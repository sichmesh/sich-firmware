// ============================================================
//  compass.h  -  SICH compass (QMC5883L / HMC5883L over I2C)
//  On the shared I2C bus. Soft auto-calibration (min/max) persisted in NVS.
//  A task reads the chip (50/s while a screen shows the heading); heading()
//  only returns the smoothed value it keeps, and does not touch the bus.
// ============================================================
#pragma once
#include <Arduino.h>

namespace compass {

bool  begin();       // scans the I2C bus too
bool  retry();       // look again (a module that powered up later); true = there is a compass
const char* chipName();   // "QMC5883L" / "QMC5883P" / "HMC5883L" / "IST8310" / "-"
const char* i2cScan();    // addresses that answered at start-up, e.g. "0D 20 3C 5F"
bool  available();
float heading();      // 0..360 smoothed, or -1: no compass / no good read for 1.5 s
bool  calibrated();   // true once enough rotation captured
void  resetCal();     // clear calibration (start fresh)

}  // namespace compass
