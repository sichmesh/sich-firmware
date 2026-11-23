// ============================================================
//  touch.h  -  SICH-P4 capacitive touch (FT6336 / GT911), polled
//
//  Same I2C bus as CardKB (GPIO 7/8). Waveshare's released LCD-3.5 uses an
//  FT6336 (FT5x06-compatible, 0x38); a GT911 variant (0x5D / 0x14) is probed
//  first, exactly like Waveshare's own lcd35_touch.cpp. No INT/RST pins used.
//
//  The driver turns raw touches into simple gestures for the menu UI:
//  tap, vertical swipe (steps), horizontal swipe, live drag and two-finger
//  contact (pinch / rotate / tilt on the map). After a two-finger contact the
//  remaining finger is ignored until it lifts too.
// ============================================================
#pragma once
#include <stdint.h>

namespace touch {

enum Type : uint8_t { NONE, TAP, SWIPE_V, SWIPE_LEFT, SWIPE_RIGHT, DRAG, TWO };

struct Gesture {
  Type    type  = NONE;
  int16_t x = 0, y = 0;   // TAP: point in UI coordinates (after rotation)
  int8_t  steps = 0;      // SWIPE_V: +N = finger moved up (next items), -N = down
  int16_t dx = 0, dy = 0; // DRAG: finger movement since the previous DRAG (while still down)
  int16_t x2 = 0, y2 = 0; // TWO: second finger (x,y = first finger)
  int16_t x0 = 0, y0 = 0; // DRAG / SWIPE / TAP: where the finger first touched
  bool    start = false;  // TWO: first report of this two-finger contact
};

bool begin();             // probe controller (call after Wire.begin)
bool present();
const char* name();       // "FT6336", "GT911" or "-"
Gesture poll();           // call every loop; DRAG while moving, TAP/SWIPE on finger-up
bool down();
bool point(int16_t& x, int16_t& y);   // one finger on the glass right now: where (UI coords)              // a finger is on the panel (incl. the end of a two-finger contact)
void debug(bool on);      // print raw + mapped coordinates on every tap

}  // namespace touch
