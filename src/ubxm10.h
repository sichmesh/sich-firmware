// ============================================================
//  ubxm10.h  -  the u-blox M10 GNSS module (HGLRC M100-5883) over UBX, next to its NMEA
//  Pure (no Arduino): driven by gps.cpp, tested on the PC (tools/gps_test).
//
//  1. Setup at every start (RAM layer only, nothing written into the module for good):
//     1 Hz, NMEA GGA/RMC/GSA/GSV each second (no GLL/VTG; the factory 10 Hz drone setup floods
//     the 115200 line), GPS + GLONASS + Galileo + BeiDou, AssistNow Autonomous on, MGA acks on.
//     The GNSS systems are read first (CFG-VALGET): changing them restarts the receiver's GNSS
//     part, so they are written only when one is off. A refused set (NAK) is retried without them.
//  2. Its navigation database (orbits, almanac, AssistNow Autonomous data): dumped while it has a
//     fix (UBX-MGA-DBD poll -> DBD entries -> MGA-ACK with their count), given back after a cold
//     power-up together with the last position / time (UBX-MGA-INI), one entry per MGA-ACK.
//     Fresh orbits turn a cold start (-148 dBm: a strong sky, ~30 s per satellite) into a hot one
//     (-159 dBm: the weak satellites of a window sill are enough).
//  Formats: u-blox M10 SPG 5.10 Interface Description (UBX-21035062).
// ============================================================
#pragma once
#include <stdint.h>
#include <string.h>
#include <stddef.h>

namespace ubx {

constexpr uint8_t CLS_ACK = 0x05, ACK_NAK = 0x00, ACK_ACK = 0x01;
constexpr uint8_t CLS_CFG = 0x06, CFG_VALSET = 0x8A, CFG_VALGET = 0x8B;
constexpr uint8_t CLS_MGA = 0x13, MGA_INI = 0x40, MGA_ACK = 0x60, MGA_DBD = 0x80;
constexpr uint16_t MAXP = 256;                     // the biggest payload we keep (DBD entries: <= 164)

// configuration keys (size in bits 30..28: 1 = L, 2 = U1, 3 = U2, 4 = U4)
constexpr uint32_t K_RATE_MEAS = 0x30210001, K_RATE_NAV = 0x30210002;
constexpr uint32_t K_GGA = 0x209100bb, K_GLL = 0x209100ca, K_GSA = 0x209100c0, K_GSV = 0x209100c5,
                   K_RMC = 0x209100ac, K_VTG = 0x209100b1;
constexpr uint32_t K_NAV_PVT = 0x20910007, K_NAV_SAT = 0x20910016, K_NAV_DOP = 0x20910039;
constexpr uint32_t K_GPS_ENA = 0x1031001f, K_GLO_ENA = 0x10310025, K_GLO_L1_ENA = 0x10310018,
                   K_GAL_ENA = 0x10310021, K_BDS_ENA = 0x10310022;
constexpr uint32_t K_USE_ANA = 0x10230001, K_ACKAIDING = 0x10110025;
constexpr uint32_t K_OUT_NMEA = 0x10740002, K_OUT_UBX = 0x10740001;

inline int valSize(uint32_t key) { switch ((key >> 28) & 7) { case 1: case 2: return 1; case 3: return 2; case 4: return 4; case 5: return 8; default: return 0; } }

// one UBX frame into out (len + 8 bytes); returns its size
inline size_t frame(uint8_t cls, uint8_t id, const uint8_t* pl, uint16_t len, uint8_t* out) {
  out[0] = 0xB5; out[1] = 0x62; out[2] = cls; out[3] = id; out[4] = (uint8_t)len; out[5] = (uint8_t)(len >> 8);
  if (len) memcpy(out + 6, pl, len);
  uint8_t a = 0, b = 0;
  for (size_t i = 2; i < 6u + len; i++) { a += out[i]; b += a; }
  out[6 + len] = a; out[7 + len] = b;
  return 8u + len;
}

// UBX-CFG-VALSET (version 0, RAM layer) built key by key
struct ValSet {
  uint8_t p[4 + 24 * 8]; uint16_t n = 4;
  ValSet() { p[0] = 0; p[1] = 0x01; p[2] = p[3] = 0; }      // version 0, layers = RAM
  void add(uint32_t key, uint32_t v) {
    int s = valSize(key); if (!s || n + 4 + s > (int)sizeof(p)) return;
    memcpy(p + n, &key, 4); n += 4;                           // little-endian (ESP32 and PC alike)
    for (int i = 0; i < s; i++) p[n++] = (uint8_t)(v >> (8 * i));
  }
};

// UBX frames picked out of the mixed NMEA + UBX byte stream
class Parser {
 public:
  bool feed(uint8_t c) {                                     // true = a whole frame with a good checksum
    switch (m_st) {
      case 0: if (c == 0xB5) { m_raw[0] = c; m_st = 1; } return false;
      case 1: if (c == 0x62) { m_raw[1] = c; m_n = 2; m_st = 2; } else m_st = c == 0xB5 ? 1 : 0; return false;
      case 2:
        m_raw[m_n++] = c;
        if (m_n == 6) { m_len = (uint16_t)(m_raw[4] | m_raw[5] << 8); if (m_len > MAXP) { m_st = 0; m_big++; return false; } }
        if (m_n >= 6 && m_n == 8u + m_len) {
          m_st = 0;
          uint8_t a = 0, b = 0;
          for (size_t i = 2; i < 6u + m_len; i++) { a += m_raw[i]; b += a; }
          if (a == m_raw[6 + m_len] && b == m_raw[7 + m_len]) { m_ok++; return true; }
          m_bad++;
        }
        return false;
    }
    m_st = 0; return false;
  }
  uint8_t cls() const { return m_raw[2]; }
  uint8_t id() const { return m_raw[3]; }
  uint16_t len() const { return m_len; }
  const uint8_t* payload() const { return m_raw + 6; }
  const uint8_t* raw() const { return m_raw; }
  size_t rawLen() const { return 8u + m_len; }
  uint32_t good() const { return m_ok; }
  uint32_t bad() const { return m_bad; }
 private:
  uint8_t m_raw[8 + MAXP]; uint16_t m_len = 0; size_t m_n = 0; int m_st = 0;
  uint32_t m_ok = 0, m_bad = 0, m_big = 0;
};

}  // namespace ubx

