// ============================================================
//  sichv2.cpp  -  the on-air protocol v2 crypto core (see sichv2.h, docs/sich-packet-v2.md)
// ============================================================
#include "sichv2.h"
#include <string.h>
#include "mbedtls/ccm.h"
#include "mbedtls/aes.h"
#include "mbedtls/hkdf.h"
#include "mbedtls/md.h"
#include "mbedtls/sha256.h"
#include "monocypher/monocypher.h"
#include "monocypher/monocypher-ed25519.h"

namespace v2 {
namespace {

const mbedtls_md_info_t* md() { return mbedtls_md_info_from_type(MBEDTLS_MD_SHA256); }
void wipe(void* p, size_t n) { crypto_wipe(p, n); }
void le16(uint8_t* p, uint16_t v) { p[0] = v; p[1] = v >> 8; }
void le32(uint8_t* p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }
uint16_t rd16(const uint8_t* p) { return p[0] | (p[1] << 8); }
uint32_t rd32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }

// SHA-256 over several parts
struct Sha {
  mbedtls_sha256_context c;
  Sha() { mbedtls_sha256_init(&c); mbedtls_sha256_starts(&c, 0); }
  ~Sha() { mbedtls_sha256_free(&c); }
  Sha& add(const void* p, size_t n) { if (n) mbedtls_sha256_update(&c, (const uint8_t*)p, n); return *this; }
  Sha& str(const char* s) { return add(s, strlen(s)); }
  void done(uint8_t out[32]) { mbedtls_sha256_finish(&c, out); }
};
void extract(const uint8_t* salt, size_t sn, const uint8_t* ikm, size_t in, uint8_t prk[32]) { mbedtls_hkdf_extract(md(), salt, sn, ikm, in, prk); }
void expand(const uint8_t prk[32], const char* info, uint8_t out[32]) { mbedtls_hkdf_expand(md(), prk, 32, (const uint8_t*)info, strlen(info), out, 32); }

// the full key schedule of one epoch (the ratchet output stays in here)
void schedule(const uint8_t E[32], const uint8_t netId[8], uint8_t aead[32], uint8_t hp[32], uint8_t next[32]) {
  uint8_t salt[13 + 1 + 8], prk[32];
  memcpy(salt, "SICH v2 epoch", 13); salt[13] = SUITE; memcpy(salt + 14, netId, 8);
  extract(salt, sizeof(salt), E, 32, prk);
  if (aead) expand(prk, "aead", aead);
  if (hp) expand(prk, "hp", hp);
  if (next) expand(prk, "ratchet", next);
  wipe(prk, 32);
}

void nonce(uint8_t kind, uint32_t ctr, const uint8_t sid[SID], uint8_t out[13]) {
  out[0] = kind; le32(out + 1, ctr); memcpy(out + 5, sid, SID);
}
// the header with hops_left zeroed
void hdrPlain(const uint8_t hdr[HDR], uint8_t out[HDR]) { memcpy(out, hdr, HDR); out[HDR - 1] &= 0x3F; }
// "SICHv2" | suite | net_id | header 13 with hops_left zeroed
constexpr int AAD_N = 6 + 1 + 8 + HDR;
void aad(const uint8_t netId[8], const uint8_t hdr[HDR], uint8_t out[AAD_N]) {
  memcpy(out, "SICHv2", 6); out[6] = SUITE; memcpy(out + 7, netId, 8); hdrPlain(hdr, out + 15);
}
// AES-256-ECB of one block
struct Aes {
  mbedtls_aes_context a;
  explicit Aes(const uint8_t k[32]) { mbedtls_aes_init(&a); mbedtls_aes_setkey_enc(&a, k, 256); }
  ~Aes() { mbedtls_aes_free(&a); }
  void enc(const uint8_t in[16], uint8_t out[16]) { mbedtls_aes_crypt_ecb(&a, MBEDTLS_AES_ENCRYPT, in, out); }
};
void mask(const uint8_t hp[32], uint8_t* frame) {
  uint8_t m[16]; Aes(hp).enc(frame + HDR, m);
  for (int i = 0; i < HDR; i++) frame[i] ^= m[i];
}
// AES-256-CCM, 13-byte nonce, 12-byte tag. enc: tag is written; dec: tag is read (and checked in constant time by mbedtls)
bool ccm(bool enc, const uint8_t key[32], const uint8_t n13[13], const uint8_t* ad, size_t adN, const uint8_t* in, size_t len, uint8_t* out, const uint8_t* tag) {
  mbedtls_ccm_context c; mbedtls_ccm_init(&c);
  bool ok = mbedtls_ccm_setkey(&c, MBEDTLS_CIPHER_ID_AES, key, 256) == 0;
  if (ok) ok = enc ? mbedtls_ccm_encrypt_and_tag(&c, len, n13, 13, ad, adN, in, out, (uint8_t*)tag, TAG) == 0
                   : mbedtls_ccm_auth_decrypt(&c, len, n13, 13, ad, adN, in, out, tag, TAG) == 0;
  mbedtls_ccm_free(&c);
  return ok;
}
// the message an Ed25519 signature covers: "SICH msg v2" | suite | net_id | epoch | header (hops zeroed) | SHA-256(inner | body)
constexpr int SIGMSG_N = 11 + 1 + 8 + 4 + HDR + 32;
void sigMsgH(const uint8_t netId[8], uint32_t epoch, const uint8_t hdr[HDR], const uint8_t h32[32], uint8_t out[SIGMSG_N]) {
  memcpy(out, "SICH msg v2", 11); out[11] = SUITE; memcpy(out + 12, netId, 8); le32(out + 20, epoch);
  hdrPlain(hdr, out + 24); memcpy(out + 24 + HDR, h32, 32);
}
void digest(const uint8_t inner[INNER], const uint8_t* body, int bodyN, uint8_t h32[32]) {
  Sha().add(inner, INNER).add(body, bodyN > 0 ? bodyN : 0).done(h32);
}

// ---- the traceroute trailer (spec 4.1) ----
// block = S ^ (a at byte 0, r at byte 1);  S = frame[HDR .. HDR+16]
void trlBlk(const uint8_t* S, uint8_t a, uint8_t r, uint8_t out[16]) { memcpy(out, S, 16); out[0] ^= a; out[1] ^= r; }
void trlTag(Aes& aes, const uint8_t* S, int i, uint8_t r, const uint8_t e5[5], const uint8_t prev[2], uint8_t tag[2]) {
  uint8_t b[16], o[16]; trlBlk(S, (uint8_t)(0x90 | i), r, b);
  for (int j = 0; j < 5; j++) b[2 + j] ^= e5[j];
  b[7] ^= prev[0]; b[8] ^= prev[1];
  aes.enc(b, o); tag[0] = o[0]; tag[1] = o[1];
}
uint8_t trlCountKs(Aes& aes, const uint8_t* S) { uint8_t b[16], o[16]; trlBlk(S, 0xC0, 0, b); aes.enc(b, o); return o[0]; }
// -> trailer length (1 + 8c), 0 = bad (count / an entry's check); fills ids / snrs
int trlRead(const uint8_t hp[32], const uint8_t* f, int n, uint32_t* ids, int8_t* snrs) {
  Aes aes(hp);
  const uint8_t* S = f + HDR;
  int c = f[n - 1] ^ trlCountKs(aes, S);
  if (c > TRL_MAX || n < MIN_FRAME + 1 + TRL_ENT * c) return 0;
  const uint8_t* t = f + n - 1 - TRL_ENT * c;
  uint8_t prev[2] = {0, 0};
  for (int i = 0; i < c; i++) {
    const uint8_t* e = t + TRL_ENT * i;
    uint8_t b[16], ks[16], p5[5], tg[2];
    trlBlk(S, (uint8_t)(0x80 | i), e[0], b); aes.enc(b, ks);
    for (int j = 0; j < 5; j++) p5[j] = e[1 + j] ^ ks[j];
    trlTag(aes, S, i, e[0], p5, prev, tg);
    if ((tg[0] ^ e[6]) | (tg[1] ^ e[7])) return 0;           // (constant time)
    prev[0] = e[6]; prev[1] = e[7];
    if (ids) ids[i] = rd32(p5);
    if (snrs) snrs[i] = (int8_t)p5[4];
  }
  return 1 + TRL_ENT * c;
}

}  // namespace

