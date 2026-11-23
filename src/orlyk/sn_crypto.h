// ============================================================
//  sn_crypto.h  -  ORLYK building blocks (mbedTLS 3.6, the same library on the device and the PC)
//
//  Only standard primitives, nothing of our own:
//    X25519 (RFC 7748), HMAC-SHA256 (RFC 2104), HKDF-SHA256 (RFC 5869), AES-256-GCM (NIST SP 800-38D).
//  Checked against pyca/cryptography (OpenSSL) in tools/orlyk_test.
// ============================================================
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace sn {

bool random(uint8_t* out, size_t n);                       // the hardware RNG (device) / getrandom (PC)
void wipe(void* p, size_t n);                              // zeroize, not optimised away

// X25519. Private keys are 32 random bytes (clamped inside, RFC 7748 5). x25519() refuses an all-zero
// result (a low-order public key from a malicious peer).
bool x25519Pub(const uint8_t priv[32], uint8_t pub[32]);
bool x25519(const uint8_t priv[32], const uint8_t peerPub[32], uint8_t out[32]);
bool x25519New(uint8_t priv[32], uint8_t pub[32]);         // a fresh key pair

void sha256(const uint8_t* d, size_t n, uint8_t out[32]);
void sha256two(const uint8_t* a, size_t al, const uint8_t* b, size_t bl, uint8_t out[32]);   // SHA256(a || b)
// HMAC-SHA256 over the concatenation of up to two parts (b may be null)
void hmac(const uint8_t* key, size_t kl, const uint8_t* a, size_t al, const uint8_t* b, size_t bl, uint8_t out[32]);
bool hkdf(const uint8_t* salt, size_t sl, const uint8_t* ikm, size_t il, const char* info, uint8_t* out, size_t ol);

// AES-256-GCM, 12-byte nonce, 16-byte tag appended: seal writes ptl+16 bytes, open reads ctl (tag included)
bool gcmSeal(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* ad, size_t adl,
             const uint8_t* pt, size_t ptl, uint8_t* out);
bool gcmOpen(const uint8_t key[32], const uint8_t nonce[12], const uint8_t* ad, size_t adl,
             const uint8_t* ct, size_t ctl, uint8_t* out);

bool equal(const uint8_t* a, const uint8_t* b, size_t n);  // constant time

}  // namespace sn
