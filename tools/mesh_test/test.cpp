// tools/mesh_test: the REAL src/lora_mesh.cpp (protocol v2) on simulated nodes, one process each.
//   A <-> R <-> B : A and B do not hear each other, R relays. X: an outsider R hears (another network / the open one).
//   The parent is the air: it routes the frames and plays the attacker that only has a radio.
// Checks the normal flow and attacks from the air and from members.
// build: M=<mbedtls host>; g++ -std=gnu++17 -O0 -g -fsanitize=address,undefined -DSIM_HOST=1 -DSICH_S3=1 -DSEC_HOST -DMID_HOST \
//   -Ihost -I../../src -I../../include -I$M/include test.cpp rng.cpp ../../src/meshid.cpp ../../src/sichv2.cpp \
//   ../../src/seccore.cpp ../../src/monocypher/monocypher.c ../../src/monocypher/monocypher-ed25519.c $M/library/libmbedcrypto.a
// run: ASAN_OPTIONS=detect_leaks=0 ./a.out
#define MID_HOST 1
#include "../../src/lora_mesh.cpp"
#include "../../src/seccore.h"
#include <unistd.h>
#include <sys/wait.h>
#include <string>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <cstring>

// ---------------------------------------------------------------- host bits the firmware needs
uint32_t g_simMs = 1000;
void simDelay(uint32_t ms) { g_simMs += ms; }
NvsStore& nvsStore() { static NvsStore s; return s; }
EspClass ESP;
HWSerial Serial;
namespace mcpx { bool present() { return true; } void scanText(char* o, int n) { snprintf(o, n, "-"); } }
namespace gps { bool hasFix() { return false; } double lat() { return 0; } double lon() { return 0; } double altM() { return 0; } bool timeValid() { return false; } }
static uint8_t g_flash[16 * 4096];
static uint32_t g_floorNvs = 0;
namespace mid { namespace plat {
bool readAt(uint32_t off, void* b, size_t n) { memcpy(b, g_flash + off, n); return true; }
bool writeAt(uint32_t off, const void* b, size_t n) { for (size_t i = 0; i < n; i++) g_flash[off + i] &= ((const uint8_t*)b)[i]; return true; }
bool eraseSector(uint32_t off) { memset(g_flash + off, 0xFF, 4096); return true; }
void trueRandom(void* p, size_t n) { FILE* f = fopen("/dev/urandom", "rb"); size_t r = fread(p, 1, n, f); (void)r; fclose(f); }
uint32_t ms() { return g_simMs; }
uint32_t wallTime() { return 0; }
uint32_t buildTime() { return v2::EPOCH0 + 320 * 86400; }
uint32_t floorLoad() { return g_floorNvs; }
void floorSave(uint32_t f) { g_floorNvs = f; }
void* bigAlloc(size_t n) { return malloc(n); }
void bigFree(void* p) { free(p); }
void lock() {} void unlock() {}
}}
uint8_t* midE();
// ---------------------------------------------------------------- the air (child side)
uint8_t g_airRx[256]; int g_airRxN = 0; float g_airRssi = -80, g_airSnr = 7;
static int g_out = -1;
static std::string hexs(const uint8_t* d, int n) { std::string s; char b[3]; for (int i = 0; i < n; i++) { snprintf(b, 3, "%02x", d[i]); s += b; } return s; }
static int unhex(const char* h, uint8_t* o) { int n = 0; while (h[0] && h[1] && h[0] != '\n' && h[0] != ' ') { unsigned v; sscanf(h, "%2x", &v); o[n++] = (uint8_t)v; h += 2; } return n; }
void airSend(const uint8_t* d, size_t n) { std::string l = "TX " + hexs(d, (int)n) + "\n"; if (write(g_out, l.data(), l.size()) < 0) {} }

