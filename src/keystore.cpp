// ============================================================
//  keystore.cpp  -  the key store v2 (see keystore.h)
// ============================================================
#include "keystore.h"
#include "seccore.h"
#include <string.h>
#include <stddef.h>
#include "mbedtls/hkdf.h"
#include "mbedtls/md.h"
#include "monocypher/monocypher.h"
#ifndef KS_HOST
#include <Arduino.h>
#include <WiFi.h>
#include "esp_partition.h"
#include "esp_efuse.h"
#include "esp_hmac.h"
#include "esp_attr.h"
#include "esp_system.h"
#include "esp_heap_caps.h"
#include "nvs_flash.h"
#endif

namespace ks {

// ---------------------------------------------------------------- platform (device here, host in the tests)
namespace plat {
bool readAt(uint32_t off, void* b, size_t n);
bool writeSector(uint32_t off, const void* b, size_t n);   // erase the 4 KB sector, then write
bool eraseSector(uint32_t off);
int  chipState();                                           // 1 ours, 0 free, -1 cannot
bool chipBurn(const uint8_t k[32]);
bool chipHmac(const void* m, size_t n, uint8_t out[32]);
void trueRandom(void* p, size_t n);
uint32_t ms();
void* bigAlloc(size_t n);
void bigFree(void* p);
void wipeRest();                                            // NVS + core dump
void restart();
bool rtcTake(uint8_t mk[32]);
void rtcPut(const uint8_t mk[32]);
}  // namespace plat

namespace {

constexpr uint32_t OFF_A = 2 * 4096, OFF_B = 3 * 4096;      // in the key area of the "spiffs" partition
constexpr char MAGIC[8] = {'S', 'I', 'C', 'H', 'K', 'S', '2', 0};
enum : uint16_t { F_CHIP = 1, F_PIN = 2, F_RC = 4, F_DURESS = 8 };

struct Rec {
  char     magic[8];
  uint16_t ver;            // 1
  uint16_t flags;
  uint32_t gen;            // the newer valid record wins
  uint32_t argonKiB, argonT, chainN;
  uint32_t fails;          // wrong tries in a row
  uint8_t  salt[16];
  uint8_t  chipChk[8];     // HMAC_chip("SICH chip check v1"): another chip gives another value
  uint8_t  mkChk[8];       // HMAC(device key, "SICH mk check v1")
  uint8_t  wrapMK[60];     // the device key: nonce 12 | ciphertext 32 | tag 16
  uint8_t  wrapRC[60];     // the same key under the recovery code
  uint8_t  duress[16];
  uint8_t  sum[32];        // SHA-256 of everything above
};
static_assert(sizeof(Rec) <= 4096, "record > sector");

Rec         s_rec;
bool        s_have = false;
State       s_state = PLAIN;
const char* s_why = "";
uint32_t    s_lastFail = 0;
uint32_t    ARGON_KIB = 4096, T_CHIP = 2, T_NOCHIP = 6, CHAIN_MS = 1500;
void      (*s_beforeWipe)() = nullptr;         // main: stop the mesh first (no record is written while the sectors go)
void      (*s_beforeRestart)() = nullptr;      // main: confirm a firmware on probation (keystore.h)
bool        s_hmacErr = false;                 // the chip key did not answer (not: answered differently)

// the chip's HMAC, tried 3 times: one glitch must not look like "another chip"
bool chipHmac3(const void* m, size_t n, uint8_t out[32]) {
  for (int i = 0; i < 3; i++) if (plat::chipHmac(m, n, out)) return true;
  s_hmacErr = true; return false;
}
void restartNow() { if (s_beforeRestart) s_beforeRestart(); plat::restart(); }

void zero(void* p, size_t n) { volatile uint8_t* v = (volatile uint8_t*)p; while (n--) *v++ = 0; }

void sumOf(const Rec& r, uint8_t out[32]) { sec::sha256(&r, offsetof(Rec, sum), out); }
bool recOk(const Rec& r) {
  if (memcmp(r.magic, MAGIC, 8) != 0 || r.ver != 1) return false;
  uint8_t h[32]; sumOf(r, h);
  if (!sec::ctEqual(h, r.sum, 32)) return false;
  return r.argonKiB >= 8 && r.argonKiB <= 16384 && r.argonT >= 1 && r.argonT <= 16 && r.chainN <= 4000000;   // sane limits
}
bool hasMagic(const Rec& r) { return memcmp(r.magic, MAGIC, 8) == 0; }

// the newer valid record; dmg = a record is there but damaged
bool readRecs(Rec& out, bool& dmg) {
  Rec a, b; dmg = false;
  bool ra = plat::readAt(OFF_A, &a, sizeof(a)), rb = plat::readAt(OFF_B, &b, sizeof(b));
  bool oa = ra && recOk(a), ob = rb && recOk(b);
  if ((ra && hasMagic(a) && !oa) || (rb && hasMagic(b) && !ob)) dmg = true;
  if (!oa && !ob) return false;
  out = (oa && (!ob || a.gen >= b.gen)) ? a : b;
  zero(&a, sizeof(a)); zero(&b, sizeof(b));
  return true;
}
bool writeAt(uint32_t off, const Rec& r) {
  if (!plat::writeSector(off, &r, sizeof(r))) return false;
  Rec chk;
  bool ok = plat::readAt(off, &chk, sizeof(chk)) && memcmp(&chk, &r, sizeof(r)) == 0;
  zero(&chk, sizeof(chk));
  return ok;
}
// the new record goes into the slot that does not hold the current one, is read back, and only then
// replaces the old one as well: no older record (an old PIN, no PIN, a lower fail count) stays behind
bool writeRec(Rec& r) {
  r.gen = (s_have ? s_rec.gen : 0) + 1;
  sumOf(r, r.sum);
  const uint32_t first = (r.gen & 1) ? OFF_A : OFF_B, second = first == OFF_A ? OFF_B : OFF_A;
  if (!writeAt(first, r)) return false;
  s_rec = r; s_have = true;
  writeAt(second, r);                       // a failure here leaves a damaged / same record: the newest still wins
  return true;
}

void hkdf(const Rec& r, const uint8_t ikm[32], const char* label, uint8_t out[32]) {
  mbedtls_hkdf(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), r.salt, 16, ikm, 32,
               (const uint8_t*)label, strlen(label), out, 32);
}
bool chipChk(uint8_t out[8]) {
  static const char M[] = "SICH chip check v1";
  uint8_t h[32]; if (!chipHmac3(M, sizeof(M) - 1, h)) return false;
  memcpy(out, h, 8); zero(h, 32); return true;
}
void mkChk(const uint8_t mk[32], uint8_t out[8]) {
  static const char M[] = "SICH mk check v1";
  uint8_t h[32]; sec::hmac256(mk, 32, M, sizeof(M) - 1, h); memcpy(out, h, 8); zero(h, 32);
}
// a secret -> 32 bytes: Argon2id (memory-hard), then the chip chain (only this chip can run it)
bool kdf(const Rec& r, const void* secret, size_t n, uint8_t out[32]) {
  uint8_t a[32], b[32];
  void* work = plat::bigAlloc((size_t)r.argonKiB * 1024);
  if (!work) { s_why = "no memory for the PIN check"; return false; }
  crypto_argon2_config cfg = {CRYPTO_ARGON2_ID, r.argonKiB, r.argonT, 1};
  crypto_argon2_inputs in = {(const uint8_t*)secret, r.salt, (uint32_t)n, 16};
  crypto_argon2(a, 32, work, cfg, in, crypto_argon2_no_extras);
  zero(work, (size_t)r.argonKiB * 1024);
  plat::bigFree(work);
  if (r.flags & F_CHIP) {
    for (uint32_t i = 0; i < r.chainN; i++) {
      if (!chipHmac3(a, 32, b)) { zero(a, 32); zero(b, 32); s_why = "chip key failed"; return false; }
      memcpy(a, b, 32);
#ifndef KS_HOST
      if ((i & 2047) == 2047) vTaskDelay(1);        // the other tasks breathe
#endif
    }
  }
  memcpy(out, a, 32); zero(a, 32); zero(b, 32);
  return true;
}
bool kek0(const Rec& r, uint8_t out[32]) {
  uint8_t m[10 + 16]; memcpy(m, "SICH T0 v1", 10); memcpy(m + 10, r.salt, 16);
  uint8_t h[32]; if (!chipHmac3(m, sizeof(m), h)) return false;
  hkdf(r, h, "SICH KEK0 v1", out); zero(h, 32); return true;
}
void aad(const Rec& r, const char* what, uint8_t out[26]) { memcpy(out, what, 10); memcpy(out + 10, r.salt, 16); }
bool wrap(const Rec& r, const char* what, const uint8_t kek[32], const uint8_t mk[32], uint8_t out[60]) {
  uint8_t a[26]; aad(r, what, a); return sec::sealKey(kek, a, 26, mk, 32, out);
}
bool unwrap(const Rec& r, const char* what, const uint8_t kek[32], const uint8_t in[60], uint8_t mk[32]) {
  uint8_t a[26]; aad(r, what, a); return sec::openKey(kek, a, 26, in, 60, mk);
}
// the recovery code: only its 24 digits count (spaces / dashes are allowed when typed)
bool rcDigits(const char* t, char out[RC_DIGITS + 1]) {
  int n = 0;
  for (const char* c = t; *c; c++) {
    if (*c >= '0' && *c <= '9') { if (n >= RC_DIGITS) return false; out[n++] = *c; }
    else if (*c != ' ' && *c != '-') return false;
  }
  out[n] = 0; return n == RC_DIGITS;
}
bool rcKek(const Rec& r, const char d[RC_DIGITS], uint8_t out[32]) {
  char s[3 + RC_DIGITS]; memcpy(s, "RC:", 3); memcpy(s + 3, d, RC_DIGITS);
  uint8_t b[32]; bool ok = kdf(r, s, sizeof(s), b);
  if (ok) hkdf(r, b, "SICH KEKRC v1", out);
  zero(b, 32); zero(s, sizeof(s)); return ok;
}
uint32_t calibrate() {
  uint8_t x[32] = {1}, y[32];
  uint32_t n = 0, t0 = plat::ms(), el = 0;
  while ((el = plat::ms() - t0) < 250) { for (int i = 0; i < 64; i++) { plat::chipHmac(x, 32, y); memcpy(x, y, 32); } n += 64; }
  uint64_t N = (uint64_t)n * CHAIN_MS / (el ? el : 1);
  if (N < 1000) N = 1000;
  if (N > 4000000) N = 4000000;
  return (uint32_t)N;
}
void makeRc(char out[RC_DIGITS + 1]) {
  int n = 0;
  while (n < RC_DIGITS) {
    uint8_t b[32]; plat::trueRandom(b, sizeof(b));
    for (int i = 0; i < 32 && n < RC_DIGITS; i++) if (b[i] < 250) out[n++] = '0' + b[i] % 10;   // no modulo bias
    zero(b, 32);
  }
  out[n] = 0;
}
void failsFromBoot() { if (s_rec.fails >= 3) s_lastFail = plat::ms(); }

}  // namespace

