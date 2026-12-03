// ============================================================
//  wifi.h  -  Wi-Fi STATION: enable, scan, connect to a network
//  (persists SSID + password, auto-connects on boot if enabled)
// ============================================================
#pragma once
#include <stdint.h>

namespace wifinet {

void begin();                       // load creds, auto-connect if enabled
bool isEnabled();
void setEnabled(bool on);           // STA on/off + persist

int  scan();                        // blocking scan; returns network count
int  scanCount();
const char* scanSsid(int i);
int  scanRssi(int i);
bool scanLocked(int i);             // encrypted network?

void connect(const char* ssid, const char* pass);  // begin + persist
bool isConnected();
int  rssi();                        // dBm, cached 5 s (0 = not joined)
const char* savedSsid();            // last configured SSID
const char* ip();                   // "" if not connected
const char* statusText();           // ВИМК / ПОШУК / ...OK / ПОМИЛКА
void forget();                      // clear saved creds + disconnect

// ---- hotspot of the web panel (own AP + captive DNS + mDNS name) ----
// apStart / apStop bring the C6 radio up or down: they can take seconds, so call
// them from a task, never from the UI loop.
bool apStart();                     // AP "SICH-xxxxxx" (WPA2, own password) + STA if enabled
const char* apError();              // why the last apStart() failed (the step + internal RAM), "" = it did not
void apStop();
bool apActive();
bool portalActive();                // = apActive() (older name, used by the dev tools)
int  apClients();                   // phones / PCs joined to our AP
void handle();                      // captive DNS, call every loop
const char* apSsid();               // device AP name to connect the phone to
const char* apPass();               // device AP password (random per device, kept in NVS)
const char* apIp();                 // "192.168.4.1"
void apNewPassword();               // a new AP password (takes effect at the next apStart)
const char* mdnsName();             // "sich-xxxx" -> http://sich-xxxx.local (the same 4 digits as the device name)
void mdnsStart();                   // after the STA got an address (from a task)
void mdnsStop();

}  // namespace wifinet
