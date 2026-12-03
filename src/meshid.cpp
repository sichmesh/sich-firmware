// ============================================================
//  meshid.cpp  -  identity, network, epochs, counter, peers (see meshid.h)
// ============================================================
#include "meshid.h"
#include "seccore.h"
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include "monocypher/monocypher.h"
#ifndef MID_HOST
#include <Arduino.h>
#include <Preferences.h>
#include <esp_bt.h>
#include <WiFi.h>
#include <time.h>
#include "esp_partition.h"
#include "esp_heap_caps.h"
#include "gps.h"
#endif

namespace mid {

namespace plat {
bool readAt(uint32_t off, void* b, size_t n);
bool writeAt(uint32_t off, const void* b, size_t n);      // write only (the bytes must be erased)
bool eraseSector(uint32_t off);
void trueRandom(void* p, size_t n);
uint32_t ms();
uint32_t wallTime();                                       // unix from a real clock (GPS), 0 = none
uint32_t buildTime();                                      // unix, when this firmware was built
uint32_t floorLoad();
void floorSave(uint32_t f);
void* bigAlloc(size_t n);
void bigFree(void* p);
void lock();                                               // one recursive mutex: the radio task and the main loop
void unlock();
}  // namespace plat
Lock::Lock() { plat::lock(); }
Lock::~Lock() { plat::unlock(); }

namespace {

constexpr uint32_t SEC = 4096;
constexpr uint32_t OFF_CTR = 4 * SEC, OFF_ID = 6 * SEC, OFF_PEERS = 8 * SEC, PEER_SECS = 3, OFF_TOPS = 14 * SEC;   // key area of "spiffs"
constexpr uint32_t CTR_RES = 256;                         // counters reserved per flash record
constexpr uint32_t CTR_END = 0xFFFFFFFFu - CTR_RES - 64;  // a new identity is needed beyond this
constexpr int      NPEER = 64, NOPEN = 16;
constexpr uint32_t HOUR_MS = 3600UL * 1000UL;
constexpr uint32_t DAY_MS = 24 * HOUR_MS;
constexpr uint32_t VOTE_AGE_S = 6 * 3600;                 // a peer's NODE counts (votes, the send epoch) 6 h after we first checked it
constexpr uint32_t ESTAB_S = 24 * 3600, STALE_S = 14 * 86400;   // a peer known a day is not pushed out by newcomers, unless unheard 14 days
constexpr int      TOPS_N = 2 * SEC / 16, TOP_STEP = 16;  // the window tops log (sectors 14/15): a record when a top moved 16 on
constexpr uint32_t CLAIM_MS = 3 * HOUR_MS;                // what peers' NODEs said about their epoch: this fresh (NODE every 2 h)
constexpr uint32_t CREDIT_MAX = 2 * 86400;                // the clock may move the floor ahead by this much at once
constexpr uint32_t STEP_S = 20 * 3600;                    // by the clock alone, with nobody heard: one step per 20 h powered on (spec 9)
constexpr int      NEW_PER_HOUR = 16;                     // new peers with no certificate per hour at most (made-up keys)
constexpr int      NCCACHE = 8;                           // certificates of keys we have not heard yet (applied at their NODE)
constexpr int      NTOMB = 32;                            // peers pushed out of the table: their window tops are kept
constexpr int      NPROV = 16;                            // places for peers with no certificate (provisional), of 64
constexpr int      NOUT = 64;                             // excluded devices kept (spec 13)
constexpr int      REKEY_BODY_MAX = v2::REKEY_MIN + v2::SID * v2::REKEY_MAX_OUT + v2::SIG;   // 199
constexpr uint32_t RK_KEEP_S = 7 * 86400;                 // the old secret helps late members this long
const char IDMAGIC[8] = {'S', 'I', 'C', 'H', 'M', 'I', 'D', '2'};
const char PRMAGIC[8] = {'S', 'I', 'C', 'H', 'P', 'R', 'S', '2'};

enum : uint8_t { PF_FOUNDER = 1, PF_OPEN = 2, PF_CLOCK = 4 };
struct Plain {                    // sealed with the device key (K_MESH)
  uint32_t ver;                   // 3 (a 2 is read and moved on: it ends at `gen`)
  uint8_t  flags, rvOld, eprevOk, _r;   // (rvOld: format 2 only; now gen & 15)
  uint32_t epoch;
  uint8_t  edSeed[32], xSk[32];
  uint8_t  netId[8], netNonce[16];
  char     name[24];
  uint8_t  E[32], Eprev[32];      // E of our epoch and of the one before (older ones are gone)
  uint32_t preE[2]; uint8_t preOk[2], _r2[2]; uint8_t preSk[2][32];
  uint32_t ctrHint;               // the counter reserved when this was saved (if the counter sectors are lost)
  uint32_t floor;                 // the time floor when this was saved (NVS can be rolled back)
  uint32_t floorU;                // the uptime floor (no clock credit in it: never past the real time) when saved
  uint32_t advU;                  // the uptime floor when our epoch last moved (the clock alone: one step per 20 h, across restarts)
  uint8_t  pool[32];              // the random pool (prekeys): stirred with the RNG, moved on after each use
  uint8_t  founderEd[32];         // the network's founder (net_id = H(founderEd | netNonce): checked when joining)
  uint8_t  role, _r3[3];          // ours: ROLE_NONE (provisional) / member / admin / founder
  uint8_t  cert[v2::CERT_N];      // our certificate (member / admin), when role is member or admin
  uint8_t  chainEd[32], chainCert[v2::CERT_N];   // a member certified by an admin: that admin's key and admin certificate
  // ---- format 3: excluding members (spec 13)
  uint16_t gen;                   // the issue number of the network secret (REKEY): rv = gen mod 16
  uint8_t  nOut, rkN;             // excluded devices kept; the length of rk (0 = none)
  uint8_t  out[NOUT][v2::SID];    // excluded devices (newest last; the oldest goes when full)
  uint8_t  rk[REKEY_BODY_MAX], _r4;   // the founder's last REKEY body (passed on to members still on the old secret) ...
  uint8_t  rkE[32];               // ... the new secret of its epoch rkEpoch (what a WRAP carries) ...
  uint8_t  oldE[32];              // ... and our old secret of epoch oldEpoch (to hear the late ones): kept 7 days
  uint32_t rkEpoch, oldEpoch, rkUntilU;   // (rkUntilU: an uptime floor)
};
// format 2 ended at `gen`; it was sealed padded to the struct's alignment (536 bytes)
constexpr size_t PLAIN_V2 = (offsetof(Plain, gen) + alignof(Plain) - 1) & ~(alignof(Plain) - 1);
static_assert(PLAIN_V2 == 536, "format 2 record size");
struct IdRec {
  char     magic[8];
  uint32_t gen, len;
  uint8_t  blob[sizeof(Plain) + sec::OVERHEAD];
};
static_assert(sizeof(IdRec) <= SEC, "id record");

struct CtrRec { uint8_t magic[2]; uint16_t fmt; uint32_t reserved; uint8_t mac[8]; };
static_assert(sizeof(CtrRec) == 16, "ctr rec");

struct PeerRec {                  // x / prekey are not kept: they come with the next NODE
  uint8_t  ed[32];
  uint32_t top, boundAt, lastSeen, id, evCtr, evEpoch;
  uint8_t  evFlags, evAny, role, _r;
  uint8_t  evH[32], evSig[64];
  uint8_t  issuer[v2::SID];       // (format 6) who certified it: a certificate of an excluded admin stops counting
};
constexpr size_t PEERREC_V5 = offsetof(PeerRec, issuer);
struct TopRec { uint8_t sid[v2::SID]; uint32_t top; uint8_t mac[4]; };   // the whole sid (4 bytes could be ground)
static_assert(sizeof(TopRec) == 16, "top rec");
struct Tomb { uint8_t sid[v2::SID]; uint32_t top; };    // a peer that left the table: its window top stays
struct PeersPlain { uint32_t ver, n; PeerRec r[NPEER]; uint32_t nt; Tomb t[NTOMB]; uint8_t netId[8]; };   // (another network's table is not loaded)
// format 5 (no issuer): read and moved on
constexpr size_t PEERS_V5 = 8 + NPEER * PEERREC_V5 + 4 + NTOMB * sizeof(Tomb) + 8;
struct PeersRec { char magic[8]; uint32_t gen, len; uint8_t blob[sizeof(PeersPlain) + sec::OVERHEAD]; };
static_assert(sizeof(PeersRec) <= PEER_SECS * SEC, "peers record");

State    s_state = S_OFF;
Plain    s_p;                     // in RAM while running
uint32_t s_gen = 0;
uint8_t  s_edSk[64], s_edPub[32], s_xPub[32], s_sid[v2::SID], s_prePub[32];
uint32_t s_id = 0;
bool     s_dirty = false; uint32_t s_saveRetryMs = 0, s_saveBackoff = 0;
// counter
uint32_t s_next = 0, s_reserved = 0; int s_ctrSlot = 0, s_ctrSector = 0, s_ctrFails = 0;
bool     s_confirmed = false;
uint8_t  s_kctr[32];
// time / epoch
uint32_t s_floor = 0, s_floorSaved = 0, s_tickMs = 0, s_credit = 0, s_clockMs = 0;
uint32_t s_floorU = 0;            // the uptime floor: the sealed / NVS one + time powered on (+ the first real time ever)
bool     s_clockEver = false;
struct Claim { uint8_t sid[v2::SID]; uint32_t e, ms; bool used; };
constexpr int NCLAIM = 16;
Claim    s_claims[NCLAIM];
// epoch key cache: our epoch .. +30
struct Cache { uint8_t E[32]; };
Cache    s_cache[31]; uint32_t s_cacheBase = 0xFFFFFFFF;
// peers
Peer*    s_peers = nullptr; int s_peerN = 0;
Peer*    s_open = nullptr;  int s_openN = 0;
uint32_t s_peersGen = 0, s_peersSavedMs = 0, s_peersBackoff = 0;
bool     s_peersDirty = false, s_peersNew = false;
int      s_topsN = 0; uint8_t s_ktop[32];
Tomb     s_tomb[NTOMB]; int s_tombN = 0;
uint32_t s_newHourMs = 0; int s_newN = 0;   // new peers this hour (NEW_PER_HOUR)
// certificates whose subject we have not heard (no NODE yet): kept here, not in the table, not passed on;
// the role is given when its NODE binds it
struct CCache { uint8_t sid[v2::SID]; uint8_t role; uint32_t ms; bool used; uint8_t issuer[v2::SID]; };
CCache   s_ccache[NCCACHE];
uint32_t s_ctrFailMs = 0;
uint32_t s_alarms = 0;
// excluding members (spec 13): a REKEY heard waits here for our WRAP (or a WRAP for the REKEY)
struct RkPend { bool on; uint16_t gen; uint32_t e; uint8_t commit[32]; uint8_t body[REKEY_BODY_MAX]; int n; };
RkPend   s_rkp = {};
constexpr int NWRAP = 4;                                         // WRAPs for us heard before their REKEY (tried when it comes)
uint8_t  s_wraps[NWRAP][v2::WRAP_N]; int s_wrapN = 0;
bool     s_outMe = false;
#ifdef MID_HOST
#define ALARM(why) do { s_alarms++; if (getenv("DBG")) fprintf(stderr, "[mid %08x] alarm: %s\n", (unsigned)s_id, why); } while (0)
#else
#define ALARM(why) s_alarms++
#endif

void zero(void* p, size_t n) { crypto_wipe(p, n); }
uint32_t rd32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
uint32_t rnd32() { uint32_t r; sec::random(&r, 4); return r; }
uint32_t idOf(const uint8_t sid[v2::SID]) { uint32_t v = rd32(sid); return (v == 0 || v == 0xFFFFFFFFu) ? 0 : v; }

void derivePublic() {
  v2::edKeys(s_p.edSeed, s_edSk, s_edPub);
  v2::xPub(s_p.xSk, s_xPub);
  v2::sidOf(s_edPub, s_sid);
  s_id = idOf(s_sid);
  int k = (s_p.preOk[0] && s_p.preE[0] == s_p.epoch) ? 0 : ((s_p.preOk[1] && s_p.preE[1] == s_p.epoch) ? 1 : -1);
  if (k >= 0) v2::xPub(s_p.preSk[k], s_prePub); else memset(s_prePub, 0, 32);
  // the counter MAC key: its own label (spec 8), apart from the record sealing
  uint8_t sub[32]; sec::subKey(sec::K_MESH, sub);
  sec::hmac256(sub, 32, "SICH mesh ctr v2", 16, s_kctr); sec::hmac256(sub, 32, "SICH mesh tops v2", 17, s_ktop); zero(sub, 32);
  s_cacheBase = 0xFFFFFFFF;
}

// ---- identity record A/B (sectors 6/7) ----
enum Load { L_OK, L_EMPTY, L_BAD, L_IOERR };
Load loadId() {
  IdRec* r = (IdRec*)plat::bigAlloc(2 * sizeof(IdRec));
  Plain* p = (Plain*)plat::bigAlloc(2 * sizeof(Plain));
  if (!r || !p) { plat::bigFree(r); plat::bigFree(p); return L_IOERR; }
  bool ok[2] = {false, false}, ours[2] = {false, false}, ioerr = false;
  for (int i = 0; i < 2; i++) {
    if (!plat::readAt(OFF_ID + i * SEC, &r[i], sizeof(IdRec))) { ioerr = true; continue; }
    if (memcmp(r[i].magic, IDMAGIC, 8)) continue;                    // erased / not ours: empty
    ours[i] = true;
    const bool v2len = r[i].len == PLAIN_V2 + sec::OVERHEAD;
    if (r[i].len != sizeof(r[i].blob) && !v2len) continue;
    uint8_t ad[12]; memcpy(ad, IDMAGIC, 8); memcpy(ad + 8, &r[i].gen, 4);
    memset(&p[i], 0, sizeof(Plain));
    ok[i] = sec::open(sec::K_MESH, ad, 12, r[i].blob, r[i].len, &p[i]) && p[i].ver == (v2len ? 2u : 3u);
    if (ok[i] && v2len) { p[i].ver = 3; p[i].gen = p[i].rvOld; p[i].rvOld = 0; }   // format 2: no exclusions yet
  }
  int b = ok[0] && (!ok[1] || r[0].gen >= r[1].gen) ? 0 : (ok[1] ? 1 : -1);
  Load res;
  if (b >= 0) {
    s_p = p[b]; s_gen = r[b].gen; res = L_OK;
    if (!(ok[0] && ok[1] && r[0].gen == r[1].gen) || r[b].len != sizeof(r[b].blob)) s_dirty = true;   // (format 2: rewritten as 3)   // the other slot is older / damaged: rewritten soon
  } else res = ioerr ? L_IOERR : ((ours[0] || ours[1]) ? L_BAD : L_EMPTY);
  zero(p, 2 * sizeof(Plain)); zero(r, 2 * sizeof(IdRec));
  plat::bigFree(p); plat::bigFree(r);
  return res;
}
bool writeVerify(uint32_t off, const void* b, size_t n) {
  if (!plat::writeAt(off, b, n)) return false;
  uint8_t chk[256]; const uint8_t* s = (const uint8_t*)b;
  for (size_t i = 0; i < n; i += sizeof(chk)) {
    size_t k = n - i < sizeof(chk) ? n - i : sizeof(chk);
    if (!plat::readAt(off + i, chk, k) || memcmp(chk, s + i, k)) return false;
  }
  return true;
}
bool saveId() {
  s_p.ctrHint = s_reserved; s_p.floor = s_floor; s_p.floorU = s_floorU;
  IdRec* r = (IdRec*)plat::bigAlloc(sizeof(IdRec));
  if (!r) return false;
  memset(r, 0, sizeof(*r));
  memcpy(r->magic, IDMAGIC, 8); r->gen = s_gen + 1; r->len = sizeof(r->blob);
  uint8_t ad[12]; memcpy(ad, IDMAGIC, 8); memcpy(ad + 8, &r->gen, 4);
  bool ok = sec::seal(sec::K_MESH, ad, 12, &s_p, sizeof(Plain), r->blob);
  // newest first into the other slot, then the old slot too (no older record stays: old epoch keys are gone)
  const uint32_t a = OFF_ID + ((r->gen & 1) ? 0 : SEC), b = OFF_ID + ((r->gen & 1) ? SEC : 0);
  ok = ok && plat::eraseSector(a) && writeVerify(a, r, sizeof(*r));
  bool both = false;
  if (ok) { s_gen = r->gen; both = plat::eraseSector(b) && writeVerify(b, r, sizeof(*r)); }
  zero(r, sizeof(*r)); plat::bigFree(r);
  s_dirty = !(ok && both);                     // the second copy failed: tried again later (an old record must not stay)
  if (s_dirty) { s_saveBackoff = s_saveBackoff ? (s_saveBackoff >= 3600000 ? 3600000 : s_saveBackoff * 2) : 60000; s_saveRetryMs = plat::ms(); }
  else s_saveBackoff = 0;
  return ok;
}

// ---- counter reservations (sectors 4/5) ----
void ctrMac(const CtrRec& c, uint8_t out[8]) {
  uint8_t m[8 + v2::SID], h[32];
  memcpy(m, &c, 8); memcpy(m + 8, s_sid, v2::SID);
  sec::hmac256(s_kctr, 32, m, sizeof(m), h); memcpy(out, h, 8); zero(h, 32);
}
bool ctrValid(const CtrRec& c) {
  if (c.magic[0] != 'C' || c.magic[1] != '3' || c.fmt != 2) return false;
  uint8_t m[8]; ctrMac(c, m); return sec::ctEqual(m, c.mac, 8);
}
bool ctrErased(const CtrRec& c) { const uint8_t* b = (const uint8_t*)&c; for (int i = 0; i < 16; i++) if (b[i] != 0xFF) return false; return true; }
bool saveId();
// the identity record keeps a hint of the counter: if the counter sectors are ever lost (erased: no key is needed
// for that), the next start goes far past it. Saved again once the counter is 64 Ki past it (2 sector erases).
void hintCheck() { if ((uint64_t)s_reserved > (uint64_t)s_p.ctrHint + 65536u && s_state == S_READY) saveId(); }
// write "reserved up to r" (exclusive); false = could not: no transmit
bool ctrReserve(uint32_t r) {
  if (s_ctrFails >= 8) return false;                               // the flash keeps failing: stop wearing it (tick tries again in 10 min)
  CtrRec c; c.magic[0] = 'C'; c.magic[1] = '3'; c.fmt = 2; c.reserved = r; ctrMac(c, c.mac);
  for (int tries = 0; tries < 3; tries++) {
    if (s_ctrSlot < (int)(SEC / 16)) {
      uint32_t off = OFF_CTR + s_ctrSector * SEC + s_ctrSlot * 16;
      s_ctrSlot++;                                                 // a failed slot is not used again
      if (writeVerify(off, &c, 16)) { s_reserved = r; s_ctrFails = 0; hintCheck(); return true; }
      if (++s_ctrFails == 8) s_ctrFailMs = plat::ms();
      continue;
    }
    // this sector is full: the other one gets the new record first; only once it checks out is this one erased
    // (this sector always holds the newest valid record, so erasing the other one loses nothing)
    const int other = s_ctrSector ^ 1;
    const uint32_t off = OFF_CTR + other * SEC;
    if (!plat::eraseSector(off) || !writeVerify(off, &c, 16)) { if (++s_ctrFails == 8) s_ctrFailMs = plat::ms(); return false; }
    plat::eraseSector(OFF_CTR + s_ctrSector * SEC);
    s_ctrSector = other; s_ctrSlot = 1; s_reserved = r; s_ctrFails = 0;
    hintCheck();
    return true;
  }
  return false;
}
// a new "next counter": never below what is reserved already, never past the end
bool ctrSet(uint64_t next) {
  if (next >= CTR_END) { s_next = CTR_END; if (s_reserved != 0xFFFFFFFFu) ctrReserve(0xFFFFFFFFu); return false; }   // used up, also after a restart
  if (next > s_next) s_next = (uint32_t)next;
  if ((uint64_t)s_next + 32 >= s_reserved) return ctrReserve(s_next + CTR_RES);
  return true;
}
bool ctrBegin(bool hadId) {
  uint32_t best = 0; bool any = false; int bestSec = 0, firstFree[2] = {(int)(SEC / 16), (int)(SEC / 16)};
  for (int s = 0; s < 2; s++) {
    for (int i = 0; i < (int)(SEC / 16); i++) {
      CtrRec c; if (!plat::readAt(OFF_CTR + s * SEC + i * 16, &c, 16)) return false;
      if (ctrErased(c)) { if (firstFree[s] == (int)(SEC / 16)) firstFree[s] = i; continue; }
      if (ctrValid(c) && (!any || c.reserved > best)) { best = c.reserved; any = true; bestSec = s; }
    }
  }
  s_ctrSector = bestSec; s_ctrSlot = firstFree[bestSec]; s_ctrFails = 0;
  uint64_t next;
  if (any) next = best > s_p.ctrHint ? best : s_p.ctrHint;
  else if (hadId) next = (uint64_t)s_p.ctrHint + (1u << 20);      // the counter records are gone (erased): far past the hint
  else next = 1;
  // nothing is sent with it before the start-up check (txProbe uses no counter) moves it past what may have
  // been used: ctrConfirm (spec 8)
  s_next = 0; s_reserved = 0; s_confirmed = false;
  if (next >= CTR_END) { s_next = CTR_END; return true; }          // used up: no transmit (a new identity is needed)
  s_next = (uint32_t)next;
  return ctrReserve(s_next + CTR_RES);
}

// ---- time floor (spec 9) ----
void raiseFloor(uint32_t t) { if (t > s_floor) s_floor = t; }
void applyClock() {
  const uint32_t t = plat::wallTime();
  if (t < v2::EPOCH0) return;
  const uint32_t bt = plat::buildTime();
  if (!s_clockEver) {
    // the first real time this device ever sees: taken if it is plausible for this firmware
    if (t + 86400 < bt || t > bt + 3u * 366u * 86400u) return;
    raiseFloor(t); if (t > s_floorU) s_floorU = t;                 // (the first one is trusted: the uptime floor too)
    s_clockEver = true; s_p.flags |= PF_CLOCK; s_dirty = true; s_clockMs = plat::ms();
    return;
  }
  if (t > s_floor) {                                               // ahead of the floor: only as far as the credit goes
    uint32_t inc = t - s_floor; if (inc > s_credit) inc = s_credit;
    s_floor += inc; s_credit -= inc;
  }
  if (t <= s_floor + 600 && t + 600 >= s_floor) s_clockMs = plat::ms();   // the clock and the floor agree (both ways)
}

// ---- epochs ----
// fresh secret bytes: the pool (filled with true randomness when the identity was made) stirred with the RNG,
// then moved on one-way - what was drawn cannot be got back from a later pool (forward secrecy of the prekeys)
void poolDraw(uint8_t out[32]) {
  uint8_t st[64], h[32];
  memcpy(st, s_p.pool, 32); sec::random(st + 32, 32);
  sec::hmac256(st, 64, "SICH pool out", 13, out);
  sec::hmac256(st, 64, "SICH pool next", 14, h); memcpy(s_p.pool, h, 32);
  zero(st, 64); zero(h, 32);
}
bool s_preGone = false;          // a prekey our last NODE may have named was dropped (2+ epochs on): a NODE is due now
void newPrekey(uint32_t e) {
  int k = !s_p.preOk[0] ? 0 : (!s_p.preOk[1] ? 1 : (s_p.preE[0] <= s_p.preE[1] ? 0 : 1));   // replace an empty / the older one
  poolDraw(s_p.preSk[k]); s_p.preE[k] = e; s_p.preOk[k] = 1;
  v2::xPub(s_p.preSk[k], s_prePub);
  int o = k ^ 1;                                                   // older than the last epoch: gone (forward secrecy)
  if (s_p.preOk[o] && s_p.preE[o] + 1 < e) { zero(s_p.preSk[o], 32); s_p.preE[o] = 0; s_p.preOk[o] = 0; s_preGone = true; }
}
void advanceTo(uint32_t e) {
  if (e <= s_p.epoch) return;
  if (e > s_p.epoch + 30) e = s_p.epoch + 30;
  const uint32_t steps = e - s_p.epoch;
  memcpy(s_p.Eprev, s_p.E, 32);
  if (steps > 1) v2::ratchet(s_p.Eprev, s_p.netId, steps - 1);
  memcpy(s_p.E, s_p.Eprev, 32); v2::ratchet(s_p.E, s_p.netId, 1);
  s_p.eprevOk = 1;
  s_p.epoch = e;
  newPrekey(e);
  s_cacheBase = 0xFFFFFFFF; zero(s_cache, sizeof(s_cache));
  s_p.advU = s_floorU;
  saveId();
}
void fillCache() {
  if (s_cacheBase == s_p.epoch) return;
  uint8_t E[32]; memcpy(E, s_p.E, 32);
  for (int i = 0; i < 31; i++) { memcpy(s_cache[i].E, E, 32); if (i < 30) v2::ratchet(E, s_p.netId, 1); }
  zero(E, 32);
  s_cacheBase = s_p.epoch;
}
// a peer known for 6 h or more (by the floor and by time powered on, or kept from before this start): its NODE counts.
// (tick latches `loaded` once the uptime part is met, so the 49.7-day wrap of millis() does not undo it)
bool aged(const Peer& p) {
  return p.boundAt + VOTE_AGE_S <= s_floor && (p.loaded || plat::ms() - p.boundMs >= VOTE_AGE_S * 1000UL);
}
// known for a day: a newcomer does not push it out of the table (only if it went unheard for 14 days)
bool established(const Peer& p) {
  return p.boundAt + ESTAB_S <= s_floor && (p.loaded || plat::ms() - p.boundMs >= VOTE_AGE_S * 1000UL);
}
// our epoch moves on (spec 9), as far as the strongest of these allows (a device powered on a few hours
// a day catches up instead of falling behind for good):
//  (a) the uptime floor: no clock credit in it, so it is never past the real time - straight there;
//  (c) a certified member known for a day spoke, and ALL certified members known for 6 h+ that spoke are ahead: up
//      to the lowest of them (the lowest statement decides: made-up members cannot push us past an honest one). With
//      two or more known for a day: as far as they say (30 a step); with one (a network of two): 7 epochs at most and
//      once in 20 h (one stolen device cannot run us far ahead). A member named in a REKEY that waits for its wrap
//      has no say. Keys with no certificate never push, they can only hold back in (b);
//  (b) the clock floor: no further than the median of the certified members that spoke (half are at or past it), or,
//      with none, of the uncertified ones (they can only hold back); with nobody at all, one step per 20 h powered on
//      (a GPS spoofer cannot run a lone device ahead).
uint32_t s_oneJumpMs = 0;          // the last (c) step that one member alone made (RAM)
bool rekeyNames(const uint8_t sid[v2::SID]) {      // named (excluded) by the REKEY that waits for our wrap
  if (!s_rkp.on || s_rkp.n <= v2::REKEY_MIN) return false;
  const int k = s_rkp.body[38];
  for (int i = 0; i < k && v2::REKEY_MIN + (i + 1) * v2::SID <= s_rkp.n; i++)
    if (!memcmp(s_rkp.body + v2::REKEY_MIN + i * v2::SID, sid, v2::SID)) return true;
  return false;
}
void epochStep() {
  if (s_state != S_READY) return;
  const uint32_t now = plat::ms();
  uint32_t mem[NCLAIM], prov[NCLAIM]; int n = 0, nEst = 0, np = 0;
  for (const Claim& c : s_claims) {
    if (!c.used || now - c.ms > CLAIM_MS) continue;
    const Peer* p = peerBySid(c.sid, false);
    if (!p || !aged(*p) || rekeyNames(c.sid)) continue;
    if (p->role >= ROLE_MEMBER) { mem[n++] = c.e; if (established(*p)) nEst++; }   // certified (spec 10.2)
    else prov[np++] = c.e;
  }
  auto sortUp = [](uint32_t* v, int k) { for (int i = 1; i < k; i++) for (int j = i; j > 0 && v[j - 1] > v[j]; j--) { uint32_t t = v[j]; v[j] = v[j - 1]; v[j - 1] = t; } };
  sortUp(mem, n); sortUp(prov, np);
  uint32_t to = s_p.epoch;
  const uint32_t eu = v2::epochOf(s_floorU); if (eu > to) to = eu;                                // (a)
  if (n > 0 && nEst >= 2 && mem[0] > to) to = mem[0];                                            // (c)
  else if (n > 0 && nEst == 1 && mem[0] > to && (!s_oneJumpMs || now - s_oneJumpMs >= STEP_S * 1000UL)) {   // (c), one member
    const uint32_t lim = s_p.epoch + 7;
    const uint32_t t1 = mem[0] < lim ? mem[0] : lim;
    if (t1 > to) { to = t1; s_oneJumpMs = now ? now : 1; }
  }
  uint32_t ef = v2::epochOf(s_floor);                                                             // (b)
  if (ef > s_p.epoch) {
    if (n > 0) { if (mem[n / 2] < ef) ef = mem[n / 2]; }
    else if (np > 0) { if (prov[np / 2] < ef) ef = prov[np / 2]; }
    else if (s_floorU < s_p.advU + STEP_S) ef = s_p.epoch; else ef = s_p.epoch + 1;
    if (ef > to) to = ef;
  }
  if (to > s_p.epoch) advanceTo(to);
}
void note(Claim* t, const uint8_t sid[v2::SID], uint32_t e) {
  const uint32_t now = plat::ms();
  int k = -1;
  for (int i = 0; i < NCLAIM; i++) if (t[i].used && !memcmp(t[i].sid, sid, v2::SID)) { k = i; break; }
  if (k < 0) for (int i = 0; i < NCLAIM; i++) if (!t[i].used || now - t[i].ms > CLAIM_MS) { k = i; break; }
  if (k < 0) {                                                     // full: a claim of a peer not known for 6 h goes first,
    for (int i = 0; i < NCLAIM && k < 0; i++) { const Peer* p = peerBySid(t[i].sid, false); if (!p || !aged(*p)) k = i; }
    for (int i = 0; i < NCLAIM && k < 0; i++) { const Peer* p = peerBySid(t[i].sid, false); if (p && p->role < ROLE_MEMBER) k = i; }   // then of an uncertified one
    if (k < 0) { k = 0; for (int i = 1; i < NCLAIM; i++) if (t[i].ms < t[k].ms) k = i; }
  }
  memcpy(t[k].sid, sid, v2::SID); t[k].e = e; t[k].ms = now; t[k].used = true;
}
void makeIdentity() {
  memset(&s_p, 0, sizeof(s_p));
  s_p.ver = 3;
  for (int i = 0; i < 8; i++) {                                    // a node id of 0 / 0xFFFFFFFF is not usable: try again
    plat::trueRandom(s_p.edSeed, 32);
    uint8_t sk[64], pub[32], sid[v2::SID]; v2::edKeys(s_p.edSeed, sk, pub); zero(sk, 64); v2::sidOf(pub, sid);
    if (idOf(sid)) break;
  }
  plat::trueRandom(s_p.xSk, 32);
  plat::trueRandom(s_p.pool, 32);
}
// a name from the air or the keys: no control bytes (they could move the cursor of a terminal / break a screen line),
// no cut UTF-8 letter at the end
void cleanName(char* out, int cap, const char* in) {
  int k = 0;
  for (; in[k] && k < cap - 1; k++) { const uint8_t c = (uint8_t)in[k]; out[k] = (c < 0x20 || c == 0x7F) ? ' ' : (char)c; }
  out[k] = 0;
  int i = k; while (i > 0 && ((uint8_t)out[i - 1] & 0xC0) == 0x80) i--;          // the start of the last letter
  if (i > 0 && ((uint8_t)out[i - 1] & 0x80)) {
    const uint8_t l = (uint8_t)out[i - 1]; const int need = l >= 0xF0 ? 4 : l >= 0xE0 ? 3 : l >= 0xC0 ? 2 : 1;
    if (k - (i - 1) < need) out[i - 1] = 0;
  }
}
// a new / another network: no exclusions, no REKEY to pass on
void exclReset(uint16_t gen) {
  s_p.gen = gen; s_p.rvOld = 0; s_p.nOut = 0; memset(s_p.out, 0, sizeof(s_p.out));
  s_p.rkN = 0; zero(s_p.rk, sizeof(s_p.rk)); zero(s_p.rkE, 32); zero(s_p.oldE, 32); s_p.rkEpoch = s_p.oldEpoch = 0; s_p.rkUntilU = 0;
  zero(&s_rkp, sizeof(s_rkp)); zero(s_wraps, sizeof(s_wraps)); s_wrapN = 0; s_outMe = false;
}
bool isOut(const uint8_t sid[v2::SID]) {
  for (int i = 0; i < s_p.nOut && i < NOUT; i++) if (!memcmp(s_p.out[i], sid, v2::SID)) return true;
  return false;
}
void addOut(const uint8_t sid[v2::SID]) {
  if (isOut(sid)) return;
  if (s_p.nOut >= NOUT) { memmove(s_p.out[0], s_p.out[1], (NOUT - 1) * v2::SID); s_p.nOut = NOUT - 1; }   // the oldest goes
  memcpy(s_p.out[s_p.nOut++], sid, v2::SID);
}
// nothing of the old network stays in RAM: keys of its epochs, epoch claims, certificates heard
void netReset() {
  s_cacheBase = 0xFFFFFFFF; zero(s_cache, sizeof(s_cache));
  memset(s_claims, 0, sizeof(s_claims));
  memset(s_ccache, 0, sizeof(s_ccache));
  s_p.advU = 0;
}
void makeNetwork(const char* name) {
  plat::trueRandom(s_p.netNonce, 16);
  uint8_t pub[32], sk[64]; v2::edKeys(s_p.edSeed, sk, pub); zero(sk, 64);
  v2::netIdOf(pub, s_p.netNonce, s_p.netId);
  plat::trueRandom(s_p.E, 32);
  memset(s_p.Eprev, 0, 32); s_p.eprevOk = 0;
  s_p.epoch = v2::epochOf(s_floor);
  s_p.flags = (s_p.flags & (PF_OPEN | PF_CLOCK)) | PF_FOUNDER; s_p.advU = 0;
  exclReset(0);
  memcpy(s_p.founderEd, pub, 32); s_p.role = ROLE_FOUNDER; memset(s_p.cert, 0, sizeof(s_p.cert));
  memset(s_p.chainEd, 0, 32); memset(s_p.chainCert, 0, sizeof(s_p.chainCert));
  cleanName(s_p.name, sizeof(s_p.name), name);
  zero(s_p.preSk, sizeof(s_p.preSk)); s_p.preOk[0] = s_p.preOk[1] = 0; s_p.preE[0] = s_p.preE[1] = 0; newPrekey(s_p.epoch);
  netReset();
}

// ---- peers (sectors 8..10 / 11..13) ----
bool idFree(uint32_t id, const Peer* except) {
  if (!id || id == s_id) return false;
  for (int i = 0; i < s_peerN; i++) if (&s_peers[i] != except && s_peers[i].id == id) return false;
  return true;
}
void peerFromRec(Peer& p, const PeerRec& r) {
  memset((void*)&p, 0, sizeof(Peer));
  memcpy(p.ed, r.ed, 32); memcpy(p.issuer, r.issuer, v2::SID);
  v2::sidOf(p.ed, p.sid); p.id = r.id;
  p.boundAt = r.boundAt; p.lastSeen = r.lastSeen; p.loaded = true; p.role = r.role;
  p.win.any = true; p.win.top = r.top; memset(p.win.bits, 0xFF, sizeof(p.win.bits));   // everything up to the top: seen
  p.loggedTop = r.top;
  p.ev.any = r.evAny; p.ev.ctr = r.evCtr; p.ev.epoch = r.evEpoch; p.ev.flags = r.evFlags;
  memcpy(p.ev.h, r.evH, 32); memcpy(p.ev.sig, r.evSig, 64);
}
void recFromPeer(PeerRec& r, const Peer& p) {
  memset(&r, 0, sizeof(r));
  memcpy(r.ed, p.ed, 32);
  r.top = p.win.any ? p.win.top : 0; r.boundAt = p.boundAt; r.lastSeen = p.lastSeen; r.id = p.id; r.role = p.role;
  memcpy(r.issuer, p.issuer, v2::SID);
  r.evAny = p.ev.any; r.evCtr = p.ev.ctr; r.evEpoch = p.ev.epoch; r.evFlags = p.ev.flags;
  memcpy(r.evH, p.ev.h, 32); memcpy(r.evSig, p.ev.sig, 64);
}
// a peer leaves the table (pushed out / forgotten): its window top is kept, so its old frames do not come back as
// new if it is taken in again
void entombTop(const uint8_t sid[v2::SID], uint32_t top) {
  for (int i = 0; i < s_tombN; i++) if (!memcmp(s_tomb[i].sid, sid, v2::SID)) { if (top > s_tomb[i].top) s_tomb[i].top = top; return; }
  if (s_tombN == NTOMB) { memmove(s_tomb, s_tomb + 1, sizeof(Tomb) * (NTOMB - 1)); s_tombN--; }   // the oldest goes
  memcpy(s_tomb[s_tombN].sid, sid, v2::SID); s_tomb[s_tombN].top = top; s_tombN++;
}
void entomb(const Peer& p) { if (p.win.any) entombTop(p.sid, p.win.top); }
void untomb(Peer& p) {
  for (int i = 0; i < s_tombN; i++) if (!memcmp(s_tomb[i].sid, p.sid, v2::SID)) {
    p.win.any = true; p.win.top = s_tomb[i].top; memset(p.win.bits, 0xFF, sizeof(p.win.bits));
    memmove(s_tomb + i, s_tomb + i + 1, sizeof(Tomb) * (s_tombN - i - 1)); s_tombN--;
    return;
  }
}
// ---- the window tops log (sectors 14/15): between two saves of the table, a top that moved 16 on is written down,
// so a power cut reopens at most 15 counters per peer for replays (spec 8)
void topMac(const TopRec& t, uint8_t out[4]) {
  uint8_t h[32]; sec::hmac256(s_ktop, 32, &t, v2::SID + 4, h); memcpy(out, h, 4); zero(h, 32);
}
bool savePeers();
void loadTops() {
  s_topsN = TOPS_N;
  for (int i = 0; i < TOPS_N; i++) {
    TopRec t; if (!plat::readAt(OFF_TOPS + i * 16, &t, 16)) return;
    const uint8_t* b = (const uint8_t*)&t; bool erased = true; for (int j = 0; j < 16; j++) if (b[j] != 0xFF) erased = false;
    if (erased) { if (s_topsN == TOPS_N) s_topsN = i; continue; }
    uint8_t m[4]; topMac(t, m);
    if (!sec::ctEqual(m, t.mac, 4)) continue;
    bool found = false;
    for (int k = 0; k < s_peerN; k++) {
      Peer& p = s_peers[k];
      if (memcmp(p.sid, t.sid, v2::SID)) continue;
      found = true;
      if (p.win.any && t.top <= p.win.top) continue;
      p.win.any = true; p.win.top = t.top; memset(p.win.bits, 0xFF, sizeof(p.win.bits)); p.loggedTop = t.top;
    }
    if (!found) entombTop(t.sid, t.top);                           // a peer taken in after the last save: kept as a tomb
  }
}
void logTop(Peer& p) {
  if (!p.win.any || (p.win.top < p.loggedTop + TOP_STEP && p.loggedTop)) return;
  if (s_topsN >= TOPS_N) { savePeers(); if (s_topsN >= TOPS_N) return; }   // full: the table takes every top, the log starts over
  TopRec t; memcpy(t.sid, p.sid, v2::SID); t.top = p.win.top; topMac(t, t.mac);
  if (writeVerify(OFF_TOPS + s_topsN * 16, &t, 16)) p.loggedTop = p.win.top;
  s_topsN++;
}
void loadPeers() {
  s_peerN = 0; s_tombN = 0;
  PeersRec* r = (PeersRec*)plat::bigAlloc(sizeof(PeersRec));
  PeersPlain* p = (PeersPlain*)plat::bigAlloc(sizeof(PeersPlain));
  if (!r || !p) { plat::bigFree(r); plat::bigFree(p); return; }
  uint32_t bestGen = 0; bool any = false;
  for (int i = 0; i < 2; i++) {
    if (!plat::readAt(OFF_PEERS + i * PEER_SECS * SEC, r, sizeof(PeersRec))) continue;
    const bool v5 = r->len == PEERS_V5 + sec::OVERHEAD;
    if (memcmp(r->magic, PRMAGIC, 8) || (r->len != sizeof(r->blob) && !v5) || (any && r->gen <= bestGen)) continue;
    uint8_t ad[12]; memcpy(ad, PRMAGIC, 8); memcpy(ad + 8, &r->gen, 4);
    PeersPlain* q = (PeersPlain*)plat::bigAlloc(sizeof(PeersPlain));
    if (!q) continue;
    memset(q, 0, sizeof(PeersPlain));
    if (sec::open(sec::K_MESH, ad, 12, r->blob, r->len, q) && q->ver == (v5 ? 5u : 6u)) {
      if (v5) {                                                    // format 5: records without the issuer, moved into place
        const uint8_t* b = (const uint8_t*)q;
        PeersPlain* c = (PeersPlain*)plat::bigAlloc(sizeof(PeersPlain));
        if (c) {
          memset(c, 0, sizeof(*c)); c->ver = 6; c->n = q->n;
          for (int k = 0; k < NPEER; k++) memcpy(&c->r[k], b + 8 + k * PEERREC_V5, PEERREC_V5);
          const uint8_t* t = b + 8 + NPEER * PEERREC_V5;
          memcpy(&c->nt, t, 4); memcpy(c->t, t + 4, NTOMB * sizeof(Tomb)); memcpy(c->netId, t + 4 + NTOMB * sizeof(Tomb), 8);
          memcpy(q, c, sizeof(*c)); zero(c, sizeof(*c)); plat::bigFree(c);
          s_peersDirty = true;
        } else q->ver = 0;
      }
      if (q->ver == 6 && q->n <= (uint32_t)NPEER && q->nt <= (uint32_t)NTOMB && !memcmp(q->netId, s_p.netId, 8)) {
        memcpy(p, q, sizeof(PeersPlain)); bestGen = r->gen; any = true;
      }
    }
    zero(q, sizeof(PeersPlain)); plat::bigFree(q);
  }
  if (any) {
    s_peersGen = bestGen;
    s_tombN = (int)p->nt; memcpy(s_tomb, p->t, sizeof(Tomb) * s_tombN);
    for (uint32_t i = 0; i < p->n; i++) {
      if (!v2::edPubOk(p->r[i].ed)) continue;
      Peer& d = s_peers[s_peerN]; peerFromRec(d, p->r[i]);
      if (!idFree(d.id, nullptr)) {                                // a stored id that clashes (cannot normally happen): another one
        d.id = idOf(d.sid); if (!idFree(d.id, nullptr)) d.id = idOf(d.sid + 4);
        if (!idFree(d.id, nullptr)) continue;
      }
      s_peerN++;
    }
  }
  zero(p, sizeof(PeersPlain)); plat::bigFree(p); plat::bigFree(r);
  loadTops();
}
bool savePeers() {
  PeersRec* r = (PeersRec*)plat::bigAlloc(sizeof(PeersRec));
  PeersPlain* p = (PeersPlain*)plat::bigAlloc(sizeof(PeersPlain));
  bool ok = r && p;
  if (ok) {
    memset(p, 0, sizeof(*p)); p->ver = 6; p->n = (uint32_t)s_peerN; memcpy(p->netId, s_p.netId, 8);
    for (int i = 0; i < s_peerN; i++) recFromPeer(p->r[i], s_peers[i]);
    p->nt = (uint32_t)s_tombN; memcpy(p->t, s_tomb, sizeof(Tomb) * s_tombN);
    memset(r, 0xFF, sizeof(*r));
    memcpy(r->magic, PRMAGIC, 8); r->gen = s_peersGen + 1; r->len = sizeof(r->blob);
    uint8_t ad[12]; memcpy(ad, PRMAGIC, 8); memcpy(ad + 8, &r->gen, 4);
    ok = sec::seal(sec::K_MESH, ad, 12, p, sizeof(*p), r->blob);
    const uint32_t off = OFF_PEERS + (r->gen & 1) * PEER_SECS * SEC;   // the other slot keeps the last good one
    for (uint32_t s = 0; ok && s < PEER_SECS; s++) ok = plat::eraseSector(off + s * SEC);
    ok = ok && writeVerify(off, r, sizeof(*r));
    if (ok) s_peersGen = r->gen;
  }
  if (p) { zero(p, sizeof(*p)); plat::bigFree(p); }
  plat::bigFree(r);
  s_peersSavedMs = plat::ms();
  if (ok) {
    s_peersDirty = false; s_peersNew = false; s_peersBackoff = 0;
    for (int i = 0; i < s_peerN; i++) s_peers[i].loggedTop = s_peers[i].win.any ? s_peers[i].win.top : 0;
    if (s_topsN > 0) {                                             // everything is in the table now: the log starts over
      bool e = plat::eraseSector(OFF_TOPS) && (s_topsN <= (int)(SEC / 16) || plat::eraseSector(OFF_TOPS + SEC));
      if (e) s_topsN = 0;
    }
  } else s_peersBackoff = s_peersBackoff ? (s_peersBackoff >= 3600000 ? 3600000 : s_peersBackoff * 2) : 60000;
  return ok;
}
Peer* table(bool open, int*& n) { n = open ? &s_openN : &s_peerN; return open ? s_open : s_peers; }

}  // namespace

// ================================================================ public
bool begin() {
  Lock g;
  s_state = S_OFF;
  if (!sec::ready()) { s_state = S_NOKEY; return false; }         // LOCKED: no device key yet
  if (!s_peers) {
    s_peers = (Peer*)plat::bigAlloc(sizeof(Peer) * NPEER);
    s_open = (Peer*)plat::bigAlloc(sizeof(Peer) * NOPEN);
    if (!s_peers || !s_open) { s_state = S_IOERR; return false; }
  }
  memset((void*)s_peers, 0, sizeof(Peer) * NPEER); memset((void*)s_open, 0, sizeof(Peer) * NOPEN);
  s_peerN = s_openN = 0;
  memset(s_claims, 0, sizeof(s_claims));
  const Load ld = loadId();
  if (ld == L_BAD) { s_state = S_BROKEN; return false; }          // ours but does not open: never overwritten silently
  if (ld == L_IOERR) { s_state = S_IOERR; return false; }
  // the time floor: NVS or the sealed copy, whichever is later; a start counts at least 2 min; never before the build
  uint32_t fl = plat::floorLoad();
  if (ld == L_OK && fl > s_p.floor + 2 * 86400) fl = s_p.floor + 2 * 86400;   // NVS is not sealed: a written-in future floor is cut
  if (ld == L_OK && s_p.floor > fl) fl = s_p.floor;
  s_floor = fl ? fl + 120 : 0;
  if (s_floor < plat::buildTime()) s_floor = plat::buildTime();
  s_floorSaved = s_floor;
  // the uptime floor: the sealed one (no NVS: that one may hold clock credit), at most the floor
  s_floorU = ld == L_OK ? s_p.floorU + 120 : 0;
  if (s_floorU < plat::buildTime()) s_floorU = plat::buildTime();
  if (s_floorU > s_floor) s_floorU = s_floor;
  s_clockEver = ld == L_OK && (s_p.flags & PF_CLOCK);
  s_credit = 6 * 3600;                                             // a start: 6 h of clock credit (more accrues while on)
  applyClock();
  if (ld == L_EMPTY) {
    makeIdentity();
    derivePublic();
    char nm[24]; snprintf(nm, sizeof(nm), "SICH-%04X", (unsigned)(s_id & 0xFFFF));
    makeNetwork(nm);
    if (s_clockEver) s_p.flags |= PF_CLOCK;
    s_gen = 0;
  }
  derivePublic();
  if (!ctrBegin(ld == L_OK)) { s_state = S_IOERR; return false; }
  if ((ld == L_EMPTY || s_dirty) && !saveId() && ld == L_EMPTY) { s_state = S_IOERR; return false; }
  loadPeers();
  s_tickMs = plat::ms();
  s_newHourMs = plat::ms(); s_newN = 0;
  s_state = S_READY;
  return true;
}
bool ready() { return s_state == S_READY; }
State state() { return s_state; }

void tick() {
  Lock g;
  if (s_state != S_READY) return;
  const uint32_t now = plat::ms();
  if (now - s_tickMs >= 60000) {
    const uint32_t mins = (now - s_tickMs) / 60000;
    s_tickMs += mins * 60000;
    s_floor += mins * 60;                                          // powered on: time passes, clock or not
    s_floorU += mins * 60;
    s_credit += mins * 15; if (s_credit > CREDIT_MAX) s_credit = CREDIT_MAX;   // 6 h of clock credit per day powered on
    applyClock();
    if (s_floor - s_floorSaved >= 600) { plat::floorSave(s_floor); s_floorSaved = s_floor; }
    if (s_floorU > s_p.floorU + 2 * 3600) s_dirty = true;          // the sealed floors keep up: a write per 2 h
    // uptime facts are latched, stale entries dropped: nothing comes back when millis() wraps after 49.7 days (L1)
    for (int i = 0; i < s_peerN; i++) if (!s_peers[i].loaded && now - s_peers[i].boundMs >= VOTE_AGE_S * 1000UL) s_peers[i].loaded = true;
    for (Claim& c : s_claims) if (c.used && now - c.ms > CLAIM_MS) c.used = false;
    if (s_clockMs && now - s_clockMs >= HOUR_MS) s_clockMs = 0;
    epochStep();                                                   // (spec 9)
    if ((uint64_t)s_reserved > (uint64_t)s_p.ctrHint + 65536) s_dirty = true;   // keep the hint near the counter
    if (s_ctrFails >= 8 && now - s_ctrFailMs >= 10 * 60000UL) s_ctrFails = 0;     // the flash failed: try again later
  }
  if (s_dirty && now - s_saveRetryMs >= s_saveBackoff) saveId();
  if (now - s_peersSavedMs >= s_peersBackoff &&
      ((s_peersNew && now - s_peersSavedMs >= 10 * 60000) || (s_peersDirty && now - s_peersSavedMs >= 30 * 60000))) savePeers();   // (new ones: the tops log has them meanwhile)
}
void stop() { Lock g; s_state = S_OFF; }
void flush() {
  Lock g;
  if (s_state != S_READY) return;
  plat::floorSave(s_floor); s_floorSaved = s_floor;
  if (s_dirty || s_floorU > s_p.floorU + 600) saveId();           // (the uptime floor is only in the sealed record)
  if (s_peersNew || s_peersDirty) savePeers();
}

uint32_t myId() { return s_id; }
const uint8_t* mySid() { return s_sid; }
const uint8_t* edPub() { return s_edPub; }
const uint8_t* edSk64() { return s_edSk; }
const uint8_t* xPub() { return s_xPub; }
const uint8_t* xSk() { return s_p.xSk; }
const uint8_t* prekeyPub() { return s_prePub; }
bool prekeySk(uint32_t e, uint8_t out[32]) {
  Lock g;
  for (int i = 0; i < 2; i++) if (s_p.preOk[i] && s_p.preE[i] == e) { memcpy(out, s_p.preSk[i], 32); return true; }
  return false;
}
bool prekeyAt(int i, uint32_t& e, uint8_t out[32]) {
  Lock g;
  if (i < 0 || i > 1 || !s_p.preOk[i]) return false;
  e = s_p.preE[i]; memcpy(out, s_p.preSk[i], 32);
  return true;
}
uint32_t idOfSid(const uint8_t sid[v2::SID]) { return idOf(sid); }

const uint8_t* netId() { return s_p.netId; }
const char* netName() { return s_p.name; }
bool founder() { return s_p.flags & PF_FOUNDER; }
uint8_t rv() { return s_p.gen & 15; }
uint16_t gen() { return s_p.gen; }
uint32_t epoch() { return s_p.epoch; }
// the epoch we send in (spec 9): the LOWEST epoch our peers known for 6 h or more said in their signed NODEs in the
// last 3 h (a peer that pushes ahead does not move it; we come up to the network after a sleep), or with no such
// peer and exactly one peer heard at all, that one's (a network of two). Never below ours, never past ours + 30.
// Only NODE statements count (a sender's own NODE says its real epoch), so it does not spread from node to node.
uint32_t txEpoch() {
  Lock g;
  const uint32_t now = plat::ms();
  uint32_t lo = 0xFFFFFFFF, loAny = 0xFFFFFFFF, any = 0; int k = 0, ka = 0, kp = 0;
  for (const Claim& c : s_claims) {
    if (!c.used || now - c.ms > CLAIM_MS) continue;
    k++; any = c.e;
    const Peer* p = peerBySid(c.sid, false);
    if (!p || !aged(*p) || rekeyNames(c.sid)) continue;
    if (p->role >= ROLE_MEMBER) { ka++; if (c.e < lo) lo = c.e; }
    else { kp++; if (c.e < loAny) loAny = c.e; }
  }
  // certified members known 6 h+: the lowest of theirs; else uncertified keys or a lone newcomer: 1 ahead at most
  // (an uncertified key cannot make us send in a far epoch)
  uint32_t e = ka ? lo : (kp ? loAny : (k == 1 ? any : s_p.epoch));
  if (!ka && e > s_p.epoch + 1) e = s_p.epoch + 1;
  if (e < s_p.epoch) e = s_p.epoch;
  return e > s_p.epoch + 30 ? s_p.epoch + 30 : e;
}
bool keys(uint32_t e, v2::EpochKeys& out) {
  Lock g;
  if (s_state != S_READY) return false;
  if (e + 1 == s_p.epoch) {
    if (!s_p.eprevOk) return false;
    v2::epochKeys(s_p.Eprev, s_p.netId, out); return true;
  }
  if (e < s_p.epoch || e > s_p.epoch + 30) return false;
  fillCache();
  v2::epochKeys(s_cache[e - s_p.epoch].E, s_p.netId, out);
  return true;
}
void heardState(uint32_t se, uint32_t frameEpoch, const uint8_t sid[v2::SID]) {
  Lock g;
  if (s_state != S_READY || se > frameEpoch) return;               // an honest node sends in its epoch or a later one
  note(s_claims, sid, se);
  epochStep();
}
// another network: other peers - the old table, its tombs and the tops log go now, not at the next save
void dropPeers() {
  s_peerN = 0; s_tombN = 0; s_peersDirty = true;
  savePeers();
  if (plat::eraseSector(OFF_TOPS) && plat::eraseSector(OFF_TOPS + SEC)) s_topsN = 0;
}
bool createNetwork(const char* name) {
  Lock g;
  if (s_state != S_READY) return false;
  makeNetwork(name);
  const bool ok = saveId();
  dropPeers();
  return ok;
}
namespace {
// prev: E is of epoch e - 1, stepped here once (the offer). No write here (the caller saves)
bool joinNet(const uint8_t nid[8], const char* name, const uint8_t E[32], uint32_t e, uint16_t gen,
             const uint8_t founderEd[32], const uint8_t nonce16[16], bool prev) {
  if (s_state != S_READY || e > 0xFFFFFF00u) return false;         // (an epoch near the end would wrap)
  uint8_t chk[8]; v2::netIdOf(founderEd, nonce16, chk);
  if (memcmp(chk, nid, 8) || !v2::edPubOk(founderEd)) return false;   // the network id names its founder (spec 3)
  memcpy(s_p.netId, nid, 8); memcpy(s_p.netNonce, nonce16, 16); memcpy(s_p.founderEd, founderEd, 32);
  s_p.role = memcmp(founderEd, s_edPub, 32) ? ROLE_NONE : ROLE_FOUNDER;
  memset(s_p.cert, 0, sizeof(s_p.cert)); memset(s_p.chainEd, 0, 32); memset(s_p.chainCert, 0, sizeof(s_p.chainCert));
  cleanName(s_p.name, sizeof(s_p.name), name);
  if (prev) { memcpy(s_p.Eprev, E, 32); s_p.eprevOk = 1; memcpy(s_p.E, E, 32); v2::ratchet(s_p.E, nid, 1); }
  else { memcpy(s_p.E, E, 32); memset(s_p.Eprev, 0, 32); s_p.eprevOk = 0; }
  s_p.epoch = e; exclReset(gen); s_p.flags = s_p.role == ROLE_FOUNDER ? (s_p.flags | PF_FOUNDER) : (s_p.flags & ~PF_FOUNDER);
  zero(s_p.preSk, sizeof(s_p.preSk)); s_p.preOk[0] = s_p.preOk[1] = 0; s_p.preE[0] = s_p.preE[1] = 0; newPrekey(e);
  netReset();
  return true;
}
}  // namespace
bool joinNetwork(const uint8_t nid[8], const char* name, const uint8_t E[32], uint32_t e, uint16_t gen,
                 const uint8_t founderEd[32], const uint8_t nonce16[16]) {
  Lock g;
  if (!joinNet(nid, name, E, e, gen, founderEd, nonce16, false)) return false;
  const bool ok = saveId();
  dropPeers();
  return ok;
}
void secretBytes(uint8_t out[32]) { Lock g; poolDraw(out); s_dirty = true; }   // (the pool moves on: saved soon)
// ---- certificates (spec 10.2) ----
uint8_t myRole() { return s_p.role; }
const uint8_t* founderEd() { return s_p.founderEd; }
namespace {
// body = subject ed 32 | cert 77 [| issuer ed 32 | issuer's admin certificate 77]: the role it proves, 0 = none
uint8_t certCheck(const uint8_t* b, int n) {
  if (n != 32 + v2::CERT_N && n != 32 + v2::CERT_N + 32 + v2::CERT_N) return 0;
  const uint8_t* ed = b; const uint8_t* c = b + 32;
  { uint8_t ss[v2::SID]; v2::sidOf(ed, ss); if (isOut(ss) || isOut(c + 5)) return 0; }   // excluded: subject or issuer (spec 13)
  uint8_t fsid[v2::SID]; v2::sidOf(s_p.founderEd, fsid);
  if (!memcmp(c + 5, fsid, v2::SID)) {                              // issued by the founder: member or admin
    if (n != 32 + v2::CERT_N || !v2::certOk(s_p.founderEd, s_p.netId, ed, c)) return 0;
    return c[0] == v2::ROLE_ADMIN ? ROLE_ADMIN : ROLE_MEMBER;
  }
  if (n != 32 + v2::CERT_N + 32 + v2::CERT_N || c[0] != v2::ROLE_MEMBER) return 0;   // an admin certifies members only
  const uint8_t* aEd = b + 32 + v2::CERT_N; const uint8_t* ac = aEd + 32;
  if (ac[0] != v2::ROLE_ADMIN || !v2::certOk(s_p.founderEd, s_p.netId, aEd, ac)) return 0;
  return v2::certOk(aEd, s_p.netId, ed, c) ? ROLE_MEMBER : 0;
}
}  // namespace
int certBody(uint8_t* out) {
  Lock g;
  if (s_state != S_READY || (s_p.role != ROLE_MEMBER && s_p.role != ROLE_ADMIN)) return 0;
  memcpy(out, s_edPub, 32); memcpy(out + 32, s_p.cert, v2::CERT_N);
  if (s_p.chainCert[0] != v2::ROLE_ADMIN) return 32 + v2::CERT_N;
  memcpy(out + 32 + v2::CERT_N, s_p.chainEd, 32); memcpy(out + 64 + v2::CERT_N, s_p.chainCert, v2::CERT_N);
  return CERT_MAX;
}
namespace {
uint8_t certTake(const uint8_t* b, int n, bool* relay, bool save) {
  if (relay) *relay = false;
  if (s_state != S_READY) return 0;
  const uint8_t role = certCheck(b, n);
  if (!role) return 0;
  const uint32_t now = plat::ms();
  if (!memcmp(b, s_edPub, 32)) {                                    // ours (handed over by an admin, or at the join)
    if (role > s_p.role) {
      s_outMe = false;
      s_p.role = role; memcpy(s_p.cert, b + 32, v2::CERT_N);
      if (n > 32 + v2::CERT_N) { memcpy(s_p.chainEd, b + 32 + v2::CERT_N, 32); memcpy(s_p.chainCert, b + 64 + v2::CERT_N, v2::CERT_N); }
      else { memset(s_p.chainEd, 0, 32); memset(s_p.chainCert, 0, v2::CERT_N); }
      if (save) saveId(); else s_dirty = true;
      if (relay) *relay = true;
    }
    return role;
  }
  uint8_t sid[v2::SID]; v2::sidOf(b, sid);
  if (!memcmp(b, s_p.founderEd, 32)) return 0;                     // (the founder needs none)
  for (int i = 0; i < s_peerN; i++) if (!memcmp(s_peers[i].sid, sid, v2::SID)) {
    Peer& p = s_peers[i];
    bool news = false;
    if (role > p.role) { p.role = role; s_peersDirty = true; news = true; }
    if (role >= p.role && memcmp(p.issuer, b + 32 + 5, v2::SID)) { memcpy(p.issuer, b + 32 + 5, v2::SID); s_peersDirty = true; }
    if (relay && (news || !p.certMs || now - p.certMs >= DAY_MS)) { *relay = true; p.certMs = now ? now : 1; }
    return role;
  }
  // not heard yet: kept aside (a CERT never puts a key with no NODE in the table)
  CCache* c = nullptr;
  for (CCache& x : s_ccache) if (x.used && !memcmp(x.sid, sid, v2::SID)) c = &x;
  if (!c) {
    c = &s_ccache[0];
    for (CCache& x : s_ccache) { if (!x.used) { c = &x; break; } if (x.ms < c->ms) c = &x; }
    memset(c, 0, sizeof(*c)); memcpy(c->sid, sid, v2::SID); c->used = true;
  }
  if (role > c->role) { c->role = role; memcpy(c->issuer, b + 32 + 5, v2::SID); }
  c->ms = now;
  return role;                     // (not passed on: made-up subjects churning the cache would be news again)
}
}  // namespace
uint8_t certIn(const uint8_t* b, int n, bool* relay) { Lock g; return certTake(b, n, relay, true); }
int issue(const uint8_t subjectEd[32], uint8_t role, uint8_t* out) {
  Lock g;
  if (s_state != S_READY || !v2::edPubOk(subjectEd) || !memcmp(subjectEd, s_edPub, 32)) return 0;
  { uint8_t ss[v2::SID]; v2::sidOf(subjectEd, ss); if (isOut(ss)) return 0; }   // excluded (spec 13)
  if (role == ROLE_ADMIN ? s_p.role != ROLE_FOUNDER : (role != ROLE_MEMBER || s_p.role < ROLE_ADMIN)) return 0;
  memcpy(out, subjectEd, 32);
  v2::certMake(s_edSk, s_p.netId, role == ROLE_ADMIN ? v2::ROLE_ADMIN : v2::ROLE_MEMBER, subjectEd, s_p.epoch, out + 32);
  int n = 32 + v2::CERT_N;
  if (s_p.role == ROLE_ADMIN) { memcpy(out + n, s_edPub, 32); memcpy(out + n + 32, s_p.cert, v2::CERT_N); n = CERT_MAX; }
  certIn(out, n);                                                   // ours too: the subject is a member here at once
  return n;
}
// what a member hands a joiner (spec 10): net_id | founder ed | nonce | E | e | gen u16 | flags | name len | name.
// flags bit 0: E is the secret of epoch e - 1 (we still have it), and the joiner steps it once itself: it sends in
// our epoch at once and still reads nodes that did not step yet (one day back)
int netOffer(uint8_t* out) {
  Lock g;
  if (s_state != S_READY) return 0;
  int k = 0;
  const bool prev = s_p.eprevOk && s_p.epoch > 0;
  const uint32_t e = s_p.epoch;
  memcpy(out + k, s_p.netId, 8); k += 8; memcpy(out + k, s_p.founderEd, 32); k += 32; memcpy(out + k, s_p.netNonce, 16); k += 16;
  memcpy(out + k, prev ? s_p.Eprev : s_p.E, 32); k += 32; out[k++] = e; out[k++] = e >> 8; out[k++] = e >> 16; out[k++] = e >> 24;
  out[k++] = (uint8_t)s_p.gen; out[k++] = (uint8_t)(s_p.gen >> 8); out[k++] = prev ? 1 : 0;
  const int nl = (int)strnlen(s_p.name, 23); out[k++] = (uint8_t)nl; memcpy(out + k, s_p.name, nl); k += nl;
  return k;
}
int outList(uint8_t* out, int max) {
  Lock g;
  int k = s_p.nOut < max ? s_p.nOut : max;
  for (int i = 0; i < k; i++) memcpy(out + i * v2::SID, s_p.out[s_p.nOut - k + i], v2::SID);   // the newest
  return k;
}
bool netAccept(const uint8_t* o, int n, const uint8_t* cert, int certN, const uint8_t* outs, int outN) {
  Lock g;
  if (n < 96 || n > NET_OFFER_MAX || o[95] > 23 || n != 96 + o[95] || (o[94] & ~1)) return false;
  char name[24]; memcpy(name, o + 96, o[95]); name[o[95]] = 0;
  const uint32_t e = rd32(o + 88);
  const uint16_t gen = (uint16_t)(o[92] | (o[93] << 8));
  const bool prev = o[94] & 1;
  if (prev && e == 0) return false;
  if (!memcmp(o + 8, s_edPub, 32)) return false;                   // we never founded it (a member faking us founder)
  if (!joinNet(o, name, o + 56, e, gen, o + 8, o + 40, prev)) return false;
  for (int i = 0; outs && i < outN; i++) if (memcmp(outs + i * v2::SID, s_sid, v2::SID)) addOut(outs + i * v2::SID);   // who is out
  if (cert && certN) certTake(cert, certN, nullptr, false);       // our certificate, when the inviter could give one
  const bool ok = saveId();                                        // one write: the network and our role together
  dropPeers();
  return ok;
}
bool setNetName(const char* name) { Lock g; cleanName(s_p.name, sizeof(s_p.name), name); return saveId(); }

// ---- excluding members (spec 13) ----
namespace {
bool rkLive() { return s_p.rkN && s_floorU <= s_p.rkUntilU; }
// the excluded leave the table; certificates of an excluded admin stop counting (ours too)
void applyOuts(const uint8_t* sids, int n) {
  for (int i = 0; i < n; i++) {
    const uint8_t* sd = sids + i * v2::SID;
    if (!memcmp(sd, s_sid, v2::SID)) { s_outMe = true; continue; }
    addOut(sd);
    for (int k = 0; k < s_peerN; k++) if (!memcmp(s_peers[k].sid, sd, v2::SID)) { entomb(s_peers[k]); s_peers[k] = s_peers[--s_peerN]; break; }
  }
  for (int k = 0; k < s_peerN; k++)
    if (s_peers[k].role == ROLE_MEMBER && isOut(s_peers[k].issuer)) { s_peers[k].role = ROLE_NONE; }
  for (CCache& c : s_ccache) if (c.used && (isOut(c.sid) || isOut(c.issuer))) c.used = false;
  if (s_p.role == ROLE_MEMBER && isOut(s_p.cert + 5)) {
    s_p.role = ROLE_NONE; memset(s_p.cert, 0, sizeof(s_p.cert)); memset(s_p.chainEd, 0, 32); memset(s_p.chainCert, 0, sizeof(s_p.chainCert));
  }
  s_peersDirty = true;
}
// to the new secret E' of epoch e (issue gen); our old one (of our epoch) is kept 7 days to hear and help the late
void moveTo(uint16_t gen, uint32_t e, const uint8_t eNew[32], const uint8_t* body, int bn) {
  memcpy(s_p.oldE, s_p.E, 32); s_p.oldEpoch = s_p.epoch;
  memcpy(s_p.rkE, eNew, 32); s_p.rkEpoch = e; memcpy(s_p.rk, body, bn); s_p.rkN = (uint8_t)bn;
  s_p.rkUntilU = s_floorU + RK_KEEP_S;
  uint8_t E[32]; memcpy(E, eNew, 32);
  if (s_p.epoch > e) v2::ratchet(E, s_p.netId, (int)(s_p.epoch - e));                          // we are ahead: on from E'
  else if (s_p.epoch < e) { s_p.epoch = e; newPrekey(e); s_p.advU = s_floorU; }                  // behind: the founder's epoch
  memcpy(s_p.E, E, 32); zero(E, 32);
  zero(s_p.Eprev, 32); s_p.eprevOk = 0;
  s_p.gen = gen;
  s_cacheBase = 0xFFFFFFFF; zero(s_cache, sizeof(s_cache));
}
}  // namespace
bool excluded(const uint8_t sid[v2::SID]) { Lock g; return isOut(sid); }
bool takePreGone() { Lock g; const bool r = s_preGone; s_preGone = false; return r; }
bool outMe() { return s_outMe; }
bool rekeyNow(const uint8_t (*sids)[v2::SID], int n) {
  Lock g;
  if (s_state != S_READY || s_p.role != ROLE_FOUNDER || n < 1 || n > v2::REKEY_MAX_OUT || s_p.gen == 0xFFFF) return false;
  for (int i = 0; i < n; i++) if (!memcmp(sids[i], s_sid, v2::SID)) return false;   // (not ourselves)
  uint8_t fresh[32], eNew[32], body[REKEY_BODY_MAX];
  poolDraw(fresh);
  v2::inject(s_p.E, fresh, eNew); zero(fresh, 32);
  const uint16_t gen = s_p.gen + 1; const uint32_t e = s_p.epoch;
  const int bn = v2::rekeyMake(s_edSk, s_p.netId, gen, e, eNew, sids, n, body);
  if (bn <= 0) { zero(eNew, 32); return false; }
  moveTo(gen, e, eNew, body, bn);
  applyOuts(&sids[0][0], n);
  zero(eNew, 32);
  saveId();                                                        // (a failed write is tried again: s_dirty)
  savePeers();
  return true;                                                     // we moved: the round to the members must go out
}
int rekeyBody(uint8_t* out) { Lock g; if (!rkLive()) return 0; memcpy(out, s_p.rk, s_p.rkN); return s_p.rkN; }
uint32_t rekeyEpoch() { return s_p.oldEpoch; }
bool oldKeys(uint32_t e, v2::EpochKeys& out) {
  Lock g;
  if (s_state != S_READY || !rkLive() || e < s_p.oldEpoch || e > s_p.oldEpoch + 8) return false;
  uint8_t E[32]; memcpy(E, s_p.oldE, 32);
  if (e > s_p.oldEpoch) v2::ratchet(E, s_p.netId, (int)(e - s_p.oldEpoch));
  v2::epochKeys(E, s_p.netId, out); zero(E, 32);
  return true;
}
bool wrapFor(const Peer* p, uint8_t out[v2::WRAP_N]) {
  Lock g;
  if (s_state != S_READY || !p || !rkLive() || p->role < ROLE_MEMBER || isOut(p->sid)) return false;
  if (!p->preOk) return false;                                     // its x and prekey come with its NODE
  uint8_t eph[32]; sec::random(eph, 32);
  const bool ok = v2::wrapSeal(s_p.netId, s_p.gen, s_p.rkEpoch, p->sid, p->x, p->pre, p->preEpoch, eph, s_p.rkE, out);
  zero(eph, 32);
  return ok;
}
namespace {
// one WRAP against the waiting REKEY's commit: true = it was ours and we moved
bool tryWrap(const uint8_t* w) {
  if (!s_rkp.on) return false;
  uint16_t g2 = 0; uint32_t e = 0; uint8_t eNew[32];
  const uint32_t pe = v2::wrapPreEpoch(w);
  bool ok = false;
  for (int i = 0; i < 2 && !ok; i++)                                // sealed to our prekey of that epoch too
    if (s_p.preOk[i] && s_p.preE[i] == pe)
      ok = v2::wrapOpen(s_p.netId, s_p.xSk, s_p.preSk[i], s_sid, w, v2::WRAP_N, s_rkp.commit, g2, e, eNew) &&
           g2 == s_rkp.gen && e == s_rkp.e;
  if (!ok) { zero(eNew, 32); return false; }
  moveTo(g2, e, eNew, s_rkp.body, s_rkp.n);
  applyOuts(s_rkp.body + v2::REKEY_MIN, s_rkp.body[38]);
  zero(eNew, 32); zero(&s_rkp, sizeof(s_rkp)); zero(s_wraps, sizeof(s_wraps)); s_wrapN = 0;
  saveId(); savePeers();
  return true;
}
}  // namespace
int rekeyIn(const uint8_t* b, int n) {
  Lock g;
  if (s_state != S_READY || n > REKEY_BODY_MAX) return 0;
  uint16_t gen = 0; uint32_t e = 0; const uint8_t* commit; const uint8_t* sids; int k = 0;
  if (!v2::rekeyParse(s_p.founderEd, s_p.netId, b, n, gen, e, commit, k, sids) || gen <= s_p.gen) return 0;
  if (s_rkp.on && gen <= s_rkp.gen) return 3;                      // (this one or a newer one waits already: not new)
  for (int i = 0; i < k; i++) if (!memcmp(sids + i * v2::SID, s_sid, v2::SID)) s_outMe = true;   // we are out: no WRAP comes
  s_rkp.on = true; s_rkp.gen = gen; s_rkp.e = e; memcpy(s_rkp.commit, commit, 32); memcpy(s_rkp.body, b, n); s_rkp.n = n;
  for (int i = 0; i < s_wrapN; i++) if (tryWrap(s_wraps[i])) return 2;   // its WRAP came first
  zero(s_wraps, sizeof(s_wraps)); s_wrapN = 0;                     // (none of them was for this REKEY)
  return 1;
}
bool wrapIn(const uint8_t* b, int n) {
  Lock g;
  if (s_state != S_READY || n != v2::WRAP_N || memcmp(b + 6, s_sid, v2::SID)) return false;
  const uint16_t gen = (uint16_t)(b[0] | (b[1] << 8));
  if (gen <= s_p.gen) return false;
  if (s_rkp.on) return tryWrap(b);                                 // tried at once against the founder's commit; never kept
  // no REKEY yet: kept (a few, newest first) and tried when it comes - a made-up one cannot push a real one out for good
  if (s_wrapN == NWRAP) s_wrapN--;
  memmove(s_wraps[1], s_wraps[0], s_wrapN * v2::WRAP_N); memcpy(s_wraps[0], b, v2::WRAP_N); s_wrapN++;
  return false;
}
uint16_t pendingGen() { Lock g; return s_rkp.on ? s_rkp.gen : 0; }

bool openOn() { return s_p.flags & PF_OPEN; }
void setOpen(bool on) { Lock g; if (on) s_p.flags |= PF_OPEN; else s_p.flags &= ~PF_OPEN; saveId(); }
const uint8_t* openNetId() {
  static uint8_t id[8]; static bool done = false;
  if (!done) { uint8_t h[32]; sec::sha256("SICH open net v2", 16, h); memcpy(id, h, 8); done = true; }
  return id;
}
void openKeys(v2::EpochKeys& out) {
  uint8_t E[32]; sec::sha256("SICH open epoch v2", 18, E);
  v2::epochKeys(E, openNetId(), out);
}

bool txBegin(Tx& t) {
  Lock g;
  if (s_state != S_READY) return false;
  if (!s_confirmed) ctrConfirm(0, false);                          // nobody confirmed the counter yet: the far jump first
  if (s_next >= CTR_END) return false;                             // used up: a new identity is needed
  if ((uint64_t)s_next + 32 >= s_reserved && !ctrReserve(s_next + CTR_RES) && s_next >= s_reserved) return false;
  t.epoch = txEpoch();
  if (!keys(t.epoch, t.k)) return false;
  t.ctr = s_next++;
  memcpy(t.netId, s_p.netId, 8); memcpy(t.sid, s_sid, v2::SID);
  return true;
}
bool txProbe(Tx& t) {
  Lock g;
  if (s_state != S_READY) return false;
  t.epoch = txEpoch();
  if (!keys(t.epoch, t.k)) return false;
  t.ctr = rnd32();                                                 // not a counter: the probe's own nonce kind (spec 8)
  memcpy(t.netId, s_p.netId, 8); memcpy(t.sid, s_sid, v2::SID);
  return true;
}
uint32_t ctrPeek() { return s_next; }
bool ctrConfirmed() { return s_confirmed; }
void ctrAtLeast(uint32_t used);
void ctrConfirm(uint32_t maxUsed, bool got) {
  Lock g;
  if (s_state != S_READY) return;
  if (s_confirmed) { if (got) ctrAtLeast(maxUsed); return; }       // something went out first (the far jump): the proof still counts
  // a proof only shortens the margin when it agrees with what we hold (any member can build one from an old frame of
  // ours); a neighbour's proof is only "at least" (it may not have heard everything): a margin either way
  const bool near = got && (uint64_t)maxUsed + CTR_RES >= s_next;
  uint64_t base = s_next; if ((uint64_t)maxUsed + 1 > base) base = (uint64_t)maxUsed + 1;
  ctrSet(base + (near ? 16384 + rnd32() % 16384 : 65536 + rnd32() % 65536));
  s_confirmed = true;
}
void ctrAtLeast(uint32_t used) {
  Lock g;
  if (s_state != S_READY) return;
  if ((uint64_t)used + 1 > s_next) ctrSet((uint64_t)used + 1 + 16384 + rnd32() % 16384);
}
void ctrIsolated() { ctrConfirm(0, false); }
uint32_t timeFloor() { return s_floor; }
uint32_t uptimeFloor() { return s_floorU; }
bool timeFromClock() { return s_clockMs && plat::ms() - s_clockMs < HOUR_MS; }

Peer* peerBySid(const uint8_t sid[v2::SID], bool open) {
  Lock g;
  int* n; Peer* t = table(open, n);
  if (!t) return nullptr;
  for (int i = 0; i < *n; i++) if (!memcmp(t[i].sid, sid, v2::SID)) return &t[i];
  return nullptr;
}
Peer* peerById(uint32_t id, bool open) {
  Lock g;
  int* n; Peer* t = table(open, n);
  if (!t || !id) return nullptr;
  for (int i = 0; i < *n; i++) if (t[i].id == id) return &t[i];
  return nullptr;
}
Peer* bind(const uint8_t sid[v2::SID], const uint8_t ed[32], bool open, uint8_t role) {
  Lock g;
  if (s_state != S_READY || !v2::edPubOk(ed)) return nullptr;
  uint8_t s2[v2::SID]; v2::sidOf(ed, s2);
  if (memcmp(s2, sid, v2::SID)) return nullptr;
  if (!memcmp(sid, s_sid, v2::SID)) { if (memcmp(ed, s_edPub, 32)) ALARM("our sid"); return nullptr; }   // cannot happen unless SHA-256 breaks
  if (!open && isOut(sid)) return nullptr;                         // excluded (spec 13): not taken in again
  if (open) role = ROLE_NONE;
  else if (!memcmp(ed, s_p.founderEd, 32)) role = ROLE_FOUNDER;   // the founder is known by its key
  int* n; Peer* t = table(open, n);
  for (int i = 0; i < *n; i++) if (!memcmp(t[i].sid, sid, v2::SID)) {                   // known (sid = H(ed): the same key)
    if (role > t[i].role) { t[i].role = role; s_peersDirty = true; }
    return &t[i];
  }
  uint32_t certMs = 0; uint8_t issuer[v2::SID] = {0};
  if (!open) for (CCache& c : s_ccache) if (c.used && !memcmp(c.sid, sid, v2::SID)) {   // its CERT came first
    if (c.role > role && role != ROLE_FOUNDER) { role = c.role; memcpy(issuer, c.issuer, v2::SID); }
    c.used = false;
  }
  // new peers without a certificate per hour: a member making keys by the thousand does not churn the table / flash
  const uint32_t now = plat::ms();
  if (!open && role == ROLE_NONE) {
    if (now - s_newHourMs >= HOUR_MS) { s_newHourMs = now; s_newN = 0; }
    if (s_newN >= NEW_PER_HOUR) return nullptr;                    // its frames wait (held); it is taken in later
  }
  // the node id shown on screen: the first 4 sid bytes; if another node already has those (a 32-bit squat or a
  // coincidence), the next 4, then any free one derived from the sid - never taken from the node that had it first,
  // never refused (two squats do not lock a member out)
  auto freeId = [&](uint32_t id) {
    if (!id || id == s_id) return false;
    for (int i = 0; i < *n; i++) if (t[i].id == id) return false;
    if (open) for (int i = 0; i < s_peerN; i++) if (s_peers[i].id == id) return false;   // open ids never shadow members
    return true;
  };
  uint32_t id = idOf(sid);
  if (!freeId(id)) {
    ALARM("id clash");
    id = idOf(sid + 4);
    for (uint32_t i = 1; !freeId(id) && i < 1000; i++) id = idOf(sid) ^ (i * 0x9E3779B9u);
    if (!freeId(id)) return nullptr;
  }
  int k = -1;
  if (open) {
    if (*n < NOPEN) k = (*n)++;
    else { k = 0; for (int i = 1; i < *n; i++) if (t[i].lastSeen < t[k].lastSeen) k = i; }
  } else {
    // our table (spec 8, 10.2): a peer with no certificate gets one of 16 places at most and never pushes out a
    // certified member or one known for a day; a certified member pushes out an uncertified one first. A peer unheard
    // for 14 days goes for anyone.
    int prov = 0; for (int i = 0; i < *n; i++) if (t[i].role == ROLE_NONE) prov++;
    auto pick = [&](bool (*ok)(const Peer&)) { int j = -1; for (int i = 0; i < *n; i++) if (ok(t[i]) && (j < 0 || t[i].lastSeen < t[j].lastSeen)) j = i; return j; };
    // of the uncertified: the least heard since this start, then the oldest - being known for a day gives an
    // uncertified key no hold on its place (made-up keys aged in the table cannot lock newcomers out)
    auto pickProv = [&]() { int j = -1; for (int i = 0; i < *n; i++) if (t[i].role == ROLE_NONE &&
        (j < 0 || t[i].nHeard < t[j].nHeard || (t[i].nHeard == t[j].nHeard && t[i].lastSeen < t[j].lastSeen))) j = i; return j; };
    auto stale = [](const Peer& q) { return q.lastSeen + STALE_S < s_floor; };
    bool fresh = false;
    if (role == ROLE_NONE) {
      if (*n < NPEER && prov < NPROV) { k = (*n)++; fresh = true; }
      else {
        k = pick([](const Peer& q) { return q.role == ROLE_NONE && q.lastSeen + STALE_S < s_floor; });
        if (k < 0) k = pickProv();
        if (k < 0 && *n >= NPEER) k = pick(stale);
      }
    } else {
      if (*n < NPEER) { k = (*n)++; fresh = true; }
      else {
        k = pickProv();
        if (k < 0) k = pick([](const Peer& q) { return !established(q); });
        if (k < 0) k = pick(stale);
      }
    }
    if (k < 0) return nullptr;                                     // no room: its frames wait (held) and are dropped
    if (!fresh) entomb(t[k]);
  }
  Peer* p = &t[k];
  memset((void*)p, 0, sizeof(Peer));
  memcpy(p->sid, sid, v2::SID); p->id = id; memcpy(p->ed, ed, 32); p->role = role; p->certMs = certMs;
  memcpy(p->issuer, issuer, v2::SID);
  p->boundAt = s_floor; p->boundMs = now; p->lastSeen = s_floor; p->lastMs = now;
  if (!open) {
    untomb(*p); s_peersNew = true; if (role == ROLE_NONE) s_newN++;
    // a stranger of the open network with this id gets another one: an open id never shows as a member
    for (int i = 0; i < s_openN; i++) if (s_open[i].id == id) {
      uint32_t alt = id;
      for (uint32_t j = 1; j < 1000; j++) {
        alt = idOf(s_open[i].sid) ^ (j * 0x85EBCA6Bu); if (!alt || alt == s_id) continue;
        bool used = false;
        for (int q = 0; q < s_peerN && !used; q++) used = s_peers[q].id == alt;
        for (int q = 0; q < s_openN && !used; q++) used = s_open[q].id == alt;
        if (!used) break;
      }
      s_open[i].id = alt;
    }
  }
  return p;
}
void refresh(Peer* p, const uint8_t x[32], const uint8_t pre[32], uint32_t preEpoch) {
  Lock g;
  if (!p) return;
  memcpy(p->x, x, 32); memcpy(p->pre, pre, 32); p->preEpoch = preEpoch; p->preOk = true;   // (checked by x25519() when used)
  p->preMs = plat::ms();
}
Heard heard(Peer* p, uint32_t ctr, uint32_t epoch, uint8_t flags, const uint8_t h32[32], const uint8_t* sig) {
  Lock g;
  if (!p || s_state != S_READY) return H_DUP;
  for (int i = 0; i < 4; i++)                                      // the copy detector: one counter, two different frames
    if (ctr && rd32(p->recent[i]) == ctr && memcmp(p->recent[i] + 4, h32, 8)) { ALARM("copy recent"); return H_COPY; }   // (counter 0 is never sent)
  if (p->ev.any && p->ev.ctr == ctr && memcmp(p->ev.h, h32, 32)) { ALARM("copy ev"); return H_COPY; }
  if (!p->win.fresh(ctr, true)) return H_DUP;
  uint8_t* r = p->recent[p->recentPos]; p->recentPos = (p->recentPos + 1) & 3;
  r[0] = ctr; r[1] = ctr >> 8; r[2] = ctr >> 16; r[3] = ctr >> 24; memcpy(r + 4, h32, 8);
  p->win.mark(ctr);
  p->lastMs = plat::ms(); p->lastSeen = s_floor;
  if (p->nHeard < 0xFFFF) p->nHeard++;
  if (sig && (!p->ev.any || ctr > p->ev.ctr)) {
    p->ev.any = true; p->ev.ctr = ctr; p->ev.epoch = epoch; p->ev.flags = flags & 0x3F;
    memcpy(p->ev.h, h32, 32); memcpy(p->ev.sig, sig, v2::SIG);
  }
  if (p >= s_peers && p < s_peers + NPEER) { s_peersDirty = true; logTop(*p); }
  return H_NEW;
}
bool heardWeak(Peer* p, uint32_t ctr) {
  Lock g;
  if (!p) return false;
  if (!p->wwin.any) { p->wwin.any = true; p->wwin.top = p->win.any ? p->win.top : 0; memset(p->wwin.bits, 0xFF, sizeof(p->wwin.bits)); }
  if (!p->wwin.fresh(ctr, false)) return false;
  p->wwin.mark(ctr);
  return true;
}
int  peerCount(bool open) { return open ? s_openN : s_peerN; }
Peer* peerAt(int i, bool open) { int* n; Peer* t = table(open, n); return t && i >= 0 && i < *n ? &t[i] : nullptr; }
void forget(const uint8_t sid[v2::SID]) {
  Lock g;
  for (int i = 0; i < s_peerN; i++) if (!memcmp(s_peers[i].sid, sid, v2::SID)) { entomb(s_peers[i]); s_peers[i] = s_peers[--s_peerN]; s_peersDirty = true; return; }
}
uint32_t alarms() { return s_alarms; }

void testReset() {
  Lock g;
  zero(&s_rkp, sizeof(s_rkp)); s_wrapN = 0; s_outMe = false;
  s_state = S_OFF; zero(&s_p, sizeof(s_p)); s_gen = 0; s_peerN = s_openN = 0; s_cacheBase = 0xFFFFFFFF; s_floor = 0;
  s_next = s_reserved = 0; s_confirmed = false; s_dirty = false; s_saveBackoff = 0; s_alarms = 0; s_clockEver = false; s_clockMs = 0;
  s_peersGen = 0; s_peersDirty = s_peersNew = false; s_floorU = 0; s_tombN = 0; s_newN = 0; s_newHourMs = 0;
  memset(s_claims, 0, sizeof(s_claims));
}

// ================================================================ device platform
#ifndef MID_HOST
namespace plat {
static const esp_partition_t* part() {
  static const esp_partition_t* p = nullptr;
  if (!p) p = esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, nullptr);
  return p;
}
bool readAt(uint32_t off, void* b, size_t n) { return part() && esp_partition_read(part(), off, b, n) == ESP_OK; }
bool writeAt(uint32_t off, const void* b, size_t n) { return part() && esp_partition_write(part(), off, b, n) == ESP_OK; }
bool eraseSector(uint32_t off) { return part() && esp_partition_erase_range(part(), off, 4096) == ESP_OK; }
void trueRandom(void* p, size_t n) {                // the hardware RNG is only pseudo-random until the RF subsystem runs
  // Wi-Fi or Bluetooth running = the RF already feeds the RNG (Heltec: Bluetooth is on, Wi-Fi must stay off next to it)
  const bool rf = WiFi.getMode() != WIFI_OFF || esp_bt_controller_get_status() == ESP_BT_CONTROLLER_STATUS_ENABLED;
  if (!rf) { WiFi.mode(WIFI_STA); delay(100); }
  esp_fill_random(p, n);
  if (!rf) WiFi.mode(WIFI_OFF);
}
uint32_t ms() { return millis(); }
uint32_t wallTime() { return gps::timeValid() ? (uint32_t)time(nullptr) : 0; }
// __DATE__ "Nov 22 2026" -> unix (00:00 UTC): the floor never starts before the firmware existed
uint32_t buildTime() {
  static uint32_t t = 0;
  if (t) return t;
  const char* d = __DATE__; static const char M[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
  int mo = 0; for (int i = 0; i < 12; i++) if (!strncmp(d, M + 3 * i, 3)) mo = i;
  int day = atoi(d + 4), yr = atoi(d + 7);
  static const int CUM[12] = {0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334};
  long days = (yr - 1970) * 365L + (yr - 1969) / 4 + CUM[mo] + day - 1 + ((mo > 1 && yr % 4 == 0) ? 1 : 0);
  t = (uint32_t)(days * 86400L);
  return t;
}
uint32_t floorLoad() { Preferences p; p.begin("mid", true); uint32_t f = p.getUInt("floor", 0); p.end(); return f; }
void floorSave(uint32_t f) { Preferences p; p.begin("mid", false); p.putUInt("floor", f); p.end(); }
void* bigAlloc(size_t n) { return heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
void bigFree(void* p) { heap_caps_free(p); }
static SemaphoreHandle_t s_mtx = nullptr;
static portMUX_TYPE s_mtxMux = portMUX_INITIALIZER_UNLOCKED;
void lock() {
  if (!s_mtx) {                                     // made once, even when two tasks get here first together
    SemaphoreHandle_t m = xSemaphoreCreateRecursiveMutex();
    portENTER_CRITICAL(&s_mtxMux);
    if (!s_mtx) { s_mtx = m; m = nullptr; }
    portEXIT_CRITICAL(&s_mtxMux);
    if (m) vSemaphoreDelete(m);
  }
  xSemaphoreTakeRecursive(s_mtx, portMAX_DELAY);
}
void unlock() { xSemaphoreGiveRecursive(s_mtx); }
}  // namespace plat
#endif

}  // namespace mid

#ifdef MID_HOST
uint8_t* midE() { return mid::s_p.E; }                     // tools/mesh_test: the founder hands its epoch secret over
uint32_t midReserved() { return mid::s_reserved; }
void midSetAdv(uint32_t u) { mid::s_p.advU = u; }         // tools/meshid_test: as if the last step was long ago
#endif