bool policyOk(uint8_t type, uint8_t flags) {
  if (type == 0x00 || type == 0x02) return false;          // not a type / reserved (the delivery receipt is inside a DM)
  if (((flags & F_DM) != 0) != (type == T_DM)) return false;
  if ((flags & F_TRL) && type != T_TRACE) return false;
  const bool unsignedOk = type == T_DM || type == T_SOS_ALIVE || type == T_VOICE || type == T_CTRA || type == T_CERT ||
                          type == T_REKEY || type == T_WRAP;
  if (!(flags & F_SIG) && !unsignedOk) return false;
  if ((flags & F_SIG) && type == T_DM) return false;
  if ((flags & F_PROBE) && (type != T_CTRQ || !(flags & F_SIG))) return false;
  return true;
}

// ---------------------------------------------------------------- keys
void epochKeys(const uint8_t E[32], const uint8_t netId[8], EpochKeys& out) { schedule(E, netId, out.aead, out.hp, nullptr); }
void ratchet(uint8_t E[32], const uint8_t netId[8], int n) {
  for (int i = 0; i < n; i++) { uint8_t nx[32]; schedule(E, netId, nullptr, nullptr, nx); memcpy(E, nx, 32); wipe(nx, 32); }
}
void inject(const uint8_t E[32], const uint8_t fresh[32], uint8_t out[32]) { extract(E, 32, fresh, 32, out); }
void netIdOf(const uint8_t founderEd[32], const uint8_t nonce16[16], uint8_t out[8]) {
  uint8_t h[32]; Sha().str("SICH net id v2").add(founderEd, 32).add(nonce16, 16).done(h); memcpy(out, h, 8);
}
void sidOf(const uint8_t edPub[32], uint8_t sid[SID]) {
  uint8_t h[32]; Sha().str("SICH sid v2").add(edPub, 32).done(h); memcpy(sid, h, SID);
}
void edKeys(const uint8_t seed[32], uint8_t sk64[64], uint8_t pub[32]) {
  uint8_t s[32]; memcpy(s, seed, 32);
  crypto_ed25519_key_pair(sk64, pub, s);     // (wipes its copy of the seed)
}
// the 7 encodings (sign bit masked) of the 8 small-order points, incl. non-canonical y = p, p + 1 (spec 3)
static const uint8_t SMALL_ORDER[7][32] = {
  {0},
  {1},
  {0x26, 0xe8, 0x95, 0x8f, 0xc2, 0xb2, 0x27, 0xb0, 0x45, 0xc3, 0xf4, 0x89, 0xf2, 0xef, 0x98, 0xf0,
   0xd5, 0xdf, 0xac, 0x05, 0xd3, 0xc6, 0x33, 0x39, 0xb1, 0x38, 0x02, 0x88, 0x6d, 0x53, 0xfc, 0x05},
  {0xc7, 0x17, 0x6a, 0x70, 0x3d, 0x4d, 0xd8, 0x4f, 0xba, 0x3c, 0x0b, 0x76, 0x0d, 0x10, 0x67, 0x0f,
   0x2a, 0x20, 0x53, 0xfa, 0x2c, 0x39, 0xcc, 0xc6, 0x4e, 0xc7, 0xfd, 0x77, 0x92, 0xac, 0x03, 0x7a},
  {0xec, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
   0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x7f},
  {0xed, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
   0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x7f},
  {0xee, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff,
   0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0xff, 0x7f},
};
bool edPubOk(const uint8_t pub[32]) {
  uint8_t m[32]; memcpy(m, pub, 32); m[31] &= 0x7F;
  // canonical: y < p = 2^255 - 19, i.e. not 0x7fff..ff{ed..ff}
  bool allFF = m[31] == 0x7F;
  for (int i = 1; i < 31 && allFF; i++) allFF = m[i] == 0xFF;
  if (allFF && m[0] >= 0xED) return false;
  for (int i = 0; i < 7; i++) if (!memcmp(m, SMALL_ORDER[i], 32)) return false;
  return true;
}
void xPub(const uint8_t sk[32], uint8_t pub[32]) { crypto_x25519_public_key(pub, sk); }
bool x25519(uint8_t out[32], const uint8_t sk[32], const uint8_t pub[32]) {
  static const uint8_t Z[32] = {0};
  crypto_x25519(out, sk, pub);
  return crypto_verify32(out, Z) != 0;
}

