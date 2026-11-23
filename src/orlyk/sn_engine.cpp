// sn_engine.cpp - see sn_engine.h
#include "sn_engine.h"
#include "sn_crypto.h"
#include <string.h>
#include <stdio.h>
#include <new>

namespace sn {
namespace {
const uint8_t MAGIC[4] = {'S', 'X', 'R', '1'};
const uint8_t PROLOGUE[] = "ORLYK1";
enum RecType : uint8_t { R_TEXT = 1, R_ACK = 2, R_HELLO = 3 };
// a record (172 bytes, inside the ratchet): type | flags | id (4) | part | parts | len | cumulative ack (4) | data (159)
constexpr int REC_DATA = 159, REC_HDR = 13;
constexpr uint32_t SEEN_WATCH_MS = 120000;
uint16_t bucketOf(const uint8_t* t, uint16_t mask) { return (uint16_t)((t[0] << 8 | t[1]) & mask); }
uint32_t rd32(const uint8_t* p) { return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3]; }
void wr32(uint8_t* p, uint32_t v) { p[0] = v >> 24; p[1] = v >> 16; p[2] = v >> 8; p[3] = v; }
// the next cut of a UTF-8 text at most n bytes long, not inside a character
size_t cut(const char* s, size_t len, size_t n) { if (len <= n) return len; size_t k = n; while (k > 0 && ((uint8_t)s[k] & 0xC0) == 0x80) k--; return k; }
}  // namespace

// ------------------------------------------------------------------ state
bool Engine::fresh() {
  wipe(this, sizeof(*this));
  new (&m_hs) NoiseXXpsk3();
  m_nextId = 1; m_seq = 1; m_mask = 0x00ff; m_pair = P_NONE; m_pairContact = -1;
  m_dirty = true;
  return x25519New(m_idPriv, m_idPub);
}

namespace { const char SMAGIC[8] = {'S', 'N', 'E', 'T', 'S', 'T', '0', '1'}; }
size_t Engine::stateSize() const { return 8 + 12 + 64 + sizeof(m_c) + sizeof(m_o) + sizeof(m_m) + 4; }
size_t Engine::save(uint8_t* out, size_t cap) {
  size_t n = stateSize(); if (cap < n) return 0;
  uint8_t* p = out;
  memcpy(p, SMAGIC, 8); p += 8;
  wr32(p, sizeof(Contact)); wr32(p + 4, sizeof(OutFrame)); wr32(p + 8, sizeof(Msg)); p += 12;
  memcpy(p, m_idPriv, 32); memcpy(p + 32, m_idPub, 32); p += 64;
  memcpy(p, m_c, sizeof(m_c)); p += sizeof(m_c);
  memcpy(p, m_o, sizeof(m_o)); p += sizeof(m_o);
  memcpy(p, m_m, sizeof(m_m)); p += sizeof(m_m);
  wr32(p, m_nextId);
  m_dirty = false;
  return n;
}
bool Engine::load(const uint8_t* p, size_t n) {
  if (n != stateSize() || memcmp(p, SMAGIC, 8) || rd32(p + 8) != sizeof(Contact) || rd32(p + 12) != sizeof(OutFrame) || rd32(p + 16) != sizeof(Msg)) return false;
  fresh();
  p += 20;
  memcpy(m_idPriv, p, 32); memcpy(m_idPub, p + 32, 32); p += 64;
  memcpy(m_c, p, sizeof(m_c)); p += sizeof(m_c);
  memcpy(m_o, p, sizeof(m_o)); p += sizeof(m_o);
  memcpy(m_m, p, sizeof(m_m)); p += sizeof(m_m);
  m_nextId = rd32(p);
  m_dirty = false;
  return true;
}

