// ============================================================
//  nmeasky.h  -  the satellites in view, from NMEA GSV + GSA (NMEA 0183 v4.10/4.11)
//  Pure (no Arduino): fed byte by byte next to TinyGPSPlus, tested on the PC.
//
//  $xxGSV,<msgs>,<msg>,<in view>{,<prn>,<elev>,<az>,<snr>}x1..4[,<signal id>]*hh
//  $xxGSA,<mode>,<fix 1/2/3>,<prn x12>,<pdop>,<hdop>,<vdop>[,<system id>]*hh
//  Talker -> system: GP GPS (G), GL GLONASS (R), GA Galileo (E), GB/BD BeiDou (C),
//  GQ QZSS (J), GI NavIC (I). GN GSA carries the system id (1..6, same order).
//  An empty SNR field = in view but not tracked (snr -1).
// ============================================================
#pragma once
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

namespace nmeasky {

struct Sat { char sys; uint8_t prn; int8_t elev; int16_t az; int8_t snr; bool used; };

struct Sky {
  Sat  s[40];
  int  n = 0;
  int  fix = 0;          // GSA: 1 none, 2 = 2D, 3 = 3D, 0 = unknown
  float hdop = 0;        // 0 = unknown
};

class Parser {
 public:
  void feed(char c, uint32_t now) {
    if (c == '$') { m_len = 0; m_on = true; }
    if (!m_on) return;
    if (c == '\r' || c == '\n') { m_buf[m_len] = 0; m_on = false; line(now); return; }
    if (m_len < (int)sizeof(m_buf) - 1) m_buf[m_len++] = c; else m_on = false;
  }
  // what is in view now (groups older than maxAgeMs left out), the best signal first
  void get(Sky& out, uint32_t now, uint32_t maxAgeMs = 5000) const {
    out.n = 0;
    for (int g = 0; g < NG; g++) {
      const Group& G = m_g[g];
      if (!G.sys || now - G.ms > maxAgeMs) continue;
      for (int i = 0; i < G.n; i++) {
        const Sat& a = G.s[i];
        int k = 0; while (k < out.n && !(out.s[k].sys == a.sys && out.s[k].prn == a.prn)) k++;
        if (k < out.n) { if (a.snr > out.s[k].snr) out.s[k].snr = a.snr; continue; }   // a 2nd band of the same satellite
        if (out.n >= (int)(sizeof(out.s) / sizeof(out.s[0]))) break;
        out.s[out.n] = a; out.s[out.n].used = isUsed(a.sys, a.prn, now, maxAgeMs); out.n++;
      }
    }
    for (int i = 1; i < out.n; i++) {                      // insertion sort: strongest first, untracked last
      Sat t = out.s[i]; int j = i - 1;
      while (j >= 0 && out.s[j].snr < t.snr) { out.s[j + 1] = out.s[j]; j--; }
      out.s[j + 1] = t;
    }
    out.fix = now - m_gsaMs <= maxAgeMs ? m_fix : 0;
    out.hdop = now - m_gsaMs <= maxAgeMs ? m_hdop : 0;
  }

 private:
  static constexpr int NG = 8;                             // (system, signal) groups
  struct Group { char sys = 0; uint8_t sig = 0; uint32_t ms = 0; int n = 0; Sat s[24]; };
  struct Used  { char sys = 0; uint32_t ms = 0; int n = 0; uint8_t prn[12]; };
  Group m_g[NG], m_pend;                                   // m_pend: a GSV set being received
  int   m_pendNext = 0;
  Used  m_u[6];
  int   m_fix = 0; float m_hdop = 0; uint32_t m_gsaMs = 0;
  char  m_buf[100]; int m_len = 0; bool m_on = false;

  static char sysOf(const char* t) {
    if (t[0] != 'G' && t[0] != 'B') return 0;
    if (t[0] == 'B' && t[1] == 'D') return 'C';
    switch (t[1]) { case 'P': return 'G'; case 'L': return 'R'; case 'A': return 'E'; case 'B': return 'C'; case 'Q': return 'J'; case 'I': return 'I'; default: return 0; }
  }
  static char sysOfId(int id) { static const char S[] = {0, 'G', 'R', 'E', 'C', 'J', 'I'}; return id >= 1 && id <= 6 ? S[id] : 0; }
  static int hex(char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 : c >= 'a' && c <= 'f' ? c - 'a' + 10 : -1; }

