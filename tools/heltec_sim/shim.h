// host shim for the Heltec V4 screen + button code (main_heltec.cpp, namespaces btn / oledui)
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <string>
#include <map>
#include <time.h>
#include <math.h>
extern "C" {
#include "u8g2.h"
}
// ---- time, pins
extern uint32_t g_now; extern bool g_btnDown;
inline uint32_t millis() { return g_now; }
inline void delay(uint32_t ms) { g_now += ms; }
#define PROGMEM
#define LOW 0
#define HIGH 1
#define OUTPUT 1
inline int digitalRead(int p) { return p == 0 ? (g_btnDown ? LOW : HIGH) : LOW; }
inline void pinMode(int, int) {}
inline void digitalWrite(int, int) {}
namespace pin { constexpr int BUTTON = 0, VEXT = 36, OLED_RST = 21, I2C_SCL = 18, I2C_SDA = 17; constexpr uint8_t ADDR_OLED = 0x3C; }
struct SerialT { template <class... A> void printf(const char* f, A... a) { ::printf(f, a...); } void println(const char* s) { ::puts(s); } };
extern SerialT Serial;
struct EspT { void restart(); };
extern EspT ESP;
// ---- Preferences (one map for all namespaces)
extern std::map<std::string, int> g_prefs;
struct Preferences {
  std::string ns;
  bool begin(const char* n, bool) { ns = n; return true; }
  void end() {}
  bool getBool(const char* k, bool d) { auto i = g_prefs.find(ns + "/" + k); return i == g_prefs.end() ? d : i->second != 0; }
  void putBool(const char* k, bool v) { g_prefs[ns + "/" + k] = v; }
};
// ---- U8G2 C++ shim over the C library (a full-frame buffer, no display)
#define U8G2_R0 (&u8g2_cb_r0)
struct U8G2_SSD1306_128X64_NONAME_F_HW_I2C {
  u8g2_t u;
  U8G2_SSD1306_128X64_NONAME_F_HW_I2C(const u8g2_cb_t* r, int, int, int) {
    u8g2_Setup_ssd1306_i2c_128x64_noname_f(&u, r, u8x8_byte_empty, u8x8_dummy_cb);
    u8g2_InitDisplay(&u); u8g2_SetFontMode(&u, 0);
  }
  void setI2CAddress(uint8_t) {}
  bool begin() { return true; }
  void enableUTF8Print() {}
  void setContrast(uint8_t) {}
  void setPowerSave(uint8_t v) { power = v; }
  void clearBuffer() { u8g2_ClearBuffer(&u); }
  void sendBuffer() { frames++; }
  void setFont(const uint8_t* f) { u8g2_SetFont(&u, f); }
  void setDrawColor(uint8_t c) { u8g2_SetDrawColor(&u, c); }
  void drawBox(int x, int y, int w, int h) { u8g2_DrawBox(&u, x, y, w, h); }
  void drawFrame(int x, int y, int w, int h) { u8g2_DrawFrame(&u, x, y, w, h); }
  void drawDisc(int x, int y, int r) { u8g2_DrawDisc(&u, x, y, r, U8G2_DRAW_ALL); }
  void drawHLine(int x, int y, int w) { u8g2_DrawHLine(&u, x, y, w); }
  void drawVLine(int x, int y, int h) { u8g2_DrawVLine(&u, x, y, h); }
  void drawPixel(int x, int y) { u8g2_DrawPixel(&u, x, y); }
  void drawCircle(int x, int y, int r) { u8g2_DrawCircle(&u, x, y, r, U8G2_DRAW_ALL); }
  void drawXBMP(int x, int y, int w, int h, const uint8_t* b) { u8g2_DrawXBMP(&u, x, y, w, h, b); }
  void setFontMode(uint8_t m) { u8g2_SetFontMode(&u, m); }
  void setBitmapMode(uint8_t m) { u8g2_SetBitmapMode(&u, m); }
  void setClipWindow(int x0, int y0, int x1, int y1) { u8g2_SetClipWindow(&u, x0, y0, x1, y1); }
  void setMaxClipWindow() { u8g2_SetMaxClipWindow(&u); }
  int  drawUTF8(int x, int y, const char* s) { return u8g2_DrawUTF8(&u, x, y, s); }
  int  drawStr(int x, int y, const char* s) { return u8g2_DrawStr(&u, x, y, s); }
  int  getUTF8Width(const char* s) { return u8g2_GetUTF8Width(&u, s); }
  int  getStrWidth(const char* s) { return u8g2_GetStrWidth(&u, s); }
  uint8_t* getBufferPtr() { return u8g2_GetBufferPtr(&u); }
  bool pixel(int x, int y) { uint8_t* b = u8g2_GetBufferPtr(&u); return b[(y / 8) * 128 + x] & (1 << (y & 7)); }
  int power = 0, frames = 0;
};
// ---- the modules the screen reads
#define FW_VERSION "2.0.0-test"
namespace os { extern bool g_ua; void saveLang(); inline const char* L(const char* en, const char* ua) { return g_ua ? ua : en; }
  namespace settings { uint32_t screenMs(); } }
