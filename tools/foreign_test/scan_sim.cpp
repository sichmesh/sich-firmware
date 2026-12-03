// Time simulation of the LoRa scanner (src/scan.cpp, the real plan) against nodes of other networks on the air.
//
// The radio is modelled the way lora_mesh.cpp scanStep() drives it:
//   - each step sets the channel (2 ms, plus Cfg::extra for a slower radio);
//   - a check (CAD) lasts cadSymbols() + 1 ms; it finds a packet of the same channel that covers at least half
//     of it (90%, 99% for a loud one); with probability falseCad it also says yes while a very loud packet (a
//     node next to the device, over -50 dBm) is on the air on another channel: what the first test on the
//     device showed; with probability noise it says yes on nothing;
//   - after a yes, 2 ms to start receiving, then the module receives for catchMs(): a preamble is found 4
//     symbols after the receiving and the preamble overlap, if then at least LOCK_SYMBOLS of it (not counting
//     its sync) are left, and that packet is received to its end; with probability falsePre a yes without a
//     packet also brings a "preamble", and the module waits (preamble + 14.25 symbols) for a header that never
//     comes;
//   - a listening slice receives every packet whose preamble it finds that way before its end.
// The nodes send at random times around their period, each its own preamble (scan::preamble()).
// Checked: how many packets were received, and when each node was first heard.
//
// g++ -O2 -DSCAN_HOST -Isrc -Itools/foreign_test ... (tools/run_host_tests.sh)
#include "scan.h"
#pragma GCC diagnostic ignored "-Wunused-variable"
#include "expected.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <vector>
#include <algorithm>

using namespace scan;

static double airMs(const Target& t, int len, int cr, int pre) {   // LoRa airtime, explicit header, CRC on, CR 4/cr
  double tsym = (double)(1 << t.sf) / t.bw;
  int de = tsym > 16.0 ? 1 : 0;
  double num = 8.0 * len - 4.0 * t.sf + 28 + 16;
  int nPay = 8 + (int)fmax(ceil(num / (4.0 * (t.sf - 2 * de))) * cr, 0.0);
  return (pre + 4.25) * tsym + nPay * tsym;
}
static int findT(int band, const char* label, float f) {
  for (int i = 0; i < targetCount(band); i++) if (!strcmp(target(band, i).label, label) && fabsf(target(band, i).freq - f) < 0.0005f) return i;
  return -1;
}
static bool sameChannel(const Target& a, const Target& b) {
  return fabsf(a.freq - b.freq) < 0.0005f && a.bw == b.bw && a.sf == b.sf && a.sync == b.sync;
}

struct Tx { const char* name; int t; double periodS; const uint8_t* pkt; int len; int cr; int rssi;
            int sent = 0, got = 0; double first = -1; double next = 0; };
struct Pkt { int tx; double start, end, preEnd; };

static double rnd() { return rand() / (RAND_MAX + 1.0); }

