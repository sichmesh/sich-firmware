// sn_crypto.cpp - see sn_crypto.h
#include "sn_crypto.h"
#include <string.h>
#include <mbedtls/ecp.h>
#include <mbedtls/md.h>
#include <mbedtls/hkdf.h>
#include <mbedtls/gcm.h>
#include <mbedtls/platform_util.h>
#if defined(ESP_PLATFORM)
#include <esp_random.h>
#else
#include <sys/random.h>
#endif

namespace sn {

bool random(uint8_t* out, size_t n) {
#if defined(ESP_PLATFORM)
  esp_fill_random(out, n);                     // true RNG while Wi-Fi / BT run (the internet chat needs Wi-Fi)
  return true;
#else
  size_t got = 0;
  while (got < n) { ssize_t r = getrandom(out + got, n - got, 0); if (r <= 0) return false; got += (size_t)r; }
  return true;
#endif
}

void wipe(void* p, size_t n) { mbedtls_platform_zeroize(p, n); }

namespace {
int rng(void*, unsigned char* o, size_t n) { return random(o, n) ? 0 : -1; }

// k * P on Curve25519; P = null means the base point
bool mul(const uint8_t priv[32], const uint8_t* peer, uint8_t out[32]) {
  uint8_t k[32]; memcpy(k, priv, 32);
  k[0] &= 248; k[31] &= 127; k[31] |= 64;     // RFC 7748 5: decodeScalar25519
  mbedtls_ecp_group g; mbedtls_mpi d; mbedtls_ecp_point P, R;
  mbedtls_ecp_group_init(&g); mbedtls_mpi_init(&d); mbedtls_ecp_point_init(&P); mbedtls_ecp_point_init(&R);
  bool ok = mbedtls_ecp_group_load(&g, MBEDTLS_ECP_DP_CURVE25519) == 0 &&
            mbedtls_mpi_read_binary_le(&d, k, 32) == 0 &&
            (peer ? mbedtls_ecp_point_read_binary(&g, &P, peer, 32) == 0      // masks the top bit (RFC 7748 5)
                  : mbedtls_ecp_copy(&P, &g.G) == 0) &&
            mbedtls_ecp_mul(&g, &R, &d, &P, rng, nullptr) == 0 &&
            mbedtls_mpi_write_binary_le(&R.MBEDTLS_PRIVATE(X), out, 32) == 0;
  mbedtls_ecp_point_free(&R); mbedtls_ecp_point_free(&P); mbedtls_mpi_free(&d); mbedtls_ecp_group_free(&g);
  wipe(k, sizeof(k));
  if (!ok) return false;
  uint8_t acc = 0; for (int i = 0; i < 32; i++) acc |= out[i];
  return acc != 0;                             // all-zero = a low-order point: refuse
}
}  // namespace

bool x25519Pub(const uint8_t priv[32], uint8_t pub[32]) { return mul(priv, nullptr, pub); }
bool x25519(const uint8_t priv[32], const uint8_t peerPub[32], uint8_t out[32]) { return mul(priv, peerPub, out); }
bool x25519New(uint8_t priv[32], uint8_t pub[32]) { return random(priv, 32) && x25519Pub(priv, pub); }

void sha256(const uint8_t* d, size_t n, uint8_t out[32]) {
  mbedtls_md(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), d, n, out);
}

void sha256two(const uint8_t* a, size_t al, const uint8_t* b, size_t bl, uint8_t out[32]) {
  mbedtls_md_context_t c; mbedtls_md_init(&c);
  mbedtls_md_setup(&c, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 0);
  mbedtls_md_starts(&c); if (al) mbedtls_md_update(&c, a, al); if (bl) mbedtls_md_update(&c, b, bl);
  mbedtls_md_finish(&c, out); mbedtls_md_free(&c);
}

void hmac(const uint8_t* key, size_t kl, const uint8_t* a, size_t al, const uint8_t* b, size_t bl, uint8_t out[32]) {
  mbedtls_md_context_t c; mbedtls_md_init(&c);
  mbedtls_md_setup(&c, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 1);
  mbedtls_md_hmac_starts(&c, key, kl);
  if (al) mbedtls_md_hmac_update(&c, a, al);
  if (b && bl) mbedtls_md_hmac_update(&c, b, bl);
  mbedtls_md_hmac_finish(&c, out);
  mbedtls_md_free(&c);
}

bool hkdf(const uint8_t* salt, size_t sl, const uint8_t* ikm, size_t il, const char* info, uint8_t* out, size_t ol) {
  return mbedtls_hkdf(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), salt, sl, ikm, il,
                      (const unsigned char*)info, info ? strlen(info) : 0, out, ol) == 0;
}

// ESP-IDF's hardware GCM refuses a null data pointer even for 0 bytes ("No input data buffer"),
// which the handshake's empty payloads are: they get a real (unused) byte to point at
static uint8_t s_none[1];

bool gcmSeal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* ad, size_t adl,
             const uint8_t* pt, size_t ptl, uint8_t* out) {
  if (!pt) pt = s_none;
  mbedtls_gcm_context g; mbedtls_gcm_init(&g);
  bool ok = mbedtls_gcm_setkey(&g, MBEDTLS_CIPHER_ID_AES, key, 256) == 0 &&
            mbedtls_gcm_crypt_and_tag(&g, MBEDTLS_GCM_ENCRYPT, ptl, nonce, 12, ad, adl, pt, out, 16, out + ptl) == 0;
  mbedtls_gcm_free(&g);
  return ok;
}

bool gcmOpen(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* ad, size_t adl,
             const uint8_t* ct, size_t ctl, uint8_t* out) {
  if (ctl < 16) return false;
  if (!out) out = s_none;                      // an empty payload with no buffer (see s_none)
  mbedtls_gcm_context g; mbedtls_gcm_init(&g);
  bool ok = mbedtls_gcm_setkey(&g, MBEDTLS_CIPHER_ID_AES, key, 256) == 0 &&
            mbedtls_gcm_auth_decrypt(&g, ctl - 16, nonce, 12, ad, adl, ct + ctl - 16, 16, ct, out) == 0;
  mbedtls_gcm_free(&g);
  if (!ok && ctl > 16) wipe(out, ctl - 16);
  return ok;
}

bool equal(const uint8_t* a, const uint8_t* b, size_t n) { uint8_t d = 0; for (size_t i = 0; i < n; i++) d |= a[i] ^ b[i]; return d == 0; }

}  // namespace sn
