// ============================================================
//  seccore.cpp  -  device key store + crypto helpers (see seccore.h)
// ============================================================
#include "seccore.h"
#include <string.h>
#include <stdio.h>
#include "mbedtls/gcm.h"
#include "mbedtls/md.h"
#include "mbedtls/hkdf.h"
#include "mbedtls/pkcs5.h"
#include "mbedtls/ecdsa.h"
#include "mbedtls/ecp.h"
#include "mbedtls/sha256.h"
#ifndef SEC_HOST
#include "esp_partition.h"
#include "esp_random.h"
#include "esp_log.h"
#include <esp_bt.h>
#include <WiFi.h>
#else
#include <stdlib.h>
extern "C" void esp_fill_random(void* buf, size_t len);
#endif

namespace sec {
namespace {

constexpr char MAGIC[8] = {'S', 'I', 'C', 'H', 'K', 'E', 'Y', '1'};
struct Rec {                       // one copy of the key record (76 bytes)
  char     magic[8];
  uint32_t ver;
  uint8_t  key[32];
  uint8_t  sum[32];                // SHA-256 of magic..key
};

bool        s_ready = false;
uint8_t     s_key[32];
uint8_t     s_sub[K_N][32];
uint32_t    s_id = 0;
const char* s_why = "not started";

bool recOk(const Rec& r) {
  if (memcmp(r.magic, MAGIC, 8) != 0 || r.ver != 1) return false;
  uint8_t h[32]; sha256(&r, offsetof(Rec, sum), h);
  return ctEqual(h, r.sum, 32);
}
void makeRec(Rec& r, const uint8_t key[32]) {
  memset(&r, 0, sizeof(r));
  memcpy(r.magic, MAGIC, 8); r.ver = 1; memcpy(r.key, key, 32);
  sha256(&r, offsetof(Rec, sum), r.sum);
}

void derive() {
  static const char* INFO[K_N] = {"SICH web v1", "SICH files v1", "SICH auth v1", "SICH mesh v2"};
  const mbedtls_md_info_t* md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
  static const uint8_t salt[] = "SICH-P4 device key";
  for (int i = 0; i < K_N; i++)
    mbedtls_hkdf(md, salt, sizeof(salt) - 1, s_key, 32, (const uint8_t*)INFO[i], strlen(INFO[i]), s_sub[i], 32);
  uint8_t h[32]; sha256(s_key, 32, h);
  s_id = ((uint32_t)h[0] << 24) | ((uint32_t)h[1] << 16) | ((uint32_t)h[2] << 8) | h[3];
  s_ready = true; s_why = "";
}

bool gcm(bool enc, const uint8_t key[32], const void* aad, size_t aadN, const uint8_t* in, size_t n, uint8_t* out) {
  mbedtls_gcm_context c; mbedtls_gcm_init(&c);
  bool ok = mbedtls_gcm_setkey(&c, MBEDTLS_CIPHER_ID_AES, key, 256) == 0;
  if (ok && enc) {
    // a synthetic nonce: HMAC(nonce key, random 16 | aad | plaintext). The hardware RNG is only pseudo-random
    // while the radio is off; if its output ever repeats, the nonce still repeats only for the very same
    // aad + plaintext (= the very same ciphertext: nothing leaks). Decrypting reads the stored nonce: old records open.
    uint8_t nk[32], rnd[16], h[32];
    hmac256(key, 32, "SICH gcm nonce key v1", 21, nk);
    random(rnd, sizeof(rnd));
    const mbedtls_md_info_t* md = mbedtls_md_info_from_type(MBEDTLS_MD_SHA256);
    mbedtls_md_context_t m; mbedtls_md_init(&m);
    ok = mbedtls_md_setup(&m, md, 1) == 0 && mbedtls_md_hmac_starts(&m, nk, 32) == 0 &&
         mbedtls_md_hmac_update(&m, rnd, sizeof(rnd)) == 0 &&
         (aadN == 0 || mbedtls_md_hmac_update(&m, (const uint8_t*)aad, aadN) == 0) &&
         (n == 0 || mbedtls_md_hmac_update(&m, in, n) == 0) && mbedtls_md_hmac_finish(&m, h) == 0;
    mbedtls_md_free(&m);
    memcpy(out, h, NONCE);
    { volatile uint8_t* v = nk; for (int i = 0; i < 32; i++) v[i] = 0; }
    { volatile uint8_t* v = h; for (int i = 0; i < 32; i++) v[i] = 0; }
    ok = ok && mbedtls_gcm_crypt_and_tag(&c, MBEDTLS_GCM_ENCRYPT, n, out, NONCE, (const uint8_t*)aad, aadN, in, out + NONCE, TAG, out + NONCE + n) == 0;
  } else if (ok) {
    if (n < OVERHEAD) ok = false;
    else ok = mbedtls_gcm_auth_decrypt(&c, n - OVERHEAD, in, NONCE, (const uint8_t*)aad, aadN, in + n - TAG, TAG, in + NONCE, out) == 0;
  }
  mbedtls_gcm_free(&c);
  return ok;
}

}  // namespace

void random(void* out, size_t n) { esp_fill_random(out, n); }

#ifndef SEC_HOST
// a NEW key needs true randomness: the hardware RNG is only pseudo-random until the RF subsystem runs
// (ESP-IDF "Random Number Generation"); bootloader_random_enable() is not in the Arduino libraries,
// so Wi-Fi is started for a moment (once: only when a key is made)
static void trueRandom(void* out, size_t n) {
  // Wi-Fi or Bluetooth running = the RF already feeds the RNG (Heltec: Bluetooth is on, Wi-Fi must stay off next to it)
  const bool rf = WiFi.getMode() != WIFI_OFF || esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_ENABLED;
  if (!rf) { WiFi.mode(WIFI_STA); delay(100); }
  esp_fill_random(out, n);
  if (!rf) WiFi.mode(WIFI_OFF);
}
#endif

bool begin() {
  if (s_ready) return true;
#ifdef SEC_HOST
  s_why = "no key store on host"; return false;
#else
  const esp_partition_t* p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, nullptr);
  if (!p || p->size < 2 * 4096) { s_why = "no key partition"; return false; }
  Rec a, b;
  if (esp_partition_read(p, 0, &a, sizeof(a)) != ESP_OK || esp_partition_read(p, 4096, &b, sizeof(b)) != ESP_OK) {
    s_why = "key store read failed"; return false;                // never make a new key because of a read error
  }
  bool okA = recOk(a), okB = recOk(b);
  if (okA && okB && memcmp(a.key, b.key, 32) != 0) okB = false;      // copies differ: copy 0 wins
  if (okA || okB) {
    const Rec& r = okA ? a : b;
    memcpy(s_key, r.key, 32);
    if (!okA || !okB) {                                               // repair the bad copy
      uint32_t off = okA ? 4096 : 0;
      if (esp_partition_erase_range(p, off, 4096) == ESP_OK) esp_partition_write(p, off, &r, sizeof(r));
      ESP_LOGW("sec", "key copy at %u repaired", (unsigned)off);
    }
  } else {
    if (!memcmp(a.magic, MAGIC, 8) || !memcmp(b.magic, MAGIC, 8))
      ESP_LOGE("sec", "both key copies are damaged: a NEW key is made, files sealed with the old one are lost");
    uint8_t k[32]; trueRandom(k, 32);
    Rec r; makeRec(r, k);
    bool w = esp_partition_erase_range(p, 0, 2 * 4096) == ESP_OK &&
             esp_partition_write(p, 0, &r, sizeof(r)) == ESP_OK &&
             esp_partition_write(p, 4096, &r, sizeof(r)) == ESP_OK;
    Rec chk; w = w && esp_partition_read(p, 0, &chk, sizeof(chk)) == ESP_OK && recOk(chk) && memcmp(chk.key, k, 32) == 0;
    if (!w) { s_why = "key store write failed"; return false; }
    memcpy(s_key, k, 32);
    memset(k, 0, sizeof(k));
    ESP_LOGW("sec", "new device key created");
  }
  derive();
  return true;
#endif
}

