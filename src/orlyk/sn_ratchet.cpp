// sn_ratchet.cpp - see sn_ratchet.h. Names follow the spec's pseudocode.
#include "sn_ratchet.h"
#include "sn_crypto.h"
#include <string.h>

namespace sn {
namespace {

void kdfRkHe(const uint8_t rk[32], const uint8_t dh[32], uint8_t rkOut[32], uint8_t ck[32], uint8_t nhk[32]) {
  uint8_t o[96]; hkdf(rk, 32, dh, 32, "ORLYK1 ratchet", o, 96);
  memcpy(rkOut, o, 32); memcpy(ck, o + 32, 32); memcpy(nhk, o + 64, 32); wipe(o, 96);
}
void kdfCk(uint8_t ck[32], uint8_t mk[32]) {
  const uint8_t c1 = 0x01, c2 = 0x02; uint8_t next[32];
  hmac(ck, 32, &c1, 1, nullptr, 0, mk); hmac(ck, 32, &c2, 1, nullptr, 0, next);
  memcpy(ck, next, 32); wipe(next, 32);
}
bool encryptMsg(const uint8_t mk[32], const uint8_t* ad, const uint8_t* encHdr, const uint8_t* pt, uint8_t* out) {
  uint8_t kn[44]; if (!hkdf(nullptr, 0, mk, 32, "ORLYK1 message", kn, 44)) return false;
  uint8_t a[32 + RB_HDR]; memcpy(a, ad, 32); memcpy(a + 32, encHdr, RB_HDR);
  bool ok = gcmSeal(kn, kn + 32, a, sizeof(a), pt, RB_PT, out);
  wipe(kn, 44); return ok;
}
bool decryptMsg(const uint8_t mk[32], const uint8_t* ad, const uint8_t* encHdr, const uint8_t* ct, uint8_t* pt) {
  uint8_t kn[44]; if (!hkdf(nullptr, 0, mk, 32, "ORLYK1 message", kn, 44)) return false;
  uint8_t a[32 + RB_HDR]; memcpy(a, ad, 32); memcpy(a + 32, encHdr, RB_HDR);
  bool ok = gcmOpen(kn, kn + 32, a, sizeof(a), ct, RB_PT + 16, pt);
  wipe(kn, 44); return ok;
}
// HENCRYPT: a random nonce per header (the header key encrypts many headers)
bool hencrypt(const uint8_t hk[32], const uint8_t dh[32], uint32_t pn, uint32_t n, uint8_t out[RB_HDR]) {
  uint8_t h[40]; memcpy(h, dh, 32);
  for (int i = 0; i < 4; i++) { h[32 + i] = (uint8_t)(pn >> (24 - 8 * i)); h[36 + i] = (uint8_t)(n >> (24 - 8 * i)); }
  if (!random(out, 12)) return false;
  return gcmSeal(hk, out, nullptr, 0, h, 40, out + 12);
}
bool hdecrypt(const uint8_t hk[32], const uint8_t in[RB_HDR], uint8_t dh[32], uint32_t& pn, uint32_t& n) {
  uint8_t h[40];
  if (!gcmOpen(hk, in, nullptr, 0, in + 12, 56, h)) return false;
  memcpy(dh, h, 32);
  pn = (uint32_t)h[32] << 24 | (uint32_t)h[33] << 16 | (uint32_t)h[34] << 8 | h[35];
  n  = (uint32_t)h[36] << 24 | (uint32_t)h[37] << 16 | (uint32_t)h[38] << 8 | h[39];
  return true;
}

}  // namespace

bool Ratchet::initAlice(const uint8_t sk[32], const uint8_t bobPub[32], const uint8_t hka[32], const uint8_t nhkb[32], const uint8_t ad32[32]) {
  wipeAll();
  if (!x25519New(dhsPriv, dhsPub)) return false;
  memcpy(dhr, bobPub, 32); hasDhr = true;
  uint8_t dh[32]; if (!x25519(dhsPriv, dhr, dh)) return false;
  kdfRkHe(sk, dh, rk, cks, nhks); wipe(dh, 32); hasCks = true;
  hasCkr = false; ns = nr = pn = 0;
  memcpy(hks, hka, 32); hasHks = true; hasHkr = false;
  memcpy(nhkr, nhkb, 32);
  memcpy(ad, ad32, 32);
  return true;
}

void Ratchet::initBob(const uint8_t sk[32], const uint8_t bobPriv[32], const uint8_t bobPub[32], const uint8_t hka[32], const uint8_t nhkb[32], const uint8_t ad32[32]) {
  wipeAll();
  memcpy(dhsPriv, bobPriv, 32); memcpy(dhsPub, bobPub, 32); hasDhr = false;
  memcpy(rk, sk, 32); hasCks = hasCkr = false; ns = nr = pn = 0;
  hasHks = false; memcpy(nhks, nhkb, 32); hasHkr = false; memcpy(nhkr, hka, 32);
  memcpy(ad, ad32, 32);
}

bool Ratchet::encrypt(const uint8_t pt[RB_PT], uint8_t body[RB_BODY]) {
  if (!hasCks || !hasHks) return false;                    // Bob cannot send before Alice's first message
  uint8_t mk[32]; kdfCk(cks, mk);
  bool ok = hencrypt(hks, dhsPub, pn, ns, body) && encryptMsg(mk, ad, body, pt, body + RB_HDR);
  wipe(mk, 32);
  if (ok) ns++;
  return ok;
}

bool Ratchet::decrypt(const uint8_t body[RB_BODY], uint8_t pt[RB_PT]) {
  const uint8_t* encHdr = body; const uint8_t* ct = body + RB_HDR;
  uint8_t dh[32]; uint32_t hpn, hn;
  // TrySkippedMessageKeysHE
  for (auto& s : skipped) {
    if (!s.used) continue;
    if (hdecrypt(s.hk, encHdr, dh, hpn, hn) && hn == s.n) {
      if (!decryptMsg(s.mk, ad, encHdr, ct, pt)) return false;
      wipe(&s, sizeof(s)); s.used = false; return true;
    }
  }
  // work on a copy: a forged or broken frame must leave the state as it was (spec 3.5)
  Ratchet t = *this;
  bool dhRatchet;
  if (t.hasHkr && hdecrypt(t.hkr, encHdr, dh, hpn, hn)) dhRatchet = false;
  else if (hdecrypt(t.nhkr, encHdr, dh, hpn, hn)) dhRatchet = true;
  else { t.wipeAll(); return false; }
  auto skip = [&](uint32_t until) -> bool {               // SkipMessageKeysHE
    if (t.nr + RB_MAX_SKIP < until) return false;
    if (!t.hasCkr) return true;
    while (t.nr < until) {
      int slot = -1; for (int i = 0; i < RB_KEEP_SKIPPED; i++) if (!t.skipped[i].used) { slot = i; break; }
      if (slot < 0) { slot = 0; for (int i = 1; i < RB_KEEP_SKIPPED; i++) if (t.skipped[i].n < t.skipped[slot].n) slot = i; }
      kdfCk(t.ckr, t.skipped[slot].mk); memcpy(t.skipped[slot].hk, t.hkr, 32);
      t.skipped[slot].n = t.nr; t.skipped[slot].used = true; t.nr++;
    }
    return true;
  };
  bool ok = true;
  if (dhRatchet) {
    ok = skip(hpn);
    if (ok) {                                              // DHRatchetHE
      t.pn = t.ns; t.ns = 0; t.nr = 0;
      memcpy(t.hks, t.nhks, 32); t.hasHks = true;
      memcpy(t.hkr, t.nhkr, 32); t.hasHkr = true;
      memcpy(t.dhr, dh, 32); t.hasDhr = true;
      uint8_t d[32];
      ok = x25519(t.dhsPriv, t.dhr, d);
      if (ok) { kdfRkHe(t.rk, d, t.rk, t.ckr, t.nhkr); t.hasCkr = true; }
      ok = ok && x25519New(t.dhsPriv, t.dhsPub) && x25519(t.dhsPriv, t.dhr, d);
      if (ok) { kdfRkHe(t.rk, d, t.rk, t.cks, t.nhks); t.hasCks = true; }
      wipe(d, 32);
    }
  }
  ok = ok && skip(hn);
  uint8_t mk[32];
  if (ok) { kdfCk(t.ckr, mk); t.nr++; ok = decryptMsg(mk, t.ad, encHdr, ct, pt); wipe(mk, 32); }
  if (ok) *this = t;
  t.wipeAll();
  return ok;
}

void Ratchet::wipeAll() { wipe(this, sizeof(*this)); }

}  // namespace sn
