// tools/gps_test/m10_test.cpp - the GPS module setup and the orbit database, on the PC
// An emulated u-blox M10 (HGLRC factory setup: 10 Hz, GLONASS off, UBX NAV-PVT on) answers
// src/ubxm10.h over a 115200-baud byte link: CFG-VALGET, CFG-VALSET (ACK / NAK), MGA-DBD dumps,
// MGA acks. Every frame the firmware sends is also written to frames.bin for pyubx2 (check_frames.py).
//   g++ -std=gnu++17 -O1 -fsanitize=address,undefined -I../../src -o m10_test m10_test.cpp && ./m10_test
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
#include <map>
#include <deque>
#include <random>
#include <string>
#include "ubxm10.h"

static int fails = 0, checks = 0;
#define CHECK(c, msg) do { checks++; if (!(c)) { fails++; printf("FAIL %s (line %d)\n", msg, __LINE__); } } while (0)

static FILE* g_frames = nullptr;

// ---------------------------------------------------------------- the module
struct Module {
  std::map<uint32_t, uint32_t> cfg;                  // RAM layer
  bool answerUbx = true;                             // UBX input on
  bool nakFourGnss = false;                          // a firmware that refuses 4 systems at once
  bool dropAckEvery3 = false;                        // lose some MGA acks
  int  gnssResets = 0, valsets = 0, valgets = 0;
  std::vector<std::vector<uint8_t>> db;              // its navigation database (DBD payloads)
  std::vector<std::vector<uint8_t>> received;        // DBD entries given back to it
  int  iniPos = 0, iniTime = 0; int32_t lastLat = 0; uint32_t lastPosAcc = 0;
  std::deque<uint8_t> out;                           // to the ESP
  ubx::Parser in;
  int ackCount = 0;