// ------------------------------------------------------------------ contacts / messages
int Engine::freeContact() const { for (int i = 0; i < MAX_CONTACTS; i++) if (!m_c[i].used) return i; return -1; }
int Engine::contactCount() const { int n = 0; for (auto& c : m_c) n += c.used; return n; }
bool Engine::contactView(int i, ContactView& v) const {
  for (auto& c : m_c) if (c.used && i-- == 0) {
    v.id = c.id; memcpy(v.name, c.name, sizeof(v.name)); v.verified = c.verified; memcpy(v.sas, c.sas, 5); v.unread = c.unread; v.lastHeard = c.lastHeard;
    return true;
  }
  return false;
}
int Engine::contactIndex(uint32_t id) const { for (int i = 0; i < MAX_CONTACTS; i++) if (m_c[i].used && m_c[i].id == id) return i; return -1; }
bool Engine::verify(uint32_t id, const char* name) {
  int i = contactIndex(id); if (i < 0) return false;
  m_c[i].verified = true; if (name && *name) snprintf(m_c[i].name, sizeof(m_c[i].name), "%s", name);
  if (m_pairContact == i) { m_pair = P_NONE; m_pairContact = -1; }
  m_dirty = true; touch(); return true;
}
bool Engine::rename(uint32_t id, const char* name) {
  int i = contactIndex(id); if (i < 0) return false;
  snprintf(m_c[i].name, sizeof(m_c[i].name), "%s", name ? name : ""); m_dirty = true; touch(); return true;
}
bool Engine::remove(uint32_t id) {
  int i = contactIndex(id); if (i < 0) return false;
  for (auto& o : m_o) if (o.used && o.contact == i) wipe(&o, sizeof(o));
  for (auto& m : m_m) if (m.used && m.contact == i) wipe(&m, sizeof(m));
  wipe(&m_c[i], sizeof(Contact));
  if (m_pairContact == i) { m_pair = P_NONE; m_pairContact = -1; }
  m_dirty = true; touch(); return true;
}
void Engine::markRead(uint32_t id) { int i = contactIndex(id); if (i >= 0 && m_c[i].unread) { m_c[i].unread = 0; m_dirty = true; touch(); } }
void Engine::sasText(const uint8_t sas[5], char out[16]) {
  uint64_t v = 0; for (int i = 0; i < 5; i++) v = v << 8 | sas[i];
  v %= 1000000000000ULL;                                   // 12 digits (~40 bits)
  snprintf(out, 16, "%04u %04u %04u", (unsigned)(v / 100000000ULL), (unsigned)(v / 10000 % 10000), (unsigned)(v % 10000));
}

int Engine::addMsg(const Msg& m) {
  int slot = -1;
  for (int i = 0; i < MAX_MSGS; i++) if (!m_m[i].used) { slot = i; break; }
  if (slot < 0) { slot = 0; for (int i = 1; i < MAX_MSGS; i++) if (m_m[i].ord < m_m[slot].ord) slot = i; }   // the oldest goes
  m_m[slot] = m; m_m[slot].used = true; m_m[slot].ord = m_nextId++;
  m_dirty = true; touch(); return slot;
}
int Engine::msgCount(uint32_t id) const { int ci = contactIndex(id), n = 0; if (ci < 0) return 0; for (auto& m : m_m) n += m.used && m.contact == ci; return n; }
bool Engine::msgGet(uint32_t id, int i, Msg& out) const {
  int ci = contactIndex(id); if (ci < 0) return false;
  // the i-th oldest of this contact
  uint32_t last = 0;
  for (int k = 0; k <= i; k++) {
    int best = -1;
    for (int j = 0; j < MAX_MSGS; j++) if (m_m[j].used && m_m[j].contact == ci && m_m[j].ord > last && (best < 0 || m_m[j].ord < m_m[best].ord)) best = j;
    if (best < 0) return false;
    last = m_m[best].ord; if (k == i) { out = m_m[best]; return true; }
  }
  return false;
}
int Engine::queued() const { int n = 0; for (auto& o : m_o) n += o.used && !o.isAck; return n; }

