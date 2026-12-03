// ============================================================
//  meshid.h  -  who we are on the air (protocol v2, docs/sich-packet-v2.md): identity, network, epochs,
//  the never-repeating counter, the peers we know.  No radio here (lora_mesh does that).
//
//  Stored in the key area of the "spiffs" partition (keystore.h uses sectors 0..3), all sealed / MAC'd with
//  the device key (seccore K_MESH), so a copy of the flash on another chip opens nothing:
//    sectors 4/5    the counter reservations (16-byte records, appended; a write that fails = no transmit)
//    sectors 6/7    the identity + network record A/B
//    sectors 8..10 / 11..13   the peers we learned (A/B): their keys, the highest counter seen, a proof of it
//    sectors 14/15  a log of the peers' window tops between two saves of the table (a power cut loses <= 15 each)
//  The time floor (never goes back) is in NVS and in the identity record; the uptime floor (no clock credit) only in
//  the identity record.
//  Needs the device key: on a LOCKED device (keystore.h) it is not ready (no mesh until the PIN).
//
//  Thread safety: every public function takes one recursive mutex. Code that works on a Peer* across
//  several calls holds mid::Lock for the whole sequence (the radio task and the main loop both use this).
// ============================================================
#pragma once
#include <stdint.h>
#include "sichv2.h"