// ================================================================ public
void begin() {
  uint8_t hand[32]; const bool haveHand = plat::rtcTake(hand);   // taken (and erased) at once, whatever happens next
  Rec r; bool dmg = false;
  if (!readRecs(r, dmg)) {
    s_have = false;
    if (dmg) {                              // a v2 record is there but damaged
      uint8_t k[32];
      zero(hand, 32);
      if (sec::legacyKey(k)) { sec::setMaster(k); zero(k, 32); s_state = PLAIN; s_why = "key record damaged: the old one is used"; return; }
      s_state = BROKEN; s_why = "both key records are damaged"; return;
    }
    zero(hand, 32);
    sec::begin();                           // the old way (plain record; made on the first start)
    s_state = PLAIN;
    return;
  }
  s_rec = r; s_have = true; zero(&r, sizeof(r));
  if (s_rec.fails >= (uint32_t)MAX_FAILS) { zero(hand, 32); wipe(); return; }   // a wipe cut short by a power loss
  failsFromBoot();
  if (s_rec.flags & F_CHIP) {
    uint8_t c[8]; s_hmacErr = false;
    if (plat::chipState() != 1 || !chipChk(c) || !sec::ctEqual(c, s_rec.chipChk, 8)) {
      zero(hand, 32);
      s_state = FOREIGN; s_why = s_hmacErr ? "the chip key did not answer" : "the keys belong to another chip"; return;
    }
  }
  { uint8_t k[32];                          // a protect() that stopped before erasing the old plain record
    if (sec::legacyKey(k)) { zero(k, 32); sec::eraseLegacy(); } }
  uint8_t mk[32], c[8];
  if (haveHand) {                           // the right PIN was entered just before this restart
    mkChk(hand, c);
    if (sec::ctEqual(c, s_rec.mkChk, 8)) { sec::setMaster(hand); zero(hand, 32); s_state = OPEN; return; }
  }
  zero(hand, 32);
  if (!(s_rec.flags & F_PIN)) {
    uint8_t k[32];
    bool ok = kek0(s_rec, k) && unwrap(s_rec, "SICHKS2 mk", k, s_rec.wrapMK, mk);
    zero(k, 32);
    if (!ok) { s_state = FOREIGN; s_why = "the key does not open with this chip"; return; }
    sec::setMaster(mk); zero(mk, 32); s_state = OPEN; return;
  }
  s_state = LOCKED;
}

