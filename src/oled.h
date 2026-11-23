// ============================================================
//  oled.h  -  the small status screen: SSD1306 0.91" 128x32 on I2C
//
//  It sits on the same bus as the MCP23017 / CardKB / compass
//  (SDA 21, SCL 47), address 0x3C (0x3D on some modules).
//  Optional: no screen found = nothing happens.
//
//  The UI draws a 1-bit 128x32 picture (an LGFX sprite) and hands it over with
//  push(); a low-priority task sends it to the screen only when it changed, so
//  the 50 ms of I2C traffic never holds up the main screen or the knob.
// ============================================================
#pragma once
#include <cstdint>

namespace oled {

constexpr int W = 128, H = 32;

bool begin();                         // probe 0x3C / 0x3D, init, start the sender task
bool present();
// a 1-bit picture as an LGFX 1bpp sprite keeps it: rows of 16 bytes, the leftmost pixel in bit 7
void push(const uint8_t* sprite1bpp);
void power(bool on);                  // display on / off (keeps the picture)

}  // namespace oled
