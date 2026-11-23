// ============================================================
//  oled.cpp  -  SSD1306 128x32 on the shared I2C bus (see oled.h)
//
//  Init sequence: SSD1306 datasheet rev 1.1, "software initialization"
//  flow chart, with the values a 128x32 module needs (MUX 0x1F, COM pins 0x02,
//  charge pump on). Horizontal addressing: 512 bytes fill the 4 pages.
//  Every Wire transaction is short (one command, or 1 + 16 data bytes): the
//  Arduino Wire lock lets the encoder task and the CardKB reads in between.
// ============================================================
#include "oled.h"
#include "config.h"
#include <Arduino.h>
#include <Wire.h>
#include <string.h>

namespace oled {
namespace {

uint8_t  s_addr = 0;
uint8_t  s_pend[W * H / 8];           // SSD1306 page layout, waiting to be sent
uint8_t  s_sent[W * H / 8];           // what the screen shows now
bool     s_dirty = false, s_first = true;
int      s_power = -1;                // wanted display on / off (-1 = no change)
portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
TaskHandle_t s_task = nullptr;

bool cmd(uint8_t c) {
  Wire.beginTransmission(s_addr);
  Wire.write(0x00); Wire.write(c);                     // Co = 0, D/C = 0: a command
  return Wire.endTransmission() == 0;
}
bool cmd2(uint8_t c, uint8_t v) {
  Wire.beginTransmission(s_addr);
  Wire.write(0x00); Wire.write(c); Wire.write(v);
  return Wire.endTransmission() == 0;
}

bool init() {
  static const uint8_t SEQ[] = {
    0xAE,              // display off
    0xD5, 0x80,        // clock divide / oscillator
    0xA8, 0x1F,        // multiplex: 32 rows
    0xD3, 0x00,        // display offset 0
    0x40,              // start line 0
    0x8D, 0x14,        // charge pump on (the module has no external VCC)
    0x20, 0x00,        // horizontal addressing
    0xA1,              // segment remap: column 127 = SEG0
    0xC8,              // COM scan from COM[N-1]
    0xDA, 0x02,        // COM pins: sequential, no remap (128x32)
    0x81, 0x8F,        // contrast
    0xD9, 0xF1,        // pre-charge
    0xDB, 0x40,        // VCOMH
    0xA4,              // show the RAM
    0xA6,              // normal (not inverted)
    0x2E,              // no scrolling
  };
  for (uint8_t c : SEQ) if (!cmd(c)) return false;
  return true;
}

void sendAll(const uint8_t* buf) {
  cmd(0x21); cmd(0); cmd(W - 1);                       // columns 0..127
  cmd(0x22); cmd(0); cmd(H / 8 - 1);                   // pages 0..3
  for (int i = 0; i < W * H / 8; i += 16) {
    Wire.beginTransmission(s_addr);
    Wire.write(0x40);                                  // Co = 0, D/C = 1: data
    Wire.write(buf + i, 16);
    Wire.endTransmission();
  }
}

void task(void*) {
  uint8_t local[W * H / 8];
  for (;;) {
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(1000));
    int pw;
    bool send = false;
    portENTER_CRITICAL(&s_mux);
    pw = s_power; s_power = -1;
    if (s_dirty) { memcpy(local, s_pend, sizeof(local)); s_dirty = false; send = true; }
    portEXIT_CRITICAL(&s_mux);
    if (send && (s_first || memcmp(local, s_sent, sizeof(local)))) {
      sendAll(local);
      memcpy(s_sent, local, sizeof(local));
      if (s_first) { cmd(0xAF); s_first = false; }     // on only once there is a picture (no RAM garbage flash)
    }
    if (pw >= 0 && !s_first) cmd(pw ? 0xAF : 0xAE);
  }
}

}  // namespace

bool begin() {
  for (uint8_t a : {(uint8_t)0x3C, (uint8_t)0x3D}) {
    Wire.beginTransmission(a);
    if (Wire.endTransmission() == 0) { s_addr = a; break; }
  }
  if (!s_addr) { Serial.println("OLED: not found (0x3C / 0x3D)"); return false; }
  if (!init()) { Serial.println("OLED: init failed"); s_addr = 0; return false; }
  xTaskCreatePinnedToCore(task, "oled", 3072, nullptr, 1, &s_task, 0);
  Serial.printf("OLED: SSD1306 128x32 at 0x%02X\n", s_addr);
  return true;
}

bool present() { return s_addr != 0; }

void push(const uint8_t* sp) {
  if (!s_addr || !sp) return;
  uint8_t pg[W * H / 8];
  memset(pg, 0, sizeof(pg));
  // sprite: row-major, 16 bytes per row, bit 7 = the leftmost pixel
  // SSD1306: page p = rows 8p..8p+7, one byte per column, bit 0 = the top row
  for (int y = 0; y < H; y++) {
    const uint8_t* row = sp + y * (W / 8);
    uint8_t bit = 1 << (y & 7);
    uint8_t* page = pg + (y >> 3) * W;
    for (int x = 0; x < W; x++) if (row[x >> 3] & (0x80 >> (x & 7))) page[x] |= bit;
  }
  portENTER_CRITICAL(&s_mux);
  memcpy(s_pend, pg, sizeof(pg)); s_dirty = true;
  portEXIT_CRITICAL(&s_mux);
  if (s_task) xTaskNotifyGive(s_task);
}

void power(bool on) {
  if (!s_addr) return;
  portENTER_CRITICAL(&s_mux); s_power = on ? 1 : 0; portEXIT_CRITICAL(&s_mux);
  if (s_task) xTaskNotifyGive(s_task);
}

}  // namespace oled
