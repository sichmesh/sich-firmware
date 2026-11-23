// ============================================================
//  orlyk.h  -  ORLYK on the device: the anonymous chat over the internet
//
//  A task talks to the relay at a fixed pace while Wi-Fi is up and ORLYK is on; the engine
//  (src/orlyk/sn_engine) holds contacts, messages and keys; its state is sealed to this device
//  on the card (vault) before any new frame leaves. docs/orlyk-protocol.md has the details.
//  Every call is safe from the UI task and the web server (one mutex).
// ============================================================
#pragma once
#include <Arduino.h>
#include "orlyk/sn_engine.h"

namespace orlyk {

constexpr const char* DEFAULT_RELAY = "https://relay.sichmesh.org";

void begin();
void tick();                               // main loop: seals the state when the network task asks (it may not write the flash)
bool ready();                              // the engine is up (false = no memory: every screen says so)
bool isOn();
void setOn(bool on);
const char* relay();                       // the relay address in use
bool setRelay(const char* url);            // https://... ; false = not a valid address
int  pace();                               // seconds between exchanges: 5, 15 or 30
void setPace(int s);

enum Link : uint8_t { L_OFF, L_NO_WIFI, L_NO_STORE, L_CONNECTING, L_ONLINE, L_ERROR, L_PHONE };   // L_PHONE = online through the phone app (Bluetooth)
Link link();
const char* linkError();                   // the last problem, in words ("" = none)
uint32_t seq();                            // grows with everything the screens show

// the engine, under the mutex (keep the time short: the network task waits)
struct Lock { Lock(); ~Lock(); sn::Engine& e; };

}  // namespace orlyk
