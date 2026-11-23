// ============================================================
//  mcpx.h  -  MCP23017 port expander (I2C 0x20) on SICH-S3
//
//  What hangs on it (config.h, namespace mcpio):
//    PA4 / PA5  KY-040 rotation (CLK / DT)
//    PA6        KY-040 push button (SW)
//    PA0..PA2   gates of the power switches (LoRa 868 / 433 / GPS), 0 = on
//  INTA -> GPIO46: any change on PA4..PA6 wakes a small task that reads the
//  port, decodes the quadrature and times the button. The UI only takes
//  ready events: steps, short press (= OK) and long press (= BACK).
// ============================================================
#pragma once
#include <stdint.h>

namespace mcpx {

// free the I2C bus if a chip still holds SDA (the ESP was reset in the middle of a read):
// 9 clocks + a STOP on the bare pins. Call BEFORE Wire.begin().
void busRecover();
bool begin();              // after Wire.begin(); a few tries; false = expander not on the bus
bool retry();              // not found at boot: try again now (call every few seconds from the loop)
bool present();
uint8_t address();         // where it answered (0 = not found)
void scanText(char* out, int n);   // "I2C: 0D 20 3C 5F" - who is on the bus now

// encoder events since the last call
int  takeSteps();          // + clockwise, - counter-clockwise (detents)
bool takePress();          // short press released
bool takeLong();           // held >= tcfg::LONG_MS (fires once, while still held)
bool buttonDown();         // the knob is pressed right now

// power switches (PA0..PA2); harmless when the switches are not fitted
void power(uint8_t port, bool on);

}  // namespace mcpx