State state() { return s_state; }
bool hmacError() { return s_hmacErr; }
void setBeforeRestart(void (*f)()) { s_beforeRestart = f; }
void setBeforeWipe(void (*f)()) { s_beforeWipe = f; }
bool pinLooksLikeCode(const char* p) { char d[RC_DIGITS + 1]; bool r = rcDigits(p, d); zero(d, sizeof(d)); return r; }
bool locked() { return s_state == LOCKED || s_state == FOREIGN || s_state == BROKEN; }
bool chipBound() { return s_have && (s_rec.flags & F_CHIP); }
bool pinSet() { return s_have && (s_rec.flags & F_PIN); }
bool duressSet() { return s_have && (s_rec.flags & F_DURESS); }
int  chipKey() { return plat::chipState(); }
int  fails() { return s_have ? (int)s_rec.fails : 0; }
const char* why() { return s_why; }
uint32_t waitMs() {
  if (!s_have || s_rec.fails < 3) return 0;
  uint32_t d = 5000u << (s_rec.fails - 3 > 6 ? 6 : s_rec.fails - 3);
  if (d > 300000) d = 300000;
  uint32_t el = plat::ms() - s_lastFail;
  return el >= d ? 0 : d - el;
}

int protect(bool bind, const char* pin, char* rcOut) {
  s_why = "";
  if (s_state != OPEN && s_state != PLAIN) return E_STATE;
  if (!sec::ready()) { s_why = "no device key"; return E_STATE; }
  const size_t pl = pin ? strlen(pin) : 0;
  int cs = plat::chipState();
  const bool useChip = cs == 1 || (bind && cs == 0);
  if (bind && cs == -1) { s_why = "the chip key block is not free"; return E_CHIP; }
  if (!useChip && pl < (size_t)PASS_MIN_NOCHIP) { s_why = "without the chip key: a passphrase of 12+ characters"; return E_SHORT; }
  if (useChip && pl > 0 && pl < (size_t)PIN_MIN_CHIP) { s_why = "the PIN: 6 or more"; return E_SHORT; }
  if (pl && pinLooksLikeCode(pin)) { s_why = "24 digits look like the recovery code"; return E_CODE; }
  if (useChip && cs == 0) {
    uint8_t k[32]; plat::trueRandom(k, 32);
    bool ok = plat::chipBurn(k);
    zero(k, 32);
    if (!ok || plat::chipState() != 1) { s_why = "burning the chip key failed"; return E_BURN; }
  }
  uint8_t mk[32]; sec::masterKey(mk);
  Rec r; memset(&r, 0, sizeof(r));
  memcpy(r.magic, MAGIC, 8); r.ver = 1;
  r.flags = (useChip ? F_CHIP : 0) | F_RC | (pl ? F_PIN : 0);
  plat::trueRandom(r.salt, 16);
  r.argonKiB = ARGON_KIB; r.argonT = useChip ? T_CHIP : T_NOCHIP;
  r.chainN = useChip ? calibrate() : 0;
  if (useChip && !chipChk(r.chipChk)) { zero(mk, 32); s_why = "chip key failed"; return E_CHIP; }
  mkChk(mk, r.mkChk);
  uint8_t kek[32], b[32], back[32];
  bool ok;
  if (pl) { ok = kdf(r, pin, pl, b); if (ok) hkdf(r, b, "SICH KEK1 v1", kek); zero(b, 32); }
  else ok = kek0(r, kek);
  ok = ok && wrap(r, "SICHKS2 mk", kek, mk, r.wrapMK) && unwrap(r, "SICHKS2 mk", kek, r.wrapMK, back) && sec::ctEqual(back, mk, 32);
  zero(kek, 32); zero(back, 32);
  char rc[RC_DIGITS + 1];
  if (ok) {
    makeRc(rc);
    ok = rcKek(r, rc, kek) && wrap(r, "SICHKS2 rc", kek, mk, r.wrapRC) && unwrap(r, "SICHKS2 rc", kek, r.wrapRC, back) && sec::ctEqual(back, mk, 32);
    zero(kek, 32); zero(back, 32);
  }
  zero(mk, 32);
  if (!ok) { zero(rc, sizeof(rc)); if (!s_why[0]) s_why = "wrapping the key failed"; return E_VERIFY; }
  const bool wasPlain = s_state == PLAIN;
  if (!writeRec(r)) { zero(rc, sizeof(rc)); s_why = "writing the key record failed"; return E_WRITE; }
  zero(&r, sizeof(r));
  if (wasPlain) sec::eraseLegacy();          // the plain copy is gone only after the wrapped one checks out
  s_state = OPEN;
  if (rcOut) memcpy(rcOut, rc, RC_DIGITS + 1);
  zero(rc, sizeof(rc));
  return OK;
}