// ---------------------------------------------------------------- frames
void innerPack(const Inner& in, uint8_t o[INNER]) {
  o[0] = in.type; le16(o + 1, in.dest); le16(o + 3, in.t2s);
  o[5] = (uint8_t)(((in.hopStart & 3) << 6) | ((in.rv & 15) << 2));
}
void innerUnpack(const uint8_t i[INNER], Inner& o) {
  o.type = i[0]; o.dest = rd16(i + 1); o.t2s = rd16(i + 3); o.hopStart = i[5] >> 6; o.rv = (i[5] >> 2) & 15;
}

int build(const EpochKeys& k, const uint8_t netId[8], uint32_t epoch, const uint8_t sid[SID], uint32_t ctr,
          uint8_t hops, uint8_t flags, const Inner& in, const uint8_t* body, int bodyN,
          const uint8_t* edSk64, uint8_t out[MAX_FRAME]) {
  if ((flags & (F_RESERVED | 0xC0)) || in.hopStart > 3 || in.rv > 15 || hops > in.hopStart || bodyN < 0) return 0;
  if (bodyN && !body) return 0;
  if (!policyOk(in.type, flags)) return 0;
  const bool sig = flags & F_SIG;
  if (sig && !edSk64) return 0;
  const int ptN = INNER + bodyN + (sig ? SIG : 0), n = HDR + ptN + TAG + ((flags & F_TRL) ? 1 : 0);
  if (n > MAX_FRAME) return 0;
  uint8_t pt[MAX_FRAME];
  innerPack(in, pt);
  if (bodyN) memcpy(pt + INNER, body, bodyN);
  memcpy(out, sid, SID); le32(out + SID, ctr); out[HDR - 1] = (uint8_t)((hops << 6) | flags);
  if (sig) {
    uint8_t h[32], m[SIGMSG_N];
    digest(pt, body, bodyN, h);
    sigMsgH(netId, epoch, out, h, m);
    crypto_ed25519_sign(pt + INNER + bodyN, edSk64, m, sizeof(m));
    wipe(h, 32); wipe(m, sizeof(m));
  }
  uint8_t n13[13], ad[AAD_N];
  nonce((flags & F_PROBE) ? 0x03 : 0x01, ctr, sid, n13);            // a probe: a random number, its own nonce kind
  aad(netId, out, ad);
  bool ok = ccm(true, k.aead, n13, ad, sizeof(ad), pt, ptN, out + HDR, out + HDR + ptN);
  wipe(pt, sizeof(pt));
  if (!ok) return 0;
  mask(k.hp, out);
  if (flags & F_TRL) { Aes aes(k.hp); out[n - 1] = trlCountKs(aes, out + HDR); }   // an empty trailer (count 0)
  return n;
}

