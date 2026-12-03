// ============================================================
//  scan.cpp  -  the LoRa scanner's channel list, plan and findings (see scan.h)
//
//  The channels come from the networks' own sources:
//    Meshtastic 2.7.26 (RadioInterface.cpp / MeshRadio.h): the preset's BW / SF, the frequency slot
//      freqStart + bw/2 + (djb2(preset name) % numChannels) * bw, sync word 0x2B. EU_868, UA_868,
//      EU_433, UA_433; a preset wider than the region falls back to LongFast.
//    MeshCore (platformio.ini, the default build): 869.618 MHz, BW 62.5 kHz, sync 0x12; the SF is set per
//      network (7 and 8 are the common ones), so every SF is checked.
//    LoRaWAN EU868 / EU433 (TTN frequency plan, LoRaWAN regional parameters): the three default uplink
//      channels 868.1 / 868.3 / 868.5 and 433.175 / 433.375 / 433.575, BW 125 kHz, SF7-12, sync 0x34.
// ============================================================
#include "scan.h"
#include <string.h>
#ifndef SCAN_HOST
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "psstack.h"
// a mutex, not a critical section: the node list is sorted and copied under it
static SemaphoreHandle_t s_mtx = nullptr;
static portMUX_TYPE s_initMux = portMUX_INITIALIZER_UNLOCKED;
static void lockScan() {
  if (!s_mtx) {
    SemaphoreHandle_t m = xSemaphoreCreateMutex();
    portENTER_CRITICAL(&s_initMux);
    if (!s_mtx) { s_mtx = m; m = nullptr; }
    portEXIT_CRITICAL(&s_initMux);
    if (m) vSemaphoreDelete(m);
  }
  xSemaphoreTake(s_mtx, portMAX_DELAY);
}
#define LOCK()   lockScan()
#define UNLOCK() xSemaphoreGive(s_mtx)
#else
#define LOCK()
#define UNLOCK()
#endif

