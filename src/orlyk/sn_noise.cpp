// sn_noise.cpp - see sn_noise.h. Section numbers: the Noise spec, revision 34.
#include "sn_noise.h"
#include "sn_crypto.h"
#include <string.h>

namespace sn {
namespace {
const char NAME[] = "Noise_XXpsk3_25519_AESGCM_SHA256";   // 32 bytes: h = the name itself (5.2 InitializeSymmetric)

// 5.2 HKDF(chaining_key, input_key_material, num_outputs) with HMAC-SHA256
void hkdf2(const uint8_t ck[32], const uint8_t* ikm, size_t n, uint8_t o1[32], uint8_t o2[32], uint8_t* o3 = nullptr) {
  uint8_t tk[32], one = 1, two = 2, three = 3;
  hmac(ck, 32, ikm, n, nullptr, 0, tk);
  uint8_t t1[32], t2[32];
  hmac(tk, 32, &one, 1, nullptr, 0, t1);
  hmac(tk, 32, t1, 32, &two, 1, t2);
  if (o3) hmac(tk, 32, t2, 32, &three, 1, o3);
  memcpy(o1, t1, 32); memcpy(o2, t2, 32);
  wipe(tk, 32); wipe(t1, 32); wipe(t2, 32);
}
// 5.1 / 12.4 AESGCM: 96-bit nonce = 32 bits of zeros + 64-bit big-endian counter
void nonceOf(uint64_t n, uint8_t out[12]) { memset(out, 0, 4); for (int i = 0; i < 8; i++) out[4 + i] = (uint8_t)(n >> (56 - 8 * i)); }
}  // namespace

bool NoiseXXpsk3::init(bool initiator, const uint8_t* prologue, size_t pl, const uint8_t s[32], const uint8_t psk[32]) {
  clear();
  m_init = initiator; m_msg = 0;
  memcpy(m_s, s, 32); if (!x25519Pub(m_s, m_spub)) return false;
  memcpy(m_psk, psk, 32);
  memcpy(m_h, NAME, 32); memcpy(m_ck, m_h, 32);           // 5.2: name is exactly HASHLEN: h = name
  m_c = NoiseCipher();
  mixHash(prologue, pl);                                   // 5.3 Initialize: MixHash(prologue); XX has no pre-messages
  return true;
}
void NoiseXXpsk3::setEphemeral(const uint8_t e[32]) { memcpy(m_e, e, 32); x25519Pub(m_e, m_epub); m_fixedE = true; }

void NoiseXXpsk3::mixHash(const uint8_t* d, size_t n) {
  uint8_t out[32]; sha256two(m_h, 32, d, n, out); memcpy(m_h, out, 32);
}
void NoiseXXpsk3::mixKey(const uint8_t* ikm, size_t n) {
  uint8_t k[32]; hkdf2(m_ck, ikm, n, m_ck, k);
  memcpy(m_c.k, k, 32); m_c.hasK = true; m_c.n = 0; wipe(k, 32);
}
void NoiseXXpsk3::mixKeyAndHash(const uint8_t* ikm, size_t n) {
  uint8_t th[32], k[32]; hkdf2(m_ck, ikm, n, m_ck, th, k);
  mixHash(th, 32);
  memcpy(m_c.k, k, 32); m_c.hasK = true; m_c.n = 0; wipe(k, 32); wipe(th, 32);
}
bool NoiseXXpsk3::encryptAndHash(const uint8_t* pt, size_t n, uint8_t* out, size_t& olen) {
  if (!m_c.hasK) { memmove(out, pt, n); olen = n; mixHash(out, n); return true; }
  uint8_t nonce[12]; nonceOf(m_c.n, nonce);
  if (!gcmSeal(m_c.k, nonce, m_h, 32, pt, n, out)) return false;
  m_c.n++; olen = n + 16; mixHash(out, olen); return true;
}
bool NoiseXXpsk3::decryptAndHash(const uint8_t* ct, size_t n, uint8_t* out, size_t& olen) {
  if (!m_c.hasK) { memmove(out, ct, n); olen = n; mixHash(ct, n); return true; }
  if (n < 16) return false;
  uint8_t nonce[12]; nonceOf(m_c.n, nonce);
  uint8_t hBefore[32]; memcpy(hBefore, m_h, 32);
  if (!gcmOpen(m_c.k, nonce, hBefore, 32, ct, n, out)) return false;
  m_c.n++; olen = n - 16; mixHash(ct, n); return true;
}
bool NoiseXXpsk3::dhMix(const uint8_t* priv, const uint8_t* pub) {
  uint8_t d[32]; if (!x25519(priv, pub, d)) return false;
  mixKey(d, 32); wipe(d, 32); return true;
}

// 5.3 WriteMessage
bool NoiseXXpsk3::write(const uint8_t* payload, size_t plen, uint8_t* out, size_t cap, size_t& olen) {
  if (!myTurn()) return false;
  size_t need = (m_msg == 0 ? 32 : m_msg == 1 ? 32 + 48 : 48) + plen + 16;
  if (cap < need) return false;
  size_t o = 0, w = 0;
  if (m_msg == 0 || m_msg == 1) {                          // e
    if (!m_fixedE && !x25519New(m_e, m_epub)) return false;
    memcpy(out + o, m_epub, 32); o += 32;
    mixHash(m_epub, 32); mixKey(m_epub, 32);               // 9.2: psk handshakes also MixKey(e.pub)
  }
  if (m_msg == 1) {                                        // <- e, ee, s, es (responder)
    if (!dhMix(m_e, m_re)) return false;                   // ee
    if (!encryptAndHash(m_spub, 32, out + o, w)) return false; o += w;   // s
    if (!dhMix(m_s, m_re)) return false;                   // es: responder DH(s, re)
  } else if (m_msg == 2) {                                 // -> s, se, psk (initiator)
    if (!encryptAndHash(m_spub, 32, out + o, w)) return false; o += w;   // s
    if (!dhMix(m_s, m_re)) return false;                   // se: initiator DH(s, re)
    mixKeyAndHash(m_psk, 32);                              // psk
  }
  if (!encryptAndHash(payload, plen, out + o, w)) return false; o += w;
  olen = o; m_msg++;
  return true;
}

// 5.3 ReadMessage
bool NoiseXXpsk3::read(const uint8_t* in, size_t ilen, uint8_t* payload, size_t cap, size_t& plen) {
  if (done() || myTurn()) return false;
  size_t fixed = m_msg == 0 ? 32 : m_msg == 1 ? 32 + 48 : 48;
  if (ilen < fixed + 16 || ilen - fixed - 16 > cap) return false;
  size_t o = 0, w = 0; uint8_t tmp[32];
  if (m_msg == 0 || m_msg == 1) {                          // e
    memcpy(m_re, in, 32); o += 32;
    mixHash(m_re, 32); mixKey(m_re, 32);
  }
  if (m_msg == 1) {                                        // (initiator reads) e, ee, s, es
    if (!dhMix(m_e, m_re)) return false;                   // ee
    if (!decryptAndHash(in + o, 48, tmp, w)) return false; memcpy(m_rs, tmp, 32); o += 48;   // s
    if (!dhMix(m_e, m_rs)) return false;                   // es: initiator DH(e, rs)
  } else if (m_msg == 2) {                                 // (responder reads) s, se, psk
    if (!decryptAndHash(in + o, 48, tmp, w)) return false; memcpy(m_rs, tmp, 32); o += 48;   // s
    if (!dhMix(m_e, m_rs)) return false;                   // se: responder DH(e, rs)
    mixKeyAndHash(m_psk, 32);                              // psk
  }
  if (!decryptAndHash(in + o, ilen - o, payload, plen)) return false;
  m_msg++;
  return true;
}

void NoiseXXpsk3::split(uint8_t k1[32], uint8_t k2[32]) const { hkdf2(m_ck, nullptr, 0, k1, k2); }   // 5.2 Split

void NoiseXXpsk3::clear() {
  wipe(m_s, 32); wipe(m_e, 32); wipe(m_psk, 32); wipe(m_ck, 32); wipe(m_c.k, 32); m_c.hasK = false; m_fixedE = false;
}

}  // namespace sn
