// ============================================================
//  keyboard.cpp  -  M5Stack CardKB over I2C (address 0x5F)
//
//  Wiring (shares the compass I2C bus, no extra GPIO needed):
//    CardKB SDA -> GPIO 41   (pin::I2C_SDA)
//    CardKB SCL -> GPIO 42   (pin::I2C_SCL)
//    CardKB VCC -> 3V3
//    CardKB GND -> GND
// ============================================================
#include "keyboard.h"
#include "config.h"
#include <Arduino.h>
#include <Wire.h>
#include "i2cbus.h"

namespace keyboard {

constexpr uint8_t KB_ADDR = 0x5F;

bool s_present = false;
bool s_debug   = false;

// polling throttle: the keypad has its own debounce, we just avoid
// hammering the bus (the compass shares it)
uint32_t s_lastPoll = 0;
constexpr uint32_t POLL_MS = 20;

bool begin() {
  // Wire is normally already started by compass::begin(); calling it
  // again with the same pins is harmless and covers the case where the
  // compass is absent or initialised later.
  Wire.begin(pin::I2C_SDA, pin::I2C_SCL);
  Wire.setClock(100000);

  // the CardKB is an ATmega8A answering as an I2C slave from its own firmware loop: one probe can miss
  // it (still starting, or busy), so ask 3 times; if it is still silent, retry() keeps looking from loop()
  for (int t = 0; t < 3 && !s_present; t++) {
    if (t) delay(25);
    Wire.beginTransmission(KB_ADDR);
    s_present = (Wire.endTransmission() == 0);
  }
  Serial.printf("Keyboard: CardKB %s (0x%02X)\n",
                s_present ? "found" : "not found", KB_ADDR);
  return s_present;
}

bool retry() {
  if (s_present) return true;
  Wire.beginTransmission(KB_ADDR);
  s_present = (Wire.endTransmission() == 0);
  if (s_present) Serial.println("Keyboard: CardKB found later");
  return s_present;
}

bool present() { return s_present; }

void debug(bool on) { s_debug = on; }

bool isPrintable(uint8_t k) { return k >= 0x20 && k <= 0x7E; }

uint8_t s_last = 0;
uint8_t s_hist[24]; int s_histN = 0;
uint8_t last() { return s_last; }
int history(uint8_t* out, int maxN) { int n = s_histN < maxN ? s_histN : maxN; memcpy(out, s_hist + (s_histN - n), n); return n; }

uint8_t read() {
  if (!s_present) return K_NONE;

  uint32_t now = millis();
  if (now - s_lastPoll < POLL_MS) return K_NONE;
  s_lastPoll = now;

  uint8_t k;
  { i2cbus::Lock bus;                                // the byte must not be swapped in Wire's buffer by another read
    if (Wire.requestFrom((int)KB_ADDR, 1) != 1) return K_NONE;
    k = Wire.read(); }
  if (k == K_NONE) return K_NONE;

  if (k == 0x0A) k = K_ENTER;                        // some keypads send LF for Enter
  s_last = k;
  if (s_histN == (int)sizeof(s_hist)) { memmove(s_hist, s_hist + 1, sizeof(s_hist) - 1); s_histN--; }
  s_hist[s_histN++] = k;
  if (s_debug) Serial.printf("KB: 0x%02X ('%c')\n", k, isPrintable(k) ? (char)k : '.');
  return k;
}

} // namespace keyboard