bool Engine::queueRecord(int ci, uint8_t type, uint32_t msgId, uint8_t part, uint8_t parts, const uint8_t* data, size_t len, bool isAck) {
  int slot = -1; for (int i = 0; i < MAX_OUT; i++) if (!m_o[i].used) { slot = i; break; }
  if (slot < 0) return false;
  Contact& c = m_c[ci];
  OutFrame& o = m_o[slot];
  if (isAck) {
    // body = nonce (12) | AES-256-GCM(ackKey, AD = "SNA" + our side) { R_ACK, part, id (4), cumulative ack (4) } | random
    uint8_t a[10] = {R_ACK, part}; wr32(a + 2, msgId); wr32(a + 6, c.cIn);
    uint8_t ad[4] = {'S', 'N', 'A', (uint8_t)(c.initiator ? 'I' : 'R')};
    uint8_t* b = o.frame + 16;
    random(b, RB_BODY);
    if (!gcmSeal(c.ackKey, b, ad, 4, a, sizeof(a), b + 12)) return false;
    token(c.mbOut, part ? "a1" : "a0", msgId, o.frame);
  } else {
    uint8_t pt[RB_PT]; memset(pt, 0, sizeof(pt));
    pt[0] = type; wr32(pt + 2, msgId); pt[6] = part; pt[7] = parts; pt[8] = (uint8_t)len;
    wr32(pt + 9, c.cIn);                                   // "I have every text of yours below this": covers a lost acknowledgement
    if (len) memcpy(pt + REC_HDR, data, len);
    bool ok = c.r.encrypt(pt, o.frame + 16);
    wipe(pt, sizeof(pt));
    if (!ok) return false;
    o.ctr = c.cOut;
    token(c.mbOut, "mb", c.cOut++, o.frame);               // texts are sent again until acknowledged: their counters keep no gap
  }
  o.used = true; o.isAck = isAck; o.contact = (uint8_t)ci; o.msgId = msgId; o.part = part;
  o.firstMs = nowMs; o.lastMs = 0; o.tries = 0;
  m_dirty = true; touch(); return true;
}

void Engine::onAckFrame(int ci, const uint8_t* b) {
  Contact& c = m_c[ci];
  uint8_t a[10]; uint8_t ad[4] = {'S', 'N', 'A', (uint8_t)(c.initiator ? 'R' : 'I')};   // the other side's
  if (!gcmOpen(c.ackKey, b, ad, 4, b + 12, sizeof(a) + 16, a) || a[0] != R_ACK) return;
  uint32_t id = rd32(a + 2), cum = rd32(a + 6);
  for (auto& o : m_o) if (o.used && !o.isAck && o.contact == ci && o.ctr < cum) ackPart(ci, o.msgId, o.part);
  ackPart(ci, id, a[1]);
}

bool Engine::send(uint32_t contactId, const char* text) {
  int ci = contactIndex(contactId); if (ci < 0 || !m_c[ci].verified) return false;
  size_t len = strlen(text); if (!len || len > MAX_TEXT) return false;
  size_t first = cut(text, len, REC_DATA); int parts = first < len ? 2 : 1;
  if (parts == 2 && len - first > REC_DATA) return false;
  int waiting = 0; for (auto& m : m_m) waiting += m.used && m.out && !m.framed;
  if (waiting >= 8) return false;                          // the ratchet cannot send yet and enough waits already
  uint32_t id; random((uint8_t*)&id, 4);
  Msg m; memset(&m, 0, sizeof(m)); m.out = true; m.framed = false; m.contact = (uint8_t)ci; m.status = M_QUEUED; m.parts = (uint8_t)parts; m.id = id; m.unixT = unixNow;
  snprintf(m.text, sizeof(m.text), "%s", text);
  addMsg(m);
  flush(ci);
  return true;
}

// texts become frames once the ratchet can send (Bob only after Alice's first message) and the outbox has room
void Engine::flush(int ci) {
  Contact& c = m_c[ci];
  if (!c.used || !c.r.hasCks) return;
  for (;;) {
    int best = -1;
    for (int j = 0; j < MAX_MSGS; j++) if (m_m[j].used && m_m[j].out && !m_m[j].framed && m_m[j].contact == ci && (best < 0 || m_m[j].ord < m_m[best].ord)) best = j;
    if (best < 0) return;
    Msg& m = m_m[best];
    int freeN = 0; for (auto& o : m_o) freeN += !o.used; if (freeN < m.parts + 1) return;   // keep one slot for an acknowledgement
    size_t len = strlen(m.text), first = cut(m.text, len, REC_DATA);
    bool ok = queueRecord(ci, R_TEXT, m.id, 0, m.parts, (const uint8_t*)m.text, first, false);
    if (ok && m.parts == 2) ok = queueRecord(ci, R_TEXT, m.id, 1, m.parts, (const uint8_t*)m.text + first, len - first, false);
    if (!ok) return;
    m.framed = true; m_dirty = true; touch();
  }
}

