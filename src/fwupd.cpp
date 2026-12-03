// ============================================================
//  fwupd.cpp  -  firmware update from the browser (see fwupd.h)
// ============================================================
#include "fwupd.h"
#include "seccore.h"
#include "web_keys.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "mbedtls/sha256.h"
#ifndef SEC_HOST
#include <Arduino.h>
#include <Preferences.h>
#include "esp_ota_ops.h"
#include "esp_app_desc.h"
#include "esp_partition.h"
#include "config.h"
#include "sdkconfig.h"
#endif

namespace fwupd {

// ================================================================= pure part
static const char MAGIC[8] = {'S','I','C','H','F','W','0','1'};

const char* errText(int e) {
  switch (e) {
    case OK: return "ok";
    case E_MAGIC: return "not a SICH firmware file (.sfw)";
    case E_SIG: return "signature is not valid";
    case E_VARIANT: return "made for another board revision";
    case E_SIZE: return "wrong size";
    case E_CHIP: return "the image does not fit this chip";
    case E_BUSY: return "another update is running";
    case E_FLASH: return "flash write failed";
    case E_HASH: return "the file is damaged (hash)";
    case E_IMAGE: return "the image did not pass the bootloader check";
    case E_BROKEN: return "the upload broke off";
    case E_SAME: return "this firmware is already running";
  }
  return "?";
}

static uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
static void cpyStr(char* dst, const uint8_t* src, int n) {             // fixed field -> C string (printable only)
  int i = 0;
  for (; i < n && src[i]; i++) dst[i] = (src[i] >= 0x20 && src[i] < 0x7f) ? (char)src[i] : '?';
  dst[i] = 0;
}

int parseHeader(const uint8_t h[HDR], Hdr& o) {
  if (memcmp(h, MAGIC, 8) != 0) return E_MAGIC;
  uint8_t hash[32]; sec::sha256(h, 128, hash);
  if (!sec::ecdsaVerify(WEB_SIGN_PUB, hash, h + 128, 64)) return E_SIG;
  cpyStr(o.variant, h + 8, 16);
  cpyStr(o.version, h + 24, 24);
  o.built = rd32(h + 48); o.imgLen = rd32(h + 52);
  memcpy(o.imgSha, h + 56, 32); memcpy(o.elfSha, h + 88, 32);
  if (o.imgLen < 1024 || !o.variant[0] || !o.version[0]) return E_SIZE;
  return OK;
}

#ifdef SICH_HELTEC_V4
const char* variant() { return "heltec-v4"; }   // Heltec WiFi LoRa 32 V4: an S3 image never goes on it, nor this one on an S3
#else
const char* variant() { return "s3"; }    // SICH-S3: one image for every ESP32-S3 N16R8 board
#endif

// what follows the three numbers: a pre-release ("-alpha.N" < "-beta.N" < "-rc.N") comes before
// the release itself; anything else ("-s3", nothing) is the release. rank 0..2 + its number, 3 = release
static int preRank(const char* s, long& n) {
  n = 0;
  if (*s != '-') return 3;
  s++;
  int r;
  if (!strncmp(s, "alpha", 5)) { r = 0; s += 5; }
  else if (!strncmp(s, "beta", 4)) { r = 1; s += 4; }
  else if (!strncmp(s, "rc", 2)) { r = 2; s += 2; }
  else return 3;
  if (*s == '.' || *s == '-') s++;
  n = strtol(s, nullptr, 10);
  return r;
}

// "2.0.0-beta.1" < "2.0.0-beta.2" < "2.0.0-beta.10" < "2.0.0-rc.1" < "2.0.0" = "2.0.0-s3" < "2.0.1-beta.1"
int cmpVersion(const char* a, const char* b) {
  for (int k = 0; k < 3; k++) {
    long x = strtol(a, (char**)&a, 10), y = strtol(b, (char**)&b, 10);
    if (x != y) return x < y ? -1 : 1;
    if (k < 2 && *a == '.') a++;
    if (k < 2 && *b == '.') b++;
  }
  long na, nb;
  int ra = preRank(a, na), rb = preRank(b, nb);
  if (ra != rb) return ra < rb ? -1 : 1;
  if (na != nb) return na < nb ? -1 : 1;
  return 0;
}

#ifndef SEC_HOST
// ================================================================= device part
namespace {

struct Rec { uint8_t elf[8]; char ver[25]; uint8_t pad[3]; uint32_t built; };   // what we know about one slot (NVS "fw")

volatile bool s_active = false, s_ready = false;
esp_ota_handle_t s_h = 0;
const esp_partition_t* s_part = nullptr;
Hdr      s_hdr;
size_t   s_got = 0;
uint8_t  s_first[24]; int s_firstN = 0;
mbedtls_sha256_context s_sha;
bool     s_probation = false;
uint32_t s_t0 = 0;
char     s_note[128] = "";
char     s_upVer[25] = "";

void recKey(const esp_partition_t* p, char* k) { snprintf(k, 12, "r_%s", p->label); }
bool recGet(const esp_partition_t* p, Rec& r) {
  char k[12]; recKey(p, k);
  Preferences pr; pr.begin("fw", true);
  bool ok = pr.getBytesLength(k) == sizeof(Rec) && pr.getBytes(k, &r, sizeof(Rec)) == sizeof(Rec);
  pr.end();
  r.ver[24] = 0;
  return ok;
}
void recPut(const esp_partition_t* p, const uint8_t* elf, const char* ver, uint32_t built) {
  Rec r = {}; memcpy(r.elf, elf, 8); snprintf(r.ver, sizeof(r.ver), "%s", ver); r.built = built;
  char k[12]; recKey(p, k);
  Preferences pr; pr.begin("fw", false); pr.putBytes(k, &r, sizeof(r)); pr.end();
}
String getStr(const char* k) { Preferences pr; pr.begin("fw", true); String s = pr.getString(k, ""); pr.end(); return s; }
void putStr(const char* k, const char* v) { Preferences pr; pr.begin("fw", false); if (v) pr.putString(k, v); else pr.remove(k); pr.end(); }

uint32_t compileTime() {                       // __DATE__ "Oct 15 2026", __TIME__ "12:34:56" (build PC clock, taken as UTC)
  static const char* M = "JanFebMarAprMayJunJulAugSepOctNovDec";
  const char* d = __DATE__; const char* t = __TIME__;
  char mn[4] = {d[0], d[1], d[2], 0};
  const char* f = strstr(M, mn);
  int mon = f ? (int)((f - M) / 3) : 0;
  int day = atoi(d + 4), yr = atoi(d + 7), hh = atoi(t), mm = atoi(t + 3), ss = atoi(t + 6);
  static const int cum[] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
  long days = (yr - 1970) * 365L + (yr - 1969) / 4 + cum[mon] + day - 1 + ((mon > 1 && yr % 4 == 0) ? 1 : 0);
  return (uint32_t)(days * 86400L + hh * 3600L + mm * 60L + ss);
}

void fail() {
  if (s_active) { esp_ota_abort(s_h); mbedtls_sha256_free(&s_sha); }
  s_active = false; s_h = 0;
}

}  // namespace

static portMUX_TYPE s_claimMux = portMUX_INITIALIZER_UNLOCKED;
static bool s_claim = false;                         // begin() in progress (the browser and the online update may race)
static int beginClaimed(const uint8_t h[HDR], size_t total);
int begin(const uint8_t h[HDR], size_t total) {
  portENTER_CRITICAL(&s_claimMux);
  bool busy = s_active || s_ready || s_claim;        // one at a time; a written / chosen firmware waits for its restart
  if (!busy) s_claim = true;
  portEXIT_CRITICAL(&s_claimMux);
  if (busy) return E_BUSY;
  int e = beginClaimed(h, total);
  portENTER_CRITICAL(&s_claimMux); s_claim = false; portEXIT_CRITICAL(&s_claimMux);
  return e;
}
static int beginClaimed(const uint8_t h[HDR], size_t total) {
  Hdr x; int e = parseHeader(h, x);
  if (e) return e;
  if (strcmp(x.variant, variant()) != 0) return E_VARIANT;
  if (total != HDR + x.imgLen) return E_SIZE;
  const esp_app_desc_t* me = esp_app_get_description();
  if (!memcmp(me->app_elf_sha256, x.elfSha, 32)) return E_SAME;
  const esp_partition_t* p = esp_ota_get_next_update_partition(nullptr);
  if (!p || x.imgLen > p->size) return E_SIZE;
  esp_ota_handle_t hh;
  if (esp_ota_begin(p, OTA_WITH_SEQUENTIAL_WRITES, &hh) != ESP_OK) return E_FLASH;
  s_h = hh; s_part = p; s_hdr = x; s_got = 0; s_firstN = 0; s_ready = false;
  snprintf(s_upVer, sizeof(s_upVer), "%s", x.version);
  mbedtls_sha256_init(&s_sha); mbedtls_sha256_starts(&s_sha, 0);
  s_active = true;
  Serial.printf("FW: update to %s (%u bytes) -> %s\n", x.version, (unsigned)x.imgLen, p->label);
  return OK;
}

int write(const uint8_t* p, size_t n) {
  if (!s_active) return E_BROKEN;
  if (s_got + n > s_hdr.imgLen) { fail(); return E_SIZE; }
  if (s_firstN < 24) {                                   // the image header: chip id + revision range
    size_t k = n < (size_t)(24 - s_firstN) ? n : (size_t)(24 - s_firstN);
    memcpy(s_first + s_firstN, p, k); s_firstN += k;
    if (s_firstN == 24) {
      uint16_t chip = s_first[12] | (s_first[13] << 8), lo = s_first[15] | (s_first[16] << 8), hi = s_first[17] | (s_first[18] << 8);
      uint16_t rev = ESP.getChipRevision();
      if (s_first[0] != 0xE9 || chip != CONFIG_IDF_FIRMWARE_CHIP_ID || rev < lo || rev > hi) {   // this chip (S3 = 9), not the P4's 18
        Serial.printf("FW: image for chip %u rev %u..%u, this is rev %u\n", chip, lo, hi, rev);
        fail(); return E_CHIP;
      }
    }
  }
  mbedtls_sha256_update(&s_sha, p, n);
  if (esp_ota_write(s_h, p, n) != ESP_OK) { fail(); return E_FLASH; }
  s_got += n;
  return OK;
}

int finish() {
  if (!s_active) return E_BROKEN;
  if (s_got != s_hdr.imgLen) { fail(); return E_BROKEN; }
  uint8_t d[32]; mbedtls_sha256_finish(&s_sha, d); mbedtls_sha256_free(&s_sha);
  if (!sec::ctEqual(d, s_hdr.imgSha, 32)) { esp_ota_abort(s_h); s_active = false; return E_HASH; }
  esp_err_t r = esp_ota_end(s_h);                        // the bootloader's own check of the image
  s_active = false; s_h = 0;
  if (r != ESP_OK) { Serial.printf("FW: esp_ota_end %s\n", esp_err_to_name(r)); return E_IMAGE; }
  recPut(s_part, s_hdr.elfSha, s_hdr.version, s_hdr.built);
  if (esp_ota_set_boot_partition(s_part) != ESP_OK) return E_IMAGE;
  putStr("try", s_part->label); putStr("tryv", s_hdr.version);
  s_ready = true;
  snprintf(s_note, sizeof(s_note), "firmware %s written: starts after the restart", s_hdr.version);
  Serial.printf("FW: %s ready in %s\n", s_hdr.version, s_part->label);
  return OK;
}

void abort() { fail(); }
bool active() { return s_active; }
int  percent() { return s_active && s_hdr.imgLen ? (int)((uint64_t)s_got * 100 / s_hdr.imgLen) : (s_ready ? 100 : 0); }
const char* upVersion() { return s_upVer; }
bool ready() { return s_ready; }

void boot() {
  const esp_partition_t* run = esp_ota_get_running_partition();
  const esp_app_desc_t* me = esp_app_get_description();
  Rec r;
  if (!recGet(run, r) || memcmp(r.elf, me->app_elf_sha256, 8) != 0) recPut(run, me->app_elf_sha256, FW_VERSION, compileTime());
  esp_ota_img_states_t st;
  if (esp_ota_get_state_partition(run, &st) == ESP_OK && st == ESP_OTA_IMG_PENDING_VERIFY) {
    s_probation = true; s_t0 = millis();
    snprintf(s_note, sizeof(s_note), "new firmware %s: checking it (%u s)", FW_VERSION, (unsigned)(PROBATION_MS / 1000));
  }
  String tr = getStr("try");
  const esp_partition_t* bad = esp_ota_get_last_invalid_partition();
  if (tr.length() && bad && tr == bad->label && tr != run->label) {
    String tv = getStr("tryv");
    snprintf(s_note, sizeof(s_note), "firmware %s did not start properly: the device went back to %s", tv.c_str(), FW_VERSION);
    putStr("try", nullptr); putStr("tryv", nullptr);
    Serial.printf("FW: %s\n", s_note);
  } else if (tr.length() && tr != run->label && !s_probation) {
    putStr("try", nullptr); putStr("tryv", nullptr);    // an old note (e.g. set to boot, then reflashed by USB)
  }
  Serial.printf("FW: running %s from %s%s\n", FW_VERSION, run->label, s_probation ? " (on probation)" : "");
}

static void confirm(const char* why) {
  if (!s_probation) return;
  s_probation = false;
  esp_ota_mark_app_valid_cancel_rollback();
  if (s_ready) return;                                 // another slot is already chosen for the next start: keep its note
  putStr("try", nullptr); putStr("tryv", nullptr);
  snprintf(s_note, sizeof(s_note), "firmware %s confirmed (%s)", FW_VERSION, why);
  Serial.printf("FW: %s\n", s_note);
}

void confirmIfHealthy() { if (s_probation && millis() - s_t0 > 10000) confirm("restarted by the user"); }
void confirmNow() { confirm("unlocked by the user"); }

void tick() {
  if (s_probation && millis() - s_t0 >= PROBATION_MS) confirm("ran 30 s");
}
bool probation() { return s_probation; }
uint32_t probationLeftMs() { uint32_t e = millis() - s_t0; return s_probation && e < PROBATION_MS ? PROBATION_MS - e : 0; }
const char* note() { return s_note; }

void slots(Slot& a, Slot& b) {
  a = {}; b = {};
  const esp_partition_t* run = esp_ota_get_running_partition();
  const esp_partition_t* oth = esp_ota_get_next_update_partition(nullptr);
  auto fill = [](Slot& s, const esp_partition_t* p, bool running) {
    if (!p) return;
    snprintf(s.label, sizeof(s.label), "%s", p->label);
    s.running = running;
    esp_app_desc_t d;
    const esp_app_desc_t* dp = nullptr;
    if (running) dp = esp_app_get_description();
    else if (esp_ota_get_partition_description(p, &d) == ESP_OK) dp = &d;
    s.present = dp != nullptr;
    if (!dp) return;
    snprintf(s.elf, sizeof(s.elf), "%02x%02x%02x%02x%02x%02x", dp->app_elf_sha256[0], dp->app_elf_sha256[1], dp->app_elf_sha256[2],
             dp->app_elf_sha256[3], dp->app_elf_sha256[4], dp->app_elf_sha256[5]);
    esp_ota_img_states_t st;
    esp_err_t e = esp_ota_get_state_partition(p, &st);
    s.valid = running || e != ESP_OK || (st != ESP_OTA_IMG_INVALID && st != ESP_OTA_IMG_ABORTED);
    Rec r;
    if (recGet(p, r) && !memcmp(r.elf, dp->app_elf_sha256, 8)) { s.known = true; snprintf(s.version, sizeof(s.version), "%s", r.ver); s.built = r.built; }
  };
  fill(a, run, true);
  if (oth && oth != run) fill(b, oth, false);
}

bool canRollback() {
  if (s_active || s_ready) return false;
  Slot a, b; slots(a, b);
  return b.present && b.valid && b.known;
}

int rollback() {
  if (!canRollback()) return E_IMAGE;
  const esp_partition_t* oth = esp_ota_get_next_update_partition(nullptr);
  if (!oth || esp_ota_set_boot_partition(oth) != ESP_OK) return E_IMAGE;
  Rec r; recGet(oth, r);
  putStr("try", oth->label); putStr("tryv", r.ver);       // it runs on probation too
  s_ready = true;
  snprintf(s_upVer, sizeof(s_upVer), "%s", r.ver);
  snprintf(s_note, sizeof(s_note), "going back to %s after the restart", r.ver);
  return OK;
}
#endif

}  // namespace fwupd

#ifndef SEC_HOST
// Arduino core: never confirm a new image at start-up by itself; fwupd::tick() does it after 30 s of running
extern "C" bool verifyRollbackLater() { return true; }
#endif