int setDuress(const char* pin) {
  s_why = "";
  if (s_state != OPEN || !pinSet()) return E_STATE;
  Rec r = s_rec;
  const size_t pl = pin ? strlen(pin) : 0;
  if (!pl) { r.flags &= ~F_DURESS; memset(r.duress, 0, 16); return writeRec(r) ? OK : E_WRITE; }
  if (pl < (size_t)((r.flags & F_CHIP) ? PIN_MIN_CHIP : PASS_MIN_NOCHIP)) { s_why = "too short"; return E_SHORT; }
  if (pinLooksLikeCode(pin)) { s_why = "24 digits look like the recovery code"; return E_CODE; }
  uint8_t b[32], kek[32], mk[32], t[32];
  if (!kdf(r, pin, pl, b)) return E_MEM;
  hkdf(r, b, "SICH KEK1 v1", kek);
  const bool same = unwrap(r, "SICHKS2 mk", kek, r.wrapMK, mk);
  zero(mk, 32); zero(kek, 32);
  if (same) { zero(b, 32); s_why = "the duress PIN must differ from the PIN"; return E_SAME; }
  hkdf(r, b, "SICH duress v1", t); zero(b, 32);
  memcpy(r.duress, t, 16); zero(t, 32);
  r.flags |= F_DURESS;
  return writeRec(r) ? OK : E_WRITE;
}

