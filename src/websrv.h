// ============================================================
//  websrv.h  -  SICH WEB: the HTTP / WebSocket server of the web panel
//
//  esp_http_server runs in its own task. Nothing in the firmware is touched from
//  that task: every API call is queued and executed by service() in loop(), the
//  same place the touch UI changes settings, so the two can never collide.
//
//  Login without sending the password: the browser derives
//      DK = PBKDF2-SHA256(password, salt, iter)
//  and answers a one-time challenge with HMAC-SHA256(DK, "SICH-LOGIN:" + nonce).
//  The device keeps only salt + DK. Session cookie (HttpOnly, SameSite=Strict),
//  POSTs need the "X-SICH: 1" header (blocks cross-site requests), 5 wrong answers
//  lock the login for 30 s, doubling up to 15 min.
// ============================================================
#pragma once
#include <Arduino.h>

namespace websrv {

// firmware side, called from service() in loop():
//   op   - "status", "device", "device.set", "wifi", "wifi.scan", "wifi.connect", "wifi.forget", "reboot", ...
//          ops starting with "_" are internal (asked by the server itself, never reachable by URL)
//   body - the request JSON ("" for GET)
//   out  - the answer JSON. Returns the HTTP status code.
typedef int (*ApiFn)(const char* op, const char* body, String& out);
void setApi(ApiFn f);
typedef void (*PushFn)(String& out);           // live status for the WebSocket, once a second
void setPush(PushFn f);

bool start();                  // HTTP server on port 80 (the Wi-Fi must be up)
const char* startError();      // why the last start() failed ("" = it did not)
void stop();
bool running();
void service();                // from loop()
bool transferring();           // a firmware / map upload is running (its own task)
int  transferPct();            // its progress, -1 = none
const char* transferWhat();    // "firmware 0.2.0-p4", "map kyiv.smap"
int  clients();                // open live (WebSocket) connections
void event(const char* json);  // push one event to all live connections (from loop)

// password
void loadAuth();               // from NVS; makes a first random password if none
bool shownPassword(char* out, int n);   // the device-made password (false: the user set his own)
void newPassword();            // device side: new random password, everyone logged out
bool lockedOut(uint32_t& leftMs);
// one-time login code on the device screen (typed in the browser instead of the password)
void otpShowNow();             // a phone joined the hotspot: make / show the code
void otpHide();                // the user closed the code window (the code stays valid)
bool otpCode(char* out7, uint32_t& leftMs);   // the code for the window (false = nothing to show / hidden)
bool otpPeek(char* out7, uint32_t& leftMs);   // the live code, also when the window was hidden (SETTINGS > WEB PANEL)
int  failedLogins();           // wrong answers since the last good login
void logoutAll();

}  // namespace websrv