  bool isUsed(char sys, uint8_t prn, uint32_t now, uint32_t maxAge) const {
    for (const Used& u : m_u) if (u.sys == sys && now - u.ms <= maxAge) for (int i = 0; i < u.n; i++) if (u.prn[i] == prn) return true;
    return false;
  }

  // split m_buf (between '$' and '*') into fields; checks the checksum
  int fields(char** f, int maxF) {
    char* star = strchr(m_buf, '*');
    if (!star || hex(star[1]) < 0 || hex(star[2]) < 0) return 0;
    uint8_t cs = 0; for (char* p = m_buf + 1; p < star; p++) cs ^= (uint8_t)*p;
    if (cs != (uint8_t)(hex(star[1]) << 4 | hex(star[2]))) return 0;
    *star = 0;
    int n = 0; char* p = m_buf + 1;
    while (n < maxF) { f[n++] = p; char* c = strchr(p, ','); if (!c) break; *c = 0; p = c + 1; }
    return n;
  }

  void line(uint32_t now) {
    if (m_len < 7) return;
    char* f[24]; int n = fields(f, 24);
    if (n < 1 || strlen(f[0]) != 5) return;
    if (!strcmp(f[0] + 2, "GSV")) gsv(f, n, now);
    else if (!strcmp(f[0] + 2, "GSA")) gsa(f, n, now);
  }

  void gsv(char** f, int n, uint32_t now) {
    char sys = sysOf(f[0]); if (!sys || n < 4) return;
    int total = atoi(f[1]), num = atoi(f[2]);
    if (total < 1 || num < 1 || num > total) return;
    int groups = (n - 4) / 4;
    uint8_t sig = ((n - 4) % 4 == 1) ? (uint8_t)strtol(f[n - 1], nullptr, 16) : 0;
    if (num == 1) { m_pend = Group(); m_pend.sys = sys; m_pend.sig = sig; m_pendNext = 1; }
    if (m_pend.sys != sys || m_pend.sig != sig || num != m_pendNext) { m_pend.sys = 0; return; }   // a lost line: drop the set
    for (int k = 0; k < groups && m_pend.n < 24; k++) {
      char** g = f + 4 + k * 4;
      if (!g[0][0]) continue;
      Sat& s = m_pend.s[m_pend.n++];
      s.sys = sys; s.prn = (uint8_t)atoi(g[0]); s.elev = g[1][0] ? (int8_t)atoi(g[1]) : -1;
      s.az = g[2][0] ? (int16_t)atoi(g[2]) : -1; s.snr = g[3][0] ? (int8_t)atoi(g[3]) : -1; s.used = false;
    }
    m_pendNext++;
    if (num == total) {                                    // the set is whole: it replaces the old one
      m_pend.ms = now;
      int slot = -1, oldest = 0;
      for (int i = 0; i < NG; i++) {
        if (m_g[i].sys == sys && m_g[i].sig == sig) { slot = i; break; }
        if (m_g[i].ms < m_g[oldest].ms || !m_g[i].sys) oldest = i;
      }
      m_g[slot >= 0 ? slot : oldest] = m_pend;
      m_pend.sys = 0;
    }
  }

  void gsa(char** f, int n, uint32_t now) {
    if (n < 18) return;
    char sys = sysOf(f[0]);
    if (n >= 19 && f[18][0]) { char s2 = sysOfId(atoi(f[18])); if (s2) sys = s2; }
    int fix = atoi(f[2]);
    if (fix >= 1 && fix <= 3) { m_fix = fix; m_gsaMs = now; }
    if (f[16][0]) m_hdop = (float)atof(f[16]);
    if (!sys) {                                            // old GN GSA, no system id: GPS 1-32, GLONASS 65-96 (u-blox)
      Used g, r; g.sys = 'G'; r.sys = 'R'; g.ms = r.ms = now;
      for (int i = 3; i < 15; i++) { int p = atoi(f[i]); if (p >= 1 && p <= 32) g.prn[g.n++] = p; else if (p >= 65 && p <= 96) r.prn[r.n++] = p; }
      store(g); store(r); return;
    }
    Used u; u.sys = sys; u.ms = now;
    for (int i = 3; i < 15; i++) if (f[i][0]) u.prn[u.n++] = (uint8_t)atoi(f[i]);
    store(u);
  }
  void store(const Used& u) {
    if (!u.n && !u.sys) return;
    int slot = 0;
    for (int i = 0; i < 6; i++) { if (m_u[i].sys == u.sys) { slot = i; break; } if (m_u[i].ms < m_u[slot].ms) slot = i; }
    m_u[slot] = u;
  }
};

}  // namespace nmeasky