bool parse(const EpochKeys& k, const uint8_t netId[8], const uint8_t* frame, int n, Parsed& o) {
  if (n < MIN_FRAME || n > MAX_FRAME) return false;
  uint8_t h[HDR + 16]; memcpy(h, frame, HDR + 16);
  mask(k.hp, h);
  memcpy(o.sid, h, SID); o.ctr = rd32(h + SID); o.hops = h[HDR - 1] >> 6; o.flags = h[HDR - 1] & 0x3F;
  if (o.flags & F_RESERVED) return false;
  o.trlN = 0;
  if (o.flags & F_TRL) {
    int tl = trlRead(k.hp, frame, n, o.trlId, o.trlSnr);
    if (!tl) return false;
    o.trlN = (tl - 1) / TRL_ENT; n -= tl;
  }
  const int ptN = n - HDR - TAG;
  if (ptN < INNER) return false;
  uint8_t n13[13], ad[AAD_N];
  nonce((o.flags & F_PROBE) ? 0x03 : 0x01, o.ctr, o.sid, n13);
  aad(netId, h, ad);
  memcpy(o.tag, frame + HDR + ptN, TAG);
  if (!ccm(false, k.aead, n13, ad, sizeof(ad), frame + HDR, ptN, o.pt, o.tag)) { wipe(o.pt, sizeof(o.pt)); return false; }
  memcpy(o.inner, o.pt, INNER); innerUnpack(o.inner, o.in);
  if (o.hops > o.in.hopStart || (o.inner[5] & 3) || !policyOk(o.in.type, o.flags)) return false;
  o.body = o.pt + INNER; o.bodyN = ptN - INNER; o.sig = nullptr;
  if (o.flags & F_SIG) {
    if (o.bodyN < SIG) return false;
    o.bodyN -= SIG; o.sig = o.pt + INNER + o.bodyN;
  }
  return true;
}

void sigDigest(const Parsed& p, uint8_t h32[32]) { digest(p.inner, p.body, p.bodyN, h32); }

bool evidenceOk(const uint8_t edPub[32], const uint8_t netId[8], uint32_t epoch, const uint8_t sid[SID], uint32_t ctr,
                uint8_t flags, const uint8_t h32[32], const uint8_t sig[SIG]) {
  if (!edPubOk(edPub)) return false;
  uint8_t hdr[HDR], m[SIGMSG_N];
  memcpy(hdr, sid, SID); le32(hdr + SID, ctr); hdr[HDR - 1] = flags & 0x3F;
  sigMsgH(netId, epoch, hdr, h32, m);
  return crypto_ed25519_check(sig, edPub, m, sizeof(m)) == 0;
}

bool sigOk(const uint8_t edPub[32], const uint8_t netId[8], uint32_t epoch, const Parsed& p) {
  if (!p.sig) return false;
  uint8_t h[32]; sigDigest(p, h);
  return evidenceOk(edPub, netId, epoch, p.sid, p.ctr, p.flags, h, p.sig);
}

bool relay(const EpochKeys& k, uint8_t* f, int n) {
  if (n < MIN_FRAME || n > MAX_FRAME) return false;
  mask(k.hp, f);                                   // unmask (the sample, bytes 13.., is not touched)
  uint8_t h = f[HDR - 1] >> 6;
  bool ok = h > 0 && !(f[HDR - 1] & F_RESERVED);
  if (ok) f[HDR - 1] = (uint8_t)(((h - 1) << 6) | (f[HDR - 1] & 0x3F));
  mask(k.hp, f);                                   // mask again (or back as it was)
  return ok;
}

int trlAppend(const EpochKeys& k, uint8_t* f, int n, uint32_t nodeId, int8_t snr4, uint8_t r) {
  if (n < MIN_FRAME + 1 || n + TRL_ENT > MAX_FRAME) return 0;
  uint8_t h[HDR + 16]; memcpy(h, f, HDR + 16); mask(k.hp, h);
  if (!(h[HDR - 1] & F_TRL)) return 0;
  int tl = trlRead(k.hp, f, n, nullptr, nullptr);
  if (!tl) return 0;
  const int c = (tl - 1) / TRL_ENT;
  if (c >= TRL_MAX) return 0;
  Aes aes(k.hp);
  const uint8_t* S = f + HDR;
  uint8_t prev[2] = {0, 0};
  if (c) { prev[0] = f[n - 3]; prev[1] = f[n - 2]; }                // the last entry's check
  uint8_t p5[5], b[16], ks[16], tg[2];
  le32(p5, nodeId); p5[4] = (uint8_t)snr4;
  trlBlk(S, (uint8_t)(0x80 | c), r, b); aes.enc(b, ks);
  trlTag(aes, S, c, r, p5, prev, tg);
  uint8_t* e = f + n - 1;                                            // over the old count byte
  e[0] = r;
  for (int j = 0; j < 5; j++) e[1 + j] = p5[j] ^ ks[j];
  e[6] = tg[0]; e[7] = tg[1];
  e[TRL_ENT] = (uint8_t)(c + 1) ^ trlCountKs(aes, S);
  return n + TRL_ENT;
}