struct Cfg {
  double falseCad = 0;    // a check says yes while a loud packet is on the air on another channel
  double falsePre = 0;    // after a yes without a packet, a "preamble" that brings no header
  double noise = 0;       // a check says yes on nothing at all
  double extra = 0;       // the radio takes this much longer per step (the plan measures its steps)
};
static std::vector<Tx> run(const char* title, int band, std::vector<Tx> txs, double minutes, const Cfg& cf,
                           unsigned seed, bool quiet = false) {
  srand(seed);
  clear(); setOn(band, false); setOn(band, true);
  std::vector<Pkt> air;
  std::vector<double> share(targetCount(band), 0.0);
  std::vector<char> hitReal(targetCount(band), 0);   // was the yes that the plan sent a catch for real
  for (auto& x : txs) x.next = rnd() * x.periodS * 1000;
  double now = 0, endT = minutes * 60000;
  auto emit = [&](double until) {                         // packets that start before 'until'
    for (size_t i = 0; i < txs.size(); i++)
      while (txs[i].next < until) {
        const Target& tg = target(band, txs[i].t);
        int pre = preamble(tg);
        double a = airMs(tg, txs[i].len, txs[i].cr, pre), tsym = (double)(1 << tg.sf) / tg.bw;
        air.push_back({(int)i, txs[i].next, txs[i].next + a, txs[i].next + (pre + 4.25) * tsym});
        txs[i].sent++;
        txs[i].next += txs[i].periodS * 1000 * (0.75 + 0.5 * rnd());
      }
  };
  auto got = [&](const Pkt& p, int ti) {
    Tx& x = txs[p.tx];
    onPacket(band, ti, x.pkt, x.len, true, (int16_t)x.rssi, 5, (uint32_t)p.end);
    x.got++; if (x.first < 0) x.first = p.end / 1000;
  };
  // the first packet of channel tg whose preamble is found by a receive started at t0, found by 'until'
  auto lockable = [&](const Target& tg, double tsym, double t0, double until) {
    int bi = -1;
    for (size_t k = 0; k < air.size(); k++) {
      const Pkt& p = air[k];
      if (!sameChannel(target(band, txs[p.tx].t), tg)) continue;
      double det = std::max(t0, p.start) + 4 * tsym;     // LOCK_SYMBOLS of the preamble itself (not its sync) left
      if (det > p.start + (preamble(tg) - LOCK_SYMBOLS + 4) * tsym || det > until) continue;
      if (bi < 0 || p.start < air[bi].start) bi = (int)k;
    }
    return bi;
  };
  while (now < endT) {
    uint32_t listen = 0;
    int ti = next(band, (uint32_t)now, listen);
    const Target& tg = target(band, ti);
    double tsym = (double)(1 << tg.sf) / tg.bw;
    double t0 = now;
    now += 2 + cf.extra;
    bool isCatch = false, real = false;
    if (!listen) {
      double cad = tsym * cadSymbols(tg) + 1;
      emit(now + cad + 3000);
      bool found = false;
      for (auto& p : air) {                              // the packet covers at least half of the check
        if (p.end < now + cad / 2 || p.start > now + cad / 2) continue;
        if (sameChannel(target(band, txs[p.tx].t), tg)) { if (rnd() < (txs[p.tx].rssi > -50 ? 0.99 : 0.9)) found = real = true; }
        else if (txs[p.tx].rssi > -50 && rnd() < cf.falseCad) found = true;
      }
      if (rnd() < cf.noise) found = true;
      now += cad;
      hitReal[ti] = real;
      if (!onCad(band, ti, found, (uint32_t)now)) { share[ti] += now - t0; continue; }
      listen = catchMs(tg); isCatch = true;
      now += 2;                                          // the result, standby, the receive started
    } else if (listen == catchMs(tg)) isCatch = true, real = hitReal[ti];   // a catch the plan asked for (after a check elsewhere)
    // receive until 'end'; a packet whose preamble was found by then is kept to its end
    double s0 = now, end = now + listen;
    emit(end + 3000);
    int n = 0;
    for (;;) {
      int bi = lockable(tg, tsym, s0, end);
      if (bi < 0) break;
      Pkt p = air[bi];
      got(p, ti); n++;
      s0 = p.end;
      if (p.end >= end) { end = p.end; break; }
    }
    if (isCatch && !n) {
      if (!real && rnd() < cf.falsePre) end += (preamble(tg) + 4.25 + 10) * tsym + 2;   // a "preamble" that brings no header
      onMiss(band, ti, (uint32_t)end);
    }
    share[ti] += end - t0;
    now = end + 1;
    air.erase(std::remove_if(air.begin(), air.end(), [&](const Pkt& p) { return p.end < now - 60000; }), air.end());
  }
  if (quiet) return txs;
  printf("%s (%.0f min, false checks %.0f%%, false preambles %.0f%%, noise %.1f%%, slower %.0f ms)\n", title, minutes,
         cf.falseCad * 100, cf.falsePre * 100, cf.noise * 100, cf.extra);
  printf("  full rounds of the other channels: %u (%.1f per min)\n  time: ", sweeps(band), sweeps(band) / minutes);
  for (int i = 0; i < targetCount(band); i++) if (share[i] / endT > 0.02) printf("%s %.4g %.0f%%  ", target(band, i).label, target(band, i).freq, 100 * share[i] / endT);
  printf("\n");
  for (auto& x : txs)
    printf("  %-38s sent %4d  received %4d (%3.0f%%)  first heard %s%.0f s\n", x.name, x.sent, x.got,
           x.sent ? 100.0 * x.got / x.sent : 0, x.first < 0 ? "never " : "after ", x.first < 0 ? 0 : x.first);
  return txs;
}

