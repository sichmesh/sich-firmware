// ============================================================
//  keyboard.h  -  M5Stack CardKB (I2C QWERTY keypad)
//
//  Shares the existing I2C bus with the compass:
//    SDA = pin::I2C_SDA (41), SCL = pin::I2C_SCL (42)
//    CardKB address 0x5F   |   QMC5883L address 0x0D
//
//  Protocol (per M5Stack docs): request 1 byte; 0 = no key,
//  otherwise the byte is the key value. Debounce is done in
//  the keypad's own MCU, so no software debounce is needed.
// ============================================================
#pragma once
#include <cstdint>

namespace keyboard {

// ---- key codes (verified against the official M5Stack CardKB key map) ----
constexpr uint8_t K_NONE  = 0x00;
constexpr uint8_t K_BKSP  = 0x08;   // Back
constexpr uint8_t K_TAB   = 0x09;   // Tab
constexpr uint8_t K_ENTER = 0x0D;   // Enter
constexpr uint8_t K_ESC   = 0x1B;   // Esc
constexpr uint8_t K_SPACE = 0x20;   // Space
constexpr uint8_t K_DEL   = 0x7F;   // Shift+Back

// arrows (verified)
constexpr uint8_t K_LEFT  = 0xB4;
constexpr uint8_t K_UP    = 0xB5;
constexpr uint8_t K_DOWN  = 0xB6;
constexpr uint8_t K_RIGHT = 0xB7;

bool begin();            // probe the keypad on I2C (call after Wire.begin)
bool present();       // true if the keypad answered at 0x5F
bool retry();         // look again (missed at start-up); true = there is one
uint8_t read();          // 0 = nothing pressed, else key code
bool isPrintable(uint8_t k);   // 0x20..0x7E
void debug(bool on);     // print every received code to Serial as hex
uint8_t last();          // the last key code received (shown on SETTINGS > ABOUT)
int  history(uint8_t* out, int maxN);   // the last key codes, oldest first (ABOUT shows them to map a keypad)

} // namespace keyboard