namespace m10 {

// what the module setup / database steps need from the outside
struct Io {
  virtual void send(const uint8_t* b, size_t n) = 0;        // to the module's UART
  virtual ~Io() {}
};

class Ctl {
 public:
  enum Phase : uint8_t { OFF, GET, SET, WAIT, RESTORE, RUN, DUMP };
  static constexpr uint32_t T_ANSWER = 1200;                  // ms for an ACK / VALGET answer
  static constexpr uint32_t T_WAIT = 3000;                    // after the setup: a fix of its own first?
  static constexpr uint32_t T_ENTRY = 300;                    // per restored entry without its MGA-ACK
  static constexpr uint32_t T_DUMP_FIRST = 120000;            // first dump: 2 min into a fix (orbits collected)
  static constexpr uint32_t T_DUMP_EVERY = 600000;            // then every 10 min while it has a fix
  static constexpr uint32_t T_DUMP_MAX = 8000;                // a dump that does not finish is dropped
  static constexpr size_t   DB_MAX = 48 * 1024;

  void attach(Io* io, uint8_t* dumpBuf, size_t dumpCap) { m_io = io; m_dump = dumpBuf; m_dumpCap = dumpCap < DB_MAX ? dumpCap : DB_MAX; }

  // the module was just powered, or this side restarted: read its GNSS systems, then set it up
  void start(uint32_t now) { m_ph = GET; m_t = now; m_tries = 0; m_cfgOk = false; m_sigWrote = false; m_restored = 0; valget(); }
  void stop() { m_ph = OFF; }

  // aiding for a cold power-up: the saved database, the last position, the time (any may be absent)
  void setRestore(const uint8_t* db, size_t n) { m_db = db; m_dbN = n; m_dbPos = 0; }
  void setPos(bool has, double lat, double lon) { m_hasPos = has; m_lat = lat; m_lon = lon; }
  void setTime(bool has, int Y, int M, int D, int h, int mi, int s) { m_hasT = has; m_Y = Y; m_M = M; m_D = D; m_h = h; m_mi = mi; m_s = s; }