static int good = 0, bad = 0;
#define EXPECT(c, what) do { if (c) good++; else { bad++; printf("FAIL %s\n", what); } } while (0)

struct Sum { int sent = 0, got = 0; double firstMax = 0; int never = 0; };
static void add(Sum& m, const Tx& x) {
  m.sent += x.sent; m.got += x.got;
  if (x.first < 0) m.never++; else if (x.first > m.firstMax) m.firstMax = x.first;
}
static void show(const char* what, const Sum& m) {
  printf("    %-40s %3.0f%% received, first heard by %4.0f s, never %d\n", what, m.sent ? 100.0 * m.got / m.sent : 0, m.firstMax, m.never);
}

static bool verbose = false;
static const int SEEDS = 10;
// runs a scene SEEDS times, prints each node's share of received packets and the latest first hearing
static std::vector<Sum> scene(const char* title, int band, const std::vector<Tx>& txs, const Cfg& cf) {
  std::vector<Sum> m(txs.size());
  for (unsigned seed = 1; seed <= SEEDS; seed++) {
    std::vector<Tx> r = run(title, band, txs, 30, cf, seed, !verbose);
    for (size_t i = 0; i < r.size(); i++) add(m[i], r[i]);
  }
  printf("  %s\n", title);
  for (size_t i = 0; i < txs.size(); i++) show(txs[i].name, m[i]);
  return m;
}
static double pc(const Sum& m) { return m.sent ? 100.0 * m.got / m.sent : 0; }