void setKeyForTest(const uint8_t key[32]) { memcpy(s_key, key, 32); derive(); }
void setMaster(const uint8_t key[32]) { memcpy(s_key, key, 32); derive(); }
void masterKey(uint8_t out[32]) { memcpy(out, s_key, 32); }
void clearKeys() {
  volatile uint8_t* a = s_key; for (size_t i = 0; i < sizeof(s_key); i++) a[i] = 0;
  volatile uint8_t* b = &s_sub[0][0]; for (size_t i = 0; i < sizeof(s_sub); i++) b[i] = 0;
  s_ready = false; s_why = "locked";
}
bool legacyKey(uint8_t out[32]) {
#ifdef SEC_HOST
  (void)out; return false;
#else
  const esp_partition_t* p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, nullptr);
  if (!p) return false;
  Rec a, b;
  if (esp_partition_read(p, 0, &a, sizeof(a)) != ESP_OK || esp_partition_read(p, 4096, &b, sizeof(b)) != ESP_OK) return false;
  const Rec* r = recOk(a) ? &a : (recOk(b) ? &b : nullptr);
  if (!r) return false;
  memcpy(out, r->key, 32);
  { volatile uint8_t* v = (volatile uint8_t*)&a; for (size_t i = 0; i < sizeof(a); i++) v[i] = 0; }
  { volatile uint8_t* v = (volatile uint8_t*)&b; for (size_t i = 0; i < sizeof(b); i++) v[i] = 0; }
  return true;