  // a UBX frame from the module
  void onFrame(const ubx::Parser& p, uint32_t now) {
    const uint8_t* pl = p.payload(); uint16_t len = p.len();
    if (m_ph == GET && p.cls() == ubx::CLS_CFG && p.id() == ubx::CFG_VALGET && len >= 4) {
      bool on[5] = {false, false, false, false, false}; int seen = 0;
      static const uint32_t K[5] = {ubx::K_GPS_ENA, ubx::K_GLO_ENA, ubx::K_GAL_ENA, ubx::K_BDS_ENA, ubx::K_GLO_L1_ENA};
      for (uint16_t i = 4; i + 4 < len + 1u;) {
        uint32_t key; memcpy(&key, pl + i, 4); i += 4;
        int s = ubx::valSize(key); if (!s || i + s > len) break;
        for (int k = 0; k < 5; k++) if (key == K[k]) { on[k] = pl[i] != 0; seen++; }
        i += s;
      }
      m_sysOk = seen == 5 && on[0] && on[1] && on[2] && on[3] && on[4];
      valset(!m_sysOk, now);
      return;
    }
    if (p.cls() == ubx::CLS_ACK && len >= 2 && pl[0] == ubx::CLS_CFG && pl[1] == ubx::CFG_VALSET && m_ph == SET) {
      if (p.id() == ubx::ACK_ACK) { m_cfgOk = true; m_sigWrote = m_withSig; toWait(now); }
      else if (m_withSig) valset(false, now);                // refused: the GNSS systems were the problem, keep the rest
      else toWait(now);                                       // refused again: go on with the module as it is
      return;
    }
    if (p.cls() == ubx::CLS_MGA && p.id() == ubx::MGA_ACK && len >= 8) {
      if (m_ph == RESTORE && m_waitAck) { m_waitAck = false; if (pl[0] == 1) m_restored++; }
      else if (m_ph == DUMP && pl[3] == ubx::MGA_DBD) {       // the end of a dump: its entry count
        uint32_t cnt; memcpy(&cnt, pl + 4, 4);
        if (!m_dumpBad && cnt == m_dumpEntries && m_dumpEntries > 0) { m_dumpReadyN = m_dumpN; m_dumps++; }
        m_ph = RUN; m_tDump = now;
      }
      return;
    }
    if (m_ph == DUMP && p.cls() == ubx::CLS_MGA && p.id() == ubx::MGA_DBD) {
      if (m_dumpN + p.rawLen() > m_dumpCap) { m_dumpBad = true; return; }
      memcpy(m_dump + m_dumpN, p.raw(), p.rawLen()); m_dumpN += p.rawLen(); m_dumpEntries++;
    }
  }

  // every few ms from the GPS task; fix = the module has a position now
  void tick(uint32_t now, bool fix) {
    if (fix && !m_fixSince) m_fixSince = now ? now : 1;
    if (!fix) m_fixSince = 0;
    switch (m_ph) {
      case GET:  if (now - m_t > T_ANSWER) { if (++m_tries < 2) { m_t = now; valget(); } else valset(true, now); } break;
      case SET:  if (now - m_t > T_ANSWER) { if (++m_tries < 3) valset(m_withSig, now); else toWait(now); } break;
      case WAIT:
        if (fix) { m_ph = RUN; break; }                           // its own orbits are good: nothing to give back
        if (now - m_t > T_WAIT) { aidStart(now); }
        break;
      case RESTORE:
        if (m_waitAck && now - m_t <= T_ENTRY) break;
        m_waitAck = false;
        if (!nextEntry(now)) { m_ph = RUN; m_db = nullptr; m_dbN = 0; }
        break;
      case RUN:
        if (m_dump && !m_dumpReadyN && m_fixSince && now - m_fixSince > T_DUMP_FIRST && (!m_tDump || now - m_tDump > T_DUMP_EVERY)) dumpStart(now);   // not over one still being saved
        break;
      case DUMP: if (now - m_t > T_DUMP_MAX) { m_ph = RUN; m_tDump = now; } break;
      default: break;
    }
  }

  // a finished dump to save (then call dumpTaken); 0 = none. Another task may save it: no new dump
  // starts (nothing is written into the buffer) until dumpTaken().
  size_t dumpReady() const { return m_dumpReadyN; }
  const uint8_t* dumpData() const { return m_dump; }
  void dumpTaken() { m_dumpReadyN = 0; }

  Phase phase() const { return m_ph; }
  bool configured() const { return m_cfgOk; }
  bool systemsWritten() const { return m_sigWrote; }
  int  restored() const { return m_restored; }           // database entries the module accepted
  uint32_t dumps() const { return m_dumps; }

 private:
  Io* m_io = nullptr;
  Phase m_ph = OFF; uint32_t m_t = 0; int m_tries = 0;
  bool m_cfgOk = false, m_withSig = false, m_sigWrote = false, m_sysOk = false;
  const uint8_t* m_db = nullptr; size_t m_dbN = 0, m_dbPos = 0; bool m_waitAck = false; int m_restored = 0;
  bool m_hasPos = false; double m_lat = 0, m_lon = 0;
  bool m_hasT = false; int m_Y = 0, m_M = 0, m_D = 0, m_h = 0, m_mi = 0, m_s = 0;
  uint8_t* m_dump = nullptr; size_t m_dumpCap = 0, m_dumpN = 0; volatile size_t m_dumpReadyN = 0; uint32_t m_dumpEntries = 0, m_dumps = 0; bool m_dumpBad = false;
  uint32_t m_fixSince = 0, m_tDump = 0;
  uint8_t m_f[8 + ubx::MAXP];

