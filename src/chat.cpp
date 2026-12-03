// ============================================================
//  chat.cpp  -  see chat.h
//
//  SD log (/sdcard/sich/chat.sx): records [0xC8][type][len16][AES-256-GCM(device files key){payload}]
//    (len16 = sealed length; the 2 header bytes are authenticated too). A card taken out of
//    the device shows no messages. The old plain chat.log ([0xC7][type][len16][payload]) is
//    read once, rewritten sealed, then overwritten with zeros and deleted.
//    type 1 ENTRY  : Disk header + text bytes + voice bytes
//    type 2 STATUS : id, from, status, pktsDone      (later state of one of our messages)
//    type 3 READ   : peer                            (everything so far in it is read)
//  Loaded at boot (the newest MAXN entries are kept), then rewritten compactly
//  when it has grown or old entries were dropped.
// ============================================================
#include <Arduino.h>
#include <esp_heap_caps.h>
#include "psstack.h"
#include <sys/stat.h>
#include <stdio.h>
#include <time.h>
#include "chat.h"
#include "gps.h"
#include "sdcard.h"
#include "buzzer.h"
#include "seccore.h"
#include "vault.h"
#include "meshid.h"

namespace chat {
namespace {

constexpr int MAXN = 300;                       // entries kept in memory
constexpr const char* DIR  = "/sdcard/sich";
constexpr const char* LOG  = "/sdcard/sich/chat.sx";
constexpr const char* OLD  = "/sdcard/sich/chat.log";      // before encryption (plain)
constexpr const char* TMP  = "/sdcard/sich/chat.tmp";
constexpr const char* BAD  = "/sdcard/sich/chat.sx.bad";
constexpr long COMPACT_AT = 384 * 1024;         // rewrite the log when it gets this big
constexpr int  MAX_TRIES = 3;                   // DM transmissions before FAILED
constexpr uint32_t ACK_WAIT_MS = 15000;         // first ACK wait; +5 s per retry
constexpr uint32_t STUCK_MS = 4UL * 60 * 1000;  // a DM that cannot be sealed (its receiver's key does not come): FAILED after
                                                // this (the key is asked again every 3.5 min; the receiver answers every 3)

struct Item {
  Entry    e;
  uint32_t seq;
  uint8_t* v;            // voice data (PSRAM)
  uint16_t vbytes;
  uint32_t gotMask;      // voice: which packets arrived
  uint8_t  tries;
  uint32_t nextTry;
  uint32_t stuckMs;      // a DM the radio could not send (no receiver key yet): since when (0 = it went out / not tried)
  bool     unread, wNew, wStat;
};
Item*    s_it = nullptr;
int      s_head = 0, s_n = 0;
uint32_t s_seq = 0;
volatile uint32_t s_changed = 1;
SemaphoreHandle_t s_mx = nullptr;
TaskHandle_t s_task = nullptr;
struct ReadRec { uint32_t peer; };
ReadRec  s_readQ[8]; int s_readN = 0;

inline Item& at(int k) { return s_it[(s_head + k) % MAXN]; }
void lock()   { xSemaphoreTake(s_mx, portMAX_DELAY); }
void unlock() { xSemaphoreGive(s_mx); }
uint32_t nowTs() { return gps::timeValid() ? (uint32_t)time(nullptr) : 0; }

Item& add() {                                   // caller holds the lock
  if (s_n == MAXN) {                            // drop the oldest
    Item& o = at(0);
    free(o.v);
    s_head = (s_head + 1) % MAXN; s_n--;
  }
  Item& it = at(s_n++);
  memset(&it, 0, sizeof(it));
  it.seq = ++s_seq;
  return it;
}
Item* findMine(uint32_t id) {
  for (int k = s_n - 1; k >= 0; k--) { Item& it = at(k); if (it.e.mine && it.e.id == id) return &it; }
  return nullptr;
}
Item* findId(uint32_t id, uint32_t from) {
  for (int k = s_n - 1; k >= 0; k--) { Item& it = at(k); if (it.e.id == id && it.e.from == from) return &it; }
  return nullptr;
}
int popcount32(uint32_t v) { int c = 0; while (v) { c += v & 1; v >>= 1; } return c; }
// largest length <= n that does not end inside a UTF-8 character
int utf8Cut(const char* t, int n) {
  int k = n;
  while (k > 0 && ((uint8_t)t[k - 1] & 0xC0) == 0x80) k--;          // continuation bytes at the end
  if (k > 0) {
    uint8_t c = (uint8_t)t[k - 1];
    int need = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : c >= 0xC0 ? 2 : 1;
    if (need > 1 && n - (k - 1) < need) return k - 1;                // the last character is incomplete
  }
  return n;
}

// ---- incoming from the radio task (copied, handled in our task) ----
struct RxText { uint32_t from, to, id; int16_t rssi, snr; uint8_t hops; uint8_t len; char t[mesh::MAX_TEXT + 1]; };
struct AckEv  { uint32_t from, id; bool ok, implicit; };
constexpr int RXQ = 8, ACKQ = 16, INCQ = 8;
RxText (&s_rxq)[RXQ] = psArray<RxText, RXQ>();  volatile int s_rxH = 0, s_rxT = 0;
AckEv  s_ackq[ACKQ]; volatile int s_akH = 0, s_akT = 0;
uint32_t s_incq[INCQ]; uint32_t s_incFrom[INCQ]; int s_inH = 0, s_inT = 0;   // under s_mx
portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
TextFilter s_filter = nullptr;

bool onText(uint32_t from, uint32_t to, uint32_t id, const char* t, int len, float rssi, float snr, int hops) {
  if (len > mesh::MAX_TEXT) len = utf8Cut(t, mesh::MAX_TEXT);
  bool took = false;
  portENTER_CRITICAL(&s_mux);
  int n = (s_rxH + 1) % RXQ;
  if (n != s_rxT) {
    took = true;
    RxText& r = s_rxq[s_rxH];
    r.from = from; r.to = to; r.id = id; r.rssi = (int16_t)rssi; r.snr = (int16_t)snr;
    r.hops = (uint8_t)hops; r.len = (uint8_t)len; memcpy(r.t, t, len); r.t[len] = 0;
    s_rxH = n;
  }
  portEXIT_CRITICAL(&s_mux);
  return took;
}
void onAck(uint32_t from, uint32_t id, bool ok, bool implicit) {
  portENTER_CRITICAL(&s_mux);
  int n = (s_akH + 1) % ACKQ;
  if (n != s_akT) { s_ackq[s_akH] = {from, id, ok, implicit}; s_akH = n; }
  portEXIT_CRITICAL(&s_mux);
}
void pushIncoming(const Item& it) {             // under s_mx
  s_incq[s_inH] = it.e.id; s_incFrom[s_inH] = it.e.from;
  s_inH = (s_inH + 1) % INCQ;
  if (s_inH == s_inT) s_inT = (s_inT + 1) % INCQ;
}

// ---------------------------------------------------------------- SD log
#pragma pack(push, 1)
struct Disk {
  uint32_t id, from, to, peer, ts;
  uint8_t  kind, status, hops, q;
  int16_t  rssi, snr;
  uint16_t frames, durMs;
  uint8_t  pkts, pktsDone;
  uint32_t gotMask;
  uint8_t  env[ENV_N];
  uint8_t  mine, unread, textLen;
  uint16_t vbytes;
};
struct DiskStat { uint32_t id, from; uint8_t status, pktsDone; };
#pragma pack(pop)

bool sdOk() { return sdcard::state() == sdcard::MOUNTED; }
// one sealed record -> out (4-byte header + sealed payload); returns the size, 0 = failed
int sealRec(uint8_t* out, int cap, uint8_t type, const void* a, int an, const void* b, int bn, const void* c, int cn) {
  int pn = an + bn + cn, sn = pn + (int)sec::OVERHEAD;
  if (4 + sn > cap || sn > 0xFFFF) return 0;
  uint8_t* plain = (uint8_t*)heap_caps_malloc(pn ? pn : 1, MALLOC_CAP_SPIRAM);
  if (!plain) return 0;
  memcpy(plain, a, an); if (bn) memcpy(plain + an, b, bn); if (cn) memcpy(plain + an + bn, c, cn);
  out[0] = 0xC8; out[1] = type; out[2] = sn & 0xFF; out[3] = sn >> 8;
  bool ok = sec::seal(sec::K_FILES, out, 2, plain, pn, out + 4);
  memset(plain, 0, pn); free(plain);
  return ok ? 4 + sn : 0;
}
bool s_wErr = false;                            // compaction: a record could not be sealed
void rec(FILE* f, uint8_t type, const void* a, int an, const void* b = nullptr, int bn = 0, const void* c = nullptr, int cn = 0) {
  int cap = 4 + an + bn + cn + (int)sec::OVERHEAD;
  uint8_t* o = (uint8_t*)heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
  int k = o ? sealRec(o, cap, type, a, an, b, bn, c, cn) : 0;
  if (!k || fwrite(o, 1, k, f) != (size_t)k) s_wErr = true;
  free(o);
}
void writeEntry(FILE* f, const Item& it) {
  Disk d = {};
  const Entry& e = it.e;
  d.id = e.id; d.from = e.from; d.to = e.to; d.peer = e.peer; d.ts = e.ts;
  d.kind = e.kind; d.status = e.status; d.hops = e.hops; d.q = e.q; d.rssi = e.rssi; d.snr = e.snr;
  d.frames = e.frames; d.durMs = e.durMs; d.pkts = e.pkts; d.pktsDone = e.pktsDone; d.gotMask = it.gotMask;
  memcpy(d.env, e.env, ENV_N); d.mine = e.mine; d.unread = it.unread;
  d.textLen = (uint8_t)strlen(e.text); d.vbytes = it.v ? it.vbytes : 0;
  rec(f, 1, &d, sizeof(d), e.text, d.textLen, it.v, d.vbytes);
}
void writeStatus(FILE* f, const Item& it) {
  DiskStat s = {it.e.id, it.e.from, it.e.status, it.e.pktsDone};
  rec(f, 2, &s, sizeof(s));
}

// the whole history from memory -> chat.tmp -> chat.sx (sealed); then the plain chat.log (if any) is wiped.
// Used for the migration, compaction and to heal the log after a failed append.
volatile bool s_rewrite = false;               // the log on the card must be rewritten before anything is appended
volatile bool s_rewriteNow = false;            // ...at once (a conversation was deleted: not after the 30 s retry pause)
bool rewriteAll(bool locked) {
  if (!sdOk() || !sec::ready()) return false;
  mkdir(DIR, 0775);
  FILE* t = fopen(TMP, "wb");
  if (!t) return false;
  if (locked) lock();
  s_wErr = false;
  for (int k = 0; k < s_n; k++) writeEntry(t, at(k));
  if (fflush(t) != 0) s_wErr = true;
  fclose(t);
  bool ok = !s_wErr;
  if (ok) { remove(LOG); ok = rename(TMP, LOG) == 0; }
  if (ok) {                                     // everything in memory is on the card now
    for (int k = 0; k < s_n; k++) { at(k).wNew = false; at(k).wStat = false; }
    s_readN = 0;
  } else remove(TMP);
  if (locked) unlock();
  if (ok) {
    struct stat st;
    if (stat(OLD, &st) == 0) { vault::scrub(OLD); Serial.println("Chat: history encrypted, the plain log was wiped"); }
    else Serial.println("Chat: log rewritten");
  }
  return ok;
}

void load() {
  if (!sdOk()) { Serial.println("Chat: no SD card, history not loaded"); return; }
  if (!sec::ready()) { Serial.println("Chat: no device key, history not loaded (and not saved)"); return; }
  mkdir(DIR, 0775);
  struct stat st;
  bool haveNew = stat(LOG, &st) == 0, haveOld = stat(OLD, &st) == 0;
  if (haveNew && haveOld) { vault::scrub(OLD); haveOld = false; }     // sealed already, the plain one was left (power cut)
  bool plain = !haveNew && haveOld;                                   // first start with encryption: read the old log once
  const char* path = plain ? OLD : LOG;
  FILE* f = fopen(path, "rb");
  if (!f) { Serial.println("Chat: no history yet"); return; }
  fseek(f, 0, SEEK_END); long size = ftell(f); fseek(f, 0, SEEK_SET);
  uint8_t* buf = (uint8_t*)heap_caps_malloc(70000, MALLOC_CAP_SPIRAM);
  uint8_t* raw = (uint8_t*)heap_caps_malloc(70000, MALLOC_CAP_SPIRAM);
  if (!buf || !raw) { free(buf); free(raw); fclose(f); Serial.println("Chat: no memory to load the history"); return; }
  int nEnt = 0, dropped = 0, nRec = 0; bool bad = false, foreign = false;
  uint8_t h[4];
  while (fread(h, 1, 4, f) == 4) {
    int len = h[2] | (h[3] << 8);
    if (plain) {
      if (h[0] != 0xC7 || (int)fread(buf, 1, len, f) != len) { bad = true; break; }
    } else {
      if (h[0] != 0xC8 || len < (int)sec::OVERHEAD || (int)fread(raw, 1, len, f) != len) { bad = true; break; }
      if (!sec::open(sec::K_FILES, h, 2, raw, len, buf)) { bad = true; if (!nRec) foreign = true; break; }
      len -= sec::OVERHEAD;
    }
    nRec++;
    if (h[1] == 1 && len >= (int)sizeof(Disk)) {
      Disk d; memcpy(&d, buf, sizeof(d));
      if ((int)sizeof(Disk) + d.textLen + d.vbytes > len || d.textLen > mesh::MAX_TEXT) continue;
      if (s_n == MAXN) dropped++;
      Item& it = add();
      Entry& e = it.e;
      e.id = d.id; e.from = d.from; e.to = d.to; e.peer = d.peer; e.ts = d.ts;
      e.kind = d.kind; e.status = d.status; e.hops = d.hops; e.q = d.q; e.rssi = d.rssi; e.snr = d.snr;
      e.frames = d.frames; e.durMs = d.durMs; e.pkts = d.pkts; e.pktsDone = d.pktsDone;
      memcpy(e.env, d.env, ENV_N); e.mine = d.mine;
      memcpy(e.text, buf + sizeof(Disk), d.textLen); e.text[d.textLen] = 0;
      it.gotMask = d.gotMask; it.unread = d.unread;
      if (d.vbytes) {
        it.v = (uint8_t*)heap_caps_malloc(d.vbytes, MALLOC_CAP_SPIRAM);
        if (it.v) { memcpy(it.v, buf + sizeof(Disk) + d.textLen, d.vbytes); it.vbytes = d.vbytes; }
      }
      nEnt++;
    } else if (h[1] == 2 && len >= (int)sizeof(DiskStat)) {
      DiskStat s; memcpy(&s, buf, sizeof(s));
      Item* it = findId(s.id, s.from);
      if (it) { it->e.status = s.status; it->e.pktsDone = s.pktsDone; }
    } else if (h[1] == 3 && len >= 4) {
      uint32_t peer; memcpy(&peer, buf, 4);
      for (int k = 0; k < s_n; k++) if (at(k).e.peer == peer) at(k).unread = false;
    }
  }
  fclose(f);
  memset(buf, 0, 70000);
  free(buf); free(raw);
  if (foreign) {                               // sealed by another device key (full chip erase): keep the file, start empty
    remove(BAD); rename(LOG, BAD);
    Serial.println("Chat: the history on the card belongs to another device key: kept as chat.sx.bad");
    return;
  }
  // what was in flight when the device went off
  for (int k = 0; k < s_n; k++) {
    Item& it = at(k);
    if (!it.e.mine) continue;
    if (it.e.kind == TEXT && it.e.status == SENDING) it.e.status = QUEUED;
    if (it.e.kind == VOICE && it.e.status == SENDING) it.e.status = FAILED;
    if (it.e.kind == TEXT && it.e.status == SENT) it.tries = MAX_TRIES;      // no ACK wait across a reboot
  }
  Serial.printf("Chat: %d messages loaded (%ld B %s, %d older dropped%s)\n", nEnt, size, plain ? "plain log" : "sealed log", dropped, bad ? ", log damaged at the end" : "");
  if (plain || size > COMPACT_AT || dropped || bad) {         // rewrite (sealed) with only what we keep
    if (!rewriteAll(false)) { s_rewrite = true; Serial.println("Chat: could not rewrite the log now: will try again (nothing appended meanwhile)"); }
  }
}

// write new entries / state changes: records are built under the lock, written without it
struct Out { uint8_t* b; int n, cap; bool bad; };
void put(Out& o, const void* d, int n) {
  if (o.n + n > o.cap) {
    int c = o.cap ? o.cap * 2 : 8192; while (c < o.n + n) c *= 2;
    uint8_t* nb = (uint8_t*)heap_caps_realloc(o.b, c, MALLOC_CAP_SPIRAM);
    if (!nb) { o.bad = true; return; }
    o.b = nb; o.cap = c;
  }
  memcpy(o.b + o.n, d, n); o.n += n;
}
void recOut(Out& o, uint8_t type, const void* a, int an, const void* b = nullptr, int bn = 0, const void* c = nullptr, int cn = 0) {
  int cap = 4 + an + bn + cn + (int)sec::OVERHEAD;
  uint8_t* r = (uint8_t*)heap_caps_malloc(cap, MALLOC_CAP_SPIRAM);
  int k = r ? sealRec(r, cap, type, a, an, b, bn, c, cn) : 0;
  if (k) put(o, r, k); else o.bad = true;
  free(r);
}
void flush() {
  if (!sdOk() || !sec::ready()) return;          // never written plain: without the key the history stays in memory
  if (s_rewrite) {                               // migration not done / a broken append: rewrite all first, append nothing
    static uint32_t tTry = 0;
    if (millis() - tTry < 30000 && !s_rewriteNow) return;
    tTry = millis(); s_rewriteNow = false;
    if (rewriteAll(true)) s_rewrite = false;
    return;
  }
  Out o = {nullptr, 0, 0, false};
  uint32_t ids[64], froms[64]; uint8_t what[64]; int nd = 0;          // to undo on a write error
  lock();
  for (int k = 0; k < s_n && nd < 64; k++) {
    Item& it = at(k);
    if (!it.wNew && !it.wStat) continue;
    if (it.wNew) {
      Disk d = {};
      const Entry& e = it.e;
      d.id = e.id; d.from = e.from; d.to = e.to; d.peer = e.peer; d.ts = e.ts;
      d.kind = e.kind; d.status = e.status; d.hops = e.hops; d.q = e.q; d.rssi = e.rssi; d.snr = e.snr;
      d.frames = e.frames; d.durMs = e.durMs; d.pkts = e.pkts; d.pktsDone = e.pktsDone; d.gotMask = it.gotMask;
      memcpy(d.env, e.env, ENV_N); d.mine = e.mine; d.unread = it.unread;
      d.textLen = (uint8_t)strlen(e.text); d.vbytes = it.v ? it.vbytes : 0;
      recOut(o, 1, &d, sizeof(d), e.text, d.textLen, it.v, d.vbytes);
      what[nd] = 1;
    } else {
      DiskStat st = {it.e.id, it.e.from, it.e.status, it.e.pktsDone};
      recOut(o, 2, &st, sizeof(st));
      what[nd] = 2;
    }
    ids[nd] = it.e.id; froms[nd] = it.e.from; nd++;
    it.wNew = false; it.wStat = false;
  }
  for (int i = 0; i < s_readN; i++) recOut(o, 3, &s_readQ[i].peer, 4);
  int nRead = s_readN; ReadRec reads[8]; memcpy(reads, s_readQ, sizeof(reads)); s_readN = 0;
  unlock();
  if (!o.n && !o.bad) { free(o.b); return; }
  mkdir(DIR, 0775);
  FILE* f = fopen(LOG, "ab");
  bool ok = !o.bad && f && (int)fwrite(o.b, 1, o.n, f) == o.n;
  if (f) fclose(f);
  free(o.b);
  if (ok) return;
  s_rewrite = true;                                    // a partial record may be in the file: rewrite it whole from memory
  lock();                                              // try again next time
  for (int i = 0; i < nd; i++) { Item* it = findId(ids[i], froms[i]); if (it) { if (what[i] == 1) it->wNew = true; else it->wStat = true; } }
  for (int i = 0; i < nRead && s_readN < 8; i++) s_readQ[s_readN++] = reads[i];
  unlock();
}

// ---------------------------------------------------------------- background task
void handleQueues() {
  for (;;) {                                         // texts
    RxText r; bool have = false;
    portENTER_CRITICAL(&s_mux);
    if (s_rxT != s_rxH) { r = s_rxq[s_rxT]; s_rxT = (s_rxT + 1) % RXQ; have = true; }
    portEXIT_CRITICAL(&s_mux);
    if (!have) break;
    if (s_filter && s_filter(r.from, r.to, r.t)) continue;
    lock();
    if (!findId(r.id, r.from)) {                      // a retry we already have: keep one copy
      Item& it = add();
      Entry& e = it.e;
      e.id = r.id; e.from = r.from; e.to = r.to; e.peer = (r.to == ALL || r.to == mesh::OPEN_CH) ? r.to : r.from;   // the open network: its own thread
      e.ts = nowTs(); e.kind = TEXT; e.status = RX; e.hops = r.hops; e.rssi = r.rssi; e.snr = r.snr;
      memcpy(e.text, r.t, r.len + 1);
      it.unread = true; it.wNew = true;
      pushIncoming(it);
      s_changed++;
      Serial.printf("Chat RX %08lx -> %s: %d B, %d dBm, hops %d\n", (unsigned long)r.from, r.to == ALL ? "ALL" : "me", r.len, r.rssi, r.hops);
    }
    unlock();
  }
  for (;;) {                                         // ACKs
    AckEv a; bool have = false;
    portENTER_CRITICAL(&s_mux);
    if (s_akT != s_akH) { a = s_ackq[s_akT]; s_akT = (s_akT + 1) % ACKQ; have = true; }
    portEXIT_CRITICAL(&s_mux);
    if (!have) break;
    lock();
    Item* it = findMine(a.id);
    if (it && it->e.kind == TEXT) {
      Entry& e = it->e;
      if (a.implicit) {
        if (e.peer == ALL && e.status == SENT) { e.status = DELIVERED; it->wStat = true; s_changed++; }
      } else if (e.peer == a.from && (e.status == SENT || e.status == FAILED)) {
        e.status = a.ok ? DELIVERED : FAILED; it->wStat = true; s_changed++;
        Serial.printf("Chat ACK %08lx for %08lx: %s\n", (unsigned long)a.from, (unsigned long)a.id, a.ok ? "delivered" : "error");
      }
    }
    unlock();
  }
}

// one transmission per call (a send blocks for its airtime)
void handleSend() {
  uint32_t now = millis();
  Item* pick = nullptr;
  lock();
  for (int k = 0; k < s_n; k++) {
    Item& it = at(k);
    if (!it.e.mine || it.e.kind != TEXT) continue;
    if (it.e.status == SENT && it.e.peer != ALL && (int32_t)(now - it.nextTry) >= 0) {
      if (it.tries >= MAX_TRIES) { it.e.status = FAILED; it.wStat = true; s_changed++; continue; }
      pick = &it; break;
    }
    if (it.e.status == QUEUED && (int32_t)(now - it.nextTry) >= 0) { pick = &it; break; }
  }
  if (!pick) { unlock(); return; }
  Entry e = pick->e;                                 // copy; send without the lock
  int len = strlen(e.text);
  bool canAir = mesh::radioOk() && mid::ready() &&
                mesh::airUsedMs() + mesh::airtimeMs(mesh::textPacketLen(len)) <= mesh::airLimitMs();
  if (!canAir) {                                     // stays queued; a retry waits a bit
    pick->nextTry = now + (mesh::radioOk() ? 5000 : 2000);
    pick->stuckMs = 0;                               // (the radio off / no airtime: not the missing key, the wait starts again)
    unlock();
    return;
  }
  bool wasQueued = pick->e.status == QUEUED;
  pick->e.status = SENDING; s_changed++;
  unlock();
  bool ok = mesh::sendText(e.peer, e.text, len, e.peer != ALL, e.id);
  lock();
  pick = findMine(e.id);
  bool firstFail = false, gaveUp = false;
  if (pick) {
    if (ok) {
      pick->tries++;
      pick->e.status = SENT;
      pick->nextTry = millis() + ACK_WAIT_MS + pick->tries * 5000;
      pick->stuckMs = 0;
    } else {                                         // the radio did not send it: not a try, wait a bit
      const uint32_t t = millis() ? millis() : 1;
      if (!pick->stuckMs) { pick->stuckMs = t; firstFail = true; }
      if (e.peer != ALL && t - pick->stuckMs >= STUCK_MS) {   // its receiver's key never came: shown as not delivered
        pick->e.status = FAILED; gaveUp = true;
      } else {
        pick->e.status = wasQueued ? QUEUED : SENT;
        pick->nextTry = t + 3000;
      }
    }
    pick->wStat = true; s_changed++;
  }
  unlock();
  if (ok || firstFail || gaveUp)                     // (a waiting DM is tried every 3 s: its first miss and the end only)
    Serial.printf("Chat TX %08lx -> %s (try %d): %s\n", (unsigned long)e.id, e.peer == ALL ? "ALL" : "DM", pick ? pick->tries : 0,
                  ok ? "on air" : gaveUp ? "not sent (no key of the receiver / the radio refused): failed" : "waiting (no key of the receiver yet / the radio refused)");
  if (ok) buzzer::tx();
}

void task(void*) {
  for (;;) {
    handleQueues();
    handleSend();
    vTaskDelay(pdMS_TO_TICKS(60));                // the history is written by chat::tick() in the main loop (see there)
  }
}

}  // namespace

// ================================================================= API
// main loop: writes the history. Not in the chat task: its stack is in PSRAM, and without an SD card the
// history lives on the internal flash, which a task with its stack in PSRAM must never write.
void tick() {
  static uint32_t t = 0;
  if (millis() - t < 60) return;
  t = millis();
  flush();
}

void begin() {
  if (!s_mx) s_mx = xSemaphoreCreateMutex();
  if (!s_it) s_it = (Item*)heap_caps_calloc(MAXN, sizeof(Item), MALLOC_CAP_SPIRAM);
  if (!s_it) { Serial.println("Chat: no PSRAM"); return; }
  lock(); load(); unlock();
  mesh::setTextHandler(onText);
  mesh::setAckHandler(onAck);
  if (!s_task) taskInPsram(task, "chat", 8192, nullptr, 1, &s_task, 1);   // stack in PSRAM: radio only (the history is written by tick())
  s_changed++;
}
uint32_t changed() { return s_changed; }

void peerName(uint32_t peer, char* out, int n) { mesh::nodeName(peer, out, n); }

namespace {
// conversations: the open network first (while it is on, or when its history is kept), then our network's channel,
// then the personal ones by newest message
constexpr int MAXC = 40;
int buildConvs(Conv* c, int maxC) {
  int n = 0;
  if (mid::openOn()) c[n++] = Conv{mesh::OPEN_CH, 0, 0, 0, false, 0, 0, ""};
  c[n++] = Conv{ALL, 0, 0, 0, false, 0, 0, ""};
  int head = n;                                       // pinned on top
  uint32_t lastSeq[MAXC] = {0};
  for (int k = 0; k < s_n; k++) {
    Item& it = at(k);
    int f = -1;
    for (int j = 0; j < n; j++) if (c[j].peer == it.e.peer) { f = j; break; }
    if (f < 0) { if (n >= maxC) continue; f = n++; c[f] = Conv{it.e.peer, 0, 0, 0, false, 0, 0, ""}; }
    Conv& v = c[f];
    v.count++; if (it.unread) v.unread++;
    v.lastTs = it.e.ts; v.lastMine = it.e.mine; v.lastKind = it.e.kind; v.lastDurMs = it.e.durMs;
    int pl = strlen(it.e.text); if (pl > (int)sizeof(v.preview) - 1) pl = utf8Cut(it.e.text, sizeof(v.preview) - 1);
    memcpy(v.preview, it.e.text, pl); v.preview[pl] = 0;
    lastSeq[f] = it.seq;
  }
  for (int f = head; f < n; f++)                      // the open network switched off, its history kept: still on top
    if (c[f].peer == mesh::OPEN_CH) {
      Conv t = c[f]; uint32_t s = lastSeq[f];
      for (int b = f; b > 0; b--) { c[b] = c[b - 1]; lastSeq[b] = lastSeq[b - 1]; }
      c[0] = t; lastSeq[0] = s; head++;
      break;
    }
  for (int a = head + 1; a < n; a++)                  // insertion sort by newest below the pinned ones
    for (int b = a; b > head && lastSeq[b] > lastSeq[b - 1]; b--) {
      Conv t = c[b]; c[b] = c[b - 1]; c[b - 1] = t;
      uint32_t s = lastSeq[b]; lastSeq[b] = lastSeq[b - 1]; lastSeq[b - 1] = s;
    }
  return n;
}
}  // namespace

int convCount() { static Conv (&c)[MAXC] = psArray<Conv, MAXC>(); lock(); int n = buildConvs(c, MAXC); unlock(); return n; }
bool conv(int i, Conv& out) {
  static Conv (&c)[MAXC] = psArray<Conv, MAXC>();
  lock(); int n = buildConvs(c, MAXC); unlock();
  if (i < 0 || i >= n) return false;
  out = c[i];
  return true;
}
int convIndex(uint32_t peer) {
  static Conv (&c)[MAXC] = psArray<Conv, MAXC>();
  lock(); int n = buildConvs(c, MAXC); unlock();
  for (int i = 0; i < n; i++) if (c[i].peer == peer) return i;
  return -1;
}

int count(uint32_t peer) {
  lock(); int c = 0; for (int k = 0; k < s_n; k++) if (at(k).e.peer == peer) c++; unlock();
  return c;
}
bool get(uint32_t peer, int i, Entry& out) {
  bool ok = false;
  lock();
  for (int k = 0, j = 0; k < s_n; k++) {
    if (at(k).e.peer != peer) continue;
    if (j++ == i) { out = at(k).e; ok = true; break; }
  }
  unlock();
  return ok;
}
int unread() { int c = 0; if (!s_it) return 0; lock(); for (int k = 0; k < s_n; k++) if (at(k).unread) c++; unlock(); return c; }
int unread(uint32_t peer) { int c = 0; lock(); for (int k = 0; k < s_n; k++) if (at(k).unread && at(k).e.peer == peer) c++; unlock(); return c; }
void markRead(uint32_t peer) {
  lock();
  bool any = false;
  for (int k = 0; k < s_n; k++) if (at(k).unread && at(k).e.peer == peer) { at(k).unread = false; any = true; }
  if (any && s_readN < 8) s_readQ[s_readN++] = {peer};
  if (any) s_changed++;
  unlock();
}

// delete a conversation: every message with that peer leaves the memory and, by a rewrite of the log, the card.
// A personal chat disappears from the list; the channels stay (empty). A DM still queued is not sent any more.
int clearConv(uint32_t peer) {
  if (!s_it) return 0;
  lock();
  int w = 0, gone = 0;
  for (int k = 0; k < s_n; k++) {
    Item& it = at(k);
    if (it.e.peer == peer) { free(it.v); it.v = nullptr; gone++; continue; }
    if (w != k) at(w) = it;
    w++;
  }
  s_n = w;
  int r = 0;                                              // its "read" records are no use now
  for (int i = 0; i < s_readN; i++) if (s_readQ[i].peer != peer) s_readQ[r++] = s_readQ[i];
  s_readN = r;
  if (gone) { s_changed++; s_rewrite = true; s_rewriteNow = true; }   // the log is written again from what is left (never appended to first)
  unlock();
  if (gone) Serial.printf("Chat: conversation !%08x deleted (%d messages)\n", (unsigned)peer, gone);
  return gone;
}

bool sendText(uint32_t peer, const char* text) {
  if (!s_it || !text) return false;
  while (*text == ' ') text++;
  int len = strlen(text);
  while (len > 0 && text[len - 1] == ' ') len--;
  if (len <= 0) return false;
  if (peer == mesh::OPEN_CH) return false;           // the open network is receive-only (spec 17)
  if (len > mesh::MAX_TEXT) { len = mesh::MAX_TEXT; while (len > 0 && (text[len] & 0xC0) == 0x80) len--; }
  lock();
  Item& it = add();
  Entry& e = it.e;
  e.id = mesh::newPacketId(); e.from = mesh::nodeId(); e.to = peer; e.peer = peer;
  e.ts = nowTs(); e.kind = TEXT; e.status = QUEUED; e.mine = true; e.hops = 0;
  memcpy(e.text, text, len); e.text[len] = 0;
  it.wNew = true;
  s_changed++;
  unlock();
  return true;
}

bool takeIncoming(Entry& out) {
  bool ok = false;
  lock();
  while (s_inT != s_inH && !ok) {
    uint32_t id = s_incq[s_inT], from = s_incFrom[s_inT];
    s_inT = (s_inT + 1) % INCQ;
    Item* it = findId(id, from);
    if (it && it->unread) { out = it->e; ok = true; }
  }
  unlock();
  return ok;
}

uint32_t addVoiceTx(uint32_t peer, uint8_t q, uint16_t frames, uint16_t durMs, uint8_t pkts,
                    const uint8_t* data, int bytes, const uint8_t* env) {
  if (!s_it) return 0;
  uint8_t* v = bytes > 0 ? (uint8_t*)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM) : nullptr;
  if (v) memcpy(v, data, bytes);
  lock();
  Item& it = add();
  Entry& e = it.e;
  e.id = mesh::newPacketId(); e.from = mesh::nodeId(); e.to = peer; e.peer = peer;
  e.ts = nowTs(); e.kind = VOICE; e.status = SENDING; e.mine = true; e.q = q;
  e.frames = frames; e.durMs = durMs; e.pkts = pkts; e.pktsDone = 0;
  if (env) memcpy(e.env, env, ENV_N);
  it.v = v; it.vbytes = v ? bytes : 0; it.gotMask = 0xFFFFFFFFu;
  uint32_t id = e.id;
  s_changed++;
  unlock();
  return id;
}
void voiceTxProgress(uint32_t id, uint8_t sent, Status st) {
  lock();
  Item* it = findMine(id);
  if (it) {
    it->e.pktsDone = sent; it->e.status = st;
    if (st != SENDING) it->wNew = true;                 // the entry goes to the SD once it is final
    s_changed++;
  }
  unlock();
}
uint32_t addVoiceRx(uint32_t from, uint32_t to, uint8_t q, uint16_t frames, uint16_t durMs, uint8_t pkts,
                uint32_t gotMask, const uint8_t* data, int bytes, const uint8_t* env, int16_t rssi, int16_t snr) {
  if (!s_it) return 0;
  uint8_t* v = bytes > 0 ? (uint8_t*)heap_caps_malloc(bytes, MALLOC_CAP_SPIRAM) : nullptr;
  if (v) memcpy(v, data, bytes);
  lock();
  Item& it = add();
  Entry& e = it.e;
  e.id = mesh::newPacketId(); e.from = from; e.to = to; e.peer = to == ALL ? ALL : from;
  e.ts = nowTs(); e.kind = VOICE; e.status = RX; e.q = q; e.rssi = rssi; e.snr = snr; e.hops = 0xFF;
  e.frames = frames; e.durMs = durMs; e.pkts = pkts; e.pktsDone = (uint8_t)popcount32(gotMask);
  if (env) memcpy(e.env, env, ENV_N);
  it.v = v; it.vbytes = v ? bytes : 0; it.gotMask = gotMask;
  it.unread = true; it.wNew = true;
  pushIncoming(it);
  uint32_t id = e.id;
  s_changed++;
  unlock();
  return id;
}
bool voiceData(uint32_t id, uint8_t*& data, int& bytes, uint8_t& q, uint16_t& frames, uint32_t& gotMask, uint8_t& pkts) {
  bool ok = false;
  lock();
  for (int k = s_n - 1; k >= 0; k--) {
    Item& it = at(k);
    if (it.e.id != id || it.e.kind != VOICE || !it.v) continue;
    data = (uint8_t*)heap_caps_malloc(it.vbytes, MALLOC_CAP_SPIRAM);
    if (data) {
      memcpy(data, it.v, it.vbytes);
      bytes = it.vbytes; q = it.e.q; frames = it.e.frames; gotMask = it.gotMask; pkts = it.e.pkts;
      ok = true;
    }
    break;
  }
  unlock();
  return ok;
}

void setTextFilter(TextFilter f) { s_filter = f; }

}  // namespace chat
