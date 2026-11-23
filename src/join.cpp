// ============================================================
//  join.cpp  -  joining a network with an invite code (see join.h, spec section 10.1)
//
//  Every entry point runs under mid::Lock (the UI core and the radio task both call in). The radio side asks
//  txDue for a frame and tells txSent when it really went out: only then does the session move on. Repeats wait
//  3 airtimes or more, with jitter, and back off (and go one hop further after two repeats).
//  Member: every new session (a HELLO with a session id not seen) is one try of the code - a REPLY lets the asker
//  check one guess offline - so the code takes 3 sessions at most, and each session ends at a wrong tag_J.
// ============================================================
#include "join.h"
#include "meshid.h"
#include "sichv2.h"
#include "monocypher/monocypher.h"
#include <Arduino.h>
#include <string.h>

namespace join {
namespace {

enum Kind : uint8_t { K_HELLO = 1, K_REPLY = 2, K_ID = 3, K_NET = 5, K_DONE = 6 };
constexpr uint32_t INVITE_MS = 600000;                    // the code lives 10 min
constexpr uint32_t HELLO_MS = 120000;                     // new device: the inviter's REPLY within 2 min
constexpr uint32_t HANDOVER_MS = 90000;                   // after the code checked out: the hand-over
constexpr int BAD_REPLIES = 3;                            // new device: REPLYs that did not check out (each tests one code)
constexpr int REPLIES = 6;                                // member: REPLYs per session at most (3, 6, 12, 24, 24 s apart)
constexpr int DONE_AGAIN = 3;                             // new device: DONE re-armed by a late NET part, in all
constexpr uint32_t LINGER_MS = 60000;                     // the new device answers a late NET part this long after OK
constexpr uint32_t ANNOUNCE_MS = 240000;                  // member: INVITE at once, after 20 s, then every 4 min
constexpr uint32_t ANNOUNCE2_MS = 20000;
constexpr int TRIES = 3;
constexpr int ID_MAX = 32 + 32 + 1 + 24 + v2::SIG;        // ed | x | name length | name | signature

struct Sess {                                             // member: one try of the code
  bool used, dead, replyDue;
  uint8_t id[8], yJ[32], yM[32], t[32], tagM[16], tagJ[16], kMJ[32], kJM[32];
  uint8_t hops, replies; uint32_t t0, lastReply;
};

State    s_st = J_IDLE;
Why      s_why = W_NONE;
bool     s_inviter = false, s_joined = false;
uint32_t s_t0 = 0, s_linkT0 = 0, s_doneT0 = 0, s_lastTx = 0, s_lastAir = 0, s_jit = 0, s_annT = 0;
char     s_code[CODE_LEN + 1] = "", s_name[25] = "", s_peerName[25] = "";
uint8_t  s_role = 0;
int      s_rep = 0, s_annN = 0; uint8_t s_lastKind = 0;
// member
Sess     s_ss[TRIES]; int s_tries = 0, s_link = -1;
bool     s_haveId = false; uint8_t s_edJ[32], s_xJ[32];
constexpr int PARTS = 4;                                  // NET: offer, signature, certificate, excluded devices
bool     s_netReady = false; uint8_t s_part[PARTS][255]; int s_partN[PARTS] = {0, 0, 0, 0}; int s_partNext = 0;
// new device
uint8_t  s_sess[8], s_a[32], s_yJ[32], s_t[32], s_kMJ[32], s_kJM[32], s_tagJ[16], s_hops = 3;
bool     s_keys = false; int s_bad = 0, s_doneAgain = 0;
bool     s_got[PARTS] = {false, false, false, false}; uint8_t s_rx[PARTS][240]; int s_rxN[PARTS] = {0, 0, 0, 0};
uint8_t  s_idFrame[255]; int s_idN = 0;                   // our sealed ID, made once (the same bytes every time)
int      s_doneLeft = 0;
// what txDue handed out, applied by txSent
uint8_t  s_dueKind = 0; int s_duePart = -1, s_dueSess = -1;
// the new device after OK: the DONE machinery goes on in the background for a while
bool     s_lg = false; uint32_t s_lgEnd = 0; uint8_t s_lgSess[8], s_lgT[32], s_lgKMJ[32], s_lgKJM[32], s_lgHops = 0; int s_lgDone = 0;

void wipeSecrets() {
  crypto_wipe(s_ss, sizeof(s_ss)); s_link = -1;
  crypto_wipe(s_a, 32); crypto_wipe(s_kMJ, 32); crypto_wipe(s_kJM, 32); crypto_wipe(s_t, 32); crypto_wipe(s_tagJ, 16);
  crypto_wipe(s_part, sizeof(s_part)); crypto_wipe(s_rx, sizeof(s_rx)); crypto_wipe(s_code, sizeof(s_code));
  crypto_wipe(s_idFrame, sizeof(s_idFrame)); s_idN = 0;
  for (int i = 0; i < PARTS; i++) { s_partN[i] = 0; s_got[i] = false; s_rxN[i] = 0; }
  s_netReady = false; s_keys = false;
}
void wipeLinger() { s_lg = false; s_lgDone = 0; crypto_wipe(s_lgT, 32); crypto_wipe(s_lgKMJ, 32); crypto_wipe(s_lgKJM, 32); }
void fail(Why w) { s_st = J_FAILED; s_why = w; wipeSecrets(); s_dueKind = 0; }
void reset() {
  wipeSecrets();
  s_st = J_IDLE; s_why = W_NONE; s_inviter = s_joined = false; s_haveId = false; s_tries = 0;
  s_partNext = 0; s_doneLeft = 0; s_role = 0; s_bad = 0; s_doneAgain = 0; s_annT = 0; s_annN = 0; s_hops = 3;
  s_rep = 0; s_lastKind = 0; s_lastTx = 0; s_lastAir = 0; s_dueKind = 0; s_duePart = -1; s_dueSess = -1;
  s_peerName[0] = 0; memset(s_edJ, 0, 32);
}
// hops byte: b1..0 left, b3..2 start
uint8_t hopsByte(uint8_t h) { if (h > 3) h = 3; return (uint8_t)((h << 2) | h); }
void hdr(uint8_t* f, uint8_t kind, const uint8_t* sess, uint8_t hops) {
  f[0] = 'S'; f[1] = 'J'; f[2] = 0x03; f[3] = kind; f[4] = hopsByte(hops); memcpy(f + 5, sess, 8);
}
// the hops a frame came over (-1 = a bad hops byte)
int traveled(const uint8_t* f) {
  const uint8_t b = f[4], left = b & 3, start = (b >> 2) & 3;
  if ((b & 0xF0) || left > start) return -1;
  return start - left;
}
// after two repeats of the same frame, one hop further (the other side may be further than its frame came)
uint8_t hopsNow(uint8_t base) { return (uint8_t)(s_rep >= 2 && base < 3 ? base + 1 : base); }
// a name from the other device: printable, no cut letter
void cleanName(char* out, const uint8_t* in, int n) {
  int k = 0;
  for (; k < n && k < 24; k++) { const uint8_t c = in[k]; out[k] = (c < 0x20 || c == 0x7F) ? ' ' : (char)c; }
  out[k] = 0;
  int i = k; while (i > 0 && ((uint8_t)out[i - 1] & 0xC0) == 0x80) i--;
  if (i > 0 && ((uint8_t)out[i - 1] & 0x80)) {
    const uint8_t l = (uint8_t)out[i - 1]; const int need = l >= 0xF0 ? 4 : l >= 0xE0 ? 3 : l >= 0xC0 ? 2 : 1;
    if (k - (i - 1) < need) out[i - 1] = 0;
  }
}
bool codeOk(const char* c) {
  if (!c || (int)strlen(c) != CODE_LEN) return false;
  for (int i = 0; i < CODE_LEN; i++) if (c[i] < '0' || c[i] > '9') return false;
  return true;
}
// 8 digits, uniform: a 32-bit draw below 4 * 10^9 (a multiple of 10^8), else the next one
void newCode(char out[CODE_LEN + 1]) {
  for (;;) {
    uint8_t r[32]; mid::secretBytes(r);
    for (int i = 0; i < 32; i += 4) {
      const uint32_t v = (uint32_t)r[i] | ((uint32_t)r[i + 1] << 8) | ((uint32_t)r[i + 2] << 16) | ((uint32_t)r[i + 3] << 24);
      if (v < 4000000000u) { snprintf(out, CODE_LEN + 1, "%08u", (unsigned)(v % 100000000u)); crypto_wipe(r, 32); return; }
    }
    crypto_wipe(r, 32);
  }
}
// the new device's identity: ed | x | name length | name | signature over it (it owns the key)
int idPlain(uint8_t* out) {
  const int nl = (int)strnlen(s_name, 24);
  memcpy(out, mid::edPub(), 32); memcpy(out + 32, mid::xPub(), 32); out[64] = (uint8_t)nl; memcpy(out + 65, s_name, nl);
  v2::joinSig(mid::edSk64(), v2::JOIN_SIG_ID, s_t, out, 65 + nl, out + 65 + nl);
  return 65 + nl + v2::SIG;
}
// member: the new device proved its key -> the network (+ a certificate when we may give one)
void buildNet() {
  if (s_netReady || !s_haveId || s_link < 0 || s_st != J_LINK) return;
  Sess& ss = s_ss[s_link];
  uint8_t offer[mid::NET_OFFER_MAX]; const int on = mid::netOffer(offer);
  uint8_t cert[mid::CERT_MAX]; int cn = 0;
  if (mid::myRole() >= mid::ROLE_ADMIN) cn = mid::issue(s_edJ, mid::ROLE_MEMBER, cert);
  uint8_t outs[1 + mid::JOIN_OUTS * v2::SID]; const int on3 = mid::outList(outs + 1, mid::JOIN_OUTS); outs[0] = (uint8_t)on3;
  if (s_st != J_LINK || s_link < 0) { crypto_wipe(offer, sizeof(offer)); return; }   // cancelled meanwhile: nothing goes out
  if (on <= 0) { fail(W_BAD); return; }
  // part 0: the offer; part 1: our key | our signature | cert length | excluded count; part 2: the cert; part 3: the
  // excluded (count | sid 8 each). Signed: offer | its key | cert length | excluded count | excluded sids
  uint8_t m[mid::NET_OFFER_MAX + 32 + 2 + mid::JOIN_OUTS * v2::SID], p1[32 + v2::SIG + 2];
  memcpy(m, offer, on); memcpy(m + on, s_edJ, 32); m[on + 32] = (uint8_t)cn; memcpy(m + on + 33, outs, 1 + on3 * v2::SID);
  const int mn = on + 34 + on3 * v2::SID;
  memcpy(p1, mid::edPub(), 32); v2::joinSig(mid::edSk64(), v2::JOIN_SIG_NET, ss.t, m, mn, p1 + 32);
  p1[32 + v2::SIG] = (uint8_t)cn; p1[33 + v2::SIG] = (uint8_t)on3;
  const uint8_t* pt[PARTS] = {offer, p1, cert, outs}; const int pn[PARTS] = {on, (int)sizeof(p1), cn, on3 ? 1 + on3 * v2::SID : 0};
  for (int i = 0; i < PARTS; i++) {
    s_partN[i] = 0;
    if (!pn[i]) continue;
    uint8_t* f = s_part[i]; hdr(f, K_NET, ss.id, ss.hops); f[HDR] = (uint8_t)i;
    const int n = v2::joinSeal(ss.kMJ, v2::JOIN_M2J, (uint8_t)i, ss.t, pt[i], pn[i], f + HDR + 1, 255 - HDR - 1);
    if (n <= 0) { crypto_wipe(offer, sizeof(offer)); crypto_wipe(m, sizeof(m)); fail(W_BAD); return; }
    s_partN[i] = HDR + 1 + n;
  }
  crypto_wipe(offer, sizeof(offer)); crypto_wipe(m, sizeof(m));
  s_role = cn ? mid::ROLE_MEMBER : mid::ROLE_NONE;
  s_netReady = true; s_lastTx = 0; s_rep = 0;
}
// new device: every part there -> check the member's signature, take the network
void tryTake() {
  if (!s_got[0] || !s_got[1]) return;
  const uint8_t* p1 = s_rx[1];
  if (s_rxN[1] != 32 + v2::SIG + 2) { fail(W_BAD); return; }
  const int cn = p1[32 + v2::SIG], on3 = p1[33 + v2::SIG];
  if ((cn && !s_got[2]) || (on3 && !s_got[3])) return;
  if ((cn && s_rxN[2] != cn) || on3 > mid::JOIN_OUTS || (on3 && (s_rxN[3] != 1 + on3 * v2::SID || s_rx[3][0] != on3))) { fail(W_BAD); return; }
  uint8_t m[mid::NET_OFFER_MAX + 32 + 2 + mid::JOIN_OUTS * v2::SID]; const int on = s_rxN[0];
  if (on > mid::NET_OFFER_MAX) { fail(W_BAD); return; }
  memcpy(m, s_rx[0], on); memcpy(m + on, mid::edPub(), 32); m[on + 32] = (uint8_t)cn; m[on + 33] = (uint8_t)on3;
  if (on3) memcpy(m + on + 34, s_rx[3] + 1, on3 * v2::SID);
  const bool sigOk = v2::joinSigOk(p1, v2::JOIN_SIG_NET, s_t, m, on + 34 + on3 * v2::SID, p1 + 32);
  crypto_wipe(m, sizeof(m));                                   // (the epoch secret was in it)
  if (!sigOk) { fail(W_BAD); return; }
  uint8_t edM[32]; memcpy(edM, p1, 32);
  if (!mid::netAccept(s_rx[0], on, cn ? s_rx[2] : nullptr, cn, on3 ? s_rx[3] + 1 : nullptr, on3)) { fail(W_BAD); return; }
  uint8_t sidM[v2::SID]; v2::sidOf(edM, sidM); mid::bind(sidM, edM, false);   // the member that let us in (its NODE comes)
  s_role = mid::myRole(); s_st = J_DONE; s_joined = true; s_doneLeft = 3; s_doneT0 = millis(); s_lastTx = 0; s_rep = 0;
  crypto_wipe(s_rx, sizeof(s_rx)); crypto_wipe(s_a, 32);
}
// a NET part that opens with this key (a finished new device answers only real ones)
bool netPartOk(const uint8_t kMJ[32], const uint8_t t[32], const uint8_t* b, int bn) {
  if (bn < 2 || b[0] >= PARTS) return false;
  uint8_t tmp[255]; int ol = 0;
  const bool ok = v2::joinOpen(kMJ, v2::JOIN_M2J, b[0], t, b + 1, bn - 1, tmp, sizeof(tmp), ol);
  crypto_wipe(tmp, sizeof(tmp));
  return ok;
}
// member: a session ends (a wrong tag, or no ID in time); the code is gone when all its tries are
void sessDead(Sess& ss) {
  crypto_wipe(ss.kMJ, 32); crypto_wipe(ss.kJM, 32); ss.dead = true; ss.replyDue = false;
  if (s_tries < TRIES || s_link >= 0) return;
  for (const Sess& x : s_ss) if (x.used && !x.dead) return;
  fail(W_TRIES);
}
// time-outs (the radio task and the UI both call it)
void tick() {
  const uint32_t now = millis();
  if (s_inviter) {
    if (s_st == J_WAIT) {
      for (Sess& ss : s_ss) if (ss.used && !ss.dead && now - ss.t0 > HANDOVER_MS) sessDead(ss);
      if (s_st == J_WAIT && now - s_t0 > INVITE_MS) fail(W_TIMEOUT);
    }
    if (s_st == J_LINK && now - s_linkT0 > HANDOVER_MS) fail(W_TIMEOUT);
  } else {
    if (s_st == J_WAIT && now - s_t0 > HELLO_MS) fail(s_bad ? W_CODE : W_TIMEOUT);
    if (s_st == J_LINK && now - s_linkT0 > HANDOVER_MS) fail(W_TIMEOUT);
    if (s_st == J_DONE && s_keys && now - s_doneT0 > 2 * LINGER_MS) wipeSecrets();   // nobody pressed OK
  }
  if (s_lg && (int32_t)(now - s_lgEnd) >= 0) wipeLinger();
}
// the wait before the next frame: 3 airtimes or the base, then twice that per repeat (8 x at most), + jitter
bool gapOk(uint32_t base) {
  if (!s_lastTx) return true;
  uint32_t g = 3 * s_lastAir; if (g < base) g = base;
  const int sh = s_rep < 1 ? 0 : (s_rep > 4 ? 3 : s_rep - 1);
  return millis() - s_lastTx >= (g << sh) + s_jit;
}
Sess* sessOf(const uint8_t* id) {
  for (Sess& ss : s_ss) if (ss.used && !memcmp(ss.id, id, 8)) return &ss;
  return nullptr;
}

// ---- member: what comes in
bool memberRx(uint8_t kind, const uint8_t* f, const uint8_t* b, int bn, int hops) {
  Sess* ss = sessOf(f + 5);
  if (kind == K_HELLO && bn == 32) {
    if (s_st != J_WAIT) return ss != nullptr;
    if (ss) {                                                  // its HELLO again: our REPLY was lost (not a new try)
      if (!ss->dead && !memcmp(ss->yJ, b, 32) && ss->replies < REPLIES) ss->replyDue = true;
      return true;
    }
    if (s_tries >= TRIES) return false;
    Sess* e = nullptr; for (Sess& x : s_ss) if (!x.used) { e = &x; break; }
    if (!e) return false;
    Sess t = {}; t.used = true; memcpy(t.id, f + 5, 8); memcpy(t.yJ, b, 32);
    t.hops = (uint8_t)hops; t.t0 = millis(); t.t0 = t.t0 ? t.t0 : 1;
    uint8_t g[32], bk[32], k[32];
    v2::inviteGen(s_code, t.id, g); mid::secretBytes(bk);
    const bool ok = v2::inviteShare(bk, g, t.yM) && v2::x25519(k, bk, t.yJ) &&
                    v2::inviteKeys(t.id, t.yJ, t.yM, k, t.t, t.tagM, t.tagJ, t.kMJ, t.kJM);
    crypto_wipe(g, 32); crypto_wipe(bk, 32); crypto_wipe(k, 32);
    if (!ok) { crypto_wipe(&t, sizeof(t)); return true; }      // a zero / low-order key: no REPLY, so no guess - and no try spent
    s_tries++;                                                 // a REPLY lets the asker test one code: one try
    *e = t; crypto_wipe(&t, sizeof(t));
    e->replyDue = true;
    return true;
  }
  if (!ss) return false;
  if (kind == K_ID && bn > 16 && s_st == J_WAIT && !ss->dead) {
    if (crypto_verify16(b, ss->tagJ) != 0) return true;       // not from the one that asked (its session id is public): ignored
    uint8_t id[ID_MAX]; int il = 0;
    if (!v2::joinOpen(ss->kJM, v2::JOIN_J2M, 0, ss->t, b + 16, bn - 16, id, sizeof(id), il) || il < 65 + v2::SIG) return true;
    const int nl = id[64];
    if (nl > 24 || il != 65 + nl + v2::SIG || !v2::joinSigOk(id, v2::JOIN_SIG_ID, ss->t, id, 65 + nl, id + 65 + nl)) return true;
    if (!memcmp(id, mid::edPub(), 32) || !v2::edPubOk(id)) return true;     // (our own key: a reflection)
    { uint8_t sj[v2::SID]; v2::sidOf(id, sj); if (mid::excluded(sj)) { sessDead(*ss); return true; } }   // excluded (spec 13): not let in
    memcpy(s_edJ, id, 32); memcpy(s_xJ, id + 32, 32); cleanName(s_peerName, id + 65, nl);
    s_haveId = true;
    s_link = (int)(ss - s_ss); s_st = J_LINK; s_linkT0 = millis();
    crypto_wipe(s_code, sizeof(s_code));                       // one join per code
    for (Sess& x : s_ss) if (&x != ss) crypto_wipe(&x, sizeof(x));
    buildNet();
    return true;
  }
  if (kind == K_DONE && s_st == J_LINK && s_netReady && (int)(ss - s_ss) == s_link) {
    uint8_t ok[8]; int ol = 0;
    if (!v2::joinOpen(ss->kJM, v2::JOIN_J2M, 1, ss->t, b, bn, ok, sizeof(ok), ol) || ol != 2 || memcmp(ok, "ok", 2)) return true;
    uint8_t sidJ[v2::SID]; v2::sidOf(s_edJ, sidJ);
    if (mid::Peer* p = mid::bind(sidJ, s_edJ, false, s_role)) { uint8_t z[32] = {0}; mid::refresh(p, s_xJ, z, 0); p->preOk = false; }
    s_st = J_DONE; wipeSecrets();
  }
  return true;
}

// ---- new device: what comes in
bool joinerRx(uint8_t kind, const uint8_t* f, const uint8_t* b, int bn, int hops) {
  if (memcmp(f + 5, s_sess, 8)) return false;
  if (kind == K_REPLY && bn == 48 && s_st == J_WAIT && !s_keys) {
    uint8_t k[32], t[32], tm[16], tj[16], kmj[32], kjm[32];
    bool ok = v2::x25519(k, s_a, b) && v2::inviteKeys(s_sess, s_yJ, b, k, t, tm, tj, kmj, kjm) && crypto_verify16(tm, b + 32) == 0;
    if (ok) {
      memcpy(s_t, t, 32); memcpy(s_kMJ, kmj, 32); memcpy(s_kJM, kjm, 32); memcpy(s_tagJ, tj, 16);
      s_keys = true; s_st = J_LINK; s_linkT0 = millis(); s_hops = (uint8_t)hops; s_lastTx = 0; s_rep = 0;
      crypto_wipe(s_a, 32);
    } else if (++s_bad >= BAD_REPLIES) fail(W_CODE);           // each one tested one code: 3 at most (a typo, or someone guessing)
    crypto_wipe(k, 32); crypto_wipe(t, 32); crypto_wipe(tm, 16); crypto_wipe(tj, 16); crypto_wipe(kmj, 32); crypto_wipe(kjm, 32);
    return true;
  }
  if (kind == K_NET && bn > 1 && s_keys && s_st == J_LINK) {
    const uint8_t part = b[0];
    if (part >= PARTS || s_got[part]) return true;
    int ol = 0;
    if (!v2::joinOpen(s_kMJ, v2::JOIN_M2J, part, s_t, b + 1, bn - 1, s_rx[part], sizeof(s_rx[part]), ol)) return true;
    s_rxN[part] = ol; s_got[part] = true;
    tryTake();
    return true;
  }
  if (kind == K_NET && s_st == J_DONE && s_keys && s_doneAgain < DONE_AGAIN && netPartOk(s_kMJ, s_t, b, bn)) {   // our "ok" was lost
    if (s_doneLeft < 2) { s_doneLeft = 2; s_doneAgain++; }
  }
  return true;
}

}  // namespace

bool invite() {
  mid::Lock l;
  if (!mid::ready() || mid::myRole() < mid::ROLE_MEMBER || mid::outMe()) return false;   // only a certified member (not excluded)
  reset(); wipeLinger();
  newCode(s_code);
  s_inviter = true; s_st = J_WAIT; s_t0 = millis();
  return true;
}
const char* code() { mid::Lock l; tick(); return (s_inviter && s_st == J_WAIT) ? s_code : ""; }
uint32_t secondsLeft() {
  mid::Lock l; tick();
  const uint32_t now = millis();
  uint32_t end = 0;
  if (s_st == J_WAIT) end = s_t0 + (s_inviter ? INVITE_MS : HELLO_MS);
  else if (s_st == J_LINK) end = s_linkT0 + HANDOVER_MS;
  else return 0;
  return (int32_t)(end - now) > 0 ? (end - now + 999) / 1000 : 0;
}
int triesLeft() { mid::Lock l; return s_inviter ? TRIES - s_tries : 0; }
bool start(const char* name, const char* code) {
  mid::Lock l;
  if (!mid::ready() || !codeOk(code)) return false;
  reset(); wipeLinger();
  uint8_t r[32]; mid::secretBytes(r); memcpy(s_sess, r, 8); crypto_wipe(r, 32);
  uint8_t g[32]; v2::inviteGen(code, s_sess, g);
  bool ok = false;
  for (int i = 0; i < 4 && !ok; i++) { mid::secretBytes(s_a); ok = v2::inviteShare(s_a, g, s_yJ); }
  crypto_wipe(g, 32);
  if (!ok) { reset(); return false; }
  snprintf(s_name, sizeof(s_name), "%s", name ? name : "");
  s_st = J_WAIT; s_t0 = millis(); s_hops = 3;
  return true;
}
void cancel() { mid::Lock l; if (s_st == J_WAIT || s_st == J_LINK) fail(W_CANCEL); }
State state() { mid::Lock l; tick(); return s_st; }
Why why() { mid::Lock l; return s_why; }
bool inviter() { mid::Lock l; return s_inviter; }
uint8_t grantedRole() { mid::Lock l; return s_role; }
const char* peerName() { mid::Lock l; return s_peerName; }
const uint8_t* peerEd() { mid::Lock l; return s_edJ; }
bool takeJoined() { mid::Lock l; const bool j = s_joined; s_joined = false; return j; }
bool announceDue(uint16_t& secs) {
  mid::Lock l; tick();
  if (!s_inviter || s_st != J_WAIT) return false;
  if (s_annT && millis() - s_annT < (s_annN == 1 ? ANNOUNCE2_MS : ANNOUNCE_MS)) return false;
  const uint32_t left = (s_t0 + INVITE_MS - millis()) / 1000;
  secs = (uint16_t)(left > 600 ? 600 : left);
  return true;
}
void announced() { mid::Lock l; s_annT = millis() ? millis() : 1; if (s_annN < 2) s_annN++; }

bool isJoinFrame(const uint8_t* f, int n) { return n >= HDR && f[0] == 'S' && f[1] == 'J' && f[2] == 0x03; }

bool onRx(const uint8_t* f, int n) {
  mid::Lock l;
  if (!isJoinFrame(f, n)) return false;
  const int hops = traveled(f);
  if (hops < 0) return true;                                   // a bad hops byte: dropped (not passed on either)
  tick();
  const uint8_t kind = f[3]; const uint8_t* b = f + HDR; const int bn = n - HDR;
  if (s_lg && !memcmp(f + 5, s_lgSess, 8)) {                   // after OK: still "ok"
    if (kind == K_NET && s_doneAgain < DONE_AGAIN && netPartOk(s_lgKMJ, s_lgT, b, bn) && s_lgDone < 2) { s_lgDone = 2; s_doneAgain++; }
    return true;
  }
  if (s_st == J_IDLE || s_st == J_FAILED) return false;
  return s_inviter ? memberRx(kind, f, b, bn, hops) : joinerRx(kind, f, b, bn, hops);
}

int txDue(uint8_t* out) {
  mid::Lock l;
  tick();
  s_dueKind = 0; s_duePart = -1; s_dueSess = -1;
  const uint32_t now = millis();
  if (s_lg && s_st == J_IDLE) {                                // after OK (the background "ok")
    if (s_lgDone <= 0 || (s_lastTx && now - s_lastTx < 800 + s_jit)) return 0;
    hdr(out, K_DONE, s_lgSess, s_lgHops);
    const int n = v2::joinSeal(s_lgKJM, v2::JOIN_J2M, 1, s_lgT, (const uint8_t*)"ok", 2, out + HDR, 255 - HDR);
    if (n <= 0) return 0;
    s_dueKind = K_DONE; return HDR + n;
  }
  if (s_st == J_IDLE || s_st == J_FAILED) return 0;
  if (s_inviter) {
    if (s_st == J_LINK && s_netReady) {                        // the hand-over, part after part, until the "ok"
      if (!gapOk(1200)) return 0;
      for (int k = 0; k < PARTS; k++) {
        const int i = (s_partNext + k) % PARTS;
        if (!s_partN[i]) continue;
        memcpy(out, s_part[i], s_partN[i]); out[4] = hopsByte(hopsNow(s_ss[s_link].hops));
        s_dueKind = K_NET; s_duePart = i;
        return s_partN[i];
      }
      return 0;
    }
    if (s_st != J_WAIT) return 0;
    for (int i = 0; i < TRIES; i++) {                          // a REPLY for each HELLO (one per 2 s per session)
      Sess& ss = s_ss[i];
      if (!ss.used || ss.dead || !ss.replyDue || ss.replies >= REPLIES || (ss.lastReply && now - ss.lastReply < (3000u << (ss.replies > 3 ? 3 : ss.replies - 1)))) continue;
      hdr(out, K_REPLY, ss.id, ss.hops); memcpy(out + HDR, ss.yM, 32); memcpy(out + HDR + 32, ss.tagM, 16);
      s_dueKind = K_REPLY; s_dueSess = i;
      return HDR + 48;
    }
    return 0;
  }
  if (s_st == J_DONE) {
    if (!s_keys || s_doneLeft <= 0) return 0;
    if (s_lastTx && now - s_lastTx < 800 + s_jit) return 0;
    hdr(out, K_DONE, s_sess, hopsNow(s_hops));
    const int n = v2::joinSeal(s_kJM, v2::JOIN_J2M, 1, s_t, (const uint8_t*)"ok", 2, out + HDR, 255 - HDR);
    if (n <= 0) return 0;
    s_dueKind = K_DONE; return HDR + n;
  }
  if (s_st == J_WAIT) {
    if (!gapOk(3000)) return 0;
    hdr(out, K_HELLO, s_sess, 3); memcpy(out + HDR, s_yJ, 32); s_dueKind = K_HELLO;
    return HDR + 32;
  }
  // J_LINK: ID until a NET part comes
  if (s_got[0] || s_got[1] || s_got[2] || !gapOk(3000)) return 0;
  if (!s_idN) {                                               // sealed once: every repeat is the same bytes
    hdr(s_idFrame, K_ID, s_sess, 0);
    memcpy(s_idFrame + HDR, s_tagJ, 16);
    uint8_t id[ID_MAX]; const int il = idPlain(id);
    const int n = v2::joinSeal(s_kJM, v2::JOIN_J2M, 0, s_t, id, il, s_idFrame + HDR + 16, 255 - HDR - 16);
    crypto_wipe(id, sizeof(id));
    if (n <= 0) return 0;
    s_idN = HDR + 16 + n;
  }
  memcpy(out, s_idFrame, s_idN); out[4] = hopsByte(hopsNow(s_hops));
  s_dueKind = K_ID; return s_idN;
}
void txSent(uint32_t airMs) {
  mid::Lock l;
  if (!s_dueKind) return;
  const uint32_t now = millis();
  s_lastAir = airMs;
  s_jit = (uint32_t)(esp_random() % 400);
  if (s_dueKind == K_REPLY) {                                  // REPLYs follow HELLOs: their own pace
    if (s_dueSess >= 0) { s_ss[s_dueSess].replyDue = false; s_ss[s_dueSess].lastReply = now ? now : 1; s_ss[s_dueSess].replies++; }
    s_dueKind = 0; s_dueSess = -1;
    return;
  }
  s_lastTx = now ? now : 1;
  if (s_dueKind == s_lastKind && s_dueKind != K_NET) s_rep++;
  else if (s_dueKind != s_lastKind) s_rep = 0;
  s_lastKind = s_dueKind;
  switch (s_dueKind) {
    case K_NET: s_partNext = (s_duePart + 1) % PARTS; if (s_partNext == 0) s_rep++; break;   // a whole round: back off
    case K_DONE: if (s_lg && s_st == J_IDLE) s_lgDone--; else s_doneLeft--; break;
    default: break;
  }
  s_dueKind = 0; s_duePart = -1;
}

void idle() {
  mid::Lock l;
  if (!s_inviter && s_st == J_DONE && s_keys) {                // the member may still be sending: answer it a while
    memcpy(s_lgSess, s_sess, 8); memcpy(s_lgT, s_t, 32); memcpy(s_lgKMJ, s_kMJ, 32); memcpy(s_lgKJM, s_kJM, 32);
    s_lgHops = s_hops; s_lgDone = s_doneLeft; s_lg = true; s_lgEnd = millis() + LINGER_MS;
  }
  const bool lg = s_lg; const uint32_t lt = s_lastTx, la = s_lastAir;
  reset();
  if (lg) { s_lastTx = lt; s_lastAir = la; }
}
void testReset() { mid::Lock l; reset(); wipeLinger(); }
}  // namespace join