// what the node's upper layers got
static int g_texts = 0, g_open = 0, g_acks = 0, g_implicit = 0, g_vParts = 0, g_vMan = 0, g_vManBad = 0;
static uint32_t g_lastFrom = 0; static std::string g_lastText;
static bool onText(uint32_t from, uint32_t to, uint32_t, const char* t, int n, float, float, int) {
  if (to == mesh::OPEN_CH) g_open++; else g_texts++;
  g_lastFrom = from; g_lastText.assign(t, n); return true;
}
static uint32_t g_lastId = 0;
static void onAck(uint32_t, uint32_t id, bool ok, bool implicit) { if (implicit) g_implicit++; else if (ok && id == g_lastId) g_acks++; }
static void onRaw(uint32_t, uint32_t, const uint8_t* p, int n, float, float, bool verified) {
  if (n > 0 && p[0] == 'V') g_vParts++;
  if (n > 0 && p[0] == 'M') { if (verified) g_vMan++; else g_vManBad++; }
}
static int whoHour() { int n = 0; for (uint32_t t : s_whoT) if (t && millis() - t < 3600000UL) n++; return n; }   // "who is" asks in the last hour
static void pump(int steps = 12) { for (int i = 0; i < steps; i++) { g_simMs += 300; rxStep(); } }
static bool g_free = !getenv("ONEPCT");
static void start(bool fresh) {
  if (fresh) { mesh::begin(); }
  mid::testReset(); mid::begin(); mesh::identityReady(); s_want = true; s_active = true; s_wasActive = false;
  s_region = g_free ? mesh::REG_FREE : mesh::REG_868M;   // FREE: no 1 % limit (the logic is tested; the budget gates in their own checks)
  memset(s_seen, 0, sizeof(s_seen)); memset(s_rq, 0, sizeof(s_rq));      // RAM of the radio layer is gone too
  for (Pend& p : s_pend) p.used = false;
}
static void child(int in, int out, int nodeIx) {
  g_out = out;
  memset(g_flash, 0xFF, sizeof(g_flash));
  uint8_t dk[32]; for (int i = 0; i < 32; i++) dk[i] = (uint8_t)(i + 50 * nodeIx); sec::setKeyForTest(dk);
  g_simMs = 1000 + nodeIx * 7;
  start(true);
  mesh::setTextHandler(onText); mesh::setAckHandler(onAck); mesh::setRawHandler(onRaw);
  std::vector<uint8_t> snap;
  FILE* f = fdopen(in, "r"); static char line[4096];
  while (fgets(line, sizeof(line), f)) {
    std::string r = "OK";
    if (!strncmp(line, "RX ", 3)) {
      g_airRxN = unhex(line + 3, g_airRx); s_rxFlag = true; rxStep(); g_airRxN = 0;
    } else if (!strncmp(line, "ID", 2)) {
      char b[200]; snprintf(b, sizeof(b), "%u %u %s %s", (unsigned)mesh::nodeId(), (unsigned)mid::epoch(), hexs(mid::mySid(), 8).c_str(), hexs(mid::edPub(), 32).c_str()); r = b;
    } else if (!strncmp(line, "NET", 3)) {
      uint8_t o[mid::NET_OFFER_MAX]; int n = mid::netOffer(o);  // the founder hands its network over (the join does this for real)
      r = hexs(o, n);
    } else if (!strncmp(line, "JOIN ", 5)) {
      uint8_t o[256]; int n = unhex(line + 5, o);
      r = mid::netAccept(o, n, nullptr, 0) ? "OK" : "FAIL";
    } else if (!strncmp(line, "ISSUE ", 6)) {                  // ISSUE <ed hex> <role>: our certificate for that key (hex), or FAIL
      uint8_t ed[32]; unsigned role = 1; char eh[80]; sscanf(line + 6, "%79s %u", eh, &role); unhex(eh, ed);
      uint8_t b[mid::CERT_MAX]; int n = mid::issue(ed, (uint8_t)role, b); r = n ? hexs(b, n) : "FAIL";
    } else if (!strncmp(line, "CERTIN ", 7)) {                 // a certificate body handed over by hand
      uint8_t b[256]; int n = unhex(line + 7, b); r = std::to_string(mid::certIn(b, n));
    } else if (!strncmp(line, "ROLE", 4)) { r = std::to_string(mid::myRole());
    } else if (!strncmp(line, "PROLE ", 6)) { unsigned id; sscanf(line + 6, "%u", &id); r = std::to_string(mesh::nodeRole(id));
    } else if (!strncmp(line, "CERTIFY ", 8)) { unsigned id, role; sscanf(line + 8, "%u %u", &id, &role); r = mesh::certify(id, (uint8_t)role) ? "OK" : "FAIL";
    } else if (!strncmp(line, "JINVITE", 7)) { r = join::invite() ? std::string(join::code()) : "FAIL";   // -> the 8 digits
    } else if (!strncmp(line, "JSTART ", 7)) { char c[16] = ""; sscanf(line + 7, "%15s", c); r = join::start("Joiner", c) ? "OK" : "FAIL";
    } else if (!strncmp(line, "JCANCEL", 7)) { join::cancel(); join::idle();
    } else if (!strncmp(line, "JTRIES", 6)) { r = std::to_string(join::triesLeft());
    } else if (!strncmp(line, "JSTATE", 6)) {
      char b[80]; snprintf(b, sizeof(b), "%d %d %d %s", (int)join::state(), (int)join::grantedRole(), (int)join::why(), join::peerName()); r = b;
    } else if (!strncmp(line, "NID", 3)) { r = hexs(mid::netId(), 8);
    } else if (!strncmp(line, "EXCLUDE ", 8)) { uint8_t ed[1][32]; unhex(line + 8, ed[0]); r = mesh::excludeEds(ed, 1) ? "OK" : "FAIL";
    } else if (!strncmp(line, "GEN", 3)) { r = std::to_string(mid::gen());
    } else if (!strncmp(line, "OUTME", 5)) { r = mid::outMe() ? "1" : "0";
    } else if (!strncmp(line, "EP", 2) && line[2] == 0) { r = std::to_string(mid::epoch());   // our epoch
    } else if (!strncmp(line, "OWNNET", 6)) { r = mid::createNetwork("Own") ? "OK" : "FAIL";
    } else if (!strncmp(line, "NODE", 4)) { r = sendNode(false) ? "OK" : "FAIL";
    } else if (!strncmp(line, "PREAGE ", 7)) {            // PREAGE <id> <epochs back> <hours ago>: the peer's prekey made that old -> preFresh
      unsigned id, back, hrs; sscanf(line + 7, "%u %u %u", &id, &back, &hrs);
      mid::Peer* q = mid::peerById(id);
      if (!q) r = "NOPEER";
      else { q->preEpoch = mid::epoch() - back; q->preMs = g_simMs - hrs * 3600000u; r = preFresh(q) ? "1" : "0"; }
    } else if (!strncmp(line, "TEXT ", 5)) {
      unsigned to, id; char t[400]; sscanf(line + 5, "%u %u %399[^\n]", &to, &id, t);
      g_lastId = id;
      r = mesh::sendText(to, t, strlen(t), true, id) ? "OK" : "FAIL";
    } else if (!strncmp(line, "VOICE ", 6)) {               // a voice part / manifest of n bytes (payload starts with the tag)
      unsigned to, n; char tag; sscanf(line + 6, "%u %u %c", &to, &n, &tag);
      uint8_t pl[256]; memset(pl, 0x33, sizeof(pl)); pl[0] = tag; pl[1] = 1; pl[2] = 0; pl[3] = 1;
      r = mesh::sendSich(to, pl, n) ? "OK" : "FAIL";
    } else if (!strncmp(line, "PUMP", 4)) { int n = 12; sscanf(line + 4, "%d", &n); pump(n);
    } else if (!strncmp(line, "WAIT ", 5)) { unsigned s; sscanf(line + 5, "%u", &s); for (unsigned i = 0; i < s; i++) { g_simMs += 1000; rxStep(); } mid::tick();
    } else if (!strncmp(line, "CLAIM ", 6)) {                // a peer's frame in a later epoch (what the radio layer reports)
      unsigned e; char sh[20]; sscanf(line + 6, "%u %19s", &e, sh); uint8_t sid[8]; unhex(sh, sid); mid::heardState(e, e, sid);
      char b[40]; snprintf(b, sizeof(b), "%u %u", (unsigned)mid::epoch(), (unsigned)mid::txEpoch()); r = b;
    } else if (!strncmp(line, "FORGET ", 7)) { char sh[20]; sscanf(line + 7, "%19s", sh); uint8_t sid[8]; unhex(sh, sid); mid::forget(sid);
    } else if (!strncmp(line, "REBOOT", 6)) { mid::flush(); start(false);
    } else if (!strncmp(line, "CUT", 3)) { start(false);       // power cut: nothing flushed
    } else if (!strncmp(line, "SNAP", 4)) { mid::flush(); snap.assign(g_flash + 4 * 4096, g_flash + 8 * 4096);
    } else if (!strncmp(line, "RESTORE", 7)) { memcpy(g_flash + 4 * 4096, snap.data(), snap.size()); start(false);   // the old copy put back
    } else if (!strncmp(line, "CTR", 3)) { char b[40]; snprintf(b, sizeof(b), "%u %d", (unsigned)mid::ctrPeek(), (int)mid::ctrConfirmed()); r = b;
    } else if (!strncmp(line, "OPEN", 4)) { mid::setOpen(true);
    } else if (!strncmp(line, "STAT", 4)) {
      char b[400]; snprintf(b, sizeof(b), "texts=%d open=%d acks=%d implicit=%d vparts=%d vman=%d vmanbad=%d last=%u attacks=%u alarms=%u peers=%d opeers=%d epoch=%u txe=%u air=%u who=%d airu=%u feed=%d feedfrom=%u pend=%d text=%s",
                            g_texts, g_open, g_acks, g_implicit, g_vParts, g_vMan, g_vManBad, (unsigned)g_lastFrom, (unsigned)mesh::attacks(), (unsigned)mesh::alarms(),
                            mid::peerCount(), mid::peerCount(true), (unsigned)mid::epoch(), (unsigned)mid::txEpoch(), (unsigned)mesh::airUsedMs(), whoHour(), (unsigned)airUsedUnv(), mesh::count(), (unsigned)(mesh::count() ? s_ring[(s_start + s_count - 1) % RING].from : 0), [](){int c=0; for (Pend& x : s_pend) if (x.used) c++; return c;}(), g_lastText.c_str());
      r = b;
    } else if (!strncmp(line, "FORGE ", 6)) {               // a member signs a frame with ITS key but puts another node's sid
      char sh[20]; unsigned type; sscanf(line + 6, "%19s %u", sh, &type);
      uint8_t sid[8]; unhex(sh, sid);
      mid::Tx t; mid::txBegin(t);
      v2::Inner in; in.type = (uint8_t)type;
      uint8_t body[64]; memset(body, 0x41, sizeof(body)); body[0] = type == v2::T_VOICE ? 'M' : 'f';
      uint8_t fr[256]; int n = v2::build(t.k, t.netId, t.epoch, sid, t.ctr + 7, 3, v2::F_SIG, in, body, 30, mid::edSk64(), fr);
      airSend(fr, n);
    } else if (!strncmp(line, "STRANGER", 8)) {             // a stranger on the open network: its NODE, then a text (open keys)
      v2::EpochKeys ok; mid::openKeys(ok); mid::Tx t; mid::txBegin(t);
      uint8_t nb[160]; int k = 0; nb[k++] = 0; memset(nb + k, 0, 4); k += 4;
      memcpy(nb + k, mid::edPub(), 32); k += 32; memcpy(nb + k, mid::xPub(), 32); k += 32; memcpy(nb + k, mid::prekeyPub(), 32); k += 32;
      memcpy(nb + k, "XXXX", 4); k += 4; memcpy(nb + k, "Stranger", 8); k += 8;
      v2::Inner in; in.type = v2::T_NODE;
      uint8_t fr[256]; int n = v2::build(ok, mid::openNetId(), 0, mid::mySid(), t.ctr, 3, v2::F_SIG, in, nb, k, mid::edSk64(), fr); airSend(fr, n);
      in.type = v2::T_TEXT;
      n = v2::build(ok, mid::openNetId(), 0, mid::mySid(), t.ctr + 1, 3, v2::F_SIG, in, (const uint8_t*)"open hello", 10, mid::edSk64(), fr); airSend(fr, n);
    } else if (!strncmp(line, "JUNK ", 5)) {               // an insider: n signed-looking frames from made-up senders (garbage signature)
      unsigned n, same; sscanf(line + 5, "%u %u", &n, &same);
      uint8_t sid[8]; mid::plat::trueRandom(sid, 8);
      for (unsigned i = 0; i < n; i++) {
        if (!same) mid::plat::trueRandom(sid, 8);
        mid::Tx t; mid::txBegin(t); v2::Inner in; in.type = v2::T_TEXT;
        uint8_t body[100]; memset(body, 'j', sizeof(body)); uint8_t fake64[64]; memset(fake64, 0x77, 64);
        uint8_t fr[256]; int nn = v2::build(t.k, t.netId, t.epoch, sid, 1000 + i, 3, v2::F_SIG, in, body, sizeof(body), fake64, fr);
        // (build signs with the given "key": the signature is garbage for that sid)
        airSend(fr, nn);
      }
    } else if (!strncmp(line, "UJUNK ", 6)) {              // an insider: n UNSIGNED voice parts from made-up senders
      unsigned n; sscanf(line + 6, "%u", &n);
      for (unsigned i = 0; i < n; i++) {
        uint8_t sid[8]; mid::plat::trueRandom(sid, 8);
        mid::Tx t; mid::txBegin(t); v2::Inner in; in.type = v2::T_VOICE;
        uint8_t body[200]; memset(body, 0x55, sizeof(body)); body[0] = 'V'; body[1] = 9; body[2] = 0; body[3] = 1; body[4] = 0; body[5] = 1;
        uint8_t fr[256]; int nn = v2::build(t.k, t.netId, t.epoch, sid, 5000 + i, 3, 0, in, body, sizeof(body), nullptr, fr);
        airSend(fr, nn);
      }
    } else if (!strncmp(line, "DJUNK ", 6)) {              // an insider: n signed-looking frames DIRECT to sid, one per made-up sender
      unsigned n; char sh[20]; sscanf(line + 6, "%u %19s", &n, sh); uint8_t to[8]; unhex(sh, to);
      for (unsigned i = 0; i < n; i++) {
        uint8_t sid[8]; mid::plat::trueRandom(sid, 8);
        mid::Tx t; mid::txBegin(t); v2::Inner in; in.type = v2::T_TEXT; in.dest = destHint(to);
        uint8_t body[60]; memset(body, 'd', sizeof(body)); memcpy(body, to, 8); uint8_t fake64[64]; memset(fake64, 0x77, 64);
        uint8_t fr[256]; int nn = v2::build(t.k, t.netId, t.epoch, sid, 7000 + i, 3, v2::F_SIG, in, body, sizeof(body), fake64, fr);
        airSend(fr, nn);
      }
    } else if (!strncmp(line, "TWIN ", 5)) {                // two different signed frames with one counter (a copy of this device)
      unsigned c; sscanf(line + 5, "%u", &c);
      mid::Tx t; mid::txBegin(t);
      v2::Inner in; in.type = v2::T_TEXT;
      for (int k = 0; k < 2; k++) {
        const char* m = k ? "twin two" : "twin one";
        uint8_t fr[256]; int n = v2::build(t.k, t.netId, t.epoch, t.sid, c, 3, v2::F_SIG, in, (const uint8_t*)m, 8, mid::edSk64(), fr);
        airSend(fr, n);
      }
    }
    r += "\n"; if (write(out, r.data(), r.size()) < 0) {}
  }
  exit(0);
}
// ---------------------------------------------------------------- parent: the air between the nodes
struct Node { int to, from; FILE* rd; };
static Node N[4];
static bool HEAR[4][4] = {{0, 1, 0, 0}, {1, 0, 1, 0}, {0, 1, 0, 0}, {0, 1, 0, 0}};   // 0 A, 1 R, 2 B, 3 X (only R hears X)
static int g_n = 0, g_fail = 0;
#define CHECK(c) do { g_n++; if (!(c)) { g_fail++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static std::vector<std::string> g_txLog, g_txBy[4];
static std::string cmd(int i, const std::string& c);
static std::vector<std::pair<int, std::string>> g_q;             // frames on the air, delivered in order (no deep nesting)
static bool g_busy = false;
static void deliver(int from, const std::string& hex) {
  g_txLog.push_back(hex); g_txBy[from].push_back(hex);
  g_q.push_back({from, hex});
  if (g_busy) return;
  g_busy = true;
  while (!g_q.empty()) {
    auto q = g_q.front(); g_q.erase(g_q.begin());
    for (int j = 0; j < 4; j++) if (HEAR[q.first][j]) cmd(j, "RX " + q.second);
  }
  g_busy = false;
}
static std::string cmd(int i, const std::string& c) {
  std::string l = c + "\n"; if (write(N[i].to, l.data(), l.size()) < 0) {}
  static char line[4096];
  for (;;) {
    if (!fgets(line, sizeof(line), N[i].rd)) return "";
    if (!strncmp(line, "TX ", 3)) { std::string h(line + 3); h.pop_back(); deliver(i, h); continue; }
    std::string r(line); r.pop_back(); return r;
  }
}
static void pumpAll(int n = 12) { for (int k = 0; k < 3; k++) for (int i = 0; i < 4; i++) cmd(i, "PUMP " + std::to_string(n)); }
// ONEPCT (the 1 % band): the test packs hours of traffic into minutes, so before a check that needs the relay R
// the budget is let refill (an hour of quiet); in the FREE band this does nothing
static void rest() { if (!g_free) for (int i = 0; i < 4; i++) cmd(i, "WAIT 3660"); }   // each node keeps its own clock
static int stat(int i, const char* key) { std::string s = cmd(i, "STAT"); auto p = s.find(std::string(key) + "="); return p == std::string::npos ? -1 : atoi(s.c_str() + p + strlen(key) + 1); }
static std::string rawTo(int i, const std::string& hex) { return cmd(i, "RX " + hex); }
static std::string flip(const std::string& h, int byte, int mask) {
  std::string o = h; unsigned v; sscanf(h.c_str() + 2 * byte, "%2x", &v); v ^= mask; char b[3]; snprintf(b, 3, "%02x", v); o[2 * byte] = b[0]; o[2 * byte + 1] = b[1]; return o;
}