// ------------------------------------------------------------------ pairing
bool Engine::inviteStart(char code[15]) {
  if (freeContact() < 0) return false;
  pairCancel();
  uint8_t raw[8]; inviteNew(raw, m_code); inviteKeys(raw, m_ik); wipe(raw, 8);
  if (!m_hs.init(false, PROLOGUE, 8, m_idPriv, m_ik.psk)) return false;
  m_pair = P_INVITE_WAIT; m_pairT0 = nowMs; memcpy(code, m_code, 15); touch();
  return true;
}
bool Engine::joinStart(const char* code) {
  uint8_t raw[8];
  if (!inviteParse(code, raw)) { m_joinErr = J_CODE; return false; }
  if (freeContact() < 0) { wipe(raw, 8); m_joinErr = J_FULL; return false; }
  pairCancel();
  inviteKeys(raw, m_ik); wipe(raw, 8);
  if (!m_hs.init(true, PROLOGUE, 8, m_idPriv, m_ik.psk)) { m_joinErr = J_INIT; return false; }
  size_t ol; uint8_t* f = m_hsFrame;
  if (!m_hs.write(nullptr, 0, f + 16, FRAME - 16, ol)) { m_joinErr = J_WRITE; return false; }   // -> e
  m_joinErr = J_OK;
  random(f + 16 + ol, FRAME - 16 - ol);
  token(m_ik.rv, "rv", 1, f);
  m_hsHave = true; m_hsTries = 0; m_hsMax = (int)(INVITE_MS / HS_RESEND_MS); m_hsLast = 0;
  m_pair = P_JOIN_WAIT; m_pairT0 = nowMs; m_code[0] = 0; touch();
  return true;
}
void Engine::pairCancel() {
  m_hs.clear(); wipe(&m_ik, sizeof(m_ik)); wipe(m_rPriv, 32); wipe(m_hsFrame, FRAME); m_hsHave = false;
  m_pair = P_NONE; m_pairContact = -1; m_code[0] = 0; touch();
}
uint32_t Engine::pairLeftMs() const {
  if (m_pair != P_INVITE_WAIT && m_pair != P_INVITE_REPLY && m_pair != P_JOIN_WAIT) return 0;
  uint32_t e = nowMs - m_pairT0; return e >= INVITE_MS ? 0 : INVITE_MS - e;
}
void Engine::finishPair(bool initiator, const uint8_t* bobPub) {
  SessionKeys k; int ci = freeContact();
  if (ci < 0 || !sessionKeys(m_hs, k)) { m_pair = P_FAILED; touch(); return; }
  Contact& c = m_c[ci]; memset(&c, 0, sizeof(c));
  c.used = true; c.verified = false; c.initiator = initiator; c.id = m_nextId++;
  memcpy(c.sas, k.sas, 5); memcpy(c.ackKey, k.ack, 32);
  if (initiator) {
    memcpy(c.mbOut, k.mbI2R, 32); memcpy(c.mbIn, k.mbR2I, 32);
    c.r.initAlice(k.sk, bobPub, k.hka, k.nhkb, m_hs.hash());
  } else {
    memcpy(c.mbOut, k.mbR2I, 32); memcpy(c.mbIn, k.mbI2R, 32);
    c.r.initBob(k.sk, m_rPriv, m_rPub, k.hka, k.nhkb, m_hs.hash());
  }
  c.lastHeard = unixNow;
  wipe(&k, sizeof(k)); wipe(m_rPriv, 32);
  m_pair = P_DONE; m_pairContact = ci;
  if (initiator) { uint32_t id; random((uint8_t*)&id, 4); queueRecord(ci, R_HELLO, id, 0, 1, nullptr, 0, false); }   // lets Bob start his ratchet
  m_dirty = true; touch();
}