#endif
}
bool eraseLegacy() {
#ifdef SEC_HOST
  return true;
#else
  const esp_partition_t* p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, nullptr);
  return p && esp_partition_erase_range(p, 0, 2 * 4096) == ESP_OK;
#endif
}
bool ready() { return s_ready; }
uint32_t keyId() { return s_id; }
const char* status() { return s_why; }
void subKey(Purpose k, uint8_t out[32]) { memcpy(out, s_sub[k], 32); }

bool seal(Purpose k, const void* aad, size_t aadN, const void* in, size_t n, uint8_t* out) {
  return s_ready && k < K_N && gcm(true, s_sub[k], aad, aadN, (const uint8_t*)in, n, out);
}
bool open(Purpose k, const void* aad, size_t aadN, const uint8_t* in, size_t n, void* out) {
  return s_ready && k < K_N && gcm(false, s_sub[k], aad, aadN, in, n, (uint8_t*)out);
}
bool sealKey(const uint8_t key[32], const void* aad, size_t aadN, const void* in, size_t n, uint8_t* out) {
  return gcm(true, key, aad, aadN, (const uint8_t*)in, n, out);
}
bool openKey(const uint8_t key[32], const void* aad, size_t aadN, const uint8_t* in, size_t n, void* out) {
  return gcm(false, key, aad, aadN, in, n, (uint8_t*)out);
}

void sha256(const void* in, size_t n, uint8_t out[32]) { mbedtls_sha256((const uint8_t*)in, n, out, 0); }
void hmac256(const void* key, size_t keyN, const void* in, size_t n, uint8_t out[32]) {
  mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), (const uint8_t*)key, keyN, (const uint8_t*)in, n, out);
}
bool pbkdf2(const char* pass, const uint8_t* salt, size_t saltN, uint32_t iter, uint8_t out[32]) {
  return mbedtls_pkcs5_pbkdf2_hmac_ext(MBEDTLS_MD_SHA256, (const uint8_t*)pass, strlen(pass), salt, saltN, iter, 32, out) == 0;
}
bool ecdsaVerify(const uint8_t pub65[65], const uint8_t hash[32], const uint8_t* sig, size_t sigN) {
  mbedtls_ecp_group g; mbedtls_ecp_point q; mbedtls_mpi r, s;
  mbedtls_ecp_group_init(&g); mbedtls_ecp_point_init(&q); mbedtls_mpi_init(&r); mbedtls_mpi_init(&s);
  bool ok = false;
  do {
    if (mbedtls_ecp_group_load(&g, MBEDTLS_ECP_DP_SECP256R1)) break;
    if (mbedtls_ecp_point_read_binary(&g, &q, pub65, 65)) break;
    if (mbedtls_ecp_check_pubkey(&g, &q)) break;
    if (sigN != 64) break;                                   // raw r|s (32 + 32)
    if (mbedtls_mpi_read_binary(&r, sig, 32) || mbedtls_mpi_read_binary(&s, sig + 32, 32)) break;
    ok = mbedtls_ecdsa_verify(&g, hash, 32, &q, &r, &s) == 0;
  } while (0);
  mbedtls_mpi_free(&r); mbedtls_mpi_free(&s); mbedtls_ecp_point_free(&q); mbedtls_ecp_group_free(&g);
  return ok;
}
bool ctEqual(const void* a, const void* b, size_t n) {
  const uint8_t *x = (const uint8_t*)a, *y = (const uint8_t*)b; uint8_t d = 0;
  for (size_t i = 0; i < n; i++) d |= x[i] ^ y[i];
  return d == 0;
}

}  // namespace sec