namespace mid {

enum State : uint8_t { S_OFF = 0, S_READY, S_NOKEY, S_BROKEN, S_IOERR };
bool begin();                   // after ks::begin(): load (or make: identity + an own network)
bool ready();
State state();                  // S_BROKEN: records are there but do not open (damage / tampering): mesh off,
                                // nothing is overwritten; SETTINGS > SECURITY > erase everything starts fresh
void tick();                    // from loop(): time floor, epoch, prekey, saving
void flush();                   // save what is pending now (before a restart / power off)
void stop();                    // a wipe is coming: nothing more is sent or written (S_OFF)

struct Lock { Lock(); ~Lock(); Lock(const Lock&) = delete; Lock& operator=(const Lock&) = delete; };

// ---- identity ----
uint32_t myId();                // the node id shown everywhere: the first 4 sid bytes (never 0 / 0xFFFFFFFF)
const uint8_t* mySid();         // 8 bytes
const uint8_t* edPub();
const uint8_t* edSk64();
const uint8_t* xPub();
const uint8_t* xSk();
const uint8_t* prekeyPub();     // this epoch's (announced in NODE)
void secretBytes(uint8_t out[32]);   // fresh secret bytes (the sealed pool + the RNG): join keys, nonces
bool prekeySk(uint32_t epoch, uint8_t out[32]);   // this epoch's or the last one's (forward secrecy: older ones are gone)
bool prekeyAt(int i, uint32_t& epoch, uint8_t out[32]);   // slot 0 / 1 (the two kept): its epoch and private half
uint32_t idOfSid(const uint8_t sid[v2::SID]);     // 0 = not usable as a node id (0 / 0xFFFFFFFF)

// ---- network ----
const uint8_t* netId();
const char* netName();
bool founder();
uint8_t rv();                   // gen mod 16: in every frame's inner header
uint16_t gen();                 // the issue number of the network secret (REKEY, spec 13)
uint32_t epoch();               // our epoch: keys of older ones than epoch - 1 are deleted
uint32_t txEpoch();             // the epoch we send in: ours, or a later one our peers already use (<= ours + 30)
// the keys of epoch e (our epoch - 1 .. + 30); false = not derivable (older ones are deleted)
bool keys(uint32_t e, v2::EpochKeys& out);
// a known peer's signed NODE (in frame epoch frameEpoch) says its own epoch (spec 9): we send in the epoch our peers
// use (txEpoch: certified members only); our epoch moves to the uptime floor, to the lowest claim when all aged
// certified members that spoke are ahead, or by the clock floor up to their median (one step per 20 h when nobody
// is heard): keys with no certificate never push it
void heardState(uint32_t stateEpoch, uint32_t frameEpoch, const uint8_t sid[v2::SID]);
bool createNetwork(const char* name);
// false = the network id is not H(founderEd | nonce16) (spec 3), or a bad epoch
bool joinNetwork(const uint8_t netId[8], const char* name, const uint8_t E[32], uint32_t e, uint16_t gen,
                 const uint8_t founderEd[32], const uint8_t nonce16[16]);

// ---- roles and certificates (spec 10.2) ----
// The founder certifies admins and members, an admin certifies members. A key with no certificate (provisional) is
// heard and shown, but does not count in the epoch rules and gets at most 16 of the 64 places in the table.
enum Role : uint8_t { ROLE_NONE = 0, ROLE_MEMBER = 1, ROLE_ADMIN = 2, ROLE_FOUNDER = 3 };
constexpr int CERT_MAX = 32 + v2::CERT_N + 32 + v2::CERT_N;   // a CERT body: subject ed | cert [| admin ed | admin cert]
constexpr int NET_OFFER_MAX = 96 + 23;
uint8_t myRole();
const uint8_t* founderEd();
int  certBody(uint8_t* out);    // our CERT body (CERT_MAX room); 0 = none (founder / provisional)
// a CERT body from the air / the join: checked against the founder (and the issuing admin's certificate); the
// subject is taken in (or raised) as a member / admin, or it is ours (kept). -> its role, 0 = refused
// A subject we have not heard is not put in the table (no NODE: no x / prekey); its role waits in a small cache and
// is given when its NODE comes. relay (may be null): pass this CERT on - it was news to us, or a day went by
uint8_t certIn(const uint8_t* body, int n, bool* relay = nullptr);
// we certify subjectEd (founder: member or admin; admin: member): the CERT body to send; 0 = not allowed
int  issue(const uint8_t subjectEd[32], uint8_t role, uint8_t* out);
int  netOffer(uint8_t* out);    // what we hand a joiner (NET_OFFER_MAX room): net id, founder, nonce, epoch secret, epoch, gen, name
// the joiner: take the network (+ its cert, + the newest excluded devices: certificates of those admins count for nothing)
bool netAccept(const uint8_t* offer, int n, const uint8_t* cert, int certN, const uint8_t* outs = nullptr, int outN = 0);
constexpr int JOIN_OUTS = 24;
int  outList(uint8_t* out, int max);   // the newest excluded sids (8 B each), for a joiner
bool setNetName(const char* name);

struct Peer;
// ---- excluding members: a new network secret (spec 13) ----
// The founder excludes devices: a fresh secret, the issue number gen + 1, a REKEY body signed by it; every member
// it knows with a certificate gets the new secret in its own WRAP (sealed to its x key). Members that moved help
// the late ones: a frame in the old secret from a certified, not excluded member gets the REKEY and a WRAP back.
// The old secret is kept 7 days for that only (nothing else is sent or shown in it).
bool excluded(const uint8_t sid[v2::SID]);
bool outMe();                   // a REKEY named us: we were excluded (the network goes on without us)
bool takePreGone();             // our epoch jumped 2+ and dropped the prekey of our last NODE: send a NODE now (once)
bool rekeyNow(const uint8_t (*sids)[v2::SID], int n);   // founder: exclude n (1..12) devices now
int  rekeyBody(uint8_t* out);   // the last REKEY body to pass on (REKEY_BODY_N room); 0 = none / older than 7 days
constexpr int REKEY_BODY_N = v2::REKEY_MIN + v2::SID * v2::REKEY_MAX_OUT + v2::SIG;
uint32_t rekeyEpoch();          // the epoch our old secret was left in (the REKEY / WRAP for the late go in its keys)
bool oldKeys(uint32_t e, v2::EpochKeys& out);   // the old secret's keys of epoch e (its epoch .. + 8; 7 days)
bool wrapFor(const Peer* p, uint8_t out[v2::WRAP_N]);   // a WRAP of the new secret for p (certified, not excluded, x known)
int  rekeyIn(const uint8_t* body, int n);       // a REKEY from the air: 0 = old / not the founder's, 1 = new here (waits
                                                // for our WRAP), 2 = moved, 3 = already waiting (not new)
uint16_t pendingGen();                          // the gen of a REKEY waiting for our WRAP (0 = none)
bool wrapIn(const uint8_t* body, int n);        // a WRAP from the air: true = ours, and we moved to the new secret

// ---- the open network (spec 17): everyone knows its key ----
bool openOn();
void setOpen(bool on);
const uint8_t* openNetId();
void openKeys(v2::EpochKeys& out);

// ---- sending (spec 8): a counter, the epoch and its keys, taken together under the lock ----
struct Tx { uint32_t ctr, epoch; v2::EpochKeys k; uint8_t netId[8], sid[v2::SID]; };
bool txBegin(Tx& t);            // false = do not transmit (not ready / the counter could not be reserved)
bool txProbe(Tx& t);            // the start-up probe (v2::F_PROBE): t.ctr is a random number, no counter is used
uint32_t ctrPeek();
// after every start the counter is not trusted: nothing but the probe goes out until ctrConfirm. The neighbours
// answer the probe with the highest counter they saw from us (CTRA, a proof signed by us, echoing the probe's random
// challenge); we go past it with a margin (16-32 Ki), or nobody answered: 64-128 Ki ahead. txBegin does the far
// jump itself when nothing was confirmed. Honest limit: a flash copy put back can still make us repeat a counter
// when the neighbours missed more than the margin of our frames of that day (spec 8).
bool ctrConfirmed();
void ctrConfirm(uint32_t maxUsed, bool got);   // got = at least one proof checked out; maxUsed = the highest
void ctrAtLeast(uint32_t used);           // a late checked proof that we already used `used`
void ctrIsolated();                       // = ctrConfirm(0, false)

// ---- time ----
uint32_t timeFloor();           // unix, never goes back; 0 = never known
uint32_t uptimeFloor();         // the floor without clock credit: powered-on time only, so never past the real time
                                // (a GPS spoofer cannot move it: the replay test on frame times uses it)
bool timeFromClock();           // a real clock (GPS) set the floor in the last hour

// ---- peers (learned from their signed NODE) ----
struct Evidence { bool any; uint32_t ctr, epoch; uint8_t flags; uint8_t h[32], sig[v2::SIG]; };
struct Peer {
  uint8_t  sid[v2::SID]; uint32_t id;   // id: the first 4 sid bytes, or the next 4 if those were taken first (shown, addressed)
  uint8_t  ed[32], x[32], pre[32]; uint32_t preEpoch; bool preOk;   // x / prekey: from its NODE (not kept in flash)
  uint32_t preMs;                       // uptime when that NODE came (RAM)
  uint32_t boundAt, boundMs;            // the floor / uptime when we first checked its NODE (votes after 6 h, kept after 24 h)
  bool     loaded;                      // from the flash (known before this start)
  uint32_t lastMs, lastSeen;            // last checked frame: uptime / floor
  v2::Window win;                       // replay window of its signed frames (spec 8)
  v2::Window wwin;                      // ... of its unsigned voice parts (RAM; starts at the signed top, 4096 ahead at most)
  uint32_t loggedTop;                   // the top last written to the tops log / the table
  Evidence ev;                          // its highest checked counter, with the proof (CTRA)
  uint32_t ctraMs;                      // when we last sent a CTRA about it
  bool     probeAns;                    // we answered its start-up probe; not again until it sends a checked frame
  uint8_t  role;                        // Role: from its certificate (kept in flash), the founder by its key
  uint8_t  issuer[v2::SID];             // the sid of who certified it (0 = not known yet: its next CERT tells)
  uint16_t nHeard;                      // checked frames since this start (RAM): of the uncertified, the least heard goes first
  uint32_t certMs;                      // when we last passed its CERT on (RAM): once a day unless it told us something new
  uint32_t helpMs;                      // when we last handed it the new network secret (RAM, spec 13)
  uint8_t  recent[4][12]; uint8_t recentPos;   // last checked (ctr 4 | digest 8): the copy detector
};
// open == false: our network's table (kept in flash); true: the open network's (RAM only, small)
Peer* peerBySid(const uint8_t sid[v2::SID], bool open = false);
Peer* peerById(uint32_t id, bool open = false);
// a checked NODE's key: the peer (known or new). nullptr = not acceptable (key, sid != H(ed), our own sid), the
// table is full of certified peers known for a day (newcomers do not push them out), or 16 uncertified new ones came
// this hour already
// (a peer that left the table keeps its window top: taken in again, its old frames are not new)
Peer* bind(const uint8_t sid[v2::SID], const uint8_t ed[32], bool open, uint8_t role = ROLE_NONE);
// its x / prekey from a NODE that checked out and was new (not a replay)
void refresh(Peer* p, const uint8_t x[32], const uint8_t pre[32], uint32_t preEpoch);
// a checked signed frame from p (h32 = v2::sigDigest): copy detector, replay window, proof.
// H_NEW: deliver. H_DUP: seen before / older than the window (a relayed copy or a replay). H_COPY: a second,
// different frame with a counter p already used - two of its signatures: a copy of p's device exists (alarm)
enum Heard : uint8_t { H_NEW, H_DUP, H_COPY };
Heard heard(Peer* p, uint32_t ctr, uint32_t epoch, uint8_t flags, const uint8_t h32[32], const uint8_t* sig);
// an unsigned voice part of p (spec 8): false = seen / outside its own window
bool heardWeak(Peer* p, uint32_t ctr);
int  peerCount(bool open = false);
Peer* peerAt(int i, bool open = false);
void forget(const uint8_t sid[v2::SID]);
uint32_t alarms();              // two frames for one counter (a copy of a device), a node id clash

// ---- host tests ----
void testReset();

}  // namespace mid