int main(int argc, char** argv) {
  verbose = argc > 1;
  int lfEU = findT(B868, "MT LongFast", 869.525f), lfUA = findT(B868, "MT LongFast", 868.375f);
  int mfEU = findT(B868, "MT MediumFast", 869.525f), mc8 = findT(B868, "MC SF8", 869.618f);
  int lw = findT(B868, "LW 868.1 SF9", 868.1f);
  int lf433 = findT(B433, "MT LongFast", 433.875f), lfUA433 = findT(B433, "MT LongFast", 434.375f);
  const int NI = (int)sizeof(MT_NODEINFO), NP = (int)sizeof(MT_POSITION), NA = (int)sizeof(MC_ADVERT);
  Tx bench = {"LongFast EU, next to the device, 3 min", lfEU, 180, MT_NODEINFO, NI, 5, -15};
  Tx benchMC = {"MeshCore, next to the device, 5 min", mc8, 300, MC_ADVERT, NA, 8, -20};
  std::vector<Tx> world = {
    {"LongFast EU, every 60 s", lfEU, 60, MT_NODEINFO, NI, 5, -95},
    {"LongFast EU, every 15 min", lfEU, 900, MT_POSITION, NP, 5, -95},
    {"LongFast UA, every 5 min", lfUA, 300, MT_NODEINFO, NI, 5, -95},
    {"MeshCore advert, every 5 min", mc8, 300, MC_ADVERT, NA, 8, -95},
    {"MediumFast EU, every 2 min", mfEU, 120, MT_MEDIUM, (int)sizeof(MT_MEDIUM), 5, -95},
    {"LoRaWAN 868.1 SF9, every 60 s", lw, 60, LW_UP, (int)sizeof(LW_UP), 5, -95},
  };
  // the radio as expected: a loud node's echoes on 30% of the checks, 30% of those bring a false preamble,
  // 0.5% of all checks say yes on nothing
  Cfg nom; nom.falseCad = 0.3; nom.falsePre = 0.3; nom.noise = 0.005;
  Cfg hard = nom; hard.falseCad = 0.6; hard.noise = 0.02;
  Cfg slow = nom; slow.extra = 3;
  for (int pass = 0; pass < 3; pass++) {
    const Cfg& cf = pass == 0 ? nom : pass == 1 ? slow : hard;
    printf("%s: echoes %.0f%%, false preambles %.0f%%, noise %.1f%%, %.0f ms slower; %d runs of 30 min\n",
           pass == 0 ? "the radio as expected" : pass == 1 ? "a slower radio" : "a noisy radio",
           cf.falseCad * 100, cf.falsePre * 100, cf.noise * 100, cf.extra, SEEDS);
    std::vector<Sum> a = scene("A. one node next to the device", B868, {bench}, cf);
    std::vector<Sum> b = scene("B. a neighbourhood", B868, world, cf);
    std::vector<Tx> both = world; both.insert(both.begin(), bench);
    std::vector<Sum> c = scene("C. the neighbourhood and a node next to the device", B868, both, cf);
    std::vector<Sum> d = scene("D. two nodes next to the device", B868,
                               {bench, benchMC, {"LongFast UA, every 5 min", lfUA, 300, MT_NODEINFO, NI, 5, -95}}, cf);
    std::vector<Sum> e = scene("E. a busy LongFast EU", B868,
                               {{"LongFast EU, every 5 s", lfEU, 5, MT_POSITION, NP, 5, -95}, world[2], world[3]}, cf);
    std::vector<Sum> f = scene("F. 433 MHz", B433,
                               {{"LongFast EU_433, every 3 min", lf433, 180, MT_NODEINFO, NI, 5, -95},
                                {"LongFast UA_433, every 3 min", lfUA433, 180, MT_NODEINFO, NI, 5, -95}}, cf);
    if (pass == 2) continue;                              // the noisy radio: printed only
    double lo = pass == 0 ? 0 : 5;                        // the slower radio: 5 points less
    EXPECT(pc(a[0]) >= 85 - lo && a[0].never == 0 && a[0].firstMax < 400, "A: the node next to the device");
    EXPECT(pc(b[0]) >= 80 - lo && b[0].never == 0 && b[0].firstMax < 240, "B: LongFast EU every 60 s");
    EXPECT(pc(b[2]) >= 70 - lo && b[2].never == 0, "B: LongFast UA");
    EXPECT(pc(b[3]) >= 70 - lo && b[3].never == 0, "B: MeshCore");
    EXPECT(pc(c[0]) >= 80 - lo && pc(c[3]) >= 60 - lo && pc(c[4]) >= 60 - lo, "C: the node next to the device, UA, MeshCore");
    // two loud nodes: every yes elsewhere first checks both their channels, which costs a quiet UA much
    EXPECT(pc(d[0]) >= 60 - lo && pc(d[1]) >= 60 - lo && pc(d[2]) >= 35 - lo, "D: two nodes next to the device, UA");
    EXPECT(pc(e[0]) >= 80 - lo && pc(e[1]) >= 60 - lo && pc(e[2]) >= 60 - lo, "E: a busy LongFast EU, UA, MeshCore");
    EXPECT(pc(f[0]) >= 80 - lo && pc(f[1]) >= 80 - lo, "F: 433 MHz");
  }
  printf("%d checks, %d failed\n", good + bad, bad);
  return bad ? 1 : 0;
}