int unlock(const char* text) {
  s_why = "";
  if (s_state != LOCKED) return T_ERROR;
  if (waitMs()) return T_WAIT;
  char d[RC_DIGITS + 1];
  const bool isRc = (s_rec.flags & F_RC) && rcDigits(text, d);
  if (!isRc) zero(d, sizeof(d));
  // the memory first: a check that cannot run must not cost a try
  void* probe = plat::bigAlloc((size_t)s_rec.argonKiB * 1024);
  if (!probe) { zero(d, sizeof(d)); s_why = "no memory for the PIN check"; return T_ERROR; }
  plat::bigFree(probe);
  // count the try BEFORE the slow check: pulling the power during it does not give a free guess
  Rec r = s_rec; r.fails++;
  if (!writeRec(r)) { zero(d, sizeof(d)); s_why = "writing the key record failed"; return T_ERROR; }
  uint8_t kek[32], b[32], mk[32];
  bool ok = false, duress = false;
  if (isRc) {
    ok = rcKek(s_rec, d, kek) && unwrap(s_rec, "SICHKS2 rc", kek, s_rec.wrapRC, mk);
    zero(d, sizeof(d));
  } else if (kdf(s_rec, text, strlen(text), b)) {
    hkdf(s_rec, b, "SICH KEK1 v1", kek);
    ok = unwrap(s_rec, "SICHKS2 mk", kek, s_rec.wrapMK, mk);
    if (!ok && (s_rec.flags & F_DURESS)) { uint8_t t[32]; hkdf(s_rec, b, "SICH duress v1", t); duress = sec::ctEqual(t, s_rec.duress, 16); zero(t, 32); }
    zero(b, 32);
  } else {                                   // the check could not run (memory / the chip key): no try spent
    zero(kek, 32); Rec u = s_rec; u.fails = u.fails ? u.fails - 1 : 0; writeRec(u); s_hmacErr = false; return T_ERROR;
  }
  zero(kek, 32);
  if (duress) { zero(mk, 32); wipe(); return T_WIPED; }
  if (ok) {
    uint8_t c[8]; mkChk(mk, c);
    if (!sec::ctEqual(c, s_rec.mkChk, 8)) { zero(mk, 32); s_why = "key check failed"; return T_ERROR; }
    Rec z = s_rec; z.fails = 0; writeRec(z);
    plat::rtcPut(mk); zero(mk, 32);
    restartNow();                             // the next boot is open (keystore.h)
    return T_OK;
  }
  zero(mk, 32);
  if (s_hmacErr) { Rec u = s_rec; u.fails = u.fails ? u.fails - 1 : 0; writeRec(u); s_hmacErr = false; return T_ERROR; }   // the chip did not answer: no try spent
  s_lastFail = plat::ms();
  if (s_rec.fails >= (uint32_t)MAX_FAILS) { wipe(); return T_WIPED; }
  return T_WRONG;
}

