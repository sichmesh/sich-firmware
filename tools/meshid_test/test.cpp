// host test of src/meshid.cpp (flash, clock, RNG simulated), including attacks:
// power cuts at every flash operation, flash copies put back,
// erased counter sectors, failing writes, a GPS spoofer, one peer pushing the epoch, peers across restarts.
// build: M=<mbedtls host>; g++ -std=gnu++17 -O1 -g -fsanitize=address,undefined -DSEC_HOST -DMID_HOST -I../../src -I$M/include \
//        test.cpp ../../src/meshid.cpp ../../src/sichv2.cpp ../../src/seccore.cpp ../../src/monocypher/monocypher.c \
//        ../../src/monocypher/monocypher-ed25519.c $M/library/libmbedcrypto.a
#include "../../src/meshid.h"
#include "../../src/seccore.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <set>
#include <vector>
extern "C" void esp_fill_random(void* buf, size_t len) { for (size_t i = 0; i < len; i++) ((uint8_t*)buf)[i] = rand(); }
static uint8_t g_flash[16 * 4096];
static uint32_t g_ms = 1000, g_wall = 0, g_floorNvs = 0; static int g_writes = 0, g_erases = 0;
static bool g_failWrite = false;
static int g_cutAt = -1, g_ops = 0; static bool g_dead = false;      // power cut after g_cutAt flash operations
static const uint32_t BUILD = 1767225600u + 300 * 86400;             // "built" on day 300
static bool op() { if (g_dead) return false; if (g_cutAt >= 0 && g_ops++ >= g_cutAt) { g_dead = true; return false; } return true; }
namespace mid { namespace plat {
bool readAt(uint32_t off, void* b, size_t n) { memcpy(b, g_flash + off, n); return true; }
bool writeAt(uint32_t off, const void* b, size_t n) {   // NOR flash: a write can only clear bits; a cut write is torn
  if (g_failWrite) return false;
  if (!op()) { if (g_dead && g_cutAt >= 0) { size_t k = rand() % (n + 1); for (size_t i = 0; i < k; i++) g_flash[off + i] &= ((const uint8_t*)b)[i]; } return false; }
  g_writes++;
  for (size_t i = 0; i < n; i++) g_flash[off + i] &= ((const uint8_t*)b)[i];
  return true;
}
bool eraseSector(uint32_t off) {
  if (!op()) { if (g_dead && g_cutAt >= 0) memset(g_flash + off, 0xFF, rand() % 4096); return false; }   // a half-done erase
  g_erases++; memset(g_flash + off, 0xFF, 4096); return true;
}
void trueRandom(void* p, size_t n) { esp_fill_random(p, n); }
uint32_t ms() { return g_ms; }
uint32_t wallTime() { return g_wall; }
uint32_t buildTime() { return BUILD; }
uint32_t floorLoad() { return g_floorNvs; }
void floorSave(uint32_t f) { g_floorNvs = f; }
void* bigAlloc(size_t n) { return malloc(n); }
void bigFree(void* p) { free(p); }
void lock() {}
void unlock() {}
}}
static int g_n = 0, g_fail = 0;
#define CHECK(c) do { g_n++; if (!(c)) { g_fail++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
void midSetAdv(uint32_t u);
static bool reboot() { mid::testReset(); return mid::begin(); }
static bool next(uint32_t& c) { mid::Tx t; if (!mid::txBegin(t)) return false; c = t.ctr; return true; }

// a peer identity made here: its NODE fields
struct Fake { uint8_t seed[32], sk[64], ed[32], x[32], sid[v2::SID]; };
static Fake fake(int i) { Fake f; memset(f.seed, 0, 32); f.seed[0] = i; f.seed[1] = 0xA5; v2::edKeys(f.seed, f.sk, f.ed); v2::sidOf(f.ed, f.sid); uint8_t xs[32]; memset(xs, i, 32); v2::xPub(xs, f.x); return f; }

// a network founded by f: its id from f's key and a nonce (spec 3)
static bool joinOf(const Fake& f, const char* name, const uint8_t E[32], uint32_t e, uint8_t rv, uint8_t nid[8]) {
  uint8_t nonce[16]; memset(nonce, 0x33, 16); v2::netIdOf(f.ed, nonce, nid);
  return mid::joinNetwork(nid, name, E, e, rv, f.ed, nonce);
}