namespace qs { extern int s_bright; }
namespace mesh { constexpr int MAX_TEXT = 200; constexpr uint32_t OPEN_CH = 0xFFFFFFFEUL; }
namespace chat { constexpr uint32_t ALL = 0xFFFFFFFFUL;
  enum Kind : uint8_t { TEXT = 0, VOICE = 1 };
  enum Status : uint8_t { QUEUED = 0, SENDING = 1, SENT = 2, DELIVERED = 3, FAILED = 4, RX = 5 };
  struct Entry { uint32_t id, from, to, peer, ts; uint8_t kind, status; uint16_t durMs; bool mine; char text[mesh::MAX_TEXT + 1]; };
  struct Conv { uint32_t peer; int count, unread; uint32_t lastTs; bool lastMine; uint8_t lastKind; uint16_t lastDurMs; char preview[48]; };
  int convCount(); bool conv(int i, Conv& o); int convIndex(uint32_t p); int count(uint32_t p); bool get(uint32_t p, int i, Entry& o);
  int unread(); int unread(uint32_t p); void markRead(uint32_t p); int clearConv(uint32_t p); void peerName(uint32_t p, char* o, int n); }
namespace gps { void toLocal(time_t t, struct tm& m); }
namespace mesh {
  const char* ownerName(); uint32_t nodeId(); int nodeCount(); bool isEnabled(); bool radioOk(); float freqMHz(); int sf(); float bwKHz();
  int txPowerOut(); const char* profileName(); const char* femName(); uint32_t airLimitMs(); uint32_t airUsedMs();
  bool setEnabled(bool); void nodeName(uint32_t id, char* o, int n);
  struct NodeInfo { uint32_t id; uint32_t ageMs; int16_t rssi; int16_t snr; uint8_t hops;
    bool hasPos; double lat, lon; int8_t battery; uint16_t mv; };
  int nodeAll(); bool nodeGet(int i, NodeInfo& o); bool nodeFind(uint32_t id, NodeInfo& o); uint8_t nodeRole(uint32_t id); bool nodeDmKey(uint32_t id);
}
namespace mid { bool ready(); const char* netName(); bool founder(); }
namespace phonelink { enum State : uint8_t { OFF, WAITING, CONNECTED, PAIRING, READY };
  State state(); uint32_t passkey(); const char* phoneName(); bool failed(); bool hasBond(); void setOn(bool); bool isOn(); uint32_t seq(); }
namespace sos {
  struct In { uint32_t from; uint8_t type; uint32_t lastMs; bool cancelled; };
  bool start(int t); void stop(); bool active(); int type(); int inCount(); bool inGet(int i, In& o); }
namespace wifinet { const char* apSsid(); }
namespace ks { enum State : uint8_t { PLAIN = 0, OPEN, LOCKED, FOREIGN, BROKEN };
  constexpr int RC_DIGITS = 24; enum Err { OK = 0, E_STATE = 1, E_SHORT, E_CHIP, E_BURN, E_WRITE, E_VERIFY, E_MEM, E_SAME, E_CODE };
  State state(); bool hmacError(); int protect(bool, const char*, char*); void wipe(); }
extern int g_battPct;