// ------------------------------------------------------------------ incoming frames
void Engine::onFrame(const uint8_t* f) {
  const uint8_t* body = f + 16; uint8_t t[16];
  // pairing
  if (m_pair == P_INVITE_WAIT) {
    token(m_ik.rv, "rv", 1, t);
    if (equal(t, f, 16)) {
      NoiseXXpsk3 hs = m_hs; uint8_t pay[8]; size_t pl;
      if (hs.read(body, HS1_LEN, pay, sizeof(pay), pl) && x25519New(m_rPriv, m_rPub)) {
        size_t ol;
        if (hs.write(m_rPub, 32, m_hsFrame + 16, FRAME - 16, ol)) {                  // <- e, ee, s, es (+ ratchet key)
          random(m_hsFrame + 16 + ol, FRAME - 16 - ol);
          token(m_ik.rv, "rv", 2, m_hsFrame);
          m_hs = hs; m_hsHave = true; m_hsTries = 0; m_hsMax = (int)(INVITE_MS / HS_RESEND_MS); m_hsLast = 0;
          m_pair = P_INVITE_REPLY; touch();
        }
      }
      return;
    }
  } else if (m_pair == P_INVITE_REPLY) {
    token(m_ik.rv, "rv", 3, t);
    if (equal(t, f, 16)) {
      NoiseXXpsk3 hs = m_hs; uint8_t pay[8]; size_t pl;
      if (hs.read(body, HS3_LEN, pay, sizeof(pay), pl)) { m_hs = hs; m_hsHave = false; finishPair(false, nullptr); }
      return;
    }
  } else if (m_pair == P_JOIN_WAIT) {
    token(m_ik.rv, "rv", 2, t);
    if (equal(t, f, 16)) {
      NoiseXXpsk3 hs = m_hs; uint8_t bobPub[40]; size_t pl;
      if (hs.read(body, HS2_LEN, bobPub, sizeof(bobPub), pl) && pl == 32) {
        size_t ol;
        if (hs.write(nullptr, 0, m_hsFrame + 16, FRAME - 16, ol)) {                 // -> s, se, psk
          random(m_hsFrame + 16 + ol, FRAME - 16 - ol);
          token(m_ik.rv, "rv", 3, m_hsFrame);
          m_hs = hs; m_hsHave = true; m_hsTries = 0; m_hsMax = 6; m_hsLast = 0;   // sent a few times: the responder may miss one
          finishPair(true, bobPub);
        }
      }
      return;
    }
  }
  // contacts
  for (int ci = 0; ci < MAX_CONTACTS; ci++) {
    Contact& c = m_c[ci]; if (!c.used) continue;
    for (int k = 0; k < 4; k++) {
      uint32_t ctr = c.cIn + k;
      if (k && (c.inBits >> (k - 1) & 1)) continue;
      token(c.mbIn, "mb", ctr, t);
      if (equal(t, f, 16)) { onContactFrame(ci, ctr, body, f, false); return; }
    }
    for (auto& o : m_o) if (o.used && !o.isAck && o.contact == ci) {
      token(c.mbIn, o.part ? "a1" : "a0", o.msgId, t);
      if (equal(t, f, 16)) { onAckFrame(ci, body); return; }
    }
    for (int s = 0; s < c.seenN; s++)                     // a frame we already have, sent again: our ack was lost
      if (equal(c.seen[s].token, f, 16)) {
        if (!c.reackMs || nowMs - c.reackMs >= 15000) { c.reackMs = nowMs ? nowMs : 1; queueRecord(ci, R_ACK, c.seen[s].msgId, c.seen[s].part, 1, nullptr, 0, true); }
        c.seen[s].ms = nowMs ? nowMs : 1;                   // keep watching while it keeps coming
        return;
      }
  }
}

void Engine::onContactFrame(int ci, uint32_t ctr, const uint8_t* body, const uint8_t* tok, bool ack) {
  Contact& c = m_c[ci];
  uint8_t pt[RB_PT];
  statMatched++;
  if (!c.r.decrypt(body, pt)) { statDecFail++; return; }  // forged / not ours: nothing changes
  (void)ack;
  if (pt[0] == R_ACK) { wipe(pt, sizeof(pt)); return; }   // acknowledgements never ride the ratchet
  // the window: cIn = lowest counter not yet received; inBits bit i = counter cIn + 1 + i received
  if (ctr == c.cIn) { c.cIn++; while (c.inBits & 1) { c.inBits >>= 1; c.cIn++; } c.inBits >>= 1; }
  else c.inBits |= 1u << (ctr - c.cIn - 1);
  c.lastHeard = unixNow;
  // remember it, to answer a copy sent again
  int s;
  if (c.seenN < 12) s = c.seenN++;
  else { memmove(&c.seen[0], &c.seen[1], sizeof(c.seen[0]) * 11); s = 11; }
  memcpy(c.seen[s].token, tok, 16); c.seen[s].msgId = rd32(pt + 2); c.seen[s].part = pt[6]; c.seen[s].type = pt[0];
  c.seen[s].ms = c.seen[s].gotMs = c.seen[s].ackMs = nowMs ? nowMs : 1;
  onRecord(ci, pt);
  wipe(pt, sizeof(pt));
  flush(ci);                                              // a first message from Alice lets Bob send
  m_dirty = true; touch();
}

