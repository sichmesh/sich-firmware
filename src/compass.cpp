// ============================================================
//  compass.cpp  -  magnetometer over I2C (Wire), soft hard-iron calibration
//
//  The "5883" compass in GPS modules is not always the same chip:
//    QMC5883L 0x0D  (older HGLRC M100-5883 / BN-880)
//    QMC5883P 0x2C  (newer batches: the QMC5883L is end-of-life)
//    HMC5883L 0x1E  (Honeywell original)
//    IST8310  0x0E  (many FPV GPS modules)
//  All four are looked for; a module that powers up later is found by retry().
//
//  A small task reads the chip 50 times a second while a screen shows the
//  heading (5 times a second otherwise, so the value is never old) and keeps a
//  smoothed heading ready: heading() never touches the bus. One failed read
//  keeps the last heading; only 1.5 s without a good read means "no compass",
//  and after 5 s the chip is looked for again (the GPS power switch takes the
//  module down with it, and it comes back unconfigured).
// ============================================================
#include <Wire.h>
#include <math.h>
#include <string.h>
#include <Preferences.h>
#include "config.h"
#include "compass.h"
#include "i2cbus.h"

namespace {

enum Chip : uint8_t { NONE, QMC_L, QMC_P, HMC, IST };
constexpr uint8_t A_QMC_L = 0x0D, A_QMC_P = 0x2C, A_HMC = 0x1E, A_IST = 0x0E;

Chip    s_chip = NONE;
uint8_t s_addr = 0;
volatile bool s_ok = false;          // the compass task reads only while this is set
uint32_t s_istT = 0;               // IST8310: time of the last single-measurement trigger

int s_minX = 32767, s_maxX = -32768;
int s_minY = 32767, s_maxY = -32768;
uint32_t s_lastSave = 0;
bool     s_calDirty = false;           // the min/max grew since the last save

// --- the sampling task and what it hands to the UI
constexpr uint32_t FAST_MS = 20;       // 50 reads a second while somebody looks at the heading
constexpr uint32_t SLOW_MS = 200;      // otherwise 5 (the value is never old when a screen opens)
constexpr uint32_t LOOK_MS = 3000;     // "somebody looks": heading() asked within this time
constexpr uint32_t LOST_MS = 1500;     // no good read for this long: "no compass" on the screen
constexpr uint32_t GONE_MS = 5000;     // ...and for this long: look for the chip again (retry())
constexpr float    ALPHA   = 0.45f;    // smoothing per read: about 35 ms behind at 50 reads a second

TaskHandle_t      s_task  = nullptr;
volatile float    s_head  = -1;        // the smoothed heading 0..360, -1 = none yet
volatile uint32_t s_goodT = 0;         // millis() of the last good read
volatile uint32_t s_askT  = 0;         // millis() of the last heading() call
volatile bool     s_lost  = false;     // no good read for LOST_MS
float    s_fx = 0, s_fy = 0;           // the smoothed field (smoothing x/y, not the angle: no jump at 0/360)
int      s_px = 0, s_py = 0;           // the previous raw read (a single odd read does not grow the calibration)
bool     s_seed = false, s_prev = false;

bool present(uint8_t a) { Wire.beginTransmission(a); return Wire.endTransmission() == 0; }
void wreg(uint8_t a, uint8_t r, uint8_t v) { Wire.beginTransmission(a); Wire.write(r); Wire.write(v); Wire.endTransmission(); }
int  rreg(uint8_t a, uint8_t r) {
  i2cbus::Lock bus;
  Wire.beginTransmission(a); Wire.write(r);
  if (Wire.endTransmission(false) != 0) return -1;
  if (Wire.requestFrom((int)a, 1) != 1) return -1;
  return Wire.read();
}
bool rblock(uint8_t a, uint8_t r, uint8_t* d, int n) {
  i2cbus::Lock bus;                               // up to the last Wire.read(): see i2cbus.h
  Wire.beginTransmission(a); Wire.write(r);
  if (Wire.endTransmission(false) != 0) return false;
  if (Wire.requestFrom((int)a, n) != n) return false;
  for (int i = 0; i < n; i++) d[i] = Wire.read();
  return true;
}

void loadCal() {
  Preferences p; p.begin("sich", true);
  s_minX = p.getInt("cx_min", 32767);  s_maxX = p.getInt("cx_max", -32768);
  s_minY = p.getInt("cy_min", 32767);  s_maxY = p.getInt("cy_max", -32768);
  p.end();
}
void saveCal() {
  Preferences p; p.begin("sich", false);
  p.putInt("cx_min", s_minX); p.putInt("cx_max", s_maxX);
  p.putInt("cy_min", s_minY); p.putInt("cy_max", s_maxY);
  p.end();
}
int16_t le16(uint8_t lo, uint8_t hi) { return (int16_t)((hi << 8) | lo); }

bool readXYZ(int& x, int& y, int& z) {
  uint8_t d[6];
  switch (s_chip) {
    case QMC_L:                                   // X/Y/Z LSB first from 0x00
      if (!rblock(A_QMC_L, 0x00, d, 6)) return false;
      x = le16(d[0], d[1]); y = le16(d[2], d[3]); z = le16(d[4], d[5]); return true;
    case QMC_P:                                   // X/Y/Z LSB first from 0x01
      if (!rblock(A_QMC_P, 0x01, d, 6)) return false;
      x = le16(d[0], d[1]); y = le16(d[2], d[3]); z = le16(d[4], d[5]); return true;
    case HMC:                                     // X, Z, Y big-endian from 0x03
      if (!rblock(A_HMC, 0x03, d, 6)) return false;
      x = (int16_t)((d[0] << 8) | d[1]); z = (int16_t)((d[2] << 8) | d[3]); y = (int16_t)((d[4] << 8) | d[5]); return true;
    case IST: {                                   // single measurement: read the last one, trigger the next
      if (millis() - s_istT < 8) delay(8 - (millis() - s_istT));
      bool ok = rblock(A_IST, 0x03, d, 6);
      wreg(A_IST, 0x0A, 0x01); s_istT = millis();
      if (!ok) return false;
      x = le16(d[0], d[1]); y = le16(d[2], d[3]); z = le16(d[4], d[5]); return true;
    }
    default: return false;
  }
}

// look for a chip on the bus and start it; false = none answers
bool probe() {
  if (present(A_QMC_L)) {
    s_chip = QMC_L; s_addr = A_QMC_L;
    wreg(A_QMC_L, 0x0B, 0x01);                    // SET/RESET period
    wreg(A_QMC_L, 0x09, 0x1D);                    // continuous, 200 Hz, 8 G, OSR 512
  } else if (present(A_QMC_P)) {
    s_chip = QMC_P; s_addr = A_QMC_P;
    wreg(A_QMC_P, 0x29, 0x06);                    // axis sign definition
    wreg(A_QMC_P, 0x0B, 0x08);                    // SET/RESET on, range 8 G
    wreg(A_QMC_P, 0x0A, 0xCD);                    // continuous mode, 200 Hz
  } else if (present(A_HMC)) {
    s_chip = HMC; s_addr = A_HMC;
    wreg(A_HMC, 0x00, 0x70); wreg(A_HMC, 0x01, 0x20); wreg(A_HMC, 0x02, 0x00);
  } else if (present(A_IST) && rreg(A_IST, 0x00) == 0x10) {   // WHO_AM_I
    s_chip = IST; s_addr = A_IST;
    wreg(A_IST, 0x41, 0x24);                      // average 16 samples
    wreg(A_IST, 0x0A, 0x01); s_istT = millis();   // first single measurement
  } else return false;
  loadCal();
  s_seed = false; s_prev = false; s_head = -1; s_lost = false; s_goodT = millis();
  s_ok = true;                                    // last: the task starts reading from here
  return true;
}

char s_scan[64] = "";

// one read: grow the calibration, smooth, publish. Runs in the compass task only.
void step() {
  uint32_t now = millis();
  int x, y, z;
  if (!readXYZ(x, y, z)) {                        // a missed read keeps the last heading
    if (now - s_goodT > LOST_MS) s_lost = true;
    if (now - s_goodT > GONE_MS) {                 // the chip went away (GPS power off, a loose wire)
      s_ok = false; s_lost = false; s_head = -1; s_seed = false; s_prev = false;
      Serial.println("Compass: no answer for 5 s, looking for it again");
    }
    return;
  }
  s_goodT = now; s_lost = false;
  // the calibration grows only with a read that the one before agrees with
  int span = s_maxX - s_minX > s_maxY - s_minY ? s_maxX - s_minX : s_maxY - s_minY;
  int tol = span > 1600 ? span / 4 : 400;
  if (s_prev && abs(x - s_px) <= tol && abs(y - s_py) <= tol) {
    if (x < s_minX) { s_minX = x; s_calDirty = true; }
    if (x > s_maxX) { s_maxX = x; s_calDirty = true; }
    if (y < s_minY) { s_minY = y; s_calDirty = true; }
    if (y > s_maxY) { s_maxY = y; s_calDirty = true; }
  }
  s_px = x; s_py = y; s_prev = true;
  if (s_calDirty && now - s_lastSave > 5000) { s_lastSave = now; s_calDirty = false; saveCal(); }
  float ox = (s_maxX + s_minX) / 2.0f, oy = (s_maxY + s_minY) / 2.0f;
  if (!s_seed) { s_fx = x; s_fy = y; s_seed = true; }
  else { s_fx += ALPHA * (x - s_fx); s_fy += ALPHA * (y - s_fy); }
  // heading = clockwise from north: atan2(y, x) as mounted on SICH (checked on the device:
  // -y turned the dial the wrong way)
  float h = atan2f(s_fy - oy, s_fx - ox) * 180.0f / PI;
  if (h < 0) h += 360.0f;
  if (h >= 360.0f) h -= 360.0f;
  s_head = h;
}

void task(void*) {
  for (;;) {
    bool look = millis() - s_askT < LOOK_MS;
    vTaskDelay(pdMS_TO_TICKS(look ? FAST_MS : SLOW_MS));
    if (s_ok) step();
  }
}

}  // anonymous namespace