  Module() {                                         // HGLRC factory setup
    cfg[ubx::K_RATE_MEAS] = 100; cfg[ubx::K_RATE_NAV] = 1;
    for (uint32_t k : {ubx::K_GGA, ubx::K_GLL, ubx::K_GSA, ubx::K_GSV, ubx::K_RMC, ubx::K_VTG}) cfg[k] = 1;
    cfg[ubx::K_NAV_PVT] = 1; cfg[ubx::K_NAV_SAT] = 0; cfg[ubx::K_NAV_DOP] = 0;
    cfg[ubx::K_GPS_ENA] = 1; cfg[ubx::K_GLO_ENA] = 0; cfg[ubx::K_GLO_L1_ENA] = 1; cfg[ubx::K_GAL_ENA] = 1; cfg[ubx::K_BDS_ENA] = 1;
    cfg[ubx::K_USE_ANA] = 0; cfg[ubx::K_ACKAIDING] = 0; cfg[ubx::K_OUT_NMEA] = 1; cfg[ubx::K_OUT_UBX] = 1;
    std::mt19937 r(5);
    for (int i = 0; i < 61; i++) { std::vector<uint8_t> p(12 + r() % 153); for (auto& b : p) b = (uint8_t)r(); if (i % 7 == 0) p[20 % p.size()] = 0xB5; db.push_back(p); }
  }
  void emit(uint8_t cls, uint8_t id, const uint8_t* pl, uint16_t len) {
    uint8_t f[8 + 300]; size_t n = ubx::frame(cls, id, pl, len, f);
    for (size_t i = 0; i < n; i++) out.push_back(f[i]);
  }
  void ack(bool ok, uint8_t cls, uint8_t id) { uint8_t p[2] = {cls, id}; emit(ubx::CLS_ACK, ok ? ubx::ACK_ACK : ubx::ACK_NAK, p, 2); }
  void mgaAck(uint8_t type, uint8_t msgId, uint32_t start) {
    if (!cfg[ubx::K_ACKAIDING]) return;
    if (dropAckEvery3 && ++ackCount % 3 == 0) return;
    uint8_t p[8] = {type, 0, 0, msgId}; memcpy(p + 4, &start, 4); emit(ubx::CLS_MGA, ubx::MGA_ACK, p, 8);
  }
  void rx(uint8_t c) {
    if (!in.feed(c)) return;
    if (!answerUbx) return;
    const uint8_t* pl = in.payload(); uint16_t len = in.len();
    if (in.cls() == ubx::CLS_CFG && in.id() == ubx::CFG_VALGET) {
      valgets++;
      std::vector<uint8_t> r = {1, pl[1], 0, 0};
      for (uint16_t i = 4; i + 4 <= len; i += 4) {
        uint32_t k; memcpy(&k, pl + i, 4);
        r.insert(r.end(), pl + i, pl + i + 4);
        int s = ubx::valSize(k); uint32_t v = cfg[k];
        for (int j = 0; j < s; j++) r.push_back((uint8_t)(v >> (8 * j)));
      }
      emit(ubx::CLS_CFG, ubx::CFG_VALGET, r.data(), (uint16_t)r.size());
    } else if (in.cls() == ubx::CLS_CFG && in.id() == ubx::CFG_VALSET) {
      valsets++;
      if (len < 4 || pl[0] != 0 || pl[1] != 0x01) { ack(false, ubx::CLS_CFG, ubx::CFG_VALSET); return; }
      std::map<uint32_t, uint32_t> nw = cfg; bool sig = false;
      for (uint16_t i = 4; i < len;) {
        uint32_t k; memcpy(&k, pl + i, 4); i += 4;
        if (!cfg.count(k)) { ack(false, ubx::CLS_CFG, ubx::CFG_VALSET); return; }   // unknown key: all refused
        int s = ubx::valSize(k); uint32_t v = 0; for (int j = 0; j < s; j++) v |= (uint32_t)pl[i + j] << (8 * j); i += s;
        if (((k >> 16) & 0xFF) == 0x31 && nw[k] != v) sig = true;
        nw[k] = v;
      }
      int majors = nw[ubx::K_GPS_ENA] + nw[ubx::K_GLO_ENA] + nw[ubx::K_GAL_ENA] + nw[ubx::K_BDS_ENA];
      if (nakFourGnss && majors > 3) { ack(false, ubx::CLS_CFG, ubx::CFG_VALSET); return; }
      if (majors == 4 && nw[ubx::K_RATE_MEAS] < 250) { ack(false, ubx::CLS_CFG, ubx::CFG_VALSET); return; }   // 4 systems not at 10 Hz
      cfg = nw; if (sig) gnssResets++;
      ack(true, ubx::CLS_CFG, ubx::CFG_VALSET);
    } else if (in.cls() == ubx::CLS_MGA && in.id() == ubx::MGA_DBD) {
      if (len == 0) {                                // poll: every entry, then the count
        for (auto& p : db) emit(ubx::CLS_MGA, ubx::MGA_DBD, p.data(), (uint16_t)p.size());
        uint8_t p[8] = {1, 0, 0, ubx::MGA_DBD}; uint32_t n = (uint32_t)db.size(); memcpy(p + 4, &n, 4);
        emit(ubx::CLS_MGA, ubx::MGA_ACK, p, 8);
      } else { received.push_back(std::vector<uint8_t>(pl, pl + len)); uint32_t st; memcpy(&st, pl, 4); mgaAck(1, ubx::MGA_DBD, st); }
    } else if (in.cls() == ubx::CLS_MGA && in.id() == ubx::MGA_INI) {
      if (len == 20 && pl[0] == 0x01) { iniPos++; memcpy(&lastLat, pl + 4, 4); memcpy(&lastPosAcc, pl + 16, 4); }
      if (len == 24 && pl[0] == 0x10) iniTime++;
      uint32_t st; memcpy(&st, pl, 4); mgaAck(1, ubx::MGA_INI, st);
    }
  }
};

// ---------------------------------------------------------------- the link + the GPS task
struct Link : m10::Io {
  std::deque<uint8_t> toModule;
  void send(const uint8_t* b, size_t n) override { for (size_t i = 0; i < n; i++) toModule.push_back(b[i]); if (g_frames) fwrite(b, 1, n, g_frames); }
};

struct Rig {
  Module m; Link link; m10::Ctl ctl; ubx::Parser esp;
  std::vector<uint8_t> dumpBuf = std::vector<uint8_t>(m10::Ctl::DB_MAX);
  std::vector<uint8_t> saved; int saves = 0;
  uint32_t now = 0; bool fix = false; std::mt19937 rng{11};
  Rig() { ctl.attach(&link, dumpBuf.data(), dumpBuf.size()); }
  void run(uint32_t ms) {                            // 1 ms steps: 11.5 bytes each way, task every 10 ms
    double cr = 0;
    for (uint32_t i = 0; i < ms; i++, now++) {
      cr += 11.52;
      while (cr >= 1) {
        cr -= 1;
        if (!link.toModule.empty()) { m.rx(link.toModule.front()); link.toModule.pop_front(); }
        if (!m.out.empty()) { uint8_t c = m.out.front(); m.out.pop_front(); if (esp.feed(c)) ctl.onFrame(esp, now); }
      }
      if (m.out.empty() && now % 100 == 0) {           // NMEA lines between the UBX frames, as the module sends them
        for (const char* q = "$GNGGA,,,,,,0,00,99.99,,,,,,*56\r\n"; *q; q++) m.out.push_back((uint8_t)*q);
      }
      if (now % 10 == 0) {
        ctl.tick(now, fix);
        if (size_t n = ctl.dumpReady()) { saved.assign(ctl.dumpData(), ctl.dumpData() + n); saves++; ctl.dumpTaken(); }
      }
    }
  }
};

