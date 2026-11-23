// ============================================================
//  mcpx.cpp  -  MCP23017: encoder + power switches (see mcpx.h)
//
//  Registers (IOCON.BANK = 0, datasheet DS20001952C, table 3-1):
//    IODIRA 0x00  GPINTENA 0x04  INTCONA 0x08  IOCON 0x0A
//    GPPUA  0x0C  INTFA    0x0E  GPIOA   0x12  OLATA 0x14
//  Every access holds the shared bus lock (i2cbus.h): a register address written
//  by one task must not be swapped by another before the read that follows it,
//  and the byte read must not be overwritten in Wire's buffer before we take it.
// ============================================================
#include "mcpx.h"
#include "config.h"
#include <Arduino.h>
#include <Wire.h>
#include "i2cbus.h"

namespace mcpx {
namespace {

constexpr uint8_t R_IODIRA = 0x00, R_GPINTENA = 0x04, R_INTCONA = 0x08, R_IOCON = 0x0A,
                  R_GPPUA = 0x0C, R_GPIOA = 0x12, R_OLATA = 0x14;
constexpr uint8_t ENC_MASK = (1 << mcpio::ENC_CLK) | (1 << mcpio::ENC_DT) | (1 << mcpio::ENC_SW);
constexpr uint8_t PWR_MASK = (1 << mcpio::PWR_L1) | (1 << mcpio::PWR_L2) | (1 << mcpio::PWR_GPS);

uint8_t  s_addr = pin::ADDR_MCP;           // 0x20 with A0..A2 on GND; another one if an address pin came loose
SemaphoreHandle_t s_irq = nullptr;
bool     s_ok = false;
uint8_t  s_olat = 0;                       // outputs: all gates low = everything powered

int32_t  s_steps = 0;                     // atomics: the task adds, the UI loop takes
uint32_t s_press = 0, s_long = 0;
volatile bool     s_down = false;

bool wr(uint8_t reg, uint8_t v) {
  i2cbus::Lock bus;
  Wire.beginTransmission(s_addr);
  Wire.write(reg); Wire.write(v);
  return Wire.endTransmission() == 0;
}
bool rd(uint8_t reg, uint8_t& v) {
  i2cbus::Lock bus;
  Wire.beginTransmission(s_addr);
  Wire.write(reg);
  bool ok = Wire.endTransmission(false) == 0 && Wire.requestFrom(s_addr, (uint8_t)1) == 1;
  if (ok) v = Wire.read();
  return ok;
}

void IRAM_ATTR onInt() {
  BaseType_t hp = pdFALSE;
  if (s_irq) xSemaphoreGiveFromISR(s_irq, &hp);
  if (hp) portYIELD_FROM_ISR();
}

// quadrature: index = previous AB << 2 | new AB
const int8_t QDEC[16] = {0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0};

void task(void*) {
  uint8_t  last = 0xFF;
  int8_t   acc = 0;
  uint8_t  prevAB = 0;
  bool     btn = false, longSent = false;
  uint32_t btnT = 0, chgT = 0;
  for (;;) {
    // woken by INTA; the timeout keeps the long-press timer and a missed edge going
    xSemaphoreTake(s_irq, pdMS_TO_TICKS(btn ? 10 : 50));
    uint8_t v;
    if (!rd(R_GPIOA, v)) { vTaskDelay(pdMS_TO_TICKS(100)); continue; }   // reading GPIOA also clears INTA
    uint32_t now = millis();
    uint8_t ab = (((v >> mcpio::ENC_CLK) & 1) << 1) | ((v >> mcpio::ENC_DT) & 1);
    if (last == 0xFF) { prevAB = ab; last = v; }
    if (ab != prevAB) {
      acc += QDEC[(prevAB << 2) | ab];
      prevAB = ab;
      if (ab == 0b11 && acc > -tcfg::ENC_DETENT && acc < tcfg::ENC_DETENT && (acc >= 2 || acc <= -2)) {
        // back at rest after a missed transition (two edges between two reads): count the click
        if (acc > 0) __atomic_add_fetch(&s_steps, 1, __ATOMIC_SEQ_CST); else __atomic_sub_fetch(&s_steps, 1, __ATOMIC_SEQ_CST);
        acc = 0;
      } else if (ab == 0b11 && acc > -tcfg::ENC_DETENT && acc < tcfg::ENC_DETENT) acc = 0;   // rest position of the KY-040
      if (acc >= tcfg::ENC_DETENT)       { __atomic_add_fetch(&s_steps, 1, __ATOMIC_SEQ_CST); acc = 0; }
      else if (acc <= -tcfg::ENC_DETENT) { __atomic_sub_fetch(&s_steps, 1, __ATOMIC_SEQ_CST); acc = 0; }
    }
    // the button: active low, 25 ms debounce
    bool raw = ((v >> mcpio::ENC_SW) & 1) == 0;
    if (raw != btn) {
      if (now - chgT >= 25) {
        btn = raw; chgT = now;
        if (btn) { btnT = now; longSent = false; }
        else if (!longSent) __atomic_add_fetch(&s_press, 1, __ATOMIC_SEQ_CST);
        s_down = btn;
      }
    } else chgT = now;
    if (btn && !longSent && now - btnT >= (uint32_t)tcfg::LONG_MS) { longSent = true; __atomic_add_fetch(&s_long, 1, __ATOMIC_SEQ_CST); }
    last = v;
  }
}

}  // namespace

}  // namespace mcpx