void Engine::ackPart(int ci, uint32_t id, uint8_t part) {
  bool hit = false;
  for (auto& o : m_o) if (o.used && !o.isAck && o.contact == ci && o.msgId == id && o.part == part) { wipe(&o, sizeof(o)); hit = true; }
  if (!hit) return;
  for (auto& m : m_m) if (m.used && m.out && m.contact == ci && m.id == id) {
    if (m.acked < m.parts) m.acked++;
    bool left = false; for (auto& o : m_o) if (o.used && o.contact == ci && o.msgId == id && !o.isAck) left = true;
    m.status = left ? M_SENT : M_DELIVERED;
  }
  m_dirty = true; touch();
}

void Engine::onRecord(int ci, const uint8_t* pt) {
  Contact& c = m_c[ci];
  uint8_t type = pt[0], part = pt[6], parts = pt[7], len = pt[8]; uint32_t id = rd32(pt + 2), cum = rd32(pt + 9);
  if (len > REC_DATA) return;
  // the cumulative acknowledgement: every text of ours below cum has arrived
  for (auto& o : m_o) if (o.used && !o.isAck && o.contact == ci && o.ctr < cum) ackPart(ci, o.msgId, o.part);
  if (type != R_TEXT && type != R_HELLO) return;
  queueRecord(ci, R_ACK, id, part, 1, nullptr, 0, true);
  if (type == R_HELLO) return;
  if (parts < 1 || parts > 2 || part >= parts) return;
  for (auto& m : m_m) if (m.used && !m.out && m.contact == ci && m.id == id) return;   // already have it
  Msg m; memset(&m, 0, sizeof(m)); m.out = false; m.contact = (uint8_t)ci; m.status = M_DELIVERED; m.parts = parts; m.id = id; m.unixT = unixNow ? unixNow : 0;
  if (parts == 1) { memcpy(m.text, pt + REC_HDR, len); m.text[len] = 0; }
  else {
    auto& a = c.asm_;
    if (a.msgId != id) { memset(&a, 0, sizeof(a)); a.msgId = id; a.parts = parts; }
    if (!(a.have & (1 << part))) { memcpy(a.text[part], pt + REC_HDR, len); a.len[part] = len; a.have |= 1 << part; }
    if (a.have != 3) return;
    memcpy(m.text, a.text[0], a.len[0]); memcpy(m.text + a.len[0], a.text[1], a.len[1]); m.text[a.len[0] + a.len[1]] = 0;
    wipe(&a, sizeof(a));
  }
  addMsg(m);
  if (c.unread < 255) c.unread++;
}

// ------------------------------------------------------------------ the exchange
// per bucket: how far we have read it. A bucket we did not watch starts at the newest position seen (frames
// in it from before are not ours to wait for: texts come again, acknowledgements and handshake replies come after).
uint32_t Engine::cursorOf(uint16_t b) const { for (auto& x : m_cur) if (x.used && x.b == b) return x.cur; return m_globalCur; }
void Engine::setCursor(uint16_t b, uint32_t c) {
  int slot = -1, lru = 0;
  for (int i = 0; i < 64; i++) {
    if (m_cur[i].used && m_cur[i].b == b) { slot = i; break; }
    if (!m_cur[i].used) { if (slot < 0) slot = i; }
    else if (m_cur[i].use < m_cur[lru].use || !m_cur[lru].used) lru = i;
  }
  if (slot < 0) slot = lru;                                     // the least recently used goes
  m_cur[slot].used = true; m_cur[slot].b = b; m_cur[slot].cur = c; m_cur[slot].use = ++m_curUse;
}

void Engine::wantedTokens(uint8_t (*tok)[16], int& n, int cap) {
  n = 0;
  if (m_pair == P_INVITE_WAIT && n < cap) token(m_ik.rv, "rv", 1, tok[n++]);
  if (m_pair == P_INVITE_REPLY && n < cap) token(m_ik.rv, "rv", 3, tok[n++]);
  if (m_pair == P_JOIN_WAIT && n < cap) token(m_ik.rv, "rv", 2, tok[n++]);
  for (auto& c : m_c) if (c.used) {
    for (int k = 0; k < 3 && n < cap; k++) token(c.mbIn, "mb", c.cIn + k, tok[n++]);
    for (int k = 0; k < c.seenN && n < cap; k++) if (nowMs - c.seen[k].ms < SEEN_WATCH_MS) memcpy(tok[n++], c.seen[k].token, 16);
  }
  for (auto& o : m_o) if (o.used && !o.isAck && n < cap) token(m_c[o.contact].mbIn, o.part ? "a1" : "a0", o.msgId, tok[n++]);
}