// ---------------------------------------------------------------- direct messages (X3DH)
namespace {
bool dmKey(const uint8_t netId[8], const uint8_t edA[32], const uint8_t edB[32], uint32_t eB, const uint8_t eph[32],
           const uint8_t ikm[96], bool ok, uint8_t k[32]) {
  if (!ok || !memcmp(edA, edB, 32)) return false;
  uint8_t salt[10 + 1 + 8 + 32 + 32 + 4 + 32], prk[32];
  memcpy(salt, "SICH v2 dm", 10); salt[10] = SUITE; memcpy(salt + 11, netId, 8);
  memcpy(salt + 19, edA, 32); memcpy(salt + 51, edB, 32); le32(salt + 83, eB); memcpy(salt + 87, eph, 32);
  extract(salt, sizeof(salt), ikm, 96, prk);
  expand(prk, "dm", k);
  wipe(prk, 32);
  return true;
}
}
bool dmSendKey(const uint8_t netId[8], const uint8_t edA[32], const uint8_t edB[32], const uint8_t xAsk[32],
               const uint8_t xB[32], const uint8_t preB[32], uint32_t eB, const uint8_t ephSk[32], uint8_t k[32]) {
  uint8_t ikm[96], eph[32];
  bool ok = x25519(ikm, xAsk, preB);                 // DH1
  ok = x25519(ikm + 32, ephSk, xB) && ok;            // DH2
  ok = x25519(ikm + 64, ephSk, preB) && ok;          // DH3
  xPub(ephSk, eph);
  ok = dmKey(netId, edA, edB, eB, eph, ikm, ok, k);
  wipe(ikm, sizeof(ikm));
  return ok;
}
bool dmRecvKey(const uint8_t netId[8], const uint8_t edA[32], const uint8_t edB[32], const uint8_t xBsk[32],
               const uint8_t xA[32], const uint8_t preBsk[32], uint32_t eB, const uint8_t eph[32], uint8_t k[32]) {
  uint8_t ikm[96];
  bool ok = x25519(ikm, preBsk, xA);
  ok = x25519(ikm + 32, xBsk, eph) && ok;
  ok = x25519(ikm + 64, preBsk, eph) && ok;
  ok = dmKey(netId, edA, edB, eB, eph, ikm, ok, k);
  wipe(ikm, sizeof(ikm));
  return ok;
}
namespace {
// the outer frame's epoch, counter, inner header (its time), the recipient and eph are authenticated too
constexpr int DMAD_N = 6 + 8 + SID + 4 + 4 + INNER + SID + 32;
void dmAd(const uint8_t netId[8], const uint8_t sidA[SID], uint32_t ctr, uint32_t epoch, const uint8_t inner[INNER],
          const uint8_t sidB[SID], const uint8_t eph[32], uint8_t ad[DMAD_N]) {
  int k = 0;
  memcpy(ad, "SICHdm", 6); k = 6; memcpy(ad + k, netId, 8); k += 8; memcpy(ad + k, sidA, SID); k += SID;
  le32(ad + k, ctr); k += 4; le32(ad + k, epoch); k += 4; memcpy(ad + k, inner, INNER); k += INNER;
  memcpy(ad + k, sidB, SID); k += SID; memcpy(ad + k, eph, 32);
}
}
int dmSeal(const uint8_t k[32], const uint8_t netId[8], const uint8_t sidA[SID], uint32_t ctr, uint32_t epoch, const uint8_t inner[INNER],
           const uint8_t sidB[SID], const uint8_t eph[32], uint8_t dmType, const uint8_t* content, int n, uint8_t* out, int outCap) {
  const int total = DM_HEAD + 1 + n + TAG;
  if (n < 0 || n > DM_MAX || (n && !content) || total > outCap) return 0;
  uint8_t pt[1 + DM_MAX]; pt[0] = dmType; if (n) memcpy(pt + 1, content, n);
  uint8_t n13[13], ad[DMAD_N];
  nonce(0x02, ctr, sidA, n13); dmAd(netId, sidA, ctr, epoch, inner, sidB, eph, ad);
  memcpy(out, sidB, SID); memcpy(out + SID, eph, 32);
  bool ok = ccm(true, k, n13, ad, sizeof(ad), pt, 1 + n, out + DM_HEAD, out + DM_HEAD + 1 + n);
  wipe(pt, sizeof(pt));
  return ok ? total : 0;
}
bool dmOpen(const uint8_t k[32], const uint8_t netId[8], const uint8_t sidA[SID], uint32_t ctr, uint32_t epoch, const uint8_t inner[INNER],
            const uint8_t* body, int n, uint8_t& dmType, uint8_t* out, int outCap, int& outN) {
  if (n < DM_HEAD + 1 + TAG || n > MAX_BODY || n - DM_HEAD - TAG - 1 > outCap) return false;
  uint8_t pt[MAX_BODY];
  uint8_t n13[13], ad[DMAD_N];
  nonce(0x02, ctr, sidA, n13); dmAd(netId, sidA, ctr, epoch, inner, body, body + SID, ad);
  const int ctN = n - DM_HEAD - TAG;
  if (!ccm(false, k, n13, ad, sizeof(ad), body + DM_HEAD, ctN, pt, body + n - TAG)) { wipe(pt, sizeof(pt)); return false; }
  dmType = pt[0]; outN = ctN - 1; if (outN) memcpy(out, pt + 1, outN);
  wipe(pt, sizeof(pt));
  return true;
}