static std::vector<uint8_t> payloadsOf(const std::vector<uint8_t>& frames, int* n) {
  std::vector<uint8_t> all; *n = 0; ubx::Parser p;
  for (uint8_t c : frames) if (p.feed(c) && p.cls() == ubx::CLS_MGA && p.id() == ubx::MGA_DBD) { all.insert(all.end(), p.payload(), p.payload() + p.len()); (*n)++; }
  return all;
}

int main() {
  setvbuf(stdout, nullptr, _IONBF, 0);
  g_frames = fopen("frames.bin", "wb");

  // 1. frame bytes: the MGA-DBD poll is B5 62 13 80 00 00 93 CC (u-blox examples)
  { uint8_t f[8]; size_t n = ubx::frame(0x13, 0x80, nullptr, 0, f);
    const uint8_t want[8] = {0xB5, 0x62, 0x13, 0x80, 0x00, 0x00, 0x93, 0xCC};
    CHECK(n == 8 && !memcmp(f, want, 8), "MGA-DBD poll bytes"); }

  // 2. first power-up, HGLRC factory setup, no saved orbits
  { Rig r; r.ctl.start(r.now); r.run(2500);
    CHECK(r.m.valgets == 1, "the systems are read first");
    CHECK(r.ctl.configured(), "the setup is taken");
    CHECK(r.m.cfg[ubx::K_RATE_MEAS] == 1000 && r.m.cfg[ubx::K_GLL] == 0 && r.m.cfg[ubx::K_VTG] == 0 && r.m.cfg[ubx::K_GSV] == 1, "1 Hz, no GLL/VTG, GSV each second");
    CHECK(r.m.cfg[ubx::K_GLO_ENA] == 1 && r.m.cfg[ubx::K_NAV_PVT] == 0, "GLONASS on, NAV-PVT off");
    CHECK(r.m.cfg[ubx::K_USE_ANA] == 1 && r.m.cfg[ubx::K_ACKAIDING] == 1, "AssistNow Autonomous + MGA acks on");
    CHECK(r.m.gnssResets == 1 && r.ctl.systemsWritten(), "systems written once (one GNSS restart)");
    r.run(4000);
    CHECK(r.ctl.phase() == m10::Ctl::RUN && r.m.received.empty() && r.m.iniPos == 0, "nothing to give back: straight on");
  }

  // 3. this side restarted, the module kept running with our setup and a fix
  { Rig r; r.m.cfg[ubx::K_GLO_ENA] = 1; r.m.cfg[ubx::K_RATE_MEAS] = 1000; r.fix = true;
    std::vector<uint8_t> fake(200, 0); r.ctl.setRestore(fake.data(), fake.size()); r.ctl.setPos(true, 51.5, -0.36);
    r.ctl.start(r.now); r.run(6000);
    CHECK(r.ctl.configured() && !r.ctl.systemsWritten() && r.m.gnssResets == 0, "no GNSS restart when the systems are already on");
    CHECK(r.m.received.empty() && r.m.iniPos == 0, "a module with a fix gets nothing given back");
  }

  // 4. a firmware that refuses 4 systems: the rest of the setup still goes in
  { Rig r; r.m.nakFourGnss = true; r.ctl.start(r.now); r.run(4000);
    CHECK(r.ctl.configured() && !r.ctl.systemsWritten() && r.m.valsets == 2, "NAK -> again without the systems");
    CHECK(r.m.cfg[ubx::K_RATE_MEAS] == 1000 && r.m.cfg[ubx::K_GLO_ENA] == 0, "1 Hz set, GLONASS left as it was");
  }

  // 5. a module that does not answer UBX: no hang
  { Rig r; r.m.answerUbx = false; r.ctl.start(r.now); r.run(12000);
    CHECK(!r.ctl.configured() && r.ctl.phase() == m10::Ctl::RUN, "no answer: goes on without the setup");
    CHECK(r.m.valgets == 0 && r.m.valsets == 0, "(the module ignored everything)");
  }

  // 6. a fix for 2+ minutes: the database is dumped and handed over for saving, then every 10 min
  std::vector<uint8_t> savedDb;
  { Rig r; r.ctl.start(r.now); r.run(3000); r.fix = true; r.run(125000);
    CHECK(r.saves == 1, "first dump 2 min into the fix");
    int n = 0; std::vector<uint8_t> got = payloadsOf(r.saved, &n), want;
    for (auto& p : r.m.db) want.insert(want.end(), p.begin(), p.end());
    CHECK(n == (int)r.m.db.size() && got == want, "the dump holds every database entry, byte for byte");
    r.run(590000); CHECK(r.saves == 1, "no second dump before 10 min");
    r.run(20000);  CHECK(r.saves == 2, "the next dump 10 min later");
    r.fix = false; r.run(700000); CHECK(r.saves == 2, "no dumps without a fix");
    savedDb = r.saved;
  }

  // 6b. a dump not yet taken (the loop busy): no new dump writes over it
  { Rig r; r.ctl.start(r.now); r.run(3000); r.fix = true;
    for (int i = 0; i < 1250000; i += 10) { r.run(10); if (r.ctl.dumpReady()) break; }
    size_t n = r.ctl.dumpReady(); std::vector<uint8_t> first(r.ctl.dumpData(), r.ctl.dumpData() + n);
    uint32_t d0 = r.ctl.dumps();
    for (int i = 0; i < 1300000; i += 10) { r.now += 10; r.ctl.tick(r.now, true); }   // 21 min, nobody takes it
    CHECK(n > 0 && r.ctl.dumps() == d0 && r.ctl.dumpReady() == n && !memcmp(r.ctl.dumpData(), first.data(), n), "an untaken dump stays as it is");
    r.ctl.dumpTaken(); r.saves = 0; r.run(5000);
    CHECK(r.saves == 1, "taken: the next dump goes ahead");
  }

  // 7. a cold power-up with the saved database: position, then every entry, one per ack
  { Rig r; r.m.cfg[ubx::K_ACKAIDING] = 0; r.m.received.clear();
    r.ctl.setRestore(savedDb.data(), savedDb.size()); r.ctl.setPos(true, 51.52, -0.35); r.ctl.setTime(false, 0, 0, 0, 0, 0, 0);
    r.ctl.start(r.now); r.run(30000);
    Module ref;
    CHECK(r.m.iniPos == 1 && r.m.iniTime == 0 && r.m.lastLat == 515200000 && r.m.lastPosAcc == 10000000, "position 100 km, no time (clock unknown)");
    CHECK(r.m.received.size() == ref.db.size() && r.m.received == ref.db, "every entry given back as dumped");
    CHECK(r.ctl.restored() == (int)ref.db.size() && r.ctl.phase() == m10::Ctl::RUN, "all accepted, then running");
  }

  // 8. acks lost: each entry waits at most 300 ms, all still sent
  { Rig r; r.m.dropAckEvery3 = true; r.ctl.setRestore(savedDb.data(), savedDb.size()); r.ctl.setTime(true, 2026, 11, 20, 21, 36, 0);
    r.ctl.start(r.now); r.run(60000);
    Module ref;
    CHECK(r.m.received.size() == ref.db.size() && r.m.iniTime == 1, "lost acks: still every entry, time given first");
    CHECK(r.ctl.restored() < (int)ref.db.size() && r.ctl.phase() == m10::Ctl::RUN, "only acked entries counted, then running");
  }

  // 9. a damaged file: stops at the damage, no reading past the end
  { Rig r; std::vector<uint8_t> cut(savedDb.begin(), savedDb.begin() + savedDb.size() / 2 + 3);
    r.ctl.setRestore(cut.data(), cut.size()); r.ctl.start(r.now); r.run(30000);
    CHECK(r.ctl.phase() == m10::Ctl::RUN && r.m.received.size() > 20 && r.m.received.size() < 61, "a cut file: the whole entries, then stop");
  }

  // 10. the parser in a noisy mixed stream
  { ubx::Parser p; std::mt19937 rg(3); int got = 0, sent = 0;
    for (int i = 0; i < 3000; i++) {
      std::string junk = "$GNGSV,3,1,12,10,62,110,34*00\r\n"; for (char c : junk) p.feed((uint8_t)c);
      for (int j = 0; j < (int)(rg() % 20); j++) p.feed((uint8_t)(rg() % 2 ? 0xB5 : rg()));
      uint8_t pl[40]; for (auto& b : pl) b = (uint8_t)rg(); uint8_t f[48]; size_t n = ubx::frame(0x13, 0x80, pl, sizeof pl, f); sent++;
      for (size_t k = 0; k < n; k++) if (p.feed(f[k]) && p.len() == 40 && !memcmp(p.payload(), pl, 40)) got++;
    }
    CHECK(got >= sent * 95 / 100, "UBX frames found among NMEA and noise (>= 95%)");
  }

  fclose(g_frames);
  printf("m10: %d checks, %d FAIL\n", checks, fails);
  return fails ? 1 : 0;
}