// ============================================================
namespace compass {

int scan() {                       // what answers on the bus (shown in SETTINGS > DEVICE > COMPONENTS)
  char t[sizeof(s_scan)] = ""; int n = 0;
  for (uint8_t a = 0x08; a < 0x78; a++) {
    if (!present(a)) continue;
    size_t l = strlen(t);
    if (l + 6 < sizeof(t)) snprintf(t + l, sizeof(t) - l, "%s%02X", n ? " " : "", a);
    n++;
  }
  memcpy(s_scan, t, sizeof(t));
  return n;
}

bool begin() {
  Wire.begin(pin::I2C_SDA, pin::I2C_SCL);
  Wire.setClock(100000);
  i2cbus::mutex();                   // make the shared lock before any task reads
  if (!s_task) xTaskCreatePinnedToCore(task, "compass", 4096, nullptr, 2, &s_task, 0);
  int n = scan();
  Serial.printf("I2C: %s\n", n ? s_scan : "nothing answers");
  if (!probe()) { s_ok = false; Serial.println("Compass: not found on I2C (0x0D / 0x2C / 0x1E / 0x0E)"); return false; }
  Serial.printf("Compass OK: %s at 0x%02X\n", chipName(), s_addr);
  return true;
}
bool retry() {
  if (s_ok) return true;
  scan();                            // keep the COMPONENTS line live
  if (!probe()) return false;
  Serial.printf("Compass found later: %s at 0x%02X\n", chipName(), s_addr);
  return true;
}
const char* chipName() {
  switch (s_chip) { case QMC_L: return "QMC5883L"; case QMC_P: return "QMC5883P"; case HMC: return "HMC5883L"; case IST: return "IST8310"; default: return "-"; }
}
const char* i2cScan() { return s_scan; }

bool available() { return s_ok; }

bool calibrated() { return (s_maxX - s_minX) > 300 && (s_maxY - s_minY) > 300; }

void resetCal() {
  s_minX = 32767; s_maxX = -32768;
  s_minY = 32767; s_maxY = -32768;
  s_calDirty = false; s_lastSave = millis();
  saveCal();
}

float heading() {
  s_askT = millis();
  if (!s_ok || s_lost) return -1;
  return s_head;
}

}  // namespace compass