// ---------------------------------------------------------------- SOS chain
namespace {
void sosStep(const uint8_t sid[SID], uint32_t sosId, int i, const uint8_t in[16], uint8_t out[16]) {
  uint8_t id[4], ix[2], h[32]; le32(id, sosId); le16(ix, (uint16_t)i);
  Sha().str("SICH sos v2").add(sid, SID).add(id, 4).add(ix, 2).add(in, 16).done(h); memcpy(out, h, 16);
}
}
void sosLink(const uint8_t seed[32], const uint8_t sid[SID], uint32_t sosId, int n, int i, uint8_t out[16]) {
  uint8_t id[4], h[32], x[16]; le32(id, sosId);
  Sha().str("SICH sos seed v2").add(seed, 32).add(sid, SID).add(id, 4).done(h); memcpy(x, h, 16);
  for (int k = n; k > i; k--) sosStep(sid, sosId, k, x, x);
  memcpy(out, x, 16);
  wipe(h, 32); wipe(x, 16);
}
bool sosCheck(const uint8_t anchor[16], int anchorI, const uint8_t sid[SID], uint32_t sosId, int i, const uint8_t hi[16]) {
  if (anchorI < 0 || i <= anchorI || i - anchorI > SOS_STEP_MAX || i > 0xFFFF) return false;
  uint8_t x[16]; memcpy(x, hi, 16);
  for (int k = i; k > anchorI; k--) sosStep(sid, sosId, k, x, x);
  return crypto_verify16(x, anchor) == 0;
}

// ---------------------------------------------------------------- certificates (spec 10.2)
static void certMsg(const uint8_t netId[8], uint8_t role, const uint8_t subjectEd[32], uint32_t issued,
                    const uint8_t issuerSid[SID], uint8_t* m) {   // "SICH cert v2" | suite | net | role | ed | issued | issuer sid
  int k = 0; memcpy(m, "SICH cert v2", 12); k = 12; m[k++] = SUITE; memcpy(m + k, netId, 8); k += 8; m[k++] = role;
  memcpy(m + k, subjectEd, 32); k += 32; le32(m + k, issued); k += 4; memcpy(m + k, issuerSid, SID);
}
constexpr int CERTMSG_N = 12 + 1 + 8 + 1 + 32 + 4 + SID;
void certMake(const uint8_t issuerSk64[64], const uint8_t netId[8], uint8_t role, const uint8_t subjectEd[32], uint32_t issued,
              uint8_t out[CERT_N]) {
  uint8_t isid[SID]; sidOf(issuerSk64 + 32, isid);                  // (Monocypher: the public key is the second half)
  out[0] = role; le32(out + 1, issued); memcpy(out + 5, isid, SID);
  uint8_t m[CERTMSG_N]; certMsg(netId, role, subjectEd, issued, isid, m);
  crypto_ed25519_sign(out + 5 + SID, issuerSk64, m, sizeof(m));
}
bool certOk(const uint8_t issuerEd[32], const uint8_t netId[8], const uint8_t subjectEd[32], const uint8_t cert[CERT_N]) {
  if ((cert[0] != ROLE_MEMBER && cert[0] != ROLE_ADMIN) || !edPubOk(issuerEd)) return false;
  uint8_t isid[SID]; sidOf(issuerEd, isid);
  if (memcmp(isid, cert + 5, SID)) return false;
  uint8_t m[CERTMSG_N]; certMsg(netId, cert[0], subjectEd, rd32(cert + 1), isid, m);
  return crypto_ed25519_check(cert + 5 + SID, issuerEd, m, sizeof(m)) == 0;
}

