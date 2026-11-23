// ============================================================
//  i2cbus.h  -  one lock around a whole register READ on the shared I2C bus
//
//  Arduino Wire locks the bus only from beginTransmission() to the end of
//  requestFrom(). The bytes then wait in Wire's ONE receive buffer until
//  Wire.read() takes them, and a read by another task in between (the encoder
//  task reads the MCP23017 up to 100 times a second) overwrites that buffer:
//  the compass then gets one byte of the expander and five 0xFF.
//  So every read holds this lock from the register address to the last
//  Wire.read(). Plain writes (the OLED) need nothing more than Wire's own lock.
// ============================================================
#pragma once
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>

namespace i2cbus {
SemaphoreHandle_t mutex();            // made on first use (in setup, before the tasks start)
struct Lock {
  Lock()  { xSemaphoreTakeRecursive(mutex(), portMAX_DELAY); }
  ~Lock() { xSemaphoreGiveRecursive(mutex()); }
  Lock(const Lock&) = delete; Lock& operator=(const Lock&) = delete;
};
}  // namespace i2cbus
