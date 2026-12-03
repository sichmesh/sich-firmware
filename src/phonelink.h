// ============================================================
//  phonelink.h  -  the SICH Mesh phone app over Bluetooth LE (docs/phone-link.md)
//
//  Off after flashing. On: the device advertises its name, a phone pairs with the 6-digit code shown
//  on the screen (LE Secure Connections, bonded), and then uses the device's API (the same ops as the
//  web panel), gets events, and can carry ORLYK's relay exchange to the internet. No phone for
//  10 minutes: Bluetooth turns itself off again.
//  Every call is from loop() unless it says otherwise.
// ============================================================
#pragma once
#include <Arduino.h>

namespace phonelink {

typedef int (*ApiFn)(const char* op, const char* body, String& out);   // webapi::api
typedef void (*PushFn)(String& out);                                   // webapi::push (the status event)

void begin(ApiFn api, PushFn push, const char* name);   // after NVS; starts Bluetooth if it was left on
void tick();                                            // in loop(): API calls, events, auto-off

bool isOn();
void setOn(bool on);                                    // saved; off = advertising stops, a phone is dropped
bool failed();                                          // the last turn-on failed (Bluetooth could not get its memory)
uint32_t failedFreeKb();                                // internal RAM (KB) that was free when it failed
uint32_t failedBlockKb();                               // ... its largest piece
uint32_t needFreeKb();                                  // what Bluetooth is started with at least

enum State : uint8_t { OFF, WAITING, CONNECTED, PAIRING, READY };   // READY = paired and the app said HELLO
State state();
uint32_t passkey();                                     // the code to show while a phone pairs (0 = none)
const char* phoneName();                                // what the app said it runs on ("" = unknown)
const char* phoneLang();                                // the app's language from HELLO ("uk" / "en", "" = not said)
uint32_t offInMs();                                     // WAITING: time until the auto-off
void forgetAll();                                       // drop every remembered phone
bool hasBond();                                         // a phone is paired: Bluetooth stays on, waiting for it to come back
uint32_t seq();                                         // grows with everything a screen shows

// ORLYK through the phone (any task): post req (320 bytes) to url + "/v1/x" via the app.
// Returns the HTTP status (200 = resp holds the 2188-byte answer), 0 = no phone / no answer in time.
bool netReady();
int netExchange(const char* url, const uint8_t* req, size_t reqLen, uint8_t* resp, size_t respLen, uint32_t timeoutMs);

}  // namespace phonelink