int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
  for (int i = 0; i < 4; i++) {
    int a[2], b[2]; if (pipe(a) || pipe(b)) return 1;
    if (fork() == 0) { close(a[1]); close(b[0]); child(a[0], b[1], i); }
    close(a[0]); close(b[1]); N[i].to = a[1]; N[i].from = b[0]; N[i].rd = fdopen(b[0], "r");
  }
  unsigned idA, idR, idB, idX, e; char sA[20], sR[20], sB[20], sX[20];
  sscanf(cmd(0, "ID").c_str(), "%u %u %19s", &idA, &e, sA); sscanf(cmd(1, "ID").c_str(), "%u %*u %19s", &idR, sR);
  sscanf(cmd(2, "ID").c_str(), "%u %*u %19s", &idB, sB); sscanf(cmd(3, "ID").c_str(), "%u %*u %19s", &idX, sX);
  CHECK(idA && idR && idB && idA != idB && idA != idR && strlen(sA) == 16);
  pumpAll();                                                    // the boot NODEs (each in its own network now)
  // R and B join A's network (X stays in its own: an outsider)
  std::string net = cmd(0, "NET");
  CHECK(cmd(1, "JOIN " + net) == "OK"); CHECK(cmd(2, "JOIN " + net) == "OK");
  char edR[80], edB[80];
  sscanf(cmd(1, "ID").c_str(), "%*u %*u %*s %79s", edR); sscanf(cmd(2, "ID").c_str(), "%*u %*u %*s %79s", edB);
  // certificates (spec 10.2): A (the founder) makes R an admin; R certifies B; B (a member) cannot certify anyone
  { std::string ca = cmd(0, std::string("ISSUE ") + edR + " 2"); CHECK(ca != "FAIL" && cmd(1, "CERTIN " + ca) == "2");
    std::string cb = cmd(1, std::string("ISSUE ") + edB + " 1"); CHECK(cb != "FAIL" && cmd(2, "CERTIN " + cb) == "1");
    CHECK(cmd(1, std::string("ISSUE ") + edB + " 2") == "FAIL");             // an admin does not make admins
    CHECK(cmd(2, std::string("ISSUE ") + edR + " 1") == "FAIL");             // a member certifies no one
    CHECK(cmd(0, "ROLE") == "3" && cmd(1, "ROLE") == "2" && cmd(2, "ROLE") == "1" && cmd(3, "ROLE") == "3"); }
  cmd(0, "NODE"); cmd(1, "NODE"); cmd(2, "NODE"); cmd(3, "NODE"); pumpAll();
  CHECK(stat(2, "peers") >= 2 && stat(0, "peers") >= 2 && stat(3, "peers") == 0);   // B knows R and A (A's NODE came relayed)
  { std::string c = cmd(0, "CTR"); CHECK(c.find(" 1") != std::string::npos); }      // confirmed (by a neighbour or the jump)

  // ---- a signed text from A to all: B gets it through R, signature checked; A hears R pass it on
  CHECK(cmd(0, "TEXT 4294967295 101 Привіт усім") == "OK"); pumpAll();
  CHECK(stat(2, "texts") == 1 && stat(1, "texts") == 1);
  CHECK(stat(0, "implicit") >= 1);
  // ---- a direct text A -> B: relayed by R, ACKed by B (through R); R does not show it
  size_t a0 = g_txBy[0].size();
  CHECK(cmd(0, "TEXT " + std::to_string(idB) + " 102 Особисто") == "OK"); pumpAll();
  CHECK(stat(2, "texts") == 2); CHECK(stat(0, "acks") == 1); CHECK(stat(1, "texts") == 1);
  // a retry of the same text (same id): the very same frame again, B keeps one copy
  size_t a1 = g_txBy[0].size();
  CHECK(cmd(0, "TEXT " + std::to_string(idB) + " 102 Особисто") == "OK"); pumpAll();
  CHECK(g_txBy[0].size() > a1 && a1 > a0 && g_txBy[0][a1] == g_txBy[0][a0]);
  CHECK(stat(2, "texts") == 2);
  // a text too long: refused before a counter is used
  { std::string c0 = cmd(0, "CTR"); std::string big(200, 'x'); CHECK(cmd(0, "TEXT 4294967295 109 " + big) == "FAIL"); CHECK(cmd(0, "CTR") == c0); }
  // a direct text to a node nobody knows: not sent
  CHECK(cmd(0, "TEXT 12345 110 hi") == "FAIL");
  // the receiver's prekey (spec 7): of our epoch or the one before; older only from a NODE of the last 12 h (a receiver
  // whose clock is days behind: that is its own epoch), at most 30 back; else none (its NODE is asked for, no DM)
  CHECK(cmd(0, "PREAGE " + std::to_string(idB) + " 1 20") == "1");
  CHECK(cmd(0, "PREAGE " + std::to_string(idB) + " 2 1") == "1");
  CHECK(cmd(0, "PREAGE " + std::to_string(idB) + " 2 13") == "0");
  CHECK(cmd(0, "PREAGE " + std::to_string(idB) + " 30 0") == "1");
  CHECK(cmd(0, "PREAGE " + std::to_string(idB) + " 31 0") == "0");
  CHECK(cmd(0, "TEXT " + std::to_string(idB) + " 112 hi") == "FAIL");    // (31 back: not sealed)
  cmd(2, "NODE"); pumpAll();                                                // its NODE again: the real prekey back

  // ---- replays: old frames to B now, and after B restarts (its peers and windows are kept)
  { std::vector<std::string> old(g_txBy[0].begin(), g_txBy[0].begin() + 4); for (auto& h : old) rawTo(2, h); }
  CHECK(stat(2, "texts") == 2);
  cmd(2, "REBOOT"); pumpAll();
  CHECK(stat(2, "peers") >= 2);
  { int t0 = stat(2, "texts"); for (auto& h : g_txBy[1]) rawTo(2, h); for (auto& h : g_txBy[0]) rawTo(1, h); pumpAll(); CHECK(stat(2, "texts") == t0); }
  // a power cut (nothing flushed) right after a new peer: still nothing old comes back as new
  cmd(2, "CUT"); pumpAll();
  { int t0 = stat(2, "texts"); for (auto& h : g_txBy[0]) rawTo(1, h); pumpAll(); CHECK(stat(2, "texts") == t0); }

  // ---- forgery: R signs with its own key under A's sid
  { int att = stat(2, "attacks"), t0 = stat(2, "texts");
    cmd(1, std::string("FORGE ") + sA + " 1"); pumpAll();
    CHECK(stat(2, "texts") == t0 && stat(2, "attacks") > att); }
  // ... and to a node that forgot A: the frame is held (not shown), A's NODE is asked for, then the check fails
  rest();
  { cmd(2, std::string("FORGET ") + sA);
    int att = stat(2, "attacks"), t0 = stat(2, "texts");
    cmd(1, std::string("FORGE ") + sA + " 1"); pumpAll();
    for (int i = 0; i < 4; i++) cmd(i, "WAIT 200");
    pumpAll();
    CHECK(stat(2, "texts") == t0); CHECK(stat(2, "attacks") > att);                 // never shown; A's NODE came, the forgery failed
    CHECK(stat(2, "peers") >= 2); }
  // ... a real text from a node B does not know yet: held, then shown once its NODE checked out (A answers a
  // "who are you?" at most every 3 min: B holds the frame up to 5 min)
  rest();
  { cmd(2, std::string("FORGET ") + sA); int t0 = stat(2, "texts");
    cmd(0, "TEXT 4294967295 111 пізнай мене"); pumpAll();
    for (int i = 0; i < 4; i++) cmd(i, "WAIT 200");
    pumpAll();
    CHECK(stat(2, "texts") == t0 + 1); }
  // a forged voice manifest under A's sid: refused; unsigned parts reach the voice layer marked unchecked
  rest();
  { CHECK(stat(2, "peers") >= 2);
    int vm = stat(2, "vman"), att = stat(2, "attacks");
    cmd(1, std::string("FORGE ") + sA + " 7"); pumpAll();
    CHECK(stat(2, "vman") == vm && stat(2, "attacks") > att);
    int vp = stat(2, "vparts");
    cmd(0, "VOICE 4294967295 200 V"); pumpAll(); CHECK(stat(2, "vparts") == vp + 1);
    cmd(0, "VOICE 4294967295 60 M"); pumpAll(); CHECK(stat(2, "vman") == vm + 1); }
  // ---- 48+ unsigned voice parts from strangers do not touch the peer table
  { int p0 = stat(2, "peers"); for (int i = 0; i < 6; i++) cmd(3, "VOICE 4294967295 100 V"); pumpAll(); CHECK(stat(2, "peers") == p0); }

  // ---- the outsider: a header bit flip / hop reset on a relayed frame: dropped as a copy
  { int t0 = stat(2, "texts"); size_t n0 = g_txLog.size();
    std::string h = g_txBy[1].back();
    rawTo(2, flip(h, 12, 0xC0)); rawTo(1, flip(h, 12, 0xC0)); pumpAll();
    CHECK(stat(2, "texts") == t0); (void)n0; }
  // a damaged frame: dropped, nothing relayed
  { std::string h = g_txBy[0].back(); h[40] = h[40] == '0' ? '1' : '0'; size_t n0 = g_txLog.size(); rawTo(1, h); pumpAll(); CHECK(g_txLog.size() == n0); }
  // the outsider's network: R neither shows nor relays it
  { size_t n0 = g_txLog.size(); cmd(3, "TEXT 4294967295 103 hello"); pumpAll(); CHECK(g_txLog.size() == n0 + 1); }

  // ---- a direct frame whose dest hint matches B but whose full sid is not B's: B ignores it
  { int t0 = stat(2, "texts"), k0 = stat(0, "acks");
    cmd(0, "TEXT " + std::to_string(idR) + " 112 для R"); pumpAll();
    CHECK(stat(2, "texts") == t0 && stat(1, "texts") >= 2 && stat(0, "acks") == k0 + 1); }

  // ---- two frames back to back: both relayed; full-size frames too
  rest();
  { size_t r0 = g_txBy[1].size();
    cmd(0, "VOICE 4294967295 216 V"); cmd(0, "VOICE 4294967295 216 V"); pumpAll();
    CHECK(g_txBy[1].size() >= r0 + 2);
    bool big = false; for (size_t i = r0; i < g_txBy[1].size(); i++) if (g_txBy[1][i].size() / 2 == 247) big = true; CHECK(big); }

  // ---- a member pushing the epoch: our epoch does not move; we only send in the later one
  rest();
  { unsigned eA0 = stat(0, "epoch");
    std::string r = cmd(0, std::string("CLAIM ") + std::to_string(eA0 + 30) + " " + sR);
    unsigned ep, txe; sscanf(r.c_str(), "%u %u", &ep, &txe);
    CHECK(ep == eA0 && txe == eA0);                          // the others said eA0: one peer cannot move it
    // a text from A in that epoch still reaches B (catch-up), B's own epoch stays
    int t0 = stat(2, "texts"); std::string rr = cmd(0, "TEXT 4294967295 113 майбутнє"); pumpAll();
    CHECK(rr == "OK");
    CHECK(stat(2, "texts") == t0 + 1 && (unsigned)stat(2, "epoch") == eA0);
    cmd(0, "WAIT 11000"); cmd(1, "WAIT 11000"); cmd(2, "WAIT 11000"); cmd(3, "WAIT 11000");   // the claims age out
    CHECK((unsigned)stat(0, "txe") == eA0); }

  // ---- unsolicited NODE replies cannot drain the budget
  { size_t b0 = g_txBy[2].size();
    for (int i = 0; i < 14; i++) { cmd(0, "TEXT 4294967295 " + std::to_string(200 + i) + " x"); }
    pumpAll();
    int nodes = 0; for (size_t i = b0; i < g_txBy[2].size(); i++) if (g_txBy[2][i].size() / 2 >= 200) nodes++;
    CHECK(nodes <= 1); }

  // ---- the open network (spec 17): a stranger's text goes to its own thread, never mixed with ours
  { int t0 = stat(1, "texts"), p0 = stat(1, "peers");
    cmd(3, "STRANGER"); pumpAll();
    CHECK(stat(1, "open") == 0 && stat(1, "texts") == t0);       // open network off: nothing
    cmd(1, "OPEN");
    cmd(3, "STRANGER"); pumpAll();
    CHECK(stat(1, "open") >= 1 && stat(1, "texts") == t0 && stat(1, "opeers") == 1 && stat(1, "peers") == p0); }

  // ---- junk from made-up senders is relayed at most twice per sender (and within 10 %
  // of the budget); a held direct text to us survives a flood of junk; a hops-0 copy alone does not stop a relay;
  // a retry of a delivered direct text gets its ACK again
  { size_t r0 = g_txBy[1].size();
    cmd(3, "JUNK 1 0");                                      // (X is not in our network: its frames are not ours)
    cmd(0, "JUNK 6 1"); pumpAll();                           // A (a member) sends 6 junk frames from one made-up sender
    int relayed = 0; for (size_t i = r0; i < g_txBy[1].size(); i++) if (g_txBy[1][i].size() / 2 >= 150 && g_txBy[1][i].size() / 2 <= 160) relayed++;
    CHECK(relayed <= 2); }
  rest();
  { cmd(2, std::string("FORGET ") + sA); int t0 = stat(2, "texts");
    cmd(0, "TEXT " + std::to_string(idB) + " 120 тримай мене");     // direct to B: held there (B forgot A)
    cmd(1, "JUNK 20 0");                                     // R floods B's held queue with made-up senders
    for (int i = 0; i < 4; i++) cmd(i, "WAIT 200");
    pumpAll();
    int asks = stat(2, "who");
    CHECK(stat(2, "texts") == t0 + 1);                       // shown once A's NODE came
    CHECK(asks >= 1 && asks <= 12); }                        // the flood does not make B ask "who is" more than 12 times an hour
  rest();
  { int t0 = stat(2, "texts"); size_t r0 = g_txBy[1].size();
    HEAR[1][2] = false;                                      // (B does not hear R for a moment: R's relay is what we count)
    cmd(0, "TEXT 4294967295 121 далі"); std::string h = g_txBy[0].back();
    rawTo(1, flip(h, 12, 0xC0));                             // an outsider's copy with hops 0, before R relays
    HEAR[1][2] = true; pumpAll();
    CHECK(g_txBy[1].size() > r0 && stat(2, "texts") == t0 + 1); }
  rest();
  { int k0 = stat(0, "acks"); size_t b0 = g_txBy[2].size();
    size_t a1 = g_txBy[0].size();
    cmd(0, "TEXT " + std::to_string(idB) + " 122 ще раз"); pumpAll();
    std::string h = g_txBy[0][a1];                           // the text frame (A may send more after it)
    rawTo(2, h); pumpAll();                                  // the same frame again (as a retry would be): B ACKs again
    rawTo(2, h); pumpAll();                                  // ... but not more than every 20 s
    int acks = 0; for (size_t i = b0; i < g_txBy[2].size(); i++) if (g_txBy[2][i].size() / 2 == mesh::DM_OVER + 5) acks++;   // a receipt: a DM
    CHECK(stat(0, "acks") >= k0 + 1 && acks == 2); }

  // ---- a copy of a device (spec 8): two frames with one counter -> alarm, the second not shown
  { int al = stat(2, "alarms"), t0 = stat(2, "texts");
    cmd(1, "TWIN 900000"); pumpAll();
    CHECK(stat(2, "alarms") == al + 1 && stat(2, "texts") == t0 + 1); }

  // ---- a flash copy put back on R (spec 8): the neighbours' proof (CTRA) lifts its counter past what they saw
  { cmd(1, "SNAP");
    for (int i = 0; i < 6; i++) cmd(1, "TEXT 4294967295 " + std::to_string(300 + i) + " r" + std::to_string(i));
    pumpAll();
    int t0 = stat(2, "texts");
    cmd(1, "RESTORE"); pumpAll(); pumpAll();
    std::string c = cmd(1, "CTR");
    CHECK(c.find(" 1") != std::string::npos);
    cmd(1, "TEXT 4294967295 400 після відкату"); pumpAll();
    CHECK(stat(2, "texts") == t0 + 1);                        // accepted: R's counter is above what B saw (no repeat)
  }


  // ================= more attacks =================
  auto cnt = [](int node, size_t from, int len) { int c = 0; for (size_t i = from; i < g_txBy[node].size(); i++) if ((int)g_txBy[node][i].size() / 2 == len) c++; return c; };
  // T1: an outsider replays ONE recorded direct text to B every 21 s: B ACKs each time (no total cap, 100 % budget)
  rest();
  { size_t a1 = g_txBy[0].size();
    cmd(0, "TEXT " + std::to_string(idB) + " 130 record me"); pumpAll();
    std::string h = g_txBy[0][a1];
    size_t b0 = g_txBy[2].size(), r0 = g_txBy[1].size();
    for (int i = 0; i < 10; i++) { cmd(2, "WAIT 21"); rawTo(2, h); }
    pumpAll();
    int acks = cnt(2, b0, mesh::DM_OVER + 5), racks = cnt(1, r0, mesh::DM_OVER + 5);
    (void)racks;
    cmd(2, "WAIT 7200"); size_t b1 = g_txBy[2].size(); rawTo(2, h); pumpAll();
    CHECK(acks <= 2 && cnt(2, b1, mesh::DM_OVER + 5) == 0); }               // re-ACK: 2 min, twice at most
  // T2: unsigned voice parts from made-up senders: relayed only on the 10 % share of unchecked senders
  rest();
  { for (int i = 0; i < 4; i++) cmd(i, "WAIT 3700");
    size_t r0 = g_txBy[1].size(); int au0 = stat(1, "airu"), ai0 = stat(1, "air");
    cmd(0, "UJUNK 8"); pumpAll(); cmd(0, "UJUNK 8"); pumpAll();
    int rel = (int)(g_txBy[1].size() - r0);
    (void)ai0; int relV = cnt(1, r0, 31 + 200);
    CHECK(relV > 0 && stat(1, "airu") - au0 >= relV * (int)airtimeOf(31 + 200)); }   // all of it on the small share
  // T3: an outsider replays an old voice part once 64 other frames rolled R's seen ring: not relayed (its own window)
  rest();
  { size_t a1 = g_txBy[0].size(); cmd(0, "VOICE 4294967295 200 V"); pumpAll(); std::string v = g_txBy[0][a1];
    for (int i = 0; i < 66; i++) cmd(0, "TEXT 4294967295 " + std::to_string(600 + i) + " t");
    pumpAll(); rest();
    size_t r0 = g_txBy[1].size(); int vp = stat(2, "vparts"); rawTo(1, v); pumpAll();
    int rel = cnt(1, r0, (int)v.size() / 2);
    CHECK(rel == 0 && stat(2, "vparts") == vp); }
  // T4: an outsider replays R's old start-up probe to B every 11 min: one CTRA (152 B), not relayed
  rest();
  { size_t r0 = g_txBy[1].size(); cmd(1, "REBOOT"); pumpAll(); pumpAll();
    std::string probe; for (size_t i = r0; i < g_txBy[1].size(); i++) if (g_txBy[1][i].size() / 2 == 31 + 64 + 17) { probe = g_txBy[1][i]; break; }
    CHECK(!probe.empty());
    std::vector<std::string> old(g_txBy[0].end() - 70, g_txBy[0].end());   // the outsider's recordings of A's old frames
    size_t b0 = g_txBy[2].size(), r1 = g_txBy[1].size();
    for (int k = 0; k < 4; k++) { cmd(2, "WAIT 660"); for (auto& o : old) rawTo(2, o); rawTo(2, probe); for (int j = 0; j < 3; j++) cmd(2, "PUMP 12"); }
    pumpAll();
    int ctra = cnt(2, b0, 31 + 121), rctra = cnt(1, r1, 31 + 121);
    CHECK(ctra <= 1 && rctra == 0); }
  // T5: an insider fills B's held queue with direct "to B" junk from 16 made-up senders: at most half the places; a real
  // text from a node B forgot is still held and shown once that node's NODE arrives
  rest();
  { cmd(2, std::string("FORGET ") + sA); int t0 = stat(2, "texts");
    cmd(1, std::string("DJUNK 16 ") + sB);
    CHECK(stat(2, "pend") <= 8);
    cmd(0, "TEXT 4294967295 140 чи дійде?");
    for (int i = 0; i < 4; i++) cmd(i, "WAIT 200");
    pumpAll(); cmd(0, "NODE"); pumpAll();
    CHECK(stat(2, "texts") == t0 + 1); }
  // T6: an open-network stranger's text stays out of the common feed (mesh::get): only the open thread
  { int f0 = stat(1, "feed"); cmd(3, "STRANGER"); pumpAll();
    CHECK(stat(1, "feed") == f0); }
  // T7: an insider's junk from ~36 made-up senders in 20 min: R and B send few "who is" (6 an hour each, one hop, a
  // neighbour's ask counts as ours)
  rest();
  { for (int i = 0; i < 4; i++) cmd(i, "WAIT 3700");
    size_t r0 = g_txBy[1].size(), b0 = g_txBy[2].size();
    cmd(0, "JUNK 12 0");
    for (int k = 0; k < 6; k++) { for (int i = 0; i < 4; i++) cmd(i, "WAIT 200"); cmd(0, "JUNK 4 0"); }
    pumpAll();
    CHECK(cnt(1, r0, 31 + 64 + 9) <= 16 && cnt(2, b0, 31 + 64 + 9) <= 10); }
  // ================= joining with an invite code (spec 10.1) =================
  // a wrong code: nothing changes on the new device, the inviter's code has one try less
  HEAR[1][3] = true;                                                                 // (from here X and R hear each other)
  rest();
  { std::string n0 = cmd(3, "NID");
    std::string code = cmd(1, "JINVITE"); CHECK(code.size() == 8);
    std::string bad = code; bad[7] = bad[7] == '9' ? '0' : (char)(bad[7] + 1);
    CHECK(cmd(3, "JSTART " + bad) == "OK");
    for (int k = 0; k < 10; k++) { cmd(1, "WAIT 3"); cmd(3, "WAIT 3"); pumpAll(2); }
    int st = 0, role = -1, why = -1; sscanf(cmd(3, "JSTATE").c_str(), "%d %d %d", &st, &role, &why);
    CHECK(st == join::J_FAILED && why == join::W_CODE && cmd(3, "NID") == n0);
    CHECK(cmd(1, "JTRIES") == "2");
    sscanf(cmd(1, "JSTATE").c_str(), "%d", &st); CHECK(st == join::J_WAIT);             // the code still waits
    cmd(1, "JCANCEL"); cmd(3, "JCANCEL"); }
  // X joins through B, a plain member two hops away (R passes the joining frames on: it heard B's INVITE): X gets
  // the network but no certificate (provisional); then R, an admin, certifies it over the air; A (the founder)
  // makes B an admin
  rest();
  { std::string netA = cmd(0, "NID");
    std::string code = cmd(2, "JINVITE"); CHECK(code.size() == 8);
    for (int i = 0; i < 4; i++) cmd(i, "WAIT 1");
    pumpAll();                                                                       // B's INVITE reaches R
    CHECK(cmd(3, "JSTART " + code) == "OK");
    for (int k = 0; k < 25; k++) { for (int i = 1; i < 4; i++) cmd(i, "WAIT 2"); pumpAll(3); }
    int st = 0, role = -1; sscanf(cmd(3, "JSTATE").c_str(), "%d %d", &st, &role);
    CHECK(st == join::J_DONE && role == 0 && cmd(3, "NID") == netA && cmd(3, "ROLE") == "0");
    CHECK(cmd(3, "EP") == cmd(2, "EP"));                                             // in the inviter's epoch at once
    char nm[40] = ""; sscanf(cmd(2, "JSTATE").c_str(), "%d %*d %*d %39s", &st, nm);
    CHECK(st == join::J_DONE && !strcmp(nm, "Joiner"));                             // B saw who joined
    for (int i = 0; i < 4; i++) cmd(i, "WAIT 30");
    pumpAll();                                                                       // X's NODE (it asked for ours)
    CHECK(cmd(1, "PROLE " + std::to_string(idX)) == "0");                            // R knows X, uncertified
    CHECK(cmd(1, "CERTIFY " + std::to_string(idX) + " 1") == "OK"); pumpAll();
    CHECK(cmd(3, "ROLE") == "1");                                                    // X got its certificate from the air
    CHECK(cmd(1, "PROLE " + std::to_string(idX)) == "1");
    for (int i = 0; i < 4; i++) cmd(i, "WAIT 5");
    pumpAll();
    CHECK(cmd(2, "PROLE " + std::to_string(idX)) == "1" || cmd(0, "PROLE " + std::to_string(idX)) == "1");   // passed on
    CHECK(cmd(2, "CERTIFY " + std::to_string(idX) + " 1") == "FAIL");             // a member certifies no one
    CHECK(cmd(0, "CERTIFY " + std::to_string(idB) + " 2") == "OK"); pumpAll();
    CHECK(cmd(2, "ROLE") == "2"); }                                                  // B is an admin now
  // a member joining through an admin next to it: certified at once (with the admin's own certificate in the chain)
  rest();
  { cmd(3, "OWNNET");                                                                // X starts over in a network of its own
    CHECK(cmd(3, "ROLE") == "3");
    std::string code = cmd(1, "JINVITE"); CHECK(code.size() == 8);
    CHECK(cmd(3, "JSTART " + code) == "OK");
    for (int k = 0; k < 20; k++) { cmd(1, "WAIT 2"); cmd(3, "WAIT 2"); pumpAll(2); }
    int st = 0, role = -1; sscanf(cmd(3, "JSTATE").c_str(), "%d %d", &st, &role);
    CHECK(st == join::J_DONE && role == 1 && cmd(3, "ROLE") == "1" && cmd(3, "NID") == cmd(0, "NID"));
    cmd(1, "JCANCEL");
    for (int i = 0; i < 4; i++) cmd(i, "WAIT 30");
    pumpAll();
    int t0 = stat(2, "texts"); cmd(3, "TEXT 4294967295 150 я з вами"); pumpAll();
    for (int i = 0; i < 4; i++) cmd(i, "WAIT 200");
    pumpAll();
    CHECK(stat(2, "texts") == t0 + 1); }                                             // X talks in the network
  // ================= excluding a member (spec 13) =================
  // A (the founder) excludes X: R and B move to the new secret (B through R), X does not and reads nothing more
  rest();
  { char edX[80] = ""; sscanf(cmd(3, "ID").c_str(), "%*u %*u %*s %79s", edX);
    CHECK(cmd(2, "EXCLUDE " + std::string(edX)) == "FAIL");                        // only the founder
    HEAR[1][2] = false;                                                              // (B does not hear R for now: it stays behind)
    CHECK(cmd(0, "EXCLUDE " + std::string(edX)) == "OK");
    for (int k = 0; k < 10; k++) { for (int i = 0; i < 4; i++) cmd(i, "WAIT 4"); pumpAll(3); }
    CHECK(cmd(0, "GEN") == "1" && cmd(1, "GEN") == "1" && cmd(2, "GEN") == "0" && cmd(3, "GEN") == "0");
    CHECK(cmd(3, "OUTME") == "1");                                                   // X heard its name in the REKEY
    HEAR[1][2] = true;
    // B, still on the old secret, says something: R (it moved) hands it the REKEY and its WRAP
    cmd(2, "TEXT 4294967295 160 я тут"); 
    for (int k = 0; k < 10; k++) { for (int i = 0; i < 4; i++) cmd(i, "WAIT 4"); pumpAll(3); }
    CHECK(cmd(2, "GEN") == "1");
    CHECK(cmd(3, "NID") == cmd(0, "NID"));                                           // (X keeps the old secret only)
    for (int i = 0; i < 4; i++) cmd(i, "WAIT 60");
    pumpAll();
    int tB = stat(2, "texts"), tX = stat(3, "texts");
    cmd(0, "TEXT 4294967295 161 без X"); pumpAll();
    for (int i = 0; i < 4; i++) cmd(i, "WAIT 30");
    pumpAll();
    CHECK(stat(2, "texts") == tB + 1 && stat(3, "texts") == tX);                    // B reads A, X does not
    CHECK(cmd(1, "PROLE " + std::to_string(idX)) == "0"); }                          // X is out of R's table
  printf("%d checks, %d failed\n", g_n, g_fail);
  for (int i = 0; i < 4; i++) close(N[i].to);
  while (wait(nullptr) > 0) {}
  return g_fail ? 1 : 0;
}