// the shared bus lock (i2cbus.h): made in setup by the first module that reads
namespace i2cbus {
SemaphoreHandle_t mutex() {
  static SemaphoreHandle_t m = nullptr;
  if (!m) m = xSemaphoreCreateRecursiveMutex();
  return m;
}
}  // namespace i2cbus

namespace mcpx {

void busRecover() {
  const int SDA_ = pin::I2C_SDA, SCL_ = pin::I2C_SCL;
  pinMode(SDA_, INPUT_PULLUP);
  pinMode(SCL_, OUTPUT_OPEN_DRAIN); digitalWrite(SCL_, HIGH); delayMicroseconds(10);
  bool held = digitalRead(SDA_) == LOW;
  for (int i = 0; i < 9; i++) {                   // a slave in the middle of a byte lets go within 9 clocks
    digitalWrite(SCL_, LOW); delayMicroseconds(10);
    digitalWrite(SCL_, HIGH); delayMicroseconds(10);
  }
  pinMode(SDA_, OUTPUT_OPEN_DRAIN);                // STOP: SDA rises while SCL is high
  digitalWrite(SDA_, LOW); delayMicroseconds(10);
  digitalWrite(SCL_, HIGH); delayMicroseconds(10);
  digitalWrite(SDA_, HIGH); delayMicroseconds(10);
  pinMode(SDA_, INPUT); pinMode(SCL_, INPUT);
  if (held) Serial.println("I2C: bus was held low (reset during a transfer) -> freed");
}

bool s_started = false;                            // the encoder task + interrupt are up (only once)
// 0x20 first (as wired), then 0x21..0x27: a loose A0/A1/A2 wire moves the chip there
bool probe() {
  for (int t = 0; t < 3; t++) {
    for (uint8_t a = 0x20; a <= 0x27; a++) {
      uint8_t ad = a;
      Wire.beginTransmission(ad);
      if (Wire.endTransmission() == 0) {
        if (ad != pin::ADDR_MCP) Serial.printf("MCP23017: answers at 0x%02X, not 0x%02X - an address pin (A0..A2) is not on GND\n", ad, pin::ADDR_MCP);
        s_addr = ad; return true;
      }
    }
    delay(10);
  }
  return false;
}

bool begin() {
  if (!s_irq) s_irq = xSemaphoreCreateBinary();
  if (!probe()) { Serial.println("MCP23017: not found at 0x20"); return false; }
  // the expander keeps its state over an ESP reset: if it was left in BANK=1, IOCON sits at 0x05
  wr(0x05, 0x00);
  wr(R_IOCON, 0x04);                                 // BANK=0, INTA open-drain (ODR): GPIO46 is a strapping pin,
                                                     // an idle-high push-pull INTA would block BOOT-button download mode
  wr(0x02, 0x00);                                    // IPOLA: no inversion
  wr(0x06, 0x00);                                    // DEFVALA
  wr(R_OLATA, s_olat);                               // power gates low (on) before they become outputs
  wr(R_IODIRA, (uint8_t)~PWR_MASK);                  // PA0..PA2 outputs, the rest inputs
  wr(R_GPPUA, ENC_MASK);                             // 100k pull-ups on the encoder lines (the KY-040 has its own too)
  wr(R_INTCONA, 0x00);                               // interrupt on any change
  wr(R_GPINTENA, ENC_MASK);
  uint8_t v; rd(R_GPIOA, v);                         // clear a pending interrupt
  s_ok = true;
  if (!s_started) {
    s_started = true;
    pinMode(pin::MCP_INT, INPUT_PULLUP);             // open-drain INTA needs the pull-up
    attachInterrupt(pin::MCP_INT, onInt, FALLING);
    xTaskCreatePinnedToCore(task, "mcpEnc", 3072, nullptr, 4, nullptr, 1);
  }
  Serial.println("MCP23017: OK (encoder on PA4/PA5/PA6, INTA -> GPIO46)");
  return true;
}

bool retry() {
  if (s_ok) return true;
  return begin();
}

bool present() { return s_ok; }
uint8_t address() { return s_ok ? s_addr : 0; }

void scanText(char* out, int n) {
  int k = snprintf(out, n, "I2C:");
  for (uint8_t a = 0x08; a < 0x78 && k < n - 4; a++) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) k += snprintf(out + k, n - k, " %02X", a);
  }
  if (k == 4) snprintf(out + k, n - k, " nothing");
}

int takeSteps() { int d = (int)__atomic_exchange_n(&s_steps, 0, __ATOMIC_SEQ_CST); return tcfg::ENC_REVERSE ? -d : d; }
bool takePress() { return __atomic_exchange_n(&s_press, 0, __ATOMIC_SEQ_CST) != 0; }
bool takeLong()  { return __atomic_exchange_n(&s_long, 0, __ATOMIC_SEQ_CST) != 0; }
bool buttonDown() { return s_down; }

void power(uint8_t port, bool on) {
  if (!s_ok || port > 7) return;
  if (on) s_olat &= ~(1 << port); else s_olat |= (1 << port);
  wr(R_OLATA, s_olat);
}

}  // namespace mcpx
