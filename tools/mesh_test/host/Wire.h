#pragma once
#include "Arduino.h"
class TwoWire : public Stream { public:
  bool begin(int = -1, int = -1, uint32_t = 0) { return true; } void setClock(uint32_t) {} void end() {}
  void beginTransmission(uint8_t a) { cur = a; } uint8_t endTransmission(bool = true) { return present(cur) ? 0 : 2; }
  uint8_t requestFrom(uint8_t, uint8_t n, bool = true) { return 0; } uint8_t requestFrom(int a, int n) { return 0; }
  size_t write(uint8_t) override { return 1; } int available() override { return 0; } int read() override { return 0; }
  uint8_t cur = 0; static bool present(uint8_t a) { return a == 0x20 || a == 0x5F || a == 0x0D || a == 0x3C; } };
extern TwoWire Wire;