void wipe() {
  if (s_beforeWipe) s_beforeWipe();                            // the mesh stops writing
  sec::clearKeys();
  const uint32_t newest = (s_have && (s_rec.gen & 1)) ? OFF_A : OFF_B;
  for (int i = 0; i < 3 && !plat::eraseSector(newest); i++) {}
  for (int i = 0; i < 3 && !plat::eraseSector(newest == OFF_A ? OFF_B : OFF_A); i++) {}
  for (int i = 0; i < 3 && !sec::eraseLegacy(); i++) {}
  // the mesh records (meshid.h: counter, identity, peers, tops, sectors 4..15) are sealed with the key that is gone:
  // erased too, so the next start makes a fresh identity instead of finding records it cannot open
  for (uint32_t s = 4; s <= 15; s++) for (int i = 0; i < 3 && !plat::eraseSector(s * 4096); i++) {}
  zero(&s_rec, sizeof(s_rec)); s_have = false;
  plat::wipeRest();
  restartNow();
}

#ifdef KS_HOST
void testArgon(uint32_t kib, uint32_t tChip, uint32_t tNoChip, uint32_t chainMs) { ARGON_KIB = kib; T_CHIP = tChip; T_NOCHIP = tNoChip; CHAIN_MS = chainMs; }
void testReset() { zero(&s_rec, sizeof(s_rec)); s_have = false; s_state = PLAIN; s_why = ""; s_lastFail = 0; s_hmacErr = false; }
#endif

