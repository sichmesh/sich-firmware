// ============================================================
//  devtools.h  -  DEVELOPER tools of SICH-P4 (hidden; unlocked per device)
//
//  unlock   : a switch on the device itself: 7 presses on SETTINGS > ABOUT, then confirm (kept in NVS);
//             the phone app / web panel can only turn it off
//  LINK TEST: N pings (SICH TRACE) to one node: RTT, delivery, signal
//  WI-FI    : passive scan through the C6 (2.4 GHz only: the C6 has no 5 GHz)
//  BLE      : passive scan of advertising packets through the C6 (NimBLE, hosted)
//  SURVEY   : walk with GPS, a ping every 20 s -> track of link quality, GPX on SD
//  vendor   : MAC OUI (IEEE) / Bluetooth company id -> maker (sich/vendors.bin on the SD card)
//  The SNIFFER itself lives in lora_mesh (mesh::sniff*).
// ============================================================
#pragma once
#include <stdint.h>

namespace dev {

void begin();                 // load the unlock flag (after NVS is up)
void tick();                  // from loop(): scans, link test, survey

// ---- unlock: a switch, turned on only on the device ----
bool unlocked();
void unlock();
void lock();

// ---- makers ----
const char* ouiVendor(const uint8_t mac[6]);   // nullptr = unknown (or a random / local address)
const char* btCompany(uint16_t id);            // nullptr = unknown
const char* vendorsWhy();                     // "" = the maker names (sich/vendors.bin) are loaded, else why not

// ---- Wi-Fi scan (passive, 2.4 GHz) ----
struct Ap {
  char     ssid[33];
  uint8_t  bssid[6];
  int8_t   rssi;
  uint8_t  ch, width;          // primary channel, 20 / 40 MHz
  const char* sec;             // "OPEN", "WPA2", "WPA2/3" ...
  bool     open, hidden;
  char     phy[12];            // "b/g/n/ax"
};
bool wifiScanStart();
int  wifiScanState();          // 0 idle, 1 scanning, 2 done, 3 starting the radio, -1 failed (wifiError)
const char* wifiError();
uint32_t wifiScanMs();         // since the scan started
int  wifiCount();
bool wifiGet(int i, Ap& out);  // strongest first

// ---- BLE scan (passive) ----
struct Ble {
  uint8_t  mac[6];
  bool     rnd;                // random (private) address
  char     name[24];
  int8_t   rssi, txp; bool hasTx;
  uint16_t company; bool hasCompany;
  uint16_t appearance; bool hasAppearance;
  bool     connectable;
  uint16_t svc[4]; uint8_t svcN;
  uint8_t  kind;               // 0 ?, 1 phone, 2 computer, 3 watch, 4 audio, 5 beacon, 6 tag, 7 sensor, 8 HID
  uint32_t first, last; uint16_t advN;
  uint8_t  ad[12]; uint8_t adN;
};
bool bleScanStart(int seconds);
int  bleScanState();           // 0 idle, 1 starting BLE, 2 scanning, 3 done, -1 failed (bleError)
const char* bleError();
uint32_t bleScanMs();
int  bleScanSeconds();
int  bleCount();
bool bleGet(int i, Ble& out);  // strongest first

// ---- LINK TEST ----
constexpr int LINK_N = 100;
void linkStart(uint32_t peer, int count);
void linkStop();
bool linkRunning();
uint32_t linkPeer();
int  linkCount();              // planned
int  linkSent();
int  linkGot();
bool linkWaiting();            // the last ping is still out
int  linkRtt(int i);           // ms, 0 = lost, -1 = not sent (airtime / radio)
float linkRssi(int i), linkSnr(int i), linkUp(int i); bool linkHasUp(int i);
const char* linkError();       // why it stopped early ("" = it did not)

// ---- SITE SURVEY ----
struct SvPt { double lat, lon; uint32_t utc; uint32_t target; bool ok; int16_t rssi; float snr, up; bool hasUp; uint32_t rtt; };
void svRec(bool on);
bool svRecording();
void svSetTarget(uint32_t id);           // 0 = auto (nearest node with a position, else the strongest)
uint32_t svTarget();
uint32_t svLastTarget();                 // the node the last ping went to
int  svCount();
bool svGet(int i, SvPt& out);
void svClear();
const char* svStatus();                  // what it is doing now ("" = nothing)
bool svExport(char* path, int n);        // GPX on the SD card, sealed to this device as <path>.sx (panel FILES gives the plain .gpx)

}  // namespace dev
