// ============================================================
//  sos.h  -  SOS of SICH-P4: our emergency broadcast + SOS heard from others
//
//  On the air it is a plain text to everyone (# ALL), readable by any SICH node:
//    "⚠ SOS MEDICAL 50.45012N 30.52341E #3"      (LAST before # = last saved fix, NO POS = none)
//    "✓ SOS CANCELLED"
//  Ours: the first and the cancel go through the chat (history); repeats are sent by
//  our own task: every 10 s for the first minute, every 30 s up to 10 min, then every
//  minute, always inside the band's airtime budget (waits when it is used up).
//  ACK = any direct message to us while our SOS is on (the ACK button of a P4 sends
//  "ACK SOS · on my way"; any other answer counts too).
//  Heard: repeats of the same SOS are not stored again (only the position / count is
//  updated); a new one raises the alarm (sticky shade + siren in main.cpp).
//  Our SOS survives a reboot (NVS).
// ============================================================
#pragma once
#include <stdint.h>

namespace sos {

enum Type : uint8_t { GENERAL = 0, MEDICAL = 1, FIRE = 2, TYPE_N = 3 };
const char* typeName(int t);              // "GENERAL", "MEDICAL", "UNDER FIRE"

void begin();                             // after chat::begin(): filter + task, resumes an SOS that was on

// ---- ours ----
bool start(int type);                     // false: LoRa is off
void stop();                              // sends the cancel
bool active();
int  type();
uint32_t elapsedMs();
int  sent();                              // transmissions so far (the first one included)
uint32_t intervalMs();                    // the current repeat interval
int32_t  nextInMs();                      // < 0 = due, waiting (see waitReason)
const char* waitReason();                 // "" / "airtime budget" / "LoRa is off"
int  ackCount();
bool ackGet(int i, uint32_t& id, uint32_t& ageMs);   // first answer first

// ---- heard ----
struct In {
  uint32_t from;
  uint8_t  type;
  bool     hasPos, lastFix;               // lastFix: the sender had no live GPS fix
  double   lat, lon;
  uint32_t firstMs, lastMs;               // millis()
  uint16_t count;
  bool     cancelled, acked, dismissed;
};
int  inCount();                           // newest first
bool inGet(int i, In& out);
bool inFind(uint32_t from, In& out);
int  inActive();                          // not cancelled, heard in the last 30 min
bool takeAlarm(uint32_t& from);           // a new SOS to announce (shade + siren)
bool takeCancel(uint32_t& from);          // an SOS was cancelled (close its shade)
void ack(uint32_t from);                  // sends "ACK SOS · on my way" to it
void dismiss(uint32_t from);

// is this chat text an SOS / an SOS cancel (for the chat bubbles and the message shade)
bool parse(const char* t, int& type, bool& hasPos, bool& lastFix, double& lat, double& lon, bool& cancel);

}  // namespace sos