// ================================================================ device platform
#ifndef KS_HOST
namespace plat {
static const esp_partition_t* part() {
  static const esp_partition_t* p = nullptr;
  if (!p) p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, nullptr);
  return p;
}
bool readAt(uint32_t off, void* b, size_t n) { return part() && esp_partition_read(part(), off, b, n) == ESP_OK; }
bool eraseSector(uint32_t off) { return part() && esp_partition_erase_range(part(), off, 4096) == ESP_OK; }
bool writeSector(uint32_t off, const void* b, size_t n) { return eraseSector(off) && esp_partition_write(part(), off, b, n) == ESP_OK; }
int chipState() {
  if (esp_efuse_get_key_purpose(EFUSE_BLK_KEY5) == ESP_EFUSE_KEY_PURPOSE_HMAC_UP) return 1;
  return esp_efuse_key_block_unused(EFUSE_BLK_KEY5) ? 0 : -1;
}
bool chipBurn(const uint8_t k[32]) { return esp_efuse_write_key(EFUSE_BLK_KEY5, ESP_EFUSE_KEY_PURPOSE_HMAC_UP, k, 32) == ESP_OK; }
bool chipHmac(const void* m, size_t n, uint8_t out[32]) { return esp_hmac_calculate(HMAC_KEY5, m, n, out) == ESP_OK; }
// the hardware RNG is only pseudo-random until the RF subsystem runs (ESP-IDF "Random Number Generation")
void trueRandom(void* p, size_t n) {
  const bool rf = WiFi.getMode() != WIFI_OFF;
  if (!rf) { WiFi.mode(WIFI_STA); delay(100); }
  esp_fill_random(p, n);
  if (!rf) WiFi.mode(WIFI_OFF);
}
uint32_t ms() { return millis(); }
void* bigAlloc(size_t n) { return heap_caps_aligned_alloc(8, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
void bigFree(void* p) { heap_caps_free(p); }
void wipeRest() {
  nvs_flash_erase();                                           // settings, Wi-Fi passwords, Bluetooth bonds
  const esp_partition_t* c = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_COREDUMP, nullptr);
  if (c) esp_partition_erase_range(c, 0, c->size);
}
void restart() { delay(200); esp_restart(); }
// the device key crosses ONE software restart in RTC memory (not kept over a power cut), then it is erased
struct Hand { uint32_t magic, inv; uint8_t mk[32]; };
RTC_NOINIT_ATTR static Hand s_hand;
constexpr uint32_t HAND_MAGIC = 0x4B53484Eu;                  // "KSHN"
bool rtcTake(uint8_t mk[32]) {
  const bool ok = s_hand.magic == HAND_MAGIC && s_hand.inv == ~HAND_MAGIC && esp_reset_reason() == ESP_RST_SW;
  if (ok) memcpy(mk, s_hand.mk, 32);
  zero(&s_hand, sizeof(s_hand));
  return ok;
}
void rtcPut(const uint8_t mk[32]) { memcpy(s_hand.mk, mk, 32); s_hand.inv = ~HAND_MAGIC; s_hand.magic = HAND_MAGIC; }
}  // namespace plat
#endif

}  // namespace ks
