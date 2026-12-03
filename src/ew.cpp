// ============================================================
//  ew.cpp  -  see ew.h
// ============================================================
#include "ew.h"
#include "psstack.h"
#include "config.h"
#include <Arduino.h>
#include <Preferences.h>
#include <esp_heap_caps.h>
#include <time.h>
#include "lora_mesh.h"
#include "chat.h"
#include "gps.h"
#include "sos.h"

namespace ew {
namespace {

portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

constexpr uint32_t SAMPLE_MS = 2000;
constexpr int   WIN_N = 64;
constexpr float JAM_DB = 15, SUS_DB = 7, CLR_DB = 5;
// An absolute level counts only when it is far above any receiver's own noise: the E22 modules
// have an LNA in front of the chip, so a quiet room can already read -95..-85 dBm (with the old
// -90 dBm limit such a room showed JAMMING at +0 dB). Real jamming is caught by the rise over
// the learned quiet level (+15 dB).
constexpr float JAM_ABS = -60;
constexpr uint32_t ALERT_GAP_MS = 5UL * 60 * 1000;   // one JAMMING alert per band per 5 min (no flapping alerts)
constexpr uint32_t QUIET_SAVE_MS = 10UL * 60 * 1000; // the quiet level is kept in flash after 10 min of CLEAR
constexpr uint32_t LOUD_SAVE_MS  = 60UL * 60 * 1000; // ...a level far above the remembered one only after 60 min
constexpr uint32_t LOUD_HOLD_MS  = 10UL * 60 * 1000; // louder than remembered at start-up: SUSPECT for up to 10 min
constexpr uint32_t WF868_MAX_MS = 120000;     // the 868 sweep gives the radio back after 2 min

struct BandState {
  float    win[WIN_N]; int winN = 0;           // raw readings since the last sample
  float    hist[HIST_N]; int histN = 0;
  float    last = 0; bool have = false;
  float    base = 0; bool haveBase = false;
  uint8_t  st = NODATA;
  int      jamCnt = 0, susCnt = 0, clrCnt = 0, noJamCnt = 0;
  uint32_t lastRaw = 0;                         // millis() of the last reading
  float    base0 = 0;                           // the first learned quiet level (the baseline may not creep far above it)
  uint32_t louderT = 0;                         // at start-up the channel was far louder than its remembered quiet level (millis, 0 = no)
};
BandState (&s_b)[BAND_N] = psArray<BandState, BAND_N>();

// waterfall
struct Wf { int8_t* rows = nullptr; int bins = 0, head = 0, n = 0; float f0 = 0, step = 0; float avg[140], peak[140]; uint32_t seq = 0; };
Wf (&s_wf)[BAND_N] = psArray<Wf, BAND_N>();
float s_peak433 = -127, s_peakF = 0; int s_busy433 = 0;

bool     s_wf868 = false; uint32_t s_wf868T0 = 0; const char* s_wf868Why = "";
bool     s_alerts = true;
int      s_alertQ[4]; int s_aqH = 0, s_aqT = 0;
uint32_t s_nextSample = 0, s_ownSeq = 0;
float    s_lastFreq = 0, s_lastBw = 0;            // the 868 baseline belongs to one channel
uint32_t s_lastAlert[BAND_N] = {0, 0};             // millis() of the last JAMMING alert per band
uint32_t s_clearSince[BAND_N] = {0, 0};            // CLEAR since (for saving the quiet level)
float    s_savedQuiet[BAND_N] = {0, 0};            // quiet level from flash (0 = none) for the current channel

// the quiet level of a band, remembered across restarts (868: for its channel)
const char* quietKey(int band) { return band == B868 ? "q868" : "q433"; }
float channelTag(int band) { return band == B868 ? mesh::freqMHz() * 1000 + mesh::bwKHz() : 433; }
void loadQuiet(int band) {
  Preferences p; p.begin("ew", true);
  float tag = p.getFloat(band == B868 ? "q868t" : "q433t", 0), q = p.getFloat(quietKey(band), 0);
  p.end();
  s_savedQuiet[band] = (tag == channelTag(band) && q < -60 && q > -140) ? q : 0;
}
void saveQuiet(int band, float q) {
  Preferences p; p.begin("ew", false);
  p.putFloat(quietKey(band), q); p.putFloat(band == B868 ? "q868t" : "q433t", channelTag(band));
  p.end();
  s_savedQuiet[band] = q;
}

struct LogE { uint32_t utc, ms; char t[56]; };
constexpr int LOG_N = 40;
LogE (&s_log)[LOG_N] = psArray<LogE, LOG_N>(); int s_logN = 0, s_logHead = 0;

const char* bandName(int b) { return b == B868 ? "868" : "433"; }

int cmpf(const void* a, const void* b) { float x = *(const float*)a, y = *(const float*)b; return x < y ? -1 : x > y; }
float percentile(float* v, int n, float q) {
  qsort(v, n, sizeof(float), cmpf);
  int i = (int)(q * (n - 1) + 0.5f); return v[i < 0 ? 0 : (i >= n ? n - 1 : i)];
}

void push(int band, float v) {                   // a raw reading (under s_mux)
  BandState& b = s_b[band];
  if (b.winN < WIN_N) b.win[b.winN++] = v; else { memmove(b.win, b.win + 1, sizeof(float) * (WIN_N - 1)); b.win[WIN_N - 1] = v; }
  b.lastRaw = millis();
}

// one sweep row from the spectrum task
void onSweep(int bandMHz, const int8_t* dbm, int n, float f0, float step) {
  int band = bandMHz == 868 ? B868 : B433;
  Wf& w = s_wf[band];
  if (!w.rows || n > 140) return;
  float tmp[140];
  portENTER_CRITICAL(&s_mux);
  if (w.bins != n) { w.bins = n; w.n = 0; w.head = 0; for (int i = 0; i < n; i++) { w.avg[i] = dbm[i]; w.peak[i] = dbm[i]; } }
  w.f0 = f0; w.step = step;
  w.head = (w.head + 1) % WF_ROWS;
  memcpy(w.rows + w.head * 140, dbm, n);
  if (w.n < WF_ROWS) w.n++;
  for (int i = 0; i < n; i++) { w.avg[i] = w.avg[i] * 0.6f + dbm[i] * 0.4f; w.peak[i] = fmaxf((float)dbm[i], w.peak[i] - 0.35f); }
  w.seq++;
  portEXIT_CRITICAL(&s_mux);
  for (int i = 0; i < n; i++) tmp[i] = dbm[i];
  if (band == B433) {
    float pk = -127, pf = f0; for (int i = 0; i < n; i++) if (dbm[i] > pk) { pk = dbm[i]; pf = f0 + i * step; }
    float med = percentile(tmp, n, 0.5f);
    portENTER_CRITICAL(&s_mux);
    s_peak433 = pk; s_peakF = pf;
    if (s_b[B433].haveBase) { int c = 0; for (int i = 0; i < n; i++) if (dbm[i] >= s_b[B433].base + JAM_DB) c++; s_busy433 = c * 100 / n; }
    push(B433, med);
    portEXIT_CRITICAL(&s_mux);
  }
  // 868 sweep rows are only for the waterfall: FSK with a narrow filter reads lower than the
  // mesh radio in LoRa, so they never feed the own-channel noise / baseline
}

void logLocked(const char* t, uint32_t utc, uint32_t ms) {      // utc / ms read before the critical section
  LogE& e = s_log[s_logHead];
  e.utc = utc; e.ms = ms;
  snprintf(e.t, sizeof(e.t), "%s", t);
  s_logHead = (s_logHead + 1) % LOG_N; if (s_logN < LOG_N) s_logN++;
}

uint32_t nowUtc() { time_t now = time(nullptr); return now > 1600000000 ? (uint32_t)now : 0; }
void resetBand(int band) { BandState& b = s_b[band]; portENTER_CRITICAL(&s_mux); b = BandState(); portEXIT_CRITICAL(&s_mux); }

// one sample per band every 2 s: percentile of the readings, baseline, state machine
void sampleBand(int band) {
  BandState& b = s_b[band];
  float v[WIN_N]; int n;
  portENTER_CRITICAL(&s_mux);
  n = b.winN; memcpy(v, b.win, n * sizeof(float)); b.winN = 0;
  portEXIT_CRITICAL(&s_mux);
  if (!n) {
    if (band == B868 && mesh::paused()) return;   // the radio is on the sweep: keep the last state
    if (b.st != NODATA && millis() - b.lastRaw > 10000) { b.st = NODATA; b.have = false; b.jamCnt = b.susCnt = b.clrCnt = 0; }
    return;
  }
  float x = percentile(v, n, 0.25f);             // LoRa bursts and short blips do not count
  b.last = x; b.have = true;
  if (b.histN < HIST_N) b.hist[b.histN++] = x; else { memmove(b.hist, b.hist + 1, sizeof(float) * (HIST_N - 1)); b.hist[HIST_N - 1] = x; }
  if (!b.haveBase && b.histN >= 10) {
    float t[HIST_N]; memcpy(t, b.hist, b.histN * sizeof(float)); b.base = percentile(t, b.histN, 0.5f); b.haveBase = true;
    b.base0 = b.base;
    // far louder at power-on than this channel's remembered quiet level: maybe jammed since before the start,
    // maybe just another place (a USB charger, a city). SUSPECT while it stays loud (10 min at most), no JAMMING alert.
    if (s_savedQuiet[band] && b.base - s_savedQuiet[band] >= JAM_DB) { b.louderT = millis(); if (!b.louderT) b.louderT = 1; }
  }
  float base = b.haveBase ? b.base : x;
  float d = x - base;
  bool jam = (b.haveBase && d >= JAM_DB) || x >= JAM_ABS, sus = b.haveBase && d >= SUS_DB;
  b.jamCnt = jam ? b.jamCnt + 1 : 0; b.susCnt = sus ? b.susCnt + 1 : 0; b.clrCnt = d < CLR_DB && !jam ? b.clrCnt + 1 : 0;
  b.noJamCnt = jam ? 0 : b.noJamCnt + 1;
  uint8_t old = b.st == NODATA ? CLEAR : b.st, st = old;
  // louder than remembered since the start (see above): SUSPECT while it stays so, at most LOUD_HOLD_MS.
  // The learned level is then the loud one, so it is neither learned further nor saved meanwhile.
  bool hold = false;
  if (b.louderT) {
    float over = x - s_savedQuiet[band];
    if (over < SUS_DB) { b.base = b.base0 = x; b.louderT = 0; }      // it went quiet: that was not this place's level
    else if (millis() - b.louderT >= LOUD_HOLD_MS) b.louderT = 0;      // stays loud: another place, taken as it is
    else hold = true;
  }
  if (hold) {                                   // (a further rise / the absolute limit still says JAMMING)
    if (old != JAM && b.jamCnt >= 3) st = JAM;
    else if (old == JAM && b.noJamCnt >= 3) st = SUSPECT;
    else if (old != JAM) st = SUSPECT;
  }
  else if (old != JAM && b.jamCnt >= 3) st = JAM;
  else if (old == CLEAR && b.susCnt >= 5) st = SUSPECT;
  else if (old == JAM && b.noJamCnt >= 3 && d >= CLR_DB) st = SUSPECT;
  else if (old != CLEAR && b.clrCnt >= 5) st = CLEAR;
  // learn the quiet level (never from a jammed band, never while the 868 radio is lent); faster downwards
  if (b.haveBase && st == CLEAR && !(band == B868 && mesh::paused())) {
    if (d < -3) b.base += (x - b.base) * 0.1f; else if (d < SUS_DB - 1) b.base += (x - b.base) * 0.02f;
    if (b.base < -135) b.base = -135; if (b.base > JAM_ABS) b.base = JAM_ABS;   // (LNA modules: a quiet room can read -95..-85 dBm)
    if (b.base > b.base0 + 12) b.base = b.base0 + 12;     // slow creeping noise is not swallowed into the quiet level
    if (b.base < b.base0) b.base0 = b.base;               // a quieter place: the reference follows down
  }
  bool changed = b.st != st && !(b.st == NODATA && st == CLEAR);
  b.st = st;
  if (st != CLEAR || !b.haveBase) s_clearSince[band] = 0;
  else if (!s_clearSince[band]) s_clearSince[band] = millis();
  else if (millis() - s_clearSince[band] >= (s_savedQuiet[band] && b.base - s_savedQuiet[band] >= SUS_DB ? LOUD_SAVE_MS : QUIET_SAVE_MS)) {
    if (!s_savedQuiet[band] || fabsf(b.base - s_savedQuiet[band]) >= 1.0f) saveQuiet(band, b.base);
    s_clearSince[band] = millis();
  }
  if (changed) {
    char t[64]; snprintf(t, sizeof(t), "%s %s \xC2\xB7 noise %d dBm (%+d dB)", bandName(band), stateName(st), (int)lroundf(x), (int)lroundf(d));
    uint32_t u = nowUtc(), m = millis();
    portENTER_CRITICAL(&s_mux); logLocked(t, u, m); portEXIT_CRITICAL(&s_mux);
    Serial.printf("EW: %s\n", t);
    if (st == JAM && s_alerts && (!s_lastAlert[band] || millis() - s_lastAlert[band] >= ALERT_GAP_MS)) {
      s_lastAlert[band] = millis();
      s_alertQ[s_aqH] = band; s_aqH = (s_aqH + 1) % 4; if (s_aqH == s_aqT) s_aqT = (s_aqT + 1) % 4;
    }
  }
}

}  // namespace

const char* stateName(int st) { static const char* N[4] = {"CLEAR", "SUSPECT", "JAMMING", "NO DATA"}; return st >= 0 && st < 4 ? N[st] : "?"; }

void begin() {
  for (int b = 0; b < BAND_N; b++) {
    s_wf[b].rows = (int8_t*)heap_caps_calloc(WF_ROWS, 140, MALLOC_CAP_SPIRAM);
    for (int i = 0; i < 140; i++) { s_wf[b].avg[i] = s_wf[b].peak[i] = -127; }
  }
  Preferences p; p.begin("ew", true); s_alerts = p.getBool("alert", true); bool s433 = p.getBool("s433", false); p.end();
  mesh::setSweepHandler(onSweep);
  for (int b = 0; b < BAND_N; b++) loadQuiet(b);
  if (mesh::has433() && s433) mesh::scan433(true);         // SICH-S3: the 433 receiver is off until turned on
  logAdd(!mesh::has433() ? (radio_cfg::USE_433 ? "EW monitor on \xC2\xB7 868 own channel (no 433 module)" : "EW monitor on \xC2\xB7 868 own channel (433 off)")
         : s433 ? "EW monitor on \xC2\xB7 868 own channel + 433 band" : "EW monitor on \xC2\xB7 868 own channel (433 receiver off)");
}

bool scan433On() { return mesh::scanning433(); }
void setScan433(bool on) {
  mesh::scan433(on && mesh::has433());
  Preferences p; p.begin("ew", false); p.putBool("s433", on); p.end();
  logAdd(on ? "433 receiver on" : "433 receiver off");
}

void tick() {
  // own 868 channel readings from the mesh radio
  float v; uint32_t seq;
  if (mesh::ownNoise(v, seq) && seq != s_ownSeq) { s_ownSeq = seq; portENTER_CRITICAL(&s_mux); push(B868, v); portEXIT_CRITICAL(&s_mux); }
  // a new channel / bandwidth: the 868 baseline starts again
  if (mesh::freqMHz() != s_lastFreq || mesh::bwKHz() != s_lastBw) {
    if (s_lastFreq) { resetBand(B868); logAdd("868 channel changed \xC2\xB7 learning the noise again"); }
    loadQuiet(B868);
    s_lastFreq = mesh::freqMHz(); s_lastBw = mesh::bwKHz();
  }
  // the spectrum task could not take the radio
  if (s_wf868 && millis() - s_wf868T0 > 1500 && !mesh::sweeping868()) { s_wf868 = false; s_wf868Why = "868 sweep could not start"; logAdd("868 sweep failed \xC2\xB7 mesh back"); }
  // the 868 sweep gives the radio back in time (and never holds it during an SOS)
  if (s_wf868 && (millis() - s_wf868T0 > WF868_MAX_MS || sos::active())) {
    s_wf868Why = sos::active() ? "stopped: SOS is on" : "stopped after 2 min to keep the mesh up";
    wfOpen868(false);
  }
  if ((int32_t)(millis() - s_nextSample) < 0) return;
  s_nextSample = millis() + SAMPLE_MS;
  for (int b = 0; b < BAND_N; b++) sampleBand(b);
}

State state(int band) { return (State)s_b[band].st; }
int overall() {
  int w = CLEAR;
  for (int b = 0; b < BAND_N; b++) { int s = s_b[b].st == NODATA ? CLEAR : s_b[b].st; if (s > w) w = s; }
  return w;
}
bool noise(int band, float& dbm) { dbm = s_b[band].last; return s_b[band].have; }
bool baseline(int band, float& dbm) { dbm = s_b[band].base; return s_b[band].haveBase; }
int history(int band, float* out, int maxN) {
  const BandState& b = s_b[band]; int n = b.histN < maxN ? b.histN : maxN;
  memcpy(out, b.hist + (b.histN - n), n * sizeof(float));
  return n;
}
bool available(int band) { return band == B868 ? (mesh::radioOk() || mesh::paused()) : mesh::has433(); }
float peak433(float& atMHz) { atMHz = s_peakF; return s_peak433; }
int busy433() { return s_busy433; }

int  wfRows(int band) { return s_wf[band].n; }
int  wfBins(int band) { return s_wf[band].bins; }
bool wfRow(int band, int i, int8_t* out) {
  Wf& w = s_wf[band];
  if (!w.rows || i < 0 || i >= w.n) return false;
  portENTER_CRITICAL(&s_mux);
  memcpy(out, w.rows + ((w.head - i + WF_ROWS) % WF_ROWS) * 140, w.bins);
  portEXIT_CRITICAL(&s_mux);
  return true;
}
void wfSpectrum(int band, float* avg, float* peak) {
  Wf& w = s_wf[band];
  portENTER_CRITICAL(&s_mux); memcpy(avg, w.avg, sizeof(w.avg)); memcpy(peak, w.peak, sizeof(w.peak)); portEXIT_CRITICAL(&s_mux);
}
void wfAxis(int band, float& f0, float& step) {
  f0 = s_wf[band].f0; step = s_wf[band].step;
  if (!step) { if (band == B868) { f0 = 863.0f; step = 0.05f; } else { f0 = 433.05f; step = 0.025f; } }
}
uint32_t wfSeq(int band) { return s_wf[band].seq; }
void wfOpen868(bool on) {
  if (on == s_wf868) return;
  if (on) {
    if (!mesh::has868()) { s_wf868Why = "no 868 module"; return; }
    if (sos::active()) { s_wf868Why = "not while SOS is on"; return; }
    s_wf868Why = "";
    s_wf868 = true; s_wf868T0 = millis();
    mesh::sweep868(true);
    logAdd("868 sweep \xC2\xB7 mesh paused");
  } else {
    s_wf868 = false;
    mesh::sweep868(false);
    logAdd("868 sweep off \xC2\xB7 mesh back");
  }
}
bool wf868Active() { return s_wf868; }
uint32_t wf868LeftMs() { uint32_t e = millis() - s_wf868T0; return s_wf868 && e < WF868_MAX_MS ? WF868_MAX_MS - e : 0; }
const char* wf868Why() { return s_wf868Why; }

int logCount() { return s_logN; }
bool logGet(int i, uint32_t& utc, uint32_t& ms, char* text, int n) {
  bool ok = false;
  portENTER_CRITICAL(&s_mux);
  if (i >= 0 && i < s_logN) { const LogE& e = s_log[(s_logHead - 1 - i + 2 * LOG_N) % LOG_N]; utc = e.utc; ms = e.ms; snprintf(text, n, "%s", e.t); ok = true; }
  portEXIT_CRITICAL(&s_mux);
  return ok;
}
void logAdd(const char* text) { uint32_t u = nowUtc(), m = millis(); portENTER_CRITICAL(&s_mux); logLocked(text, u, m); portEXIT_CRITICAL(&s_mux); }

bool alerts() { return s_alerts; }
void setAlerts(bool on) {
  s_alerts = on;
  Preferences p; p.begin("ew", false); p.putBool("alert", on); p.end();
  logAdd(on ? "alerts ON" : "alerts OFF");
}
bool takeAlert(int& band) {
  if (s_aqT == s_aqH) return false;
  band = s_alertQ[s_aqT]; s_aqT = (s_aqT + 1) % 4; return true;
}
bool report() {
  if (!mesh::radioOk() && !mesh::paused()) return false;      // during the 868 sweep it waits in the chat queue
  char t[160]; int k = snprintf(t, sizeof(t), "\xE2\x89\x88 EW REPORT");
  for (int b = 0; b < BAND_N; b++) {
    if (!available(b) || !s_b[b].have) continue;
    k += snprintf(t + k, sizeof(t) - k, " \xC2\xB7 %s %s %d dBm", bandName(b), stateName(s_b[b].st), (int)lroundf(s_b[b].last));
  }
  if (gps::hasFix()) k += snprintf(t + k, sizeof(t) - k, " \xC2\xB7 %.5f%c %.5f%c", fabs(gps::lat()), gps::lat() < 0 ? 'S' : 'N', fabs(gps::lon()), gps::lon() < 0 ? 'W' : 'E');
  else if (gps::hasLastFix()) k += snprintf(t + k, sizeof(t) - k, " \xC2\xB7 %.5f%c %.5f%c LAST", fabs(gps::lastLat()), gps::lastLat() < 0 ? 'S' : 'N', fabs(gps::lastLon()), gps::lastLon() < 0 ? 'W' : 'E');
  bool ok = chat::sendText(chat::ALL, t);
  if (ok) logAdd("REPORT sent to the network channel");
  return ok;
}

}  // namespace ew