  void send(uint8_t cls, uint8_t id, const uint8_t* pl, uint16_t len) { if (m_io) m_io->send(m_f, ubx::frame(cls, id, pl, len, m_f)); }

  void valget() {
    uint8_t p[4 + 5 * 4] = {0, 0, 0, 0};                    // version 0, layer 0 = RAM, position 0
    const uint32_t K[5] = {ubx::K_GPS_ENA, ubx::K_GLO_ENA, ubx::K_GAL_ENA, ubx::K_BDS_ENA, ubx::K_GLO_L1_ENA};
    for (int i = 0; i < 5; i++) memcpy(p + 4 + i * 4, &K[i], 4);
    send(ubx::CLS_CFG, ubx::CFG_VALGET, p, sizeof(p));
  }
  void valset(bool withSig, uint32_t now) {
    if (m_ph != SET) m_tries = 0;
    m_ph = SET; m_t = now; m_withSig = withSig;
    ubx::ValSet v;
    v.add(ubx::K_RATE_MEAS, 1000); v.add(ubx::K_RATE_NAV, 1);
    v.add(ubx::K_GGA, 1); v.add(ubx::K_RMC, 1); v.add(ubx::K_GSA, 1); v.add(ubx::K_GSV, 1);
    v.add(ubx::K_GLL, 0); v.add(ubx::K_VTG, 0);
    v.add(ubx::K_NAV_PVT, 0); v.add(ubx::K_NAV_SAT, 0); v.add(ubx::K_NAV_DOP, 0);
    v.add(ubx::K_OUT_NMEA, 1); v.add(ubx::K_OUT_UBX, 1);
    v.add(ubx::K_ACKAIDING, 1); v.add(ubx::K_USE_ANA, 1);
    if (withSig) { v.add(ubx::K_GPS_ENA, 1); v.add(ubx::K_GLO_ENA, 1); v.add(ubx::K_GLO_L1_ENA, 1); v.add(ubx::K_GAL_ENA, 1); v.add(ubx::K_BDS_ENA, 1); }
    send(ubx::CLS_CFG, ubx::CFG_VALSET, v.p, v.n);
  }
  void toWait(uint32_t now) { m_ph = WAIT; m_t = now; }

  // a cold start: time, position, then the database (u-blox order: time first)
  void aidStart(uint32_t now) {
    if (m_hasT && m_Y >= 2024) {                              // UBX-MGA-INI-TIME_UTC
      uint8_t p[24] = {0};
      p[0] = 0x10; p[3] = 0x80;                               // type, version 0, ref none, leap seconds unknown
      p[4] = (uint8_t)m_Y; p[5] = (uint8_t)(m_Y >> 8); p[6] = (uint8_t)m_M; p[7] = (uint8_t)m_D;
      p[8] = (uint8_t)m_h; p[9] = (uint8_t)m_mi; p[10] = (uint8_t)m_s;
      p[16] = 2;                                              // tAccS = 2 s
      send(ubx::CLS_MGA, ubx::MGA_INI, p, 24);
    }
    if (m_hasPos) {                                           // UBX-MGA-INI-POS_LLH, 100 km (the device may have travelled)
      uint8_t p[20] = {0};
      p[0] = 0x01;
      int32_t la = (int32_t)(m_lat * 1e7 + (m_lat >= 0 ? 0.5 : -0.5)), lo = (int32_t)(m_lon * 1e7 + (m_lon >= 0 ? 0.5 : -0.5));
      uint32_t acc = 10000000;                                // cm
      memcpy(p + 4, &la, 4); memcpy(p + 8, &lo, 4); memcpy(p + 16, &acc, 4);
      send(ubx::CLS_MGA, ubx::MGA_INI, p, 20);
    }
    m_ph = RESTORE; m_t = now; m_waitAck = false; m_dbPos = 0;
  }
  bool nextEntry(uint32_t now) {                              // the next saved DBD frame, as it was dumped
    while (m_db && m_dbPos + 8 <= m_dbN) {
      const uint8_t* f = m_db + m_dbPos;
      uint16_t len = (uint16_t)(f[4] | f[5] << 8);
      if (f[0] != 0xB5 || f[1] != 0x62 || m_dbPos + 8u + len > m_dbN) return false;   // damaged: stop
      m_dbPos += 8u + len;
      if (f[2] != ubx::CLS_MGA || f[3] != ubx::MGA_DBD) continue;
      if (m_io) m_io->send(f, 8u + len);
      m_waitAck = true; m_t = now;
      return true;
    }
    return false;
  }
  void dumpStart(uint32_t now) {
    m_ph = DUMP; m_t = now; m_dumpN = 0; m_dumpEntries = 0; m_dumpBad = false;
    send(ubx::CLS_MGA, ubx::MGA_DBD, nullptr, 0);
  }
};

}  // namespace m10
