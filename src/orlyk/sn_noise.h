// ============================================================
//  sn_noise.h  -  Noise_XXpsk3_25519_AESGCM_SHA256 (The Noise Protocol Framework, rev 34)
//
//    -> e
//    <- e, ee, s, es
//    -> s, se, psk
//  With a psk in the pattern, "e" also does MixKey(e.pub) (spec 9.2), so every payload is encrypted.
//  Interoperates with the independent Python implementation "noiseprotocol" (tools/orlyk_test).
// ============================================================
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace sn {

struct NoiseCipher { uint8_t k[32]; bool hasK = false; uint64_t n = 0; };

class NoiseXXpsk3 {
 public:
  // s = our static private key; psk = 32 bytes; prologue may be empty
  bool init(bool initiator, const uint8_t* prologue, size_t pl, const uint8_t s[32], const uint8_t psk[32]);
  void setEphemeral(const uint8_t e[32]);   // tests only: a fixed ephemeral key
  // the next message: write (our turn) or read (theirs). false = refused / out of turn
  bool write(const uint8_t* payload, size_t plen, uint8_t* out, size_t cap, size_t& olen);
  bool read(const uint8_t* in, size_t ilen, uint8_t* payload, size_t cap, size_t& plen);
  bool done() const { return m_msg == 3; }
  bool myTurn() const { return !done() && ((m_msg % 2 == 0) == m_init); }
  // after done(): the transport keys (k1 initiator->responder, k2 back) and the handshake hash
  void split(uint8_t k1[32], uint8_t k2[32]) const;
  const uint8_t* hash() const { return m_h; }
  const uint8_t* remoteStatic() const { return m_rs; }
  void clear();
  ~NoiseXXpsk3() { clear(); }

 private:
  bool m_init = false; int m_msg = 0; bool m_fixedE = false;
  uint8_t m_s[32], m_spub[32], m_e[32], m_epub[32], m_rs[32], m_re[32], m_psk[32];
  uint8_t m_ck[32], m_h[32];
  NoiseCipher m_c;
  void mixHash(const uint8_t* d, size_t n);
  void mixKey(const uint8_t* ikm, size_t n);
  void mixKeyAndHash(const uint8_t* ikm, size_t n);
  bool encryptAndHash(const uint8_t* pt, size_t n, uint8_t* out, size_t& olen);
  bool decryptAndHash(const uint8_t* ct, size_t n, uint8_t* out, size_t& olen);
  bool dhMix(const uint8_t* priv, const uint8_t* pub);
};

}  // namespace sn