void Engine::buildRequest(uint8_t req[REQ_SIZE]) {
  random(req, REQ_SIZE);
  memcpy(req, MAGIC, 4); req[4] = 0; req[5] = 8;
  for (int ci = 0; ci < MAX_CONTACTS; ci++) flush(ci);
  // expiry: an invite / join that nobody answered
  if ((m_pair == P_INVITE_WAIT || m_pair == P_INVITE_REPLY || m_pair == P_JOIN_WAIT) && nowMs - m_pairT0 >= INVITE_MS) { pairCancel(); m_pair = P_FAILED; }
  // buckets: the ones we need (rotating when more than 8), random ones to fill up
  uint8_t tok[64][16]; int nt; wantedTokens(tok, nt, 64);
  uint16_t need[64]; int nn = 0;
  for (int i = 0; i < nt; i++) { uint16_t b = bucketOf(tok[i], m_mask); bool dup = false; for (int j = 0; j < nn; j++) dup |= need[j] == b; if (!dup) need[nn++] = b; }
  uint16_t pick[8]; int np = 0;
  for (int i = 0; i < nn && np < 8; i++) pick[np++] = need[(m_rot + i) % nn];
  if (nn > 8) m_rot = (m_rot + 8) % nn;
  m_lastRealN = np; memcpy(m_lastReal, pick, sizeof(uint16_t) * np);
  uint32_t cur = 0xFFFFFFFF; for (int i = 0; i < np; i++) { uint32_t c = cursorOf(pick[i]); if (c < cur) cur = c; }
  if (!np) cur = 0;
  while (np < 8) {
    uint16_t b; random((uint8_t*)&b, 2); b &= m_mask; bool dup = false; for (int j = 0; j < np; j++) dup |= pick[j] == b; if (!dup) pick[np++] = b;
  }
  for (int i = 7; i > 0; i--) { uint8_t r; random(&r, 1); int j = r % (i + 1); uint16_t t = pick[i]; pick[i] = pick[j]; pick[j] = t; }   // real ones not first
  for (int i = 0; i < 8; i++) { req[6 + 2 * i] = pick[i] >> 8; req[7 + 2 * i] = (uint8_t)pick[i]; }
  wr32(req + 22, cur);
  // the frame: a handshake message, a message (new first, then one due again), or random bytes
  uint8_t* fr = req + 26;
  if (m_hsHave && m_hsTries < m_hsMax && (!m_hsLast || nowMs - m_hsLast >= HS_RESEND_MS)) {
    memcpy(fr, m_hsFrame, FRAME); m_hsLast = nowMs ? nowMs : 1; m_hsTries++; return;
  }
  int best = -1;
  for (int i = 0; i < MAX_OUT; i++) {
    OutFrame& o = m_o[i]; if (!o.used) continue;
    if (!o.isAck && nowMs - o.firstMs >= GIVE_UP_MS) {        // a day without an acknowledgement: give up
      for (auto& m : m_m) if (m.used && m.out && m.contact == o.contact && m.id == o.msgId) m.status = M_FAILED;
      wipe(&o, sizeof(o)); touch(); m_dirty = true; continue;
    }
    bool due = o.tries == 0 || nowMs - o.lastMs >= RESEND_MS;
    if (!due) continue;
    if (!o.isAck) {                                          // the receiver looks 3 ahead of what it lacks: no point sending further
      uint32_t low = o.ctr; for (auto& p : m_o) if (p.used && !p.isAck && p.contact == o.contact && p.ctr < low) low = p.ctr;
      if (o.ctr >= low + 3) continue;
    }
    if (best < 0 || (o.tries == 0 && m_o[best].tries > 0) || (o.tries > 0 && m_o[best].tries > 0 && o.lastMs < m_o[best].lastMs) ||
        (o.tries == 0 && m_o[best].tries == 0 && o.firstMs < m_o[best].firstMs)) best = i;
  }
  if (best < 0) {
    // nothing due: instead of random bytes, repeat an acknowledgement of something received lately (every 30 s
    // for 10 min, then every 10 min for a day - as long as the sender keeps trying). It carries our cumulative
    // acknowledgement, so one that gets through answers everything older too.
    for (int ci = 0; ci < MAX_CONTACTS && best < 0; ci++) {
      Contact& c = m_c[ci]; if (!c.used) continue;
      for (int k = 0; k < c.seenN; k++) {
        auto& e = c.seen[k];
        uint32_t age = nowMs - e.gotMs, every = age < REACK_FOR_MS ? REACK_EVERY_MS : REACK_LATE_MS;
        if (age < GIVE_UP_MS && nowMs - e.ackMs >= every && queueRecord(ci, R_ACK, e.msgId, e.part, 1, nullptr, 0, true)) {
          e.ackMs = nowMs ? nowMs : 1;
          for (int i = 0; i < MAX_OUT; i++) if (m_o[i].used && m_o[i].isAck && m_o[i].tries == 0 && m_o[i].contact == ci && m_o[i].msgId == e.msgId) { best = i; break; }
          break;
        }
      }
    }
  }
  if (best >= 0) {
    OutFrame& o = m_o[best];
    memcpy(fr, o.frame, FRAME); o.tries++; o.lastMs = nowMs ? nowMs : 1;
    if (o.isAck) wipe(&o, sizeof(o));                        // acknowledgements go once
    else for (auto& m : m_m) if (m.used && m.out && m.contact == o.contact && m.id == o.msgId && m.status == M_QUEUED) { m.status = M_SENT; touch(); }
  }
  // (no frame due: fr keeps the random bytes made above - a dummy)
}