// ---------------------------------------------------------------- joining
static const char* joinLabel(uint8_t kind) { return kind == JOIN_SIG_ID ? "SICH join id v2" : "SICH join net v2"; }
void joinSig(const uint8_t edSk64[64], uint8_t kind, const uint8_t t[32], const uint8_t* data, int n, uint8_t sig[SIG]) {
  uint8_t m[16 + 32 + 256]; const int l = (int)strlen(joinLabel(kind));
  if (n < 0 || n > 256) { memset(sig, 0, SIG); return; }
  memcpy(m, joinLabel(kind), l); memcpy(m + l, t, 32); if (n) memcpy(m + l + 32, data, n);
  crypto_ed25519_sign(sig, edSk64, m, l + 32 + n);
}
bool joinSigOk(const uint8_t ed[32], uint8_t kind, const uint8_t t[32], const uint8_t* data, int n, const uint8_t sig[SIG]) {
  if (n < 0 || n > 256 || !edPubOk(ed) || (kind != JOIN_SIG_ID && kind != JOIN_SIG_NET)) return false;
  uint8_t m[16 + 32 + 256]; const int l = (int)strlen(joinLabel(kind));
  memcpy(m, joinLabel(kind), l); memcpy(m + l, t, 32); if (n) memcpy(m + l + 32, data, n);
  return crypto_ed25519_check(sig, ed, m, l + 32 + n) == 0;
}
void inviteGen(const char code[INVITE_DIGITS], const uint8_t sess[8], uint8_t g[32]) {
  uint8_t h[32]; Sha().str("SICH invite g v2").add(code, INVITE_DIGITS).add(sess, 8).done(h);
  crypto_elligator_map(g, h);                       // (the top 2 bits of h are ignored)
  wipe(h, 32);
}
bool inviteShare(const uint8_t sk[32], const uint8_t g[32], uint8_t y[32]) { return x25519(y, sk, g); }
bool inviteKeys(const uint8_t sess[8], const uint8_t yJ[32], const uint8_t yM[32], const uint8_t k[32],
                uint8_t t[32], uint8_t tagM[16], uint8_t tagJ[16], uint8_t kMJ[32], uint8_t kJM[32]) {
  static const uint8_t Z[32] = {0};
  if (crypto_verify32(k, Z) == 0 || crypto_verify32(yJ, yM) == 0) return false;
  Sha().str("SICH invite t v2").add(sess, 8).add(yJ, 32).add(yM, 32).done(t);
  uint8_t prk[32], kc[32], m[33], h[32];
  extract(t, 32, k, 32, prk);
  expand(prk, "SICH invite conf v2", kc);
  memcpy(m + 1, t, 32);
  m[0] = 'M'; mbedtls_md_hmac(md(), kc, 32, m, 33, h); memcpy(tagM, h, 16);
  m[0] = 'J'; mbedtls_md_hmac(md(), kc, 32, m, 33, h); memcpy(tagJ, h, 16);
  expand(prk, "SICH join m->j v2", kMJ); expand(prk, "SICH join j->m v2", kJM);
  wipe(prk, 32); wipe(kc, 32); wipe(h, 32);
  return true;
}
namespace {
void joinNonceAd(uint8_t kind, uint8_t part, const uint8_t t[32], uint8_t n13[13], uint8_t ad[40]) {
  memset(n13, 0, 13); n13[0] = kind; n13[1] = part;
  memcpy(ad, "SICHjoin", 8); memcpy(ad + 8, t, 32);
}
// a key of all zeros is never a join key (a wiped one): nothing is sealed / opened with it
bool zeroKey(const uint8_t k[32]) { uint8_t a = 0; for (int i = 0; i < 32; i++) a |= k[i]; return a == 0; }
}
int joinSeal(const uint8_t k[32], uint8_t kind, uint8_t part, const uint8_t t[32], const uint8_t* pt, int n, uint8_t* out, int outCap) {
  if (zeroKey(k) || n < 0 || n > MAX_FRAME - TAG || (n && !pt) || n + TAG > outCap) return 0;
  uint8_t n13[13], ad[40]; joinNonceAd(kind, part, t, n13, ad);
  return ccm(true, k, n13, ad, sizeof(ad), pt, n, out, out + n) ? n + TAG : 0;
}
bool joinOpen(const uint8_t k[32], uint8_t kind, uint8_t part, const uint8_t t[32], const uint8_t* ct, int n,
              uint8_t* out, int outCap, int& outN) {
  if (zeroKey(k) || n < TAG || n - TAG > outCap) return false;
  uint8_t n13[13], ad[40]; joinNonceAd(kind, part, t, n13, ad);
  if (!ccm(false, k, n13, ad, sizeof(ad), ct, n - TAG, out, ct + n - TAG)) { wipe(out, n - TAG); return false; }
  outN = n - TAG;
  return true;
}