namespace scan {
namespace {

using namespace foreign;

#define MT(f, bw, sf, ch) {f, bw, sf, SYNC_MESHTASTIC, P_MESHTASTIC, ch, "MT " ch}
#define MC(sf, lab)       {869.618f, 62.5f, sf, SYNC_PRIVATE, P_MESHCORE, nullptr, lab}
#define LW(f, sf, lab)    {f, 125.0f, sf, SYNC_LORAWAN, P_LORAWAN, nullptr, lab}

const Target T868[] = {
  // Meshtastic EU_868 (869.4-869.65): one 250 kHz slot, two 125 kHz ones (the slots of 2.7 and 2.8 alike, unless said)
  MT(869.525f, 250.0f, 11, "LongFast"),   MT(869.525f, 250.0f, 9, "MediumFast"), MT(869.525f, 250.0f, 10, "MediumSlow"),
  MT(869.525f, 250.0f, 8, "ShortSlow"),   MT(869.525f, 250.0f, 7, "ShortFast"),
  MT(869.4625f, 125.0f, 12, "LongSlow"),  MT(869.5875f, 125.0f, 11, "LongMod"),
  // Meshtastic UA_868 (868.0-868.6)
  MT(868.375f, 250.0f, 11, "LongFast"),   MT(868.125f, 250.0f, 9, "MediumFast"), MT(868.375f, 250.0f, 10, "MediumSlow"),
  MT(868.125f, 250.0f, 8, "ShortSlow"),   MT(868.375f, 250.0f, 7, "ShortFast"),
  MT(868.3125f, 125.0f, 12, "LongSlow"),  MT(868.1875f, 125.0f, 11, "LongMod"),
  MT(868.25f, 500.0f, 11, "LongTurbo"),   MT(868.25f, 500.0f, 7, "ShortTurbo"),
  // Meshtastic 2.8: EU_866 (865.6-867.6, its LITE presets) and EU_N_868 (869.4-869.65, NARROW presets, slot 1)
  MT(866.3f, 125.0f, 9, "LiteFast"),      MT(865.7f, 125.0f, 10, "LiteSlow"),
  MT(869.44165f, 62.5f, 7, "NarrowFast"), MT(869.44165f, 62.5f, 8, "NarrowSlow"),
  // MeshCore
  MC(7, "MC SF7"), MC(8, "MC SF8"), MC(9, "MC SF9"), MC(10, "MC SF10"), MC(11, "MC SF11"), MC(12, "MC SF12"),
  // LoRaWAN EU868 default uplink channels
  LW(868.1f, 7, "LW 868.1 SF7"), LW(868.1f, 8, "LW 868.1 SF8"), LW(868.1f, 9, "LW 868.1 SF9"),
  LW(868.1f, 10, "LW 868.1 SF10"), LW(868.1f, 11, "LW 868.1 SF11"), LW(868.1f, 12, "LW 868.1 SF12"),
  LW(868.3f, 7, "LW 868.3 SF7"), LW(868.3f, 8, "LW 868.3 SF8"), LW(868.3f, 9, "LW 868.3 SF9"),
  LW(868.3f, 10, "LW 868.3 SF10"), LW(868.3f, 11, "LW 868.3 SF11"), LW(868.3f, 12, "LW 868.3 SF12"),
  LW(868.5f, 7, "LW 868.5 SF7"), LW(868.5f, 8, "LW 868.5 SF8"), LW(868.5f, 9, "LW 868.5 SF9"),
  LW(868.5f, 10, "LW 868.5 SF10"), LW(868.5f, 11, "LW 868.5 SF11"), LW(868.5f, 12, "LW 868.5 SF12"),
};
const Target T433[] = {
  // Meshtastic EU_433 (433.0-434.0)
  MT(433.875f, 250.0f, 11, "LongFast"),   MT(433.125f, 250.0f, 9, "MediumFast"), MT(433.875f, 250.0f, 10, "MediumSlow"),
  MT(433.625f, 250.0f, 8, "ShortSlow"),   MT(433.875f, 250.0f, 7, "ShortFast"),
  MT(433.3125f, 125.0f, 12, "LongSlow"),  MT(433.6875f, 125.0f, 11, "LongMod"),
  MT(433.75f, 500.0f, 11, "LongTurbo"),   MT(433.75f, 500.0f, 7, "ShortTurbo"),
  // Meshtastic UA_433 (433.0-434.7): the slots EU_433 does not already have
  MT(434.375f, 250.0f, 11, "LongFast"),   MT(434.125f, 250.0f, 8, "ShortSlow"),  MT(433.375f, 250.0f, 7, "ShortFast"),
  MT(433.0625f, 125.0f, 12, "LongSlow"),  MT(434.25f, 500.0f, 11, "LongTurbo"),  MT(434.25f, 500.0f, 7, "ShortTurbo"),
  // Meshtastic 2.8 counts the slots by rounding (UA_433: 7 of 250 kHz, not 6) and adds MediumTurbo
  MT(434.5625f, 125.0f, 12, "LongSlow"),  MT(434.375f, 250.0f, 10, "MediumSlow"), MT(434.375f, 250.0f, 9, "MediumFast"),
  MT(433.375f, 250.0f, 8, "ShortSlow"),   MT(433.25f, 500.0f, 9, "MediumTurbo"),  MT(433.75f, 500.0f, 9, "MediumTurbo"),
  // LoRaWAN EU433 default channels
  LW(433.175f, 7, "LW 433.175 SF7"), LW(433.175f, 8, "LW 433.175 SF8"), LW(433.175f, 9, "LW 433.175 SF9"),
  LW(433.175f, 10, "LW 433.175 SF10"), LW(433.175f, 11, "LW 433.175 SF11"), LW(433.175f, 12, "LW 433.175 SF12"),
  LW(433.375f, 7, "LW 433.375 SF7"), LW(433.375f, 8, "LW 433.375 SF8"), LW(433.375f, 9, "LW 433.375 SF9"),
  LW(433.375f, 10, "LW 433.375 SF10"), LW(433.375f, 11, "LW 433.375 SF11"), LW(433.375f, 12, "LW 433.375 SF12"),
  LW(433.575f, 7, "LW 433.575 SF7"), LW(433.575f, 8, "LW 433.575 SF8"), LW(433.575f, 9, "LW 433.575 SF9"),
  LW(433.575f, 10, "LW 433.575 SF10"), LW(433.575f, 11, "LW 433.575 SF11"), LW(433.575f, 12, "LW 433.575 SF12"),
};
constexpr int N868 = sizeof(T868) / sizeof(T868[0]), N433 = sizeof(T433) / sizeof(T433[0]);
constexpr int NMAX = N868 > N433 ? N868 : N433;

const Target* list(int band) { return band == B433 ? T433 : T868; }
int count(int band) { return band == B433 ? N433 : N868; }

// The plan. One module hears one channel at a time, and a packet only from its preamble on (a check, CAD,
// that lands in the middle of a packet is too late to receive it). Nearly every node of a network sits on its
// default channel and sends once in minutes. So the module watches those channels (the primary ones:
// Meshtastic LongFast EU and UA, MeshCore EU; a channel where a packet was read too, while the checks fit)
// by checking each of them again before a preamble that began just after its last check is over: a preamble
// is found while it lasts, and the module receives the packet from there. The other channels get a check
// now and then: in the gaps, else at most SIDE_GAP_MS apart and 1/SIDE_SHARE of the time; a yes there gets
// one listening slice. A very loud node (next to the device) also makes checks on other channels say yes:
// those are its echoes, so with one around its channel is checked first.
constexpr uint32_t FOCUS_MS = 2000;       // one listening slice on the chosen channel
constexpr uint32_t SIDE_GAP_MS = 300;     // a check of another channel that does not fit the gaps: at most this often,
constexpr int SIDE_SHARE = 16;            // and at most 1/16 of the time
constexpr uint32_t LEARN_MS = 15UL * 60000; // a channel with a packet this recent is watched
constexpr uint32_t ECHO_MS = 1500;        // the loud node's channel said yes this recently: a yes elsewhere is likely its echo
constexpr int16_t STRONG_RSSI = -50;      // a node this loud (next to the device) makes checks elsewhere say yes
constexpr uint32_t BUSY_MS = 250;         // a check found LoRa but no preamble came (the middle of a packet): skip it this long
constexpr uint32_t PROBE_GAP_MS = 20000;  // at most one listening slice for a check this often (all channels)
constexpr uint32_t PROBE_MS = 1500;       // that slice
constexpr uint32_t SLICE_GAP_MS = 30000;  // a channel with packets but too short a preamble to watch: a slice this often
constexpr uint32_t SLICE_MS = 2000;
constexpr int MIN_WIN_MS = 25;            // a channel can be watched when its window is at least this
constexpr int MAXL = 8;                   // channels watched (primary + learned)
constexpr float MAX_LOAD = 1.0f;          // learned channels are watched while all the checks take at most this share

struct BandState {
  bool on = false;
  int  focus = -1;
  int  pos = 0;                           // the next other channel to check
  uint32_t sweeps = 0, onMs = 0;
  int  probe = -1;                        // a channel whose check found LoRa: one slice there next
  uint32_t probeAt = 0;                   // when the last such slice was
  uint32_t sideAt = 0;                    // when the next check that does not fit a gap may be (0 = now)
  uint32_t sliceAt = 0; int slicePos = 0;
  int  verify = -1, verifyFor = -1;       // a yes on verifyFor with a very loud node on verify: check verify first
  int  catchNext = -1;                    // verify said no: receive on this one now
  bool altDone = false;                   // catchNext is the other loud node's channel (no further one)
  bool inAlt = false;                     // the receive asked for last is that one
  int  stepMs = STEP_MS;                  // how long a check takes on top of its symbols (measured)
  int  step8 = STEP_MS * 8;               // its running average, x8
  int  stepT = -1; uint32_t stepAt = 0;   // the check asked for last, and when
  Activity act[NMAX];
  uint32_t chkMs[NMAX] = {};              // when it was last checked (watched channels)
  uint32_t hitMs[NMAX] = {};              // when a check last found LoRa there
  uint32_t busyMs[NMAX] = {};             // skip checks there until then
  uint32_t pktMs[NMAX] = {};              // when a packet was last read there
  uint32_t strongMs[NMAX] = {};           // when a very loud packet came there
  uint32_t probeMs[NMAX] = {};            // when it last got a slice for a check
};
BandState s_b[BAND_N];

#ifndef SCAN_HOST
Node (&s_nodes)[MAX_NODES] = psArray<Node, MAX_NODES>();
Heard (&s_heard)[MAX_HEARD] = psArray<Heard, MAX_HEARD>();
#else
Node s_nodes[MAX_NODES];
Heard s_heard[MAX_HEARD];
#endif
int s_nodeN = 0;
int s_heardN = 0, s_heardPos = 0;

int findTarget(int band, const char* label, float f) {
  for (int i = 0; i < count(band); i++) {
    const Target& t = list(band)[i];
    if (!strcmp(t.label, label) && t.freq > f - 0.0005f && t.freq < f + 0.0005f) return i;
  }
  return -1;
}
// the primary channels, most used first
int primaries(int band, int* out) {
  int n = 0, c;
  auto add = [&](const char* l, float f) { if ((c = findTarget(band, l, f)) >= 0) out[n++] = c; };
  if (band == B868) {
    add("MT LongFast", 869.525f);         // Meshtastic EU_868 default
    add("MT LongFast", 868.375f);         // Meshtastic UA_868 default
    add("MC SF8", 869.618f);              // MeshCore EU / UK default
  } else {
    add("MT LongFast", 433.875f);         // Meshtastic EU_433 default
    add("MT LongFast", 434.375f);         // Meshtastic UA_433 default
  }
  return n;
}
bool recent(const BandState& b, int c, uint32_t now) { return b.pktMs[c] && now - b.pktMs[c] <= LEARN_MS; }
float symMs(const Target& t) { return (float)(1 << t.sf) / t.bw; }
// how long a check takes (with setting the channel), and how long after one the next must start so that a
// preamble that began just after it is still found with enough of it left to receive the packet
// (step = the time around the check itself, measured: see onCad)
int costMs(const Target& t, int step) { return (int)(cadSymbols(t) * symMs(t) + 0.999f) + step; }
int windowMs(const Target& t, int step) { return (int)((preamble(t) - LOCK_SYMBOLS - cadSymbols(t)) * symMs(t)) - step; }
bool inSet(const int* set, int n, int c) { for (int k = 0; k < n; k++) if (set[k] == c) return true; return false; }
// the watched channels: the primary ones, then those where a packet was read lately (if they can be watched)
int watchSet(const BandState& b, int band, uint32_t now, int* out) {
  int n = primaries(band, out);
  // a learned channel only while the checks still fit: each watched one takes cost/window of the time
  float load = 0;
  for (int k = 0; k < n; k++) load += (float)costMs(list(band)[out[k]], b.stepMs) / windowMs(list(band)[out[k]], b.stepMs);
  for (int c = 0; c < count(band) && n < MAXL; c++) {
    if (!recent(b, c, now) || inSet(out, n, c)) continue;
    int w = windowMs(list(band)[c], b.stepMs);
    if (w < MIN_WIN_MS) continue;
    float l = (float)costMs(list(band)[c], b.stepMs) / w;
    if (load + l > MAX_LOAD) continue;
    load += l; out[n++] = c;
  }
  return n;
}
// a very loud node (next to the device) on this channel lately
bool loud(const BandState& b, int c, uint32_t now) { return b.strongMs[c] && now - b.strongMs[c] <= LEARN_MS; }

// the same node? A LoRaWAN join request (DevEUI) and data frames (DevAddr) are kept apart: two numbering spaces
bool same(const Node& n, uint8_t proto, uint32_t id, uint8_t kind, uint64_t eui) {
  if (n.proto != proto || n.id != id) return false;
  if (proto != foreign::P_LORAWAN) return true;
  bool j = kind == foreign::K_LW_JOIN;
  return (n.kind == foreign::K_LW_JOIN) == j && (!j || n.eui == eui);
}
// the node record: an old one, else a free one, else the oldest (caller holds the lock)
Node* slot(uint8_t proto, uint32_t id, uint8_t kind, uint64_t eui) {
  for (int i = 0; i < s_nodeN; i++) if (same(s_nodes[i], proto, id, kind, eui)) return &s_nodes[i];
  if (s_nodeN < MAX_NODES) { Node* n = &s_nodes[s_nodeN++]; *n = Node(); return n; }
  int o = 0;
  for (int i = 1; i < MAX_NODES; i++) if (s_nodes[i].lastMs - s_nodes[o].lastMs > 0x80000000u) o = i;   // the least recent
  s_nodes[o] = Node();
  return &s_nodes[o];
}

}  // namespace

int targetCount(int band) { return band >= 0 && band < BAND_N ? count(band) : 0; }
const Target& target(int band, int i) {
  int n = targetCount(band);
  if (i < 0 || i >= n) i = 0;
  return list(band)[i];
}

Activity activity(int band, int t) {
  Activity a;
  if (band < 0 || band >= BAND_N || t < 0 || t >= count(band)) return a;
  LOCK(); a = s_b[band].act[t]; UNLOCK();
  return a;
}

void setOn(int band, bool v) {
  if (band < 0 || band >= BAND_N) return;
  LOCK();
  BandState& b = s_b[band];
  if (v && !b.on) {
    b.pos = 0; b.probe = -1; b.probeAt = 0; b.sideAt = 0; b.sliceAt = 0; b.onMs = 0; b.verify = b.verifyFor = b.catchNext = -1; b.altDone = b.inAlt = false;
    b.stepMs = STEP_MS; b.step8 = STEP_MS * 8; b.stepT = -1; b.stepAt = 0;
    for (int i = 0; i < NMAX; i++) { b.chkMs[i] = 0; b.busyMs[i] = 0; }
  }
  b.on = v;
  UNLOCK();
}
bool on(int band) { return band >= 0 && band < BAND_N && s_b[band].on; }
void setFocus(int band, int t) {
  if (band < 0 || band >= BAND_N) return;
  if (t >= count(band)) t = -1;
  LOCK();
  BandState& b = s_b[band];
  b.focus = t < 0 ? -1 : t;
  b.verify = b.verifyFor = b.catchNext = b.probe = -1; b.altDone = b.inAlt = false;
  UNLOCK();
}
int focus(int band) { return band >= 0 && band < BAND_N ? s_b[band].focus : -1; }
uint32_t sweeps(int band) { return band >= 0 && band < BAND_N ? s_b[band].sweeps : 0; }
uint32_t onSinceMs(int band) { return band >= 0 && band < BAND_N && s_b[band].on ? s_b[band].onMs : 0; }

void clear() {
  LOCK();
  for (BandState& b : s_b) {
    for (int i = 0; i < NMAX; i++) { b.act[i] = Activity(); b.chkMs[i] = b.hitMs[i] = b.busyMs[i] = b.pktMs[i] = b.strongMs[i] = b.probeMs[i] = 0; }
    b.sweeps = 0; b.probe = -1; b.probeAt = 0; b.sideAt = 0; b.sliceAt = 0; b.verify = b.verifyFor = b.catchNext = -1; b.altDone = b.inAlt = false;
  }
  s_nodeN = 0; s_heardN = 0; s_heardPos = 0;
  UNLOCK();
}

int next(int band, uint32_t now, uint32_t& listenMs) {
  listenMs = 0;
  if (band < 0 || band >= BAND_N) return -1;
  if (!now) now = 1;
  LOCK();
  BandState& b = s_b[band];
  int n = count(band);
  const Target* L = list(band);
  if (!b.onMs) b.onMs = now;
  if (b.focus >= 0 && b.focus < n) { int t = b.focus; listenMs = FOCUS_MS; UNLOCK(); return t; }
  b.inAlt = false;
  if (b.catchNext >= 0) { int t = b.catchNext; b.catchNext = -1; b.inAlt = b.altDone; b.altDone = false; listenMs = catchMs(L[t]); UNLOCK(); return t; }
  if (b.verify >= 0) { int t = b.verify; b.chkMs[t] = now; b.stepT = t; b.stepAt = now; UNLOCK(); return t; }
  int set[MAXL]; int ns = watchSet(b, band, now, set);
  // a listening slice: where a check found LoRa (now and then), or a channel with packets that cannot be watched
  if (b.probe >= 0 && (!b.probeAt || now - b.probeAt >= PROBE_GAP_MS)) {
    int t = b.probe; b.probe = -1; b.probeAt = now; b.probeMs[t] = now;
    listenMs = PROBE_MS; UNLOCK(); return t;
  }
  b.probe = -1;
  if (now - b.sliceAt >= SLICE_GAP_MS || !b.sliceAt) {
    for (int k = 0; k < n; k++) {
      int c = (b.slicePos + k) % n;
      if (recent(b, c, now) && !inSet(set, ns, c)) {
        b.slicePos = (c + 1) % n; b.sliceAt = now;
        listenMs = SLICE_MS; UNLOCK(); return c;
      }
    }
    b.sliceAt = now;
  }
  // the watched channel whose check is due first
  int best = -1; int32_t due = 0;
  for (int k = 0; k < ns; k++) {
    int c = set[k];
    if ((int32_t)(b.busyMs[c] - now) > 0) continue;
    int32_t d = b.chkMs[c] ? (int32_t)(b.chkMs[c] + windowMs(L[c], b.stepMs) - now) : -1000000 + k;
    if (best < 0 || d < due) { best = c; due = d; }
  }
  // another channel: when it fits before that, else at most every SIDE_GAP_MS
  int side = -1;
  for (int k = 0; k < n; k++) {
    int c = (b.pos + k) % n;
    if (!inSet(set, ns, c) && (int32_t)(b.busyMs[c] - now) <= 0) { side = c; break; }
  }
  if (side >= 0) {
    // it fits when, after it, every watched channel can still be checked in time (earliest due first)
    bool fits = true;
    int32_t ds[MAXL], cs[MAXL]; int nd = 0;
    for (int k = 0; k < ns; k++) {
      int c = set[k];
      if ((int32_t)(b.busyMs[c] - now) > 0) continue;
      int32_t d = b.chkMs[c] ? (int32_t)(b.chkMs[c] + windowMs(L[c], b.stepMs) - now) : -1000000;
      int j = nd++;
      while (j > 0 && ds[j - 1] > d) { ds[j] = ds[j - 1]; cs[j] = cs[j - 1]; j--; }
      ds[j] = d; cs[j] = costMs(L[c], b.stepMs);
    }
    int32_t acc = costMs(L[side], b.stepMs);
    for (int k = 0; k < nd && fits; k++) { if (ds[k] < acc) fits = false; acc += cs[k]; }
    if (fits || !b.sideAt || (int32_t)(now - b.sideAt) >= 0) {
      if (!fits) {
        uint32_t w = (uint32_t)costMs(L[side], b.stepMs) * SIDE_SHARE;
        b.sideAt = now + (w > SIDE_GAP_MS ? w : SIDE_GAP_MS); if (!b.sideAt) b.sideAt = 1;
      }
      if (side < b.pos) b.sweeps++;
      b.pos = side + 1; if (b.pos >= n) { b.pos = 0; b.sweeps++; }
      b.stepT = side; b.stepAt = now;
      UNLOCK(); return side;
    }
  }
  if (best < 0) best = set[0];
  b.chkMs[best] = now; b.stepT = best; b.stepAt = now;
  UNLOCK(); return best;
}

bool onCad(int band, int t, bool found, uint32_t now) {
  if (band < 0 || band >= BAND_N || t < 0 || t >= count(band)) return false;
  if (!now) now = 1;
  LOCK();
  BandState& b = s_b[band];
  int pri[MAXL]; int np = primaries(band, pri);
  if (b.stepT == t && b.stepAt && inSet(pri, np, t)) {  // how long the step took beyond the check's symbols
    int over = (int)(now - b.stepAt) - (int)(cadSymbols(list(band)[t]) * symMs(list(band)[t]));
    if (over < 1) over = 1;
    if (over > 40) over = 40;
    b.step8 += over - b.step8 / 8;
    b.stepMs = (b.step8 + 4) / 8;
    if (b.stepMs < 2) b.stepMs = 2;
  }
  b.stepT = -1;
  if (b.verify == t) {                                   // the check of the loud node's channel
    int f = b.verifyFor; b.verify = b.verifyFor = -1;
    if (!found && f >= 0) {                              // it is quiet: the next loud one, else the yes was real
      int set[MAXL]; int ns = watchSet(b, band, now, set);
      int k = 0; while (k < ns && set[k] != t) k++;
      for (k++; k < ns; k++) {
        int d = set[k];
        if (d != f && loud(b, d, now) && (int32_t)(b.busyMs[d] - now) <= 0) { b.verify = d; b.verifyFor = f; UNLOCK(); return false; }
      }
      b.catchNext = f; UNLOCK(); return false;
    }
    if (found) {                                         // it was that one: receive there
      b.act[t].cad++; b.act[t].lastMs = now; b.hitMs[t] = now;
      UNLOCK(); return true;
    }
  }
  if (!found) { UNLOCK(); return false; }
  Activity& a = b.act[t];
  a.cad++; a.lastMs = now;
  int set[MAXL]; int ns = watchSet(b, band, now, set);
  // an echo? Only a very loud node (next to the device) makes checks elsewhere say yes: a yes on its channel
  // a moment ago, or that channel in the middle of a packet, means this one is likely its echo; else, with
  // such a node around, its channel is checked first
  // (when this channel has a loud node itself, it is received at once: a miss there tries the other one)
  bool echo = false;
  for (int k = 0; k < ns && !echo; k++) {
    int d = set[k];
    if (d == t || !loud(b, d, now)) continue;
    if ((b.hitMs[d] && now - b.hitMs[d] < ECHO_MS) || (int32_t)(b.busyMs[d] - now) > 0) { echo = true; continue; }
    if (loud(b, t, now)) continue;
    echo = true;
    b.verify = d; b.verifyFor = t;
    break;
  }
  b.hitMs[t] = now;
  if (!echo && !inSet(set, ns, t) && b.probe < 0 && (!b.probeMs[t] || now - b.probeMs[t] > PROBE_GAP_MS)) b.probe = t;
  UNLOCK();
  return !echo;
}

void onMiss(int band, int t, uint32_t now) {
  if (band < 0 || band >= BAND_N || t < 0 || t >= count(band)) return;
  if (!now) now = 1;
  LOCK();
  BandState& b = s_b[band];
  b.busyMs[t] = now + BUSY_MS;
  // a loud node's channel said yes but brought no preamble: likely the echo of the other loud node, whose
  // preamble may still be on: receive there now (once)
  bool alt = b.inAlt; b.inAlt = false;
  if (!alt && b.catchNext < 0 && loud(b, t, now) && b.hitMs[t] && now - b.hitMs[t] < 1000) {
    int set[MAXL]; int ns = watchSet(b, band, now, set);
    for (int k = 0; k < ns; k++) {
      int d = set[k];
      if (d != t && loud(b, d, now) && (int32_t)(b.busyMs[d] - now) <= 0) { b.catchNext = d; b.altDone = true; break; }
    }
  }
  UNLOCK();
}

void onPacket(int band, int t, const uint8_t* p, int n, bool crcOk, int16_t rssi, float snr, uint32_t now) {
  if (band < 0 || band >= BAND_N || t < 0 || t >= count(band) || n <= 0) return;
  const Target& tg = list(band)[t];
  Heard h;
  h.ms = now ? now : 1; h.band = (uint8_t)band; h.target = (uint8_t)t; h.len = (uint8_t)(n > 255 ? 255 : n);
  h.rssi = rssi; h.snr = snr;
  bool known = crcOk && foreign::decode(p, n, tg.proto, tg.mtCh, h.f);
  if (!known) { h.f = foreign::Frame(); h.f.proto = foreign::P_LORA; }

  LOCK();
  Activity& a = s_b[band].act[t];
  a.pkts++; a.lastMs = h.ms; a.rssi = rssi; a.snr = snr;
  if (known) s_b[band].pktMs[t] = h.ms;                 // a packet this network's way: watch it from now on
  if (crcOk && rssi >= STRONG_RSSI) s_b[band].strongMs[t] = h.ms;
  s_heard[s_heardPos] = h; s_heardPos = (s_heardPos + 1) % MAX_HEARD; if (s_heardN < MAX_HEARD) s_heardN++;
  // a node: a Meshtastic header (the sender's number is open), a signed MeshCore advert, a LoRaWAN device
  bool isNode = known && h.f.id && (h.f.proto == foreign::P_MESHTASTIC || h.f.decoded);
  if (isNode) {
    Node* nd = slot(h.f.proto, h.f.id, h.f.kind, h.f.eui);
    if (!nd->count) { nd->proto = h.f.proto; nd->id = h.f.id; nd->firstMs = h.ms; }
    nd->count++; nd->lastMs = h.ms; nd->rssi = rssi; nd->snr = snr;
    nd->band = (uint8_t)band; nd->target = (uint8_t)t;
    nd->lastWhat = h.f.what; nd->lastDecoded = h.f.decoded;
    if (h.f.hops >= 0) nd->hops = h.f.hops;
    if (h.f.eui) nd->eui = h.f.eui;
    if (h.f.kind && !(nd->count > 1 && h.f.kind == foreign::K_LW_DOWN)) nd->kind = h.f.kind;   // a downlink to a device seen sending stays that device
    if (h.f.defaultKey) nd->defaultKey = true;
    if (h.f.proto == foreign::P_MESHTASTIC) { nd->chHash = h.f.chHash; nd->direct = h.f.chHash == 0 && h.f.to != 0xFFFFFFFFu; }
    if (h.f.name[0]) memcpy(nd->name, h.f.name, sizeof(nd->name));
    if (h.f.shortName[0]) memcpy(nd->shortName, h.f.shortName, sizeof(nd->shortName));
    if (h.f.hasPos) { nd->hasPos = true; nd->latE7 = h.f.latE7; nd->lonE7 = h.f.lonE7; }
  }
  UNLOCK();
}

int nodeCount() { return s_nodeN; }
int posCount() { LOCK(); int n = 0; for (int i = 0; i < s_nodeN; i++) n += s_nodes[i].hasPos; UNLOCK(); return n; }

bool node(int i, Node& out) {
  LOCK();
  if (i < 0 || i >= s_nodeN) { UNLOCK(); return false; }
  // the i-th most recent: count how many are newer
  bool found = false;
  for (int k = 0; k < s_nodeN && !found; k++) {
    int newer = 0;
    for (int j = 0; j < s_nodeN; j++)
      if (j != k && (s_nodes[j].lastMs > s_nodes[k].lastMs || (s_nodes[j].lastMs == s_nodes[k].lastMs && j > k))) newer++;
    if (newer == i) { out = s_nodes[k]; found = true; }
  }
  UNLOCK();
  return found;
}

bool nodeById(uint8_t proto, uint32_t id, Node& out) {
  LOCK();
  for (int i = 0; i < s_nodeN; i++) if (s_nodes[i].proto == proto && s_nodes[i].id == id) { out = s_nodes[i]; UNLOCK(); return true; }
  UNLOCK();
  return false;
}

int nodes(Node* out, int max) {
  LOCK();
  int n = s_nodeN < max ? s_nodeN : max;
  for (int i = 0; i < n; i++) out[i] = s_nodes[i];
  UNLOCK();
  // newest first; of two heard in the same millisecond the later slot first (as node(i))
  for (int i = 1; i < n; i++) {
    Node t = out[i]; int j = i - 1;
    while (j >= 0 && out[j].lastMs <= t.lastMs) { out[j + 1] = out[j]; j--; }
    out[j + 1] = t;
  }
  return n;
}

int heardCount() { return s_heardN; }
bool heard(int i, Heard& out) {
  LOCK();
  if (i < 0 || i >= s_heardN) { UNLOCK(); return false; }
  out = s_heard[(s_heardPos - 1 - i + MAX_HEARD) % MAX_HEARD];
  UNLOCK();
  return true;
}

}  // namespace scan
