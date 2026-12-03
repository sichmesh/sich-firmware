// ============================================================
//  gps.cpp  -  M100 GNSS over UART1 (TinyGPSPlus + nmeasky + UBX, ubxm10.h)
//  Background parse on core 0, thread-safe snapshot, clock sync.
//  At every start the module is set up (1 Hz, the NMEA we read, 4 GNSS systems, AssistNow
//  Autonomous); while it has a fix its navigation database is saved (sealed, /sdcard/sich/gpsdb.sx)
//  and given back after a cold power-up, so the next fix comes in seconds even near a window.
// ============================================================
#include <TinyGPSPlus.h>
#include <Preferences.h>
#include <sys/time.h>
#include <time.h>
#include <string.h>
#include <math.h>
#include "config.h"
#include "gps.h"
#include "nmeasky.h"
#include "tzrule.h"
#include "ubxm10.h"
#include "vault.h"
#include "sdcard.h"
#include "seccore.h"
#include <esp_heap_caps.h>
#include "psstack.h"

namespace {

HardwareSerial GPSSerial(1);
TinyGPSPlus    tgps;

constexpr int  GPS_BAUD = 115200;
constexpr int  GPS_RXBUF = 2048;          // one second of NMEA comes in one burst (~500-700 B): 256 lost bytes when the CPU was busy
constexpr const char* DB_PATH = "/sdcard/sich/gpsdb.sx";
constexpr uint32_t DB_MAGIC = 0x31424447; // "GDB1": magic, unix time of the save (0 = unknown), then the DBD frames
int s_zone = 0;                           // time zone id (see zoneName below); default Kyiv

bool s_want   = false;                    // user intent (persisted, default OFF)
bool s_active = false;                    // UART powered + running
bool s_uartUp = false;

// thread-safe snapshot for the UI
struct Snap { bool fix; int sats; double lat, lon, alt, spd; };
Snap s_snap = {false, 0, 0, 0, 0, 0};
SemaphoreHandle_t s_mtx = nullptr;
nmeasky::Parser s_skyP;                   // satellites in view (GSV/GSA), fed next to TinyGPSPlus
nmeasky::Sky    s_sky;                    // its copy for the UI (under s_mtx)
ubx::Parser     s_ubxP;                   // UBX frames from the module (setup answers, database)
m10::Ctl        s_ctl;                    // module setup + database save / restore
uint8_t*        s_dumpBuf = nullptr;      // PSRAM, a database dump being received
uint8_t*        s_dbFile = nullptr;       // PSRAM, the saved database being given back (freed after)
// The task's stack is in PSRAM (internal RAM is short with Bluetooth), so it never touches the flash:
// the main loop (gps::tick) loads the saved orbits, seals new ones and writes the last fix to NVS.
volatile bool   s_loadReq = false;        // loop: load the saved orbits, then let the task start the setup
volatile bool   s_startGo = false;        // task: start the setup now (the loop prepared the aiding)
volatile bool   s_fixDirty = false;       // task -> loop: a new last fix to write to NVS
volatile uint32_t s_savedAt = 0;          // unix time of the last save (0 = none / unknown)
volatile uint32_t s_savedMs = 0;          // millis() of a save made in this run
volatile int    s_restoredN = 0;          // entries given back at this start (accepted by the module)

struct UartIo : m10::Io { void send(const uint8_t* b, size_t n) override; } s_io;

bool     s_timeValid = false;
uint32_t s_lastSync  = 0;

// last known fix (persisted, for warm-start seeding + instant display)
double   s_lastLat = 0, s_lastLon = 0;
bool     s_hasLast = false;
uint32_t s_lastFixSave = 0;

// ------------------------------------------------------------
void loadSettings() {
  Preferences p; p.begin("sich", true);
  s_want    = p.getBool("gps_en", false);
  s_hasLast = p.getBool("gps_haslast", false);
  s_lastLat = p.getDouble("gps_lat", 0);
  s_lastLon = p.getDouble("gps_lon", 0);
  if (p.isKey("tz_zone")) { s_zone = p.getInt("tz_zone", 0); if (!tzrule::valid(s_zone)) s_zone = 0; }
  else if (p.isKey("tz_off")) {                       // an old record kept a fixed offset in hours
    int h = p.getInt("tz_off", 3);
    s_zone = (h == 2 || h == 3) ? 0 : h == 0 ? 1 : h == 1 ? 2 : 100 + h;
  }
  p.end();
}
void saveSettings() {
  Preferences p; p.begin("sich", false);
  p.putBool("gps_en", s_want);
  p.end();
}
void saveLastFix() {
  Preferences p; p.begin("sich", false);
  p.putBool("gps_haslast", true);
  p.putDouble("gps_lat", s_lastLat);
  p.putDouble("gps_lon", s_lastLon);
  p.end();
}

bool isLeap(int y) { return (y % 4 == 0 && y % 100 != 0) || (y % 400 == 0); }

time_t toEpochUTC(int Y, int M, int D, int h, int m, int s) {
  static const int cum[] = {0,31,59,90,120,151,181,212,243,273,304,334};
  long days = 0;
  for (int y = 1970; y < Y; y++) days += isLeap(y) ? 366 : 365;
  days += cum[M - 1];
  if (M > 2 && isLeap(Y)) days += 1;
  days += (D - 1);
  return (time_t)days * 86400 + h * 3600 + m * 60 + s;
}

void maybeSyncClock() {
  if (!tgps.time.isValid() || !tgps.date.isValid()) return;
  if (tgps.date.year() < 2023) return;                 // ignore garbage
  if (s_timeValid && millis() - s_lastSync < 600000UL) return;  // re-sync every 10 min
  time_t epoch = toEpochUTC(tgps.date.year(), tgps.date.month(), tgps.date.day(),
                            tgps.time.hour(), tgps.time.minute(), tgps.time.second());
  struct timeval tv = { epoch, 0 };
  settimeofday(&tv, nullptr);
  s_timeValid = true;
  s_lastSync = millis();
}

void snapshot() {
  xSemaphoreTake(s_mtx, portMAX_DELAY);
  s_snap.fix  = tgps.location.isValid() && tgps.location.age() < 5000;
  s_snap.sats = tgps.satellites.isValid() ? tgps.satellites.value() : 0;
  if (tgps.location.isValid()) { s_snap.lat = tgps.location.lat(); s_snap.lon = tgps.location.lng(); }
  if (tgps.altitude.isValid()) s_snap.alt = tgps.altitude.meters();
  if (tgps.speed.isValid())    s_snap.spd = tgps.speed.kmph();
  bool fix = s_snap.fix; double la = s_snap.lat, lo = s_snap.lon;
  xSemaphoreGive(s_mtx);

  if (fix) {                                   // remember last good fix
    s_lastLat = la; s_lastLon = lo; s_hasLast = true;
    if (millis() - s_lastFixSave > 60000UL) { s_lastFixSave = millis(); s_fixDirty = true; }   // NVS: by the loop
  }
}

// ------------------------------------------------------------
void UartIo::send(const uint8_t* b, size_t n) { if (s_uartUp) { GPSSerial.write(b, n); GPSSerial.flush(); } }

// the saved database, if any: given to the setup with the last position and the clock
void prepareStart() {
  if (s_dbFile) { free(s_dbFile); s_dbFile = nullptr; }
  s_ctl.setRestore(nullptr, 0);
  if (sdcard::state() == sdcard::MOUNTED && sec::ready()) {
    uint8_t* d = nullptr; size_t n = 0;
    if (vault::open(DB_PATH, d, n)) {
      uint32_t magic = 0, at = 0;
      if (n > 8) { memcpy(&magic, d, 4); memcpy(&at, d + 4, 4); }
      if (magic == DB_MAGIC) { s_dbFile = d; s_savedAt = at; s_ctl.setRestore(d + 8, n - 8); }
      else free(d);
    }
  }
  s_ctl.setPos(s_hasLast, s_lastLat, s_lastLon);
  if (s_timeValid) {
    time_t now = time(nullptr); struct tm t; gmtime_r(&now, &t);
    s_ctl.setTime(true, t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);
  } else s_ctl.setTime(false, 0, 0, 0, 0, 0, 0);
}

// a finished dump -> sealed to the card / flash (main loop: internal stack)
void saveDump() {
  size_t n = s_ctl.dumpReady();
  if (!n) return;
  if (sdcard::state() == sdcard::MOUNTED && sec::ready()) {
    uint8_t* f = (uint8_t*)heap_caps_malloc(n + 8, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (f) {
      uint32_t magic = DB_MAGIC, at = s_timeValid ? (uint32_t)time(nullptr) : 0;
      memcpy(f, &magic, 4); memcpy(f + 4, &at, 4); memcpy(f + 8, s_ctl.dumpData(), n);
      if (vault::seal(DB_PATH, f, n + 8)) { s_savedAt = at; s_savedMs = millis() ? millis() : 1; }
      memset(f, 0, n + 8); free(f);
    }
  }
  s_ctl.dumpTaken();
}

void gpsTask(void*) {
  uint32_t lastSnap = 0;
  for (;;) {
    if (s_active) {
      if (s_startGo) { s_startGo = false; s_ctl.start(millis()); }
      while (GPSSerial.available()) {
        int c = GPSSerial.read(); if (c < 0) break;
        tgps.encode((char)c); s_skyP.feed((char)c, millis());
        if (s_ubxP.feed((uint8_t)c)) s_ctl.onFrame(s_ubxP, millis());
      }
      bool fix = tgps.location.isValid() && tgps.location.age() < 5000;
      s_ctl.tick(millis(), fix);
      if (s_ctl.phase() == m10::Ctl::RUN && s_dbFile) { s_restoredN = s_ctl.restored(); free(s_dbFile); s_dbFile = nullptr; }
      if (millis() - lastSnap > 500) {
        lastSnap = millis();
        snapshot();
        { nmeasky::Sky k; s_skyP.get(k, millis(), 8000);     // GSV may come only every 5 s if the setup was refused
          xSemaphoreTake(s_mtx, portMAX_DELAY); s_sky = k; xSemaphoreGive(s_mtx); }
        maybeSyncClock();
      }
    }
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}

bool powerOn() {
  if (pin::GPS_RX < 0 || pin::GPS_TX < 0) return false;   // SICH-P4: no GPS fitted
  if (pin::GPS_PWR >= 0) { pinMode(pin::GPS_PWR, OUTPUT); digitalWrite(pin::GPS_PWR, HIGH); delay(300); }
  if (!s_uartUp) {
    GPSSerial.setRxBufferSize(GPS_RXBUF);                  // before begin()
    GPSSerial.begin(GPS_BAUD, SERIAL_8N1, pin::GPS_RX, pin::GPS_TX);
    s_uartUp = true;
  }
  return true;
}
void powerOff() {
  s_ctl.stop();
  if (s_uartUp) { GPSSerial.end(); s_uartUp = false; }
  if (pin::GPS_PWR >= 0) digitalWrite(pin::GPS_PWR, LOW);
}

}  // anonymous namespace

// ============================================================
namespace gps {

bool begin() {
  s_mtx = xSemaphoreCreateMutex();
  if (pin::GPS_PWR >= 0) { pinMode(pin::GPS_PWR, OUTPUT); digitalWrite(pin::GPS_PWR, LOW); }
  loadSettings();
  if (pin::GPS_RX < 0 || pin::GPS_TX < 0) { Serial.println("GPS: none on this board"); return false; }   // the settings only (time zone)
  s_dumpBuf = (uint8_t*)heap_caps_malloc(m10::Ctl::DB_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  s_ctl.attach(&s_io, s_dumpBuf, s_dumpBuf ? m10::Ctl::DB_MAX : 0);
  taskInPsram(gpsTask, "gps", 6144, nullptr, 1, nullptr, 0);   // stack in PSRAM: UART only, its files go through tick()
  if (s_want) {
    s_active = powerOn();
    s_loadReq = true;        // loop loads the saved orbits, then the task sets the module up
    Serial.println("GPS ON (saved)");
  }
  else        { Serial.println("GPS OFF (default)"); }
  return s_active;
}

bool setEnabled(bool on) {
  if (pin::GPS_RX < 0 || pin::GPS_TX < 0) return false;   // no GPS on this board: nothing to turn on (or to show as searching)
  s_want = on;
  if (on) {
    if (!s_active) {
      s_active = powerOn();
      s_loadReq = true;      // setup + aiding: loop loads, task sends
    }
  }
  else    { if (s_active) { s_active = false; vTaskDelay(pdMS_TO_TICKS(40)); powerOff(); } }   // the task stops reading first
  saveSettings();
  return s_active;
}

bool isEnabled() { return s_want; }

// main loop: what the GPS task may not do itself (flash / SD with its stack in PSRAM)
void tick() {
  if (s_loadReq) { s_loadReq = false; prepareStart(); s_startGo = true; }
  if (s_fixDirty) { s_fixDirty = false; saveLastFix(); }
  saveDump();
}

bool hasFix() {
  if (!s_mtx) return false;                              // begin() not run yet
  xSemaphoreTake(s_mtx, portMAX_DELAY); bool f = s_snap.fix; xSemaphoreGive(s_mtx); return f;
}
int sats() {
  if (!s_mtx) return 0;
  xSemaphoreTake(s_mtx, portMAX_DELAY); int s = s_snap.sats; xSemaphoreGive(s_mtx); return s;
}
void sky(nmeasky::Sky& out) {
  if (!s_active || !s_mtx) { out.n = 0; out.fix = 0; out.hdop = 0; return; }
  xSemaphoreTake(s_mtx, portMAX_DELAY); out = s_sky; xSemaphoreGive(s_mtx);
}
double lat() {
  if (!s_mtx) return 0;
  xSemaphoreTake(s_mtx, portMAX_DELAY); double v = s_snap.lat; xSemaphoreGive(s_mtx); return v;
}
double lon() {
  if (!s_mtx) return 0;
  xSemaphoreTake(s_mtx, portMAX_DELAY); double v = s_snap.lon; xSemaphoreGive(s_mtx); return v;
}
double altM() {
  if (!s_mtx) return 0;
  xSemaphoreTake(s_mtx, portMAX_DELAY); double v = s_snap.alt; xSemaphoreGive(s_mtx); return v;
}
double speedKmh() {
  if (!s_mtx) return 0;
  xSemaphoreTake(s_mtx, portMAX_DELAY); double v = s_snap.spd; xSemaphoreGive(s_mtx); return v;
}

const char* statusText() {
  static char buf[16];
  if (!s_want) return "ВИМК";
  if (hasFix()) { snprintf(buf, sizeof(buf), "ФІКС %d", sats()); return buf; }
  return "ПОШУК";
}

bool timeValid() { return s_timeValid; }

void diag(Diag& d) {
  d.configured = s_ctl.configured();
  d.setupDone = s_ctl.phase() >= m10::Ctl::WAIT;
  d.restoring = s_ctl.phase() == m10::Ctl::RESTORE;
  d.restored = s_restoredN ? s_restoredN : s_ctl.restored();
  d.saved = s_savedAt != 0 || s_savedMs != 0;
  long age = -1;
  if (s_savedMs) age = (long)((millis() - s_savedMs) / 60000);
  else if (s_savedAt && s_timeValid) { long a = (long)time(nullptr) - (long)s_savedAt; if (a >= 0) age = a / 60; }
  d.savedMinAgo = age;
  d.lineErrors = tgps.failedChecksum() + s_ubxP.bad();
}

bool   hasLastFix() { return s_hasLast; }
double lastLat()    { return s_lastLat; }
double lastLon()    { return s_lastLon; }

void localHHMM(char* out6) {
  if (!s_timeValid) { strcpy(out6, "--:--"); return; }
  struct tm t; toLocal(time(nullptr), t);
  snprintf(out6, 6, "%02d:%02d", t.tm_hour, t.tm_min);
}

// ---- time zones (the rules: tzrule.h) --------------------------------------------------
bool summerAt(time_t utc) { return tzrule::summerAt(s_zone, utc); }
long offsetAt(time_t utc) { return tzrule::offsetAt(s_zone, utc); }
void toLocal(time_t utc, struct tm& out) { time_t t = utc + offsetAt(utc); gmtime_r(&t, &out); }
int  zone() { return s_zone; }
bool setZone(int z) {
  if (!tzrule::valid(z)) return false;
  s_zone = z;
  Preferences p; p.begin("sich", false); p.putInt("tz_zone", s_zone); p.end();
  return true;
}
void zoneStep(int dir) { setZone(tzrule::step(s_zone, dir)); }
void zoneName(int z, bool ua, char* out, int n) { tzrule::name(z, ua, out, n); }
bool zoneHasSummer(int z) { return tzrule::hasSummer(z); }

// hours from UTC now (summer time included)
int  tzOffset() { return (int)(offsetAt(time(nullptr)) / 3600); }
void setTzOffset(int hours) {                       // the older "fixed offset" setting (web panel before 1.10)
  if (hours < -12) hours = -12;
  if (hours > 14)  hours = 14;
  setZone(hours == 0 ? 3 : 100 + hours);
}

}  // namespace gps