bool Engine::takeResponse(const uint8_t* r, size_t n) {
  if (n != RESP_SIZE || memcmp(r, MAGIC, 4)) return false;
  uint16_t mask = (uint16_t)(r[4] << 8 | r[5]); uint32_t cur = rd32(r + 6); int cnt = r[10];
  if (cnt > 8) return false;
  lastOkMs = nowMs ? nowMs : 1;
  bool more = r[11] != 0;
  if (mask != m_mask) { m_mask = mask; for (auto& x : m_cur) x.used = false; m_globalCur = 0; }   // the relay changed its buckets
  else {
    for (int i = 0; i < m_lastRealN; i++) setCursor(m_lastReal[i], cur);
    if (!more && cur > m_globalCur) m_globalCur = cur;
    if (cur < m_globalCur && !more) m_globalCur = cur;          // the relay restarted: its numbers began again
  }
  for (int i = 0; i < cnt; i++) onFrame(r + 12 + i * FRAME);
  return true;
}

#ifndef ESP_PLATFORM
std::string Engine::debug() const {
  std::string o; char b[200];
  for (int i = 0; i < MAX_CONTACTS; i++) if (m_c[i].used) {
    const Contact& c = m_c[i];
    snprintf(b, sizeof(b), "c%d cOut=%u cIn=%u bits=%x cks=%d ckr=%d hks=%d hkr=%d ns=%u nr=%u; ", i, c.cOut, c.cIn, c.inBits, c.r.hasCks, c.r.hasCkr, c.r.hasHks, c.r.hasHkr, c.r.ns, c.r.nr); o += b;
  }
  for (int i = 0; i < MAX_OUT; i++) if (m_o[i].used) { snprintf(b, sizeof(b), "o%d ack=%d id=%08x tries=%u; ", i, m_o[i].isAck, m_o[i].msgId, m_o[i].tries); o += b; }
  snprintf(b, sizeof(b), "pair=%d hsHave=%d tries=%d/%d matched=%u decfail=%u", m_pair, m_hsHave, m_hsTries, m_hsMax, statMatched, statDecFail); o += b;
  for (int i = 0; i < MAX_OUT; i++) if (m_o[i].used) { snprintf(b, sizeof(b), " [ctr %u tok %02x%02x b%04x]", m_o[i].ctr, m_o[i].frame[0], m_o[i].frame[1], (m_o[i].frame[0] << 8 | m_o[i].frame[1]) & m_mask); o += b; }
  uint8_t tok[64][16]; int nt; const_cast<Engine*>(this)->wantedTokens(tok, nt, 64);
  o += " want:"; for (int i = 0; i < nt; i++) { snprintf(b, sizeof(b), " %02x%02x", tok[i][0], tok[i][1]); o += b; }
  for (auto& x : m_cur) if (x.used) { snprintf(b, sizeof(b), " cur[%04x]=%u", x.b, x.cur); o += b; }
  return o;
}
#endif
}  // namespace sn