// ---------------------------------------------------------------- excluding members (REKEY / WRAP)
void rekeyCommit(const uint8_t netId[8], uint16_t gen, uint32_t e, const uint8_t eNew[32], uint8_t out[32]) {
  uint8_t g[2], ee[4]; le16(g, gen); le32(ee, e);
  Sha().str("SICH rekey c v2").add(netId, 8).add(g, 2).add(ee, 4).add(eNew, 32).done(out);
}
namespace {
// "SICH rekey v2" | suite | net | head
constexpr int RKMSG_MAX = 13 + 1 + 8 + REKEY_MIN + SID * REKEY_MAX_OUT;
int rekeyMsg(const uint8_t netId[8], const uint8_t* head, int hn, uint8_t* m) {
  memcpy(m, "SICH rekey v2", 13); m[13] = SUITE; memcpy(m + 14, netId, 8); memcpy(m + 22, head, hn);
  return 22 + hn;
}
}
int rekeyMake(const uint8_t founderSk64[64], const uint8_t netId[8], uint16_t gen, uint32_t e, const uint8_t eNew[32],
              const uint8_t (*sids)[SID], int n, uint8_t* out) {
  if (n < 0 || n > REKEY_MAX_OUT || (n && !sids)) return 0;
  le16(out, gen); le32(out + 2, e); rekeyCommit(netId, gen, e, eNew, out + 6); out[38] = (uint8_t)n;
  for (int i = 0; i < n; i++) memcpy(out + REKEY_MIN + SID * i, sids[i], SID);
  const int hn = REKEY_MIN + SID * n;
  uint8_t m[RKMSG_MAX]; const int mn = rekeyMsg(netId, out, hn, m);
  crypto_ed25519_sign(out + hn, founderSk64, m, mn);
  return hn + SIG;
}
bool rekeyParse(const uint8_t founderEd[32], const uint8_t netId[8], const uint8_t* body, int n, uint16_t& gen, uint32_t& e,
                const uint8_t*& commit, int& outN, const uint8_t*& sids) {
  if (n < REKEY_MIN + SIG || !edPubOk(founderEd)) return false;
  const int k = body[38];
  if (k > REKEY_MAX_OUT || n != REKEY_MIN + SID * k + SIG) return false;
  uint8_t m[RKMSG_MAX]; const int mn = rekeyMsg(netId, body, n - SIG, m);
  if (crypto_ed25519_check(body + n - SIG, founderEd, m, mn) != 0) return false;
  gen = rd16(body); e = rd32(body + 2); commit = body + 6; outN = k; sids = body + REKEY_MIN;
  return true;
}
namespace {
bool wrapKey(const uint8_t netId[8], const uint8_t head[WRAP_HEAD], const uint8_t dh[64], uint8_t k[32]) {
  uint8_t salt[18 + 8 + WRAP_HEAD], prk[32];
  memcpy(salt, "SICH rekey wrap v2", 18); memcpy(salt + 18, netId, 8); memcpy(salt + 26, head, WRAP_HEAD);
  extract(salt, sizeof(salt), dh, 64, prk);
  expand(prk, "wrap", k);
  wipe(prk, 32);
  return true;
}
}
bool wrapSeal(const uint8_t netId[8], uint16_t gen, uint32_t e, const uint8_t sid[SID], const uint8_t xTarget[32],
              const uint8_t preTarget[32], uint32_t pe, const uint8_t ephSk[32], const uint8_t eNew[32], uint8_t out[WRAP_N]) {
  le16(out, gen); le32(out + 2, e); memcpy(out + 6, sid, SID); le32(out + 14, pe); xPub(ephSk, out + 18);
  uint8_t dh[64], k[32], n13[13] = {0x05};
  bool ok = x25519(dh, ephSk, xTarget);
  ok = x25519(dh + 32, ephSk, preTarget) && ok;
  if (ok) { wrapKey(netId, out, dh, k); ok = ccm(true, k, n13, out, WRAP_HEAD, eNew, 32, out + WRAP_HEAD, out + WRAP_HEAD + 32); }
  wipe(dh, 64); wipe(k, 32);
  return ok;
}
bool wrapOpen(const uint8_t netId[8], const uint8_t xSk[32], const uint8_t preSk[32], const uint8_t mySid[SID], const uint8_t* body, int n,
              const uint8_t commit[32], uint16_t& gen, uint32_t& e, uint8_t eNew[32]) {
  if (n != WRAP_N || memcmp(body + 6, mySid, SID)) return false;
  uint8_t dh[64], k[32], n13[13] = {0x05}, pt[32], c[32];
  bool ok = x25519(dh, xSk, body + 18);
  ok = x25519(dh + 32, preSk, body + 18) && ok;
  if (ok) { wrapKey(netId, body, dh, k); ok = ccm(false, k, n13, body, WRAP_HEAD, body + WRAP_HEAD, 32, pt, body + WRAP_HEAD + 32); }
  if (ok) { rekeyCommit(netId, rd16(body), rd32(body + 2), pt, c); ok = crypto_verify32(c, commit) == 0; }
  if (ok) { gen = rd16(body); e = rd32(body + 2); memcpy(eNew, pt, 32); }
  wipe(dh, 64); wipe(k, 32); wipe(pt, 32);
  return ok;
}

// ---------------------------------------------------------------- replay window
bool Window::fresh(uint32_t c, bool strong) const {
  if (!any) return true;
  if (c > top) return strong || c - top < AHEAD;
  uint32_t d = top - c;
  if (d >= BELOW) return false;
  return !(bits[d >> 5] & (1u << (d & 31)));
}
void Window::mark(uint32_t c) {
  if (!any) { any = true; top = c; memset(bits, 0, sizeof(bits)); bits[0] = 1; return; }
  if (c > top) {
    uint32_t s = c - top;
    if (s >= BELOW) memset(bits, 0, sizeof(bits));
    else {                                            // shift the bitmap up by s (bit d = top - d)
      uint32_t w = s >> 5, b = s & 31;
      for (int i = 31; i >= 0; i--) {
        uint32_t v = 0;
        int j = i - (int)w;
        if (j >= 0) { v = bits[j] << b; if (b && j - 1 >= 0) v |= bits[j - 1] >> (32 - b); }
        bits[i] = v;
      }
    }
    top = c; bits[0] |= 1;
    return;
  }
  uint32_t d = top - c;
  if (d < BELOW) bits[d >> 5] |= 1u << (d & 31);
}

}  // namespace v2
