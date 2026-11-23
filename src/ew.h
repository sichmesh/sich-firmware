// ============================================================
//  ew.h  -  EW (jamming) monitor of SICH-P4
//
//  868: noise on our own mesh channel, measured between packets by the mesh radio
//       (no interruption). The full 863-870 MHz waterfall lends the radio to a sweep
//       only while that screen is open (mesh paused, LoRa restored afterwards).
//  433: the SX1268 (not used for the mesh) sweeps 433.05-434.79 MHz all the time.
//  Every 2 s a noise sample per band (low percentile = LoRa bursts do not count);
//  a baseline is learned while the band is quiet. State: CLEAR, SUSPECT (+7 dB for
//  10 s), JAMMING (+15 dB, or above -60 dBm, for 6 s); back to CLEAR below +5 dB for 10 s.
//  The quiet level is kept per channel; one JAMMING alert per band per 5 min.
//  Events go to a log; a new JAMMING raises an alert (shade + sound, can be turned off).
//  REPORT: a text to everyone with the bands, noise and our position.
// ============================================================
#pragma once
#include <stdint.h>

namespace ew {

enum Band : uint8_t { B868 = 0, B433 = 1, BAND_N = 2 };
enum State : uint8_t { CLEAR = 0, SUSPECT = 1, JAM = 2, NODATA = 3 };
constexpr int HIST_N = 60;                 // noise samples kept (one per 2 s = 2 min)
constexpr int WF_ROWS = 128;               // waterfall rows kept per band

void begin();                              // after mesh::begin()
void tick();                               // from loop()

State state(int band);
const char* stateName(int st);             // "CLEAR" / "SUSPECT" / "JAMMING" / "NO DATA"
int   overall();                           // the worst of the bands (NODATA counts as CLEAR)
bool  noise(int band, float& dbm);         // the last sample
bool  baseline(int band, float& dbm);
int   history(int band, float* out, int maxN);   // oldest first
bool  available(int band);                 // 868: LoRa on; 433: module found
float peak433(float& atMHz);               // strongest bin of the last 433 sweep (dBm)
int   busy433();                           // % of 433 bins well above the baseline

// waterfall: rows of one band, newest first (dBm per bin)
int   wfRows(int band);
int   wfBins(int band);
bool  wfRow(int band, int i, int8_t* out); // i = 0 newest
void  wfSpectrum(int band, float* avg, float* peak);   // smoothed + decaying peak per bin
void  wfAxis(int band, float& f0, float& step);
uint32_t wfSeq(int band);                  // grows per new row
void  wfOpen868(bool on);                  // the 868 waterfall screen is open (lends the radio)
bool  wf868Active();
uint32_t wf868LeftMs();                    // auto-stop countdown (keeps the mesh alive)
const char* wf868Why();                    // why it stopped / cannot start ("" = fine)

// log (newest first)
int   logCount();
bool  logGet(int i, uint32_t& utc, uint32_t& ms, char* text, int n);
void  logAdd(const char* text);

// SICH-S3: the 433 receiver (scanner) is OFF by default; turned on in SETTINGS > RADIO
bool  scan433On();
void  setScan433(bool on);

// alerts
bool  alerts();
void  setAlerts(bool on);
bool  takeAlert(int& band);                // a band just became JAMMING
bool  report();                            // sends the EW report to # ALL (false: LoRa off)

}  // namespace ew
