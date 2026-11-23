// ============================================================
//  seccore.h  -  SICH-P4 security core
//
//  Device key: 32 random bytes made on the first start and kept in the "spiffs" data
//  partition (two copies, sectors 0 and 1). That area is not touched by the
//  factory .bin or by OTA updates, so the key survives reflashing; a full chip
//  erase makes a new one (data sealed with the old key is then unreadable).
//  Sub-keys per purpose are derived with HKDF-SHA256, so one purpose can never
//  open another one's data.
//
//  seal / open: AES-256-GCM (hardware AES), layout nonce(12) | ciphertext | tag(16).
//  verify: ECDSA P-256 / SHA-256 (web packages are signed on the developer's PC).
// ============================================================
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace sec {

enum Purpose : uint8_t { K_WEB = 0, K_FILES = 1, K_AUTH = 2, K_MESH = 3, K_N = 4 };
constexpr size_t NONCE = 12, TAG = 16, OVERHEAD = NONCE + TAG;

bool begin();                       // load or create the device key
bool ready();
uint32_t keyId();                   // short fingerprint of the device key (for the UI)
const char* status();               // "" = ok, else why the key store failed

void random(void* out, size_t n);   // hardware RNG

// AES-256-GCM with a device sub-key. out needs n + OVERHEAD bytes (seal) / n - OVERHEAD (open).
bool seal(Purpose k, const void* aad, size_t aadN, const void* in, size_t n, uint8_t* out);
bool open(Purpose k, const void* aad, size_t aadN, const uint8_t* in, size_t n, void* out);
// same with an explicit key (transport layer of web packages)
bool sealKey(const uint8_t key[32], const void* aad, size_t aadN, const void* in, size_t n, uint8_t* out);
bool openKey(const uint8_t key[32], const void* aad, size_t aadN, const uint8_t* in, size_t n, void* out);

void sha256(const void* in, size_t n, uint8_t out[32]);
void hmac256(const void* key, size_t keyN, const void* in, size_t n, uint8_t out[32]);
bool pbkdf2(const char* pass, const uint8_t* salt, size_t saltN, uint32_t iter, uint8_t out[32]);
bool ecdsaVerify(const uint8_t pub65[65], const uint8_t hash[32], const uint8_t* sigDer, size_t sigN);
bool ctEqual(const void* a, const void* b, size_t n);   // constant time

// derived key for a purpose (32 bytes); for code that needs its own MAC key
void subKey(Purpose k, uint8_t out[32]);

// ---- for keystore.h (the key store v2: the device key wrapped with the chip key / PIN) ----
bool legacyKey(uint8_t out[32]);           // the old plain record (sectors 0/1) without making a new one
bool eraseLegacy();                        // erase the old plain record (after keystore wrapped the key)
void setMaster(const uint8_t key[32]);     // use this device key (unwrapped by keystore)
void masterKey(uint8_t out[32]);           // the device key in use (keystore wraps it); call only when ready()
void clearKeys();                          // forget the keys in RAM (wipe)

// test hook (host): use this key instead of the partition
void setKeyForTest(const uint8_t key[32]);

}  // namespace sec
