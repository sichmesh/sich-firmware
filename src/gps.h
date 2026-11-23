// ============================================================
//  gps.h  -  SICH GPS (M100 GNSS over UART / TinyGPSPlus)
//  Runtime on/off + NVS persistence + background parse (core 0).
//  Also syncs the system clock (UTC) once it has time; local time via the chosen zone.
// ============================================================
#pragma once
#include <Arduino.h>
#include <time.h>
#include "nmeasky.h"

namespace gps {

bool begin();                    // load settings, start task; power ON only if saved-on
void tick();                     // main loop: the GPS files (saved orbits, last fix) - never from the task

bool isEnabled();                // user intent (persisted)
bool setEnabled(bool on);        // power on/off + persist

bool   hasFix();
int    sats();                   // used in the fix (GGA)
void   sky(nmeasky::Sky& out);   // in view: system, number, elevation, azimuth, signal (dB-Hz), used; fix type, HDOP
double lat();
double lon();
double altM();
double speedKmh();

const char* statusText();        // "ВИМК" / "ПОШУК" / "ФІКС N"

bool   hasLastFix();             // a fix was saved on a previous run
double lastLat();
double lastLon();

bool timeValid();                // GPS time acquired at least once

// how the module setup and its saved orbits stand (the GPS screen shows it)
struct Diag {
  bool configured = false;       // the module took our setup (1 Hz, 4 systems, AssistNow Autonomous)
  bool setupDone = false;        // the setup step is over (taken or not)
  bool restoring = false;        // the saved orbits are being given back now
  int  restored = 0;             // saved entries the module accepted at this start
  bool saved = false;            // orbits are saved on the card / flash
  long savedMinAgo = -1;         // how long ago (-1 = unknown)
  uint32_t lineErrors = 0;       // damaged NMEA / UBX lines (a bad wire or a lost byte)
};
void diag(Diag& d);
void localHHMM(char* out6);      // "HH:MM" in the selected timezone, or "--:--"

int  tzOffset();                 // hours from UTC now (summer time included)
void setTzOffset(int hours);     // a fixed offset (older web panel): set + persist
// time zones: 0 Kyiv, 1 London, 2 Warsaw/Berlin (EU summer time), 3 UTC, 100+h a fixed UTC+h
int  zone();
bool setZone(int id);            // set + persist; false = no such zone
void zoneStep(int dir);          // the knob on SETTINGS > TIME
void zoneName(int id, bool ua, char* out, int n);
bool zoneHasSummer(int id);
bool summerAt(time_t utc);       // summer time in the chosen zone at that moment
long offsetAt(time_t utc);       // seconds from UTC at that moment
void toLocal(time_t utc, struct tm& out);   // a UTC unix time -> local calendar time

}  // namespace gps