int main() {
  srand(1);
  memset(g_flash, 0xFF, sizeof(g_flash));
  uint8_t dk[32]; for (int i = 0; i < 32; i++) dk[i] = i * 3 + 1; sec::setKeyForTest(dk);
  g_wall = v2::EPOCH0 + 330 * 86400 + 3600;            // a GPS clock on 2026-11-27
  CHECK(mid::begin() && mid::ready() && mid::state() == mid::S_READY);
  uint32_t id = mid::myId(); uint8_t ed[32]; memcpy(ed, mid::edPub(), 32);
  CHECK(id && mid::epoch() == 330 && mid::founder() && !strncmp(mid::netName(), "SICH-", 5));
  CHECK(mid::idOfSid(mid::mySid()) == id);
  uint8_t net[8]; memcpy(net, mid::netId(), 8);
  CHECK(!mid::ctrConfirmed());
  // identity + network survive a restart
  CHECK(reboot() && mid::myId() == id && !memcmp(mid::edPub(), ed, 32) && !memcmp(mid::netId(), net, 8) && mid::epoch() == 330);

  // ---- counter: strictly growing, never reused across restarts (the sector rolls over too)
  { std::set<uint32_t> used; uint32_t last = 0; bool mono = true;
    for (int r = 0; r < 40; r++) {
      for (int i = 0; i < 300; i++) { uint32_t c; if (!next(c)) { mono = false; break; } if (used.count(c) || c <= last) mono = false; used.insert(c); last = c; }
      reboot();
    }
    CHECK(mono && used.size() == 12000);
    uint32_t c; CHECK(next(c) && c > last); }
  // ---- every start: unconfirmed; nothing but the probe (no counter) before the check; a proof -> past it + 16-32 Ki;
  // nobody -> 64-128 Ki; a frame before the check makes the far jump itself
  { reboot(); const uint32_t base = mid::ctrPeek(); CHECK(!mid::ctrConfirmed());
    { mid::Tx t; CHECK(mid::txProbe(t) && mid::ctrPeek() == base && !mid::ctrConfirmed()); }      // the probe spends no counter
    mid::ctrConfirm(base + 5000, true); CHECK(mid::ctrConfirmed());
    uint32_t c1; CHECK(next(c1) && c1 >= base + 5001 + 16384 && c1 < base + 5001 + 32768);
    mid::ctrAtLeast(10); uint32_t c2; CHECK(next(c2) && c2 == c1 + 1);                   // an old proof changes nothing
    mid::ctrAtLeast(c2 + 100); uint32_t c3; CHECK(next(c3) && c3 > c2 + 100 + 16384);       // a late proof: past it again
    mid::ctrConfirm(c3 + 1000, true); uint32_t c4; CHECK(next(c4) && c4 > c3 + 1000 + 16384);   // a proof after the jump still counts
    mid::ctrConfirm(5, true); uint32_t c4b; CHECK(next(c4b) && c4b == c4 + 1);                  // ... an old one changes nothing
    reboot(); { const uint32_t b1 = mid::ctrPeek(); mid::ctrConfirm(5, true); uint32_t cs; CHECK(next(cs) && cs >= b1 + 65536); }   // a stale proof: the far margin
    reboot(); const uint32_t b2 = mid::ctrPeek(); mid::ctrIsolated(); uint32_t c5; CHECK(next(c5) && c5 >= b2 + 65536 && mid::ctrConfirmed());
    reboot(); const uint32_t b3 = mid::ctrPeek(); uint32_t c6; CHECK(next(c6) && c6 >= b3 + 65536 && mid::ctrConfirmed()); }   // a frame first: the far jump
  // ---- power cut at every flash operation: no counter is ever handed out twice
  { bool ok = true; int cuts = 0;
    for (int cut = 0; cut < 400; cut++) {
      reboot(); g_cutAt = cut; g_ops = 0; g_dead = false;
      std::vector<uint32_t> before; uint32_t c;
      for (int i = 0; i < 700; i++) if (next(c)) before.push_back(c);
      g_cutAt = -1; g_dead = false;
      if (!reboot()) { ok = false; printf("cut %d: no start\n", cut); continue; }
      cuts++;
      uint32_t mx = 0; for (uint32_t v : before) if (v > mx) mx = v;
      for (int i = 0; i < 300; i++) { if (!next(c)) { ok = false; break; } if (c <= mx) { ok = false; printf("cut %d: counter %u again\n", cut, c); break; } }
      if (mid::myId() != id) { ok = false; printf("cut %d: identity lost\n", cut); }
    }
    CHECK(ok && cuts == 400); }
  // ---- failing writes: no counter beyond what is reserved; repeated failures stop wearing the flash
  { reboot(); g_failWrite = true; int e0 = g_erases; uint32_t c; int got = 0;
    for (int i = 0; i < 2000; i++) if (next(c)) got++;
    CHECK(got < 300); CHECK(g_erases - e0 < 4);
    g_failWrite = false; reboot(); uint32_t d; CHECK(next(d) && d > c); }
  // ---- the counter sectors erased (no key needed): never back to 1, far past the hint in the identity record
  { reboot(); uint32_t c; for (int i = 0; i < 100; i++) next(c);
    mid::flush(); for (int i = 0; i < 100; i++) next(c);
    memset(g_flash + 4 * 4096, 0xFF, 2 * 4096);
    CHECK(reboot()); uint32_t d; CHECK(next(d) && d > c && d >= (1u << 20)); }
  // ---- a flash copy put back (sectors 4..7 of an earlier day): after the neighbour's proof it is past what was used
  { reboot(); uint32_t c; next(c);
    std::vector<uint8_t> copy(g_flash + 4 * 4096, g_flash + 8 * 4096);
    uint32_t maxUsed = 0; for (int r = 0; r < 5; r++) { mid::ctrConfirm(0, true); for (int i = 0; i < 500; i++) { next(c); if (c > maxUsed) maxUsed = c; } reboot(); }
    memcpy(g_flash + 4 * 4096, copy.data(), copy.size());
    CHECK(reboot());
    CHECK(mid::ctrPeek() < maxUsed);                                   // locally it cannot know (spec 8: the network tells it)
    mid::ctrConfirm(maxUsed, true); uint32_t e; CHECK(next(e) && e > maxUsed + 16384); }
  // ---- the identity record: a damaged slot -> the other one, and both slots are rewritten
  { reboot(); g_flash[6 * 4096 + 40] ^= 0xFF; CHECK(reboot() && mid::myId() == id);
    mid::tick(); CHECK(!memcmp(g_flash + 6 * 4096, g_flash + 7 * 4096, 2048)); }
  // ---- both slots ours but not opening (damage / tampering): BROKEN, nothing overwritten, no new identity
  { std::vector<uint8_t> keep(g_flash + 6 * 4096, g_flash + 8 * 4096);
    g_flash[6 * 4096 + 40] ^= 0xFF; g_flash[7 * 4096 + 40] ^= 0xFF;
    CHECK(!reboot() && mid::state() == mid::S_BROKEN);
    CHECK(g_flash[6 * 4096] == 'S' && g_flash[7 * 4096] == 'S');
    memcpy(g_flash + 6 * 4096, keep.data(), keep.size()); CHECK(reboot() && mid::myId() == id); }
  // ---- another device key (a copy of the flash on another chip): BROKEN, the copy opens nothing
  { uint8_t dk2[32]; memset(dk2, 9, 32); sec::setKeyForTest(dk2); CHECK(!reboot() && mid::state() == mid::S_BROKEN); sec::setKeyForTest(dk); CHECK(reboot()); }
  // ---- garbage that is not ours in the sectors (data of another firmware): treated as empty
  { std::vector<uint8_t> keep(g_flash, g_flash + sizeof(g_flash));
    memset(g_flash + 4 * 4096, 0x5A, 10 * 4096); CHECK(reboot() && mid::state() == mid::S_READY && mid::myId() != id);
    memcpy(g_flash, keep.data(), keep.size()); CHECK(reboot() && mid::myId() == id); }

  // ---- epoch keys window
  v2::EpochKeys k, k2;
  CHECK(mid::keys(330, k) && mid::keys(331, k) && mid::keys(360, k) && !mid::keys(361, k) && !mid::keys(329, k));   // no Eprev yet
  // (a) the uptime floor moves the epoch straight there (it is never past the real time); (b) the clock
  // alone, with nobody heard, one step per 20 h powered on (kept across a restart)
  CHECK(mid::keys(331, k2));
  g_wall = v2::EPOCH0 + 331 * 86400 + 100; g_ms += 23UL * 3600 * 1000; mid::tick();   // a day goes by, powered on
  const uint32_t e1 = mid::epoch();
  CHECK(e1 >= 331 && e1 == v2::epochOf(mid::uptimeFloor()));
  { v2::EpochKeys kk; CHECK(mid::keys(331, kk) && !memcmp(kk.aead, k2.aead, 32)); }     // the same key as predicted
  g_wall = v2::EPOCH0 + (e1 + 2) * 86400; g_ms += 60000; mid::tick(); CHECK(mid::epoch() == e1);   // the clock: < 20 h since the step
  mid::flush(); CHECK(reboot() && mid::epoch() == e1); g_ms += 60000; mid::tick(); CHECK(mid::epoch() == e1);   // (kept across a restart)
  g_ms += 21UL * 3600 * 1000; mid::tick(); CHECK(mid::epoch() == e1 + 1);
  CHECK(mid::keys(e1, k) && !mid::keys(e1 - 1, k));      // e-1 kept, older gone
  CHECK(reboot() && mid::epoch() == e1 + 1 && !mid::keys(e1 - 1, k) && mid::keys(e1, k));
  // ---- the GPS spoofer: the floor moves ahead only as far as the credit goes (2 days, + 6 h per day on)
  { uint32_t fl = mid::timeFloor(); g_wall = fl + 5u * 366u * 86400u; g_ms += 120000; mid::tick();
    CHECK(mid::timeFloor() <= fl + 6 * 3600 + 600);
    uint32_t f2 = mid::timeFloor(); for (int i = 0; i < 20; i++) { g_ms += 60000; mid::tick(); }
    CHECK(mid::timeFloor() <= f2 + 20 * 60 + 20 * 15 + 60);
    CHECK(reboot() && mid::timeFloor() < fl + 13 * 3600); }
  g_wall = 0;
  // ---- the epoch (spec 9): by certified members only when ALL aged ones that spoke are ahead and one of them
  // is known for a day - up to the lowest of them (made-up keys cannot push us past an honest member); the send epoch
  // is the lowest the aged members say; keys with no certificate move nothing
  { for (int i = 0; i < 60; i++) { g_ms += 21 * 3600UL * 1000; mid::tick(); }                   // the epoch catches up with the floor
    const uint32_t e0 = mid::epoch();
    CHECK(e0 == v2::epochOf(mid::timeFloor()));
    Fake a = fake(1), b = fake(2), c = fake(3);
    mid::Peer* pa = mid::bind(a.sid, a.ed, false, mid::ROLE_MEMBER); mid::Peer* pb = mid::bind(b.sid, b.ed, false, mid::ROLE_MEMBER);   // (certified)
    CHECK(pa && pb && mid::peerCount() >= 2);
    mid::heardState(e0 + 30, e0 + 30, a.sid); mid::heardState(e0 + 30, e0 + 30, b.sid); CHECK(mid::epoch() == e0);   // bound just now
    CHECK(mid::txEpoch() == e0);                                                                     // two fresh claims: not counted
    pa->boundAt -= 7 * 3600; pb->boundAt -= 7 * 3600; pa->loaded = pb->loaded = true;              // aged, not established
    mid::heardState(e0 + 30, e0 + 30, a.sid); mid::heardState(e0 + 1, e0 + 1, b.sid); CHECK(mid::epoch() == e0);   // not known a day
    CHECK(mid::txEpoch() == e0 + 1);                                                                 // but heard: the lowest of theirs
    pa->boundAt -= 20 * 3600; pb->boundAt -= 20 * 3600;                                            // known for a day
    mid::heardState(e0 + 30, e0 + 30, a.sid); mid::heardState(e0 + 1, e0 + 1, b.sid);
    CHECK(mid::epoch() == e0 + 1);                                                                   // the lowest of them decides
    // one honest aged member that is not ahead holds us: made-up members (a, b) cannot push past it
    mid::Peer* pc = mid::bind(c.sid, c.ed, false, mid::ROLE_MEMBER); CHECK(pc); pc->boundAt -= 30 * 3600; pc->loaded = true;
    mid::heardState(e0 + 1, e0 + 1, c.sid); mid::heardState(e0 + 30, e0 + 30, a.sid); mid::heardState(e0 + 30, e0 + 30, b.sid);
    CHECK(mid::epoch() == e0 + 1 && mid::txEpoch() == e0 + 1);                                      // c holds it
    mid::heardState(e0 + 4, e0 + 4, c.sid); CHECK(mid::epoch() == e0 + 4);                          // all ahead: up to the lowest (no 20 h wait)
    const uint32_t eNow = mid::epoch();
    mid::heardState(eNow + 40, eNow + 3, a.sid); CHECK(mid::epoch() == eNow);                       // a NODE saying more than its frame: ignored
    // uncertified keys (aged, a day known): no say in our epoch or the send epoch while members speak
    { Fake u1 = fake(6), u2 = fake(7), u3 = fake(8);
      mid::Peer* q1 = mid::bind(u1.sid, u1.ed, false); mid::Peer* q2 = mid::bind(u2.sid, u2.ed, false); mid::Peer* q3 = mid::bind(u3.sid, u3.ed, false);
      CHECK(q1 && q2 && q3);
      for (mid::Peer* q : {q1, q2, q3}) { q->boundAt -= 30 * 3600; q->loaded = true; }
      mid::heardState(eNow, eNow, c.sid);
      for (const Fake* u : {&u1, &u2, &u3}) mid::heardState(eNow + 20, eNow + 20, u->sid);
      CHECK(mid::epoch() == eNow && mid::txEpoch() == eNow);
      for (const Fake* u : {&u1, &u2, &u3}) mid::forget(u->sid); }
    // the send epoch: the lowest of the aged members (a member pushing ahead does not move it)
    mid::heardState(mid::epoch(), mid::epoch(), b.sid); mid::heardState(mid::epoch(), mid::epoch(), c.sid); mid::heardState(mid::epoch() + 30, mid::epoch() + 30, a.sid);
    CHECK(mid::txEpoch() == mid::epoch());
    // a node that slept: its members are ahead -> it sends in their epoch at once, and steps there too
    { const uint32_t ep = mid::epoch();
      mid::heardState(ep + 5, ep + 5, a.sid); mid::heardState(ep + 5, ep + 5, b.sid); mid::heardState(ep + 5, ep + 5, c.sid);
      CHECK(mid::txEpoch() == ep + 5 && mid::epoch() == ep + 5);
      mid::Tx t; CHECK(mid::txBegin(t) && t.epoch == ep + 5); }
    g_ms += 4 * 3600UL * 1000; mid::tick(); CHECK(mid::txEpoch() == mid::epoch());                 // old claims expire
    // a network of two (one peer heard, not aged): its epoch, at most one ahead
    Fake d2 = fake(5); g_ms += 3700000; CHECK(mid::bind(d2.sid, d2.ed, false));
    mid::heardState(mid::epoch() + 3, mid::epoch() + 3, d2.sid); CHECK(mid::txEpoch() == mid::epoch() + 1);
    g_ms += 4 * 3600UL * 1000; mid::tick();
    // a network of two where we were off for days: its one certified member known a day is ahead -> we catch up
    // to it (one is enough; the old claims of a, b, c expired above)
    { mid::Peer* q = mid::peerBySid(d2.sid); CHECK(q); q->role = mid::ROLE_MEMBER; q->boundAt -= 30 * 3600; q->loaded = true;
      const uint32_t ep = mid::epoch();
      mid::heardState(ep + 3, ep + 3, d2.sid); CHECK(mid::epoch() == ep + 3 && mid::txEpoch() == ep + 3);
      // one member alone: once in 20 h, 7 at most (a stolen device cannot run us far ahead frame by frame)
      mid::heardState(ep + 20, ep + 20, d2.sid); CHECK(mid::epoch() == ep + 3);
      g_ms += 21 * 3600UL * 1000;
      mid::heardState(ep + 20, ep + 20, d2.sid); CHECK(mid::epoch() == ep + 10);
      // known 6 h but not a day: alone it does not push
      const uint32_t e2 = mid::epoch(); q->boundAt += 30 * 3600; q->boundAt -= 7 * 3600; g_ms += 21 * 3600UL * 1000;
      mid::heardState(e2 + 2, e2 + 2, d2.sid); CHECK(mid::epoch() == e2);
      q->role = mid::ROLE_NONE; q->boundAt += 7 * 3600; }
    g_ms += 4 * 3600UL * 1000; mid::tick(); }
  // ---- a GPS clock far ahead does not pull the epoch past what the aged peers say (the uptime floor still runs)
  { Fake a = fake(1), b = fake(2), c = fake(3); const uint32_t e1 = mid::epoch(), fu = mid::uptimeFloor();
    g_ms += 21 * 3600UL * 1000; mid::tick();                                                         // (20 h since the last step)
    g_wall = mid::timeFloor() + 20 * 86400;
    for (int i = 0; i < 30; i++) { g_ms += 60000; mid::heardState(mid::epoch(), mid::epoch(), a.sid); mid::heardState(mid::epoch(), mid::epoch(), b.sid); mid::heardState(mid::epoch(), mid::epoch(), c.sid); mid::tick(); }
    CHECK(mid::timeFloor() > mid::uptimeFloor() + 5 * 3600);                                        // the clock pushed the floor (credit) ...
    CHECK(mid::uptimeFloor() <= fu + 22 * 3600);                                                     // ... not the uptime floor
    CHECK(mid::epoch() == e1);                                                                       // the peers stay: so do we
    g_wall = 0; }
  // ---- peers: binding rules, the copy detector, persistence, the tops log
  { Fake a = fake(1), d = fake(4);
    mid::Peer* pa = mid::peerBySid(a.sid); CHECK(pa);
    CHECK(mid::bind(a.sid, d.ed, false) == nullptr);                                  // a sid that is not H(ed)
    uint8_t small[32] = {1}; uint8_t ss[v2::SID]; v2::sidOf(small, ss); CHECK(!mid::bind(ss, small, false));   // small-order key
    CHECK(!mid::bind(mid::mySid(), ed, false));                                       // our own sid
    uint32_t al = mid::alarms();
    uint8_t h1[32], h2[32], sig[64]; memset(h1, 1, 32); memset(h2, 2, 32); memset(sig, 3, 64);
    CHECK(mid::heard(pa, 5000, 332, v2::F_SIG, h1, sig) == mid::H_NEW);
    CHECK(mid::heard(pa, 5000, 332, v2::F_SIG, h1, sig) == mid::H_DUP);               // a relayed copy
    CHECK(mid::heard(pa, 5000, 332, v2::F_SIG, h2, sig) == mid::H_COPY && mid::alarms() == al + 1);   // another frame, same counter
    CHECK(mid::heard(pa, 3000, 332, v2::F_SIG, h2, sig) == mid::H_DUP);               // below the window
    CHECK(mid::heard(pa, 5001, 332, v2::F_SIG, h2, sig) == mid::H_NEW && pa->ev.ctr == 5001);
    mid::flush();
    CHECK(reboot()); pa = mid::peerBySid(a.sid);
    CHECK(pa && !memcmp(pa->ed, a.ed, 32) && pa->ev.any && pa->ev.ctr == 5001 && pa->id == mid::idOfSid(a.sid) && pa->loaded);
    CHECK(mid::heard(pa, 5001, 332, v2::F_SIG, h2, sig) == mid::H_DUP);               // a replay after the restart: refused
    CHECK(mid::heard(pa, 4990, 332, v2::F_SIG, h1, sig) == mid::H_DUP);
    CHECK(mid::heard(pa, 5002, 332, v2::F_SIG, h1, sig) == mid::H_NEW);
    // a power cut (no flush): the tops log keeps all but the last < 16
    for (uint32_t c = 5003; c < 5100; c++) { uint8_t hh[32]; memset(hh, c & 0xFF, 32); mid::heard(pa, c, 332, v2::F_SIG, hh, sig); }
    mid::testReset(); CHECK(mid::begin()); pa = mid::peerBySid(a.sid);
    { uint8_t hh[32]; memset(hh, 9, 32); CHECK(pa && mid::heard(pa, 5080, 332, v2::F_SIG, hh, sig) == mid::H_DUP); }
    // the open network: its own table, never in flash, never mixed with ours
    mid::Peer* po = mid::bind(d.sid, d.ed, true);
    CHECK(po && !mid::peerBySid(d.sid, false) && mid::peerBySid(d.sid, true) == po);
    CHECK(mid::heard(po, 9, 0, v2::F_SIG, h1, sig) == mid::H_NEW);
    CHECK(reboot() && !mid::peerBySid(d.sid, true));
    // the table (spec 8, 10.2): 64 places, at most 16 for peers with no certificate, 8 of those new per hour; a certified
    // member pushes out an uncertified peer first; established (a day) members stay; one unheard 14 days goes
    { int took = 0; for (int i = 300; i < 340; i++) { Fake f = fake(i); if (mid::bind(f.sid, f.ed, false)) took++; } CHECK(took <= 16); }
    for (int i = 340; i < 380; i++) { g_ms += 451000; Fake f = fake(i); mid::bind(f.sid, f.ed, false); }
    { int prov = 0; for (int i = 0; i < mid::peerCount(); i++) if (mid::peerAt(i)->role == mid::ROLE_NONE) prov++; CHECK(prov <= 16); }
    // uncertified keys known for a day do not lock a newcomer out: the least heard one goes
    { mid::Peer* quiet = nullptr; int prov = 0;
      for (int i = 0; i < mid::peerCount(); i++) { mid::Peer* q = mid::peerAt(i); if (q->role != mid::ROLE_NONE) continue;
        prov++; q->boundAt -= 30 * 3600; q->loaded = true; q->nHeard = 50; quiet = q; }
      CHECK(prov == 16 && quiet); quiet->nHeard = 1; uint8_t qs[v2::SID]; memcpy(qs, quiet->sid, v2::SID);
      g_ms += 3700000; Fake nf = fake(390); CHECK(mid::bind(nf.sid, nf.ed, false) && !mid::peerBySid(qs)); }
    for (int i = 10; i < 80; i++) { Fake f = fake(i); mid::Peer* p = mid::bind(f.sid, f.ed, false, mid::ROLE_MEMBER); if (p) p->lastSeen = mid::timeFloor() + i; }
    CHECK(mid::peerCount() == 64 && mid::peerBySid(a.sid));
    { int prov = 0; for (int i = 0; i < mid::peerCount(); i++) if (mid::peerAt(i)->role == mid::ROLE_NONE) prov++; CHECK(prov == 0); }   // members took their places
    for (int i = 0; i < mid::peerCount(); i++) { mid::Peer* p = mid::peerAt(i); p->boundAt -= 2 * 86400; p->loaded = true; }
    Fake z = fake(200); g_ms += 3700000;
    CHECK(!mid::bind(z.sid, z.ed, false) && !mid::bind(z.sid, z.ed, false, mid::ROLE_MEMBER) && mid::peerBySid(a.sid));   // full of established members
    mid::Peer* old = mid::peerAt(5); old->lastSeen = mid::timeFloor() - 15 * 86400;
    CHECK(mid::bind(z.sid, z.ed, false) && mid::peerBySid(a.sid));                                    // ... but one unheard 14 days goes
    // a node id taken first by another key (a 32-bit squat): the newcomer gets the next 4 bytes, nobody is refused
    { Fake q = fake(201); uint32_t al2 = mid::alarms(); mid::Peer* sq = mid::peerAt(7); sq->id = mid::idOfSid(q.sid);   // (as if ground)
      mid::peerAt(8)->lastSeen = mid::timeFloor() - 15 * 86400;
      mid::Peer* pq = mid::bind(q.sid, q.ed, false);
      CHECK(pq && pq->id == mid::idOfSid(q.sid + 4) && sq->id == mid::idOfSid(q.sid) && mid::alarms() == al2 + 1);
      CHECK(mid::peerById(pq->id) == pq);
      // both of its ids squatted: still taken in, with another free id
      Fake q2 = fake(202); g_ms += 3700000; mid::peerAt(9)->id = mid::idOfSid(q2.sid); mid::peerAt(10)->id = mid::idOfSid(q2.sid + 4);
      mid::peerAt(11)->lastSeen = mid::timeFloor() - 15 * 86400;
      mid::Peer* pq2 = mid::bind(q2.sid, q2.ed, false);
      CHECK(pq2 && pq2->id && pq2->id != mid::idOfSid(q2.sid) && pq2->id != mid::idOfSid(q2.sid + 4) && mid::peerById(pq2->id) == pq2); } }
  // ---- a peer that left the table keeps its window top; one taken in after the last save too (power cut)
  { Fake v = fake(210); g_ms += 3700000;
    uint8_t hh[32], sg[64]; memset(sg, 3, 64);
    mid::Peer* pv = mid::bind(v.sid, v.ed, false); CHECK(pv);
    for (uint32_t c = 10; c <= 19; c++) { memset(hh, c, 32); mid::heard(pv, c, 332, v2::F_SIG, hh, sg); }
    mid::forget(v.sid); CHECK(!mid::peerBySid(v.sid));
    pv = mid::bind(v.sid, v.ed, false); memset(hh, 12, 32);
    CHECK(pv && mid::heard(pv, 12, 332, v2::F_SIG, hh, sg) == mid::H_DUP);                  // its old frame: not new again
    memset(hh, 20, 32); CHECK(mid::heard(pv, 20, 332, v2::F_SIG, hh, sg) == mid::H_NEW);
    Fake w = fake(211); mid::Peer* pw = mid::bind(w.sid, w.ed, false); CHECK(pw);
    for (uint32_t c = 100; c <= 140; c++) { memset(hh, c, 32); mid::heard(pw, c, 332, v2::F_SIG, hh, sg); }
    mid::testReset(); CHECK(mid::begin()); CHECK(!mid::peerBySid(w.sid));                    // a power cut before the save
    g_ms += 3700000; pw = mid::bind(w.sid, w.ed, false); memset(hh, 120, 32);
    CHECK(pw && mid::heard(pw, 120, 332, v2::F_SIG, hh, sg) == mid::H_DUP);                 // the tops log knew it
    // unsigned voice parts: their own window (4096 ahead at most), starting at the signed top
    CHECK(mid::heardWeak(pw, 150) && !mid::heardWeak(pw, 150) && !mid::heardWeak(pw, 100) && !mid::heardWeak(pw, 150 + 5000)); }
  // ---- certificates (spec 10.2): we are the founder here; D an admin, E a member certified by D
  { Fake D = fake(220), E = fake(221), F = fake(222); g_ms += 3700000;
    CHECK(mid::myRole() == mid::ROLE_FOUNDER && !memcmp(mid::founderEd(), mid::edPub(), 32));
    uint8_t bd[mid::CERT_MAX]; int nd = mid::issue(D.ed, mid::ROLE_ADMIN, bd);
    CHECK(nd == 32 + v2::CERT_N && !mid::peerBySid(D.sid));                                   // not heard yet: not in the table
    { mid::Peer* pd = mid::bind(D.sid, D.ed, false); CHECK(pd && pd->role == mid::ROLE_ADMIN); }   // its NODE: the role waited
    uint8_t be[mid::CERT_MAX]; memcpy(be, E.ed, 32);
    v2::certMake(D.sk, mid::netId(), v2::ROLE_MEMBER, E.ed, mid::epoch(), be + 32);
    memcpy(be + 32 + v2::CERT_N, D.ed, 32); memcpy(be + 64 + v2::CERT_N, bd + 32, v2::CERT_N);
    { bool rl = true; CHECK(mid::certIn(be, mid::CERT_MAX, &rl) == mid::ROLE_MEMBER && !rl && !mid::peerBySid(E.sid));   // unheard: kept, not passed on
      CHECK(mid::certIn(be, mid::CERT_MAX, &rl) == mid::ROLE_MEMBER && !rl);                  // the same again: not passed on
      mid::Peer* pe = mid::bind(E.sid, E.ed, false); CHECK(pe && pe->role == mid::ROLE_MEMBER);
      CHECK(mid::certIn(be, mid::CERT_MAX, &rl) == mid::ROLE_MEMBER && rl);                   // heard now: passed on once
      CHECK(mid::certIn(be, mid::CERT_MAX, &rl) == mid::ROLE_MEMBER && !rl);                  // (a day not gone by)
      g_ms += 25 * 3600000UL; CHECK(mid::certIn(be, mid::CERT_MAX, &rl) == mid::ROLE_MEMBER && rl); }   // once a day
    CHECK(mid::certIn(be, 32 + v2::CERT_N) == 0);                                             // without the admin's certificate
    uint8_t bf[mid::CERT_MAX]; int nf = mid::issue(F.ed, mid::ROLE_MEMBER, bf); CHECK(nf == 32 + v2::CERT_N);
    { uint8_t bx[mid::CERT_MAX]; Fake G = fake(223); memcpy(bx, G.ed, 32);                    // a member (F) certifying: refused
      v2::certMake(F.sk, mid::netId(), v2::ROLE_MEMBER, G.ed, mid::epoch(), bx + 32);
      memcpy(bx + 32 + v2::CERT_N, F.ed, 32); memcpy(bx + 64 + v2::CERT_N, bf + 32, v2::CERT_N);
      CHECK(mid::certIn(bx, mid::CERT_MAX) == 0 && !mid::peerBySid(G.sid));
      v2::certMake(D.sk, mid::netId(), v2::ROLE_ADMIN, G.ed, mid::epoch(), bx + 32);             // an admin making an admin: refused
      memcpy(bx + 32 + v2::CERT_N, D.ed, 32); memcpy(bx + 64 + v2::CERT_N, bd + 32, v2::CERT_N);
      CHECK(mid::certIn(bx, mid::CERT_MAX) == 0);
      uint8_t other[8] = {1}; v2::certMake(mid::edSk64(), other, v2::ROLE_MEMBER, G.ed, 1, bx + 32);   // another network's
      CHECK(mid::certIn(bx, 32 + v2::CERT_N) == 0); }
    CHECK(mid::certBody(bd) == 0);                                                            // the founder needs none
    mid::flush(); CHECK(reboot() && mid::peerBySid(E.sid) && mid::peerBySid(E.sid)->role == mid::ROLE_MEMBER); }   // kept
  // ---- prekeys: epoch 0 is a real epoch (the empty marker is separate)
  { uint8_t nid[8], E[32] = {1}; CHECK(joinOf(fake(90), "Zero", E, 0, 0, nid));
    uint8_t p0[32]; CHECK(mid::prekeySk(0, p0));
    Fake a = fake(1), b = fake(2);
    mid::Peer* x1 = mid::bind(a.sid, a.ed, false); mid::Peer* x2 = mid::bind(b.sid, b.ed, false);
    x1->boundAt -= 7 * 3600; x2->boundAt -= 7 * 3600; x1->loaded = x2->loaded = true;
    g_ms += 21 * 3600UL * 1000;
    mid::heardState(1, 1, a.sid); mid::heardState(1, 1, b.sid);
    CHECK(mid::epoch() > 1 && mid::epoch() <= v2::epochOf(mid::uptimeFloor()));                  // a network far behind our uptime: caught up (30 a step)
    uint8_t q[32]; CHECK(mid::prekeySk(mid::epoch(), q)); }
  // ---- join another network: other keys, other peers
  { uint8_t nid[8], E[32]; for (int i = 0; i < 32; i++) E[i] = 0x40 + i;
    CHECK(joinOf(fake(91), "Field", E, 500, 2, nid) && !mid::founder() && mid::epoch() == 500 && mid::rv() == 2 && mid::peerCount() == 0);
    CHECK(mid::myRole() == mid::ROLE_NONE && mid::certBody(nullptr) == 0);
    { Fake F91 = fake(91); uint8_t bc[mid::CERT_MAX]; memcpy(bc, mid::edPub(), 32);         // the founder certifies us
      v2::certMake(F91.sk, nid, v2::ROLE_MEMBER, mid::edPub(), 500, bc + 32);
      CHECK(mid::certIn(bc, 32 + v2::CERT_N) == mid::ROLE_MEMBER && mid::myRole() == mid::ROLE_MEMBER);
      uint8_t ob[mid::CERT_MAX]; CHECK(mid::certBody(ob) == 32 + v2::CERT_N && !memcmp(ob, bc, 32 + v2::CERT_N));
      Fake H = fake(224); CHECK(mid::issue(H.ed, mid::ROLE_MEMBER, ob) == 0);                 // a member certifies no one
      CHECK(reboot() && mid::myRole() == mid::ROLE_MEMBER); }
    { uint8_t n2[8]; CHECK(!joinOf(fake(91), "Bad", E, 0xFFFFFFF0u, 0, n2)); }               // an epoch that would wrap
    { uint8_t nonce[16] = {0}; Fake f = fake(91); CHECK(!mid::joinNetwork(nid, "Bad", E, 500, 2, f.ed, nonce)); }   // the id does not name the founder
    mid::testReset(); CHECK(mid::begin() && mid::peerCount() == 0);                         // the old peers are gone from the flash at once (L7)
    { v2::EpochKeys a, b; mid::keys(500, a); v2::epochKeys(E, nid, b); CHECK(!memcmp(a.aead, b.aead, 32)); }
    CHECK(reboot() && mid::epoch() == 500 && !strcmp(mid::netName(), "Field") && mid::myId() == id); }
  // ---- open network: the same keys on every device
  { v2::EpochKeys a, b; mid::openKeys(a); mid::openKeys(b); CHECK(!memcmp(a.aead, b.aead, 32) && !mid::openOn()); mid::setOpen(true); reboot(); CHECK(mid::openOn()); }
  // ---- the end of the counter: no transmit (never a wrap)
  { CHECK(reboot()); mid::ctrAtLeast(0xFFFFFFF0u); uint32_t c; CHECK(!next(c)); CHECK(reboot()); CHECK(!next(c)); }
  // ---- locked: no device key -> not ready
  sec::clearKeys(); mid::testReset(); CHECK(!mid::begin() && !mid::ready() && mid::state() == mid::S_NOKEY);
  printf("%d checks, %d failed\n", g_n, g_fail);
  return g_fail ? 1 : 0;
}
