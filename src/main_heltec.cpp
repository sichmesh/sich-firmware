// ============================================================
//  main_heltec.cpp  -  SICH on a Heltec WiFi LoRa 32 V4 (env heltec-v4; main.cpp is the SICH-S3's)
//
//  The same mesh core (protocol v2, chat, network, keys) as the SICH-S3, run from the SICH Mesh phone app
//  over Bluetooth: the app talks to webapi::api() exactly as on the S3. The board's own screen and button
//  only show what is going on:
//    OLED 128x64: the node, its network, the last message, the radio, Bluetooth (the pairing code).
//    PRG button : press = the next page (and wakes the screen), hold = "yes" where a page asks.
//  Not on this board (the app hides them): the map, THE AIR scanner, EW, voice, Wi-Fi / the web panel,
//  GPS, sound.
// ============================================================
#include <Arduino.h>
#include <esp_heap_caps.h>
#include "psstack.h"
#include <dirent.h>
#include <sys/stat.h>
#include "mbedtls/platform.h"
#include <esp_attr.h>
#include <esp_core_dump.h>
#include <esp_system.h>
#include <Preferences.h>
#include <nvs.h>
#include "host/ble_store.h"
#include <Wire.h>
#include <WiFi.h>
#include <ArduinoJson.h>
#include <U8g2lib.h>
#include <qrcode.h>
#include "config.h"
#include "lora_mesh.h"
#include "gps.h"
#include "compass.h"
#include "crumb.h"
#include "keyboard.h"
#include "sdcard.h"
#include "mapview.h"
#include "voice.h"
#include "chat.h"
#include "devtools.h"
#include "sos.h"
#include "ew.h"
#include "scan.h"
#include "seccore.h"
#include "keystore.h"
#include "meshid.h"
#include "fwupd.h"
#include "fwnet.h"
#include "vault.h"
#include "webpkg.h"
#include "websrv.h"
#include "audio.h"
#include "wifinet.h"
#include "captlog.h"
#include "orlyk.h"
#include "phonelink.h"
#include "buzzer.h"

void drawFrame();

#include "i2cbus.h"
namespace i2cbus {                       // (mcpx.cpp holds it on the S3; no expander here)
SemaphoreHandle_t mutex() { static SemaphoreHandle_t m = xSemaphoreCreateRecursiveMutex(); return m; }
}

// ============================================================ what web_api.inc reads from the UI
namespace os {
bool g_ua = false;                       // English by default, as on the S3 (the app sets it)
inline const char* L(const char* en, const char* ua) { return g_ua ? ua : en; }
void loadLang() { Preferences p; p.begin("ui", true); g_ua = p.getUChar("ua", 0) != 0; p.end(); }
void saveLang() { Preferences p; p.begin("ui", false); p.putUChar("ua", g_ua ? 1 : 0); p.end(); }
const char* sn() { static char b[6]; snprintf(b, sizeof(b), "%04X", (unsigned)(mesh::nodeId() & 0xFFFF)); return b; }
#include "pointfmt.inc"

namespace settings {                     // the same NVS keys as the S3: the screen timeout darkens the OLED
const int SHADE_OPT[3] = {4, 6, 10};
const int SCR_OPT[6] = {15, 30, 60, 120, 300, 0};     // 0 = never
int s_shade = 1, s_scr = 2;
void load() { Preferences p; p.begin("ui", true); s_shade = p.getUChar("shade", 1); s_scr = p.getUChar("scr", 2); p.end();
  if (s_shade > 2) s_shade = 1; if (s_scr > 5) s_scr = 2; }
void save() { Preferences p; p.begin("ui", false); p.putUChar("shade", s_shade); p.putUChar("scr", s_scr); p.end(); }
uint32_t screenMs() { return SCR_OPT[s_scr] * 1000UL; }
}  // namespace settings

namespace scanui {                       // no scanner on this board: it never runs
int s_bands = 0, s_last = 1;
void start(int) {}
void stop() {}
}  // namespace scanui

namespace dv { namespace snif {
#include "sniftype.inc"
} }
}  // namespace os

namespace oledui { void contrast(int pct); void wake(); }

namespace qs {                           // brightness = the OLED contrast
int s_bright = 100;
void apply() { oledui::contrast(s_bright); }
void load() { Preferences p; p.begin("sich", true); s_bright = p.getUChar("bl", 100); p.end(); if (s_bright < 5 || s_bright > 100) s_bright = 100; }
void save() { Preferences p; p.begin("sich", false); p.putUChar("bl", (uint8_t)s_bright); p.end(); }
}  // namespace qs

namespace standby {
void poke() { oledui::wake(); }
}

// ---- the "black box": what ran when the chip restarted (as main.cpp) ----
RTC_NOINIT_ATTR uint32_t g_crumbMagic;
RTC_NOINIT_ATTR volatile uint32_t g_crumbUi;
RTC_NOINIT_ATTR volatile uint32_t g_crumbLd;
char g_lastCrash[96] = "";
char g_dump1[64] = "", g_dump2[64] = "";
static const char* resetName(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_PANIC:    return "CRASH (panic)";
    case ESP_RST_INT_WDT:  return "WATCHDOG (interrupt)";
    case ESP_RST_TASK_WDT: return "WATCHDOG (task)";
    case ESP_RST_WDT:      return "WATCHDOG";
    case ESP_RST_BROWNOUT: return "POWER DIP (brownout)";
    default:               return nullptr;
  }
}
static void dumpBoot() {
  if (esp_core_dump_image_check() == ESP_OK) {
    esp_core_dump_summary_t* d = (esp_core_dump_summary_t*)calloc(1, sizeof(esp_core_dump_summary_t));
    if (d && esp_core_dump_get_summary(d) == ESP_OK) {
      d->exc_task[15] = 0;
      snprintf(g_dump1, sizeof(g_dump1), "%s @%08lx c%lu v%08lx %.6s", d->exc_task, (unsigned long)d->exc_pc,
               (unsigned long)d->ex_info.exc_cause, (unsigned long)d->ex_info.exc_vaddr, (const char*)d->app_elf_sha256);
      int n = 0;
      for (uint32_t i = 0; i < d->exc_bt_info.depth && i < 5 && n < (int)sizeof(g_dump2) - 10; i++)
        n += snprintf(g_dump2 + n, sizeof(g_dump2) - n, "%s%08lx", i ? " " : "", (unsigned long)d->exc_bt_info.bt[i]);
      Serial.printf("CORE DUMP: %s | %s\n", g_dump1, g_dump2);
      Preferences p; p.begin("sichdbg", false); p.putString("d1", g_dump1); p.putString("d2", g_dump2); p.end();
    }
    free(d);
    esp_core_dump_image_erase();
    return;
  }
  Preferences p; p.begin("sichdbg", true);
  p.getString("d1", g_dump1, sizeof(g_dump1)); p.getString("d2", g_dump2, sizeof(g_dump2));
  p.end();
}
static void crumbBoot() {
  const char* rn = resetName(esp_reset_reason());
  if (rn) { snprintf(g_lastCrash, sizeof(g_lastCrash), "%s", rn); Serial.printf("LAST RESTART: %s\n", g_lastCrash); }
  g_crumbMagic = 0x51C4B0C5; g_crumbUi = 0; g_crumbLd = 0;
}

#include "join.h"
#include "web_api.inc"                   // the API the phone app uses (the same file as on the S3)

// ============================================================ battery
static int g_battPct = -1;
static int batteryCached() { return g_battPct; }
static void batteryPoll() {
  static uint32_t t = 0;
  if (t && millis() - t < 30000) return;
  t = millis();
  digitalWrite(pin::VBAT_CTRL, HIGH); delay(2);          // the divider in
  uint32_t mv = 0;
  for (int i = 0; i < 8; i++) mv += analogReadMilliVolts(pin::VBAT_ADC);
  digitalWrite(pin::VBAT_CTRL, LOW);
  mv = (uint32_t)(mv / 8 * pin::VBAT_MUL);
  if (mv < 3000 || mv > 4450) { g_battPct = -1; return; }   // no cell (USB only)
  static const uint16_t MV[] = {3300, 3500, 3600, 3700, 3750, 3800, 3900, 4000, 4100, 4200};
  static const uint8_t  PC[] = {0,    5,    10,   30,   45,   55,   70,   82,   92,   100};
  int pct = 100;
  if (mv <= MV[0]) pct = 0;
  else for (int i = 1; i < 10; i++) if (mv <= MV[i]) { pct = PC[i - 1] + (int)((mv - MV[i - 1]) * (PC[i] - PC[i - 1]) / (MV[i] - MV[i - 1])); break; }
  g_battPct = pct;
}

// ============================================================ the button (PRG, GPIO0 to GND)
namespace btn {
constexpr uint32_t LONG_MS = 1000, SURE_MS = 3000, DEBOUNCE_MS = 30;
bool s_down = false, s_long = false, s_sure = false;
uint32_t s_t = 0, s_pressAt = 0;           // s_pressAt: when the press now held began
enum Ev { NONE, SHORT, LONG, SURE };        // SURE: held 3 s (what cannot be undone asks for it)
Ev poll() {
  bool d = digitalRead(pin::BUTTON) == LOW;
  uint32_t now = millis();
  if (d != s_down && now - s_t >= DEBOUNCE_MS) {
    s_down = d; s_t = now;
    if (d) { s_pressAt = now; return NONE; }
    bool wasLong = s_long; s_long = s_sure = false; return wasLong ? NONE : SHORT;      // released
  }
  if (s_down && !s_long && now - s_t >= LONG_MS) { s_long = true; return LONG; }      // held: fires once, while held
  if (s_down && s_long && !s_sure && now - s_t >= SURE_MS) { s_sure = true; return SURE; }
  return NONE;
}
}  // namespace btn

// ============================================================ the OLED
namespace oledui {
U8G2_SSD1306_128X64_NONAME_F_HW_I2C u8g2(U8G2_R0, pin::OLED_RST, pin::I2C_SCL, pin::I2C_SDA);
bool     s_ok = false, s_dirty = true, s_dark = false;
uint32_t s_lastInput = 0;

// what is on screen: the drum (the app's vertical "revolver": a press turns it, a hold opens the item in the middle),
// a section, the chats, one chat, an SOS
enum View { V_DRUM = 0, V_CHATS, V_THREAD, V_NODES, V_SOSOUT, V_RADIO, V_DEV, V_SOS, V_NODE };
enum Sec { S_CHATS = 0, S_NODES, S_SOS, S_RADIO, S_DEV, S_N };     // the drum's items
int s_lsSel = 0;                         // a section's drum (nodes, SOS, radio, device): the row in the middle
uint32_t s_ndId = 0;                     // ...the nodes: whose row it is (the list is sorted by the last heard)
int s_view = V_DRUM;
int s_sec = S_CHATS;                     // the drum: the item in the middle
int s_chSel = 0;                         // the chats: the item in the middle (the conversations, then BACK)
uint32_t s_chPeer = 0;                   // ...whose it is (0 = BACK): the row follows it when the list is sorted again
uint32_t s_thPeer = chat::ALL;           // one chat: whose
int s_thSel = 0;                         // ...the card: 0 = the newest message .. n-1 = the oldest, n = DELETE, n+1 = BACK
                                         //    (no messages: 0 = "none yet", 1 = BACK: nothing to delete)
int s_thFrom = 1;                        // ...where BACK returns: the chats or the nodes (V_CHATS / V_NODES)
uint32_t s_animAt = 0;                   // the last turn: the items slide one row up (ANIM_MS)
constexpr int ANIM_MS = 280;
// what a page asks before everything else
enum Mode { M_PAGES, M_LOCK, M_WIPE };   // (no PIN here: the chip key is never written by this board, see heltec-v4.md)
int s_mode = M_PAGES;
uint32_t s_modeAt = 0;                  // when the page that asks came up: a press older than it never answers it
void setMode(int m) { s_mode = m; s_modeAt = millis(); }
bool fresh() { return (int32_t)(btn::s_pressAt - s_modeAt) > 0; }

// the last message heard
uint32_t s_msgFrom = 0, s_msgPeer = 0, s_msgAt = 0;
char s_msgText[mesh::MAX_TEXT + 1] = "";
bool s_msgSos = false;

void contrast(int pct) { if (s_ok) u8g2.setContrast((uint8_t)(pct * 255 / 100)); }
void wake() {
  s_lastInput = millis();
  if (s_dark) { s_dark = false; if (s_ok) u8g2.setPowerSave(0); }
  s_dirty = true;
}

bool begin() {
  pinMode(pin::VEXT, OUTPUT); digitalWrite(pin::VEXT, LOW);    // Vext on: the OLED's supply
  delay(50);
  u8g2.setI2CAddress(pin::ADDR_OLED << 1);
  s_ok = u8g2.begin();
  if (!s_ok) { Serial.println("OLED: not found"); return false; }
  u8g2.enableUTF8Print();
  contrast(qs::s_bright);
  s_lastInput = millis();
  return true;
}

// ---- drawing helpers: 128 x 64, the 6x13 font = 21 characters a line ----
const uint8_t* F_S = u8g2_font_5x8_t_cyrillic;
const uint8_t* F_M = u8g2_font_6x13_t_cyrillic;
const uint8_t* F_L = u8g2_font_9x15_t_cyrillic;

// the OLED fonts have no typographic punctuation (it would draw as nothing): plain look-alikes, in place
void punct(char* t) {
  char* o = t;
  for (const char* p = t; *p;) {
    const uint8_t a = (uint8_t)p[0], b = (uint8_t)p[1], c = b ? (uint8_t)p[2] : 0;
    if (a == 0xC2 && b == 0xB7) { *o++ = '|'; p += 2; }                                     // middle dot
    else if (a == 0xC2 && (b == 0xAB || b == 0xBB)) { *o++ = '"'; p += 2; }               // « »
    else if (a == 0xCA && b == 0xBC) { *o++ = '\''; p += 2; }                             // modifier apostrophe
    else if (a == 0xE2 && b == 0x80 && (c == 0x98 || c == 0x99)) { *o++ = '\''; p += 3; } // ' '
    else if (a == 0xE2 && b == 0x80 && (c == 0x9C || c == 0x9D)) { *o++ = '"'; p += 3; }  // " "
    else if (a == 0xE2 && b == 0x80 && (c == 0x93 || c == 0x94)) { *o++ = '-'; p += 3; }  // en / em dash
    else if (a == 0xE2 && b == 0x80 && c == 0xA6) { *o++ = '.'; *o++ = '.'; *o++ = '.'; p += 3; }   // ellipsis (3 bytes -> 3)
    else *o++ = *p++;
  }
  *o = 0;
}
// cut a UTF-8 text to what fits in w pixels (with ".." when cut)
void fit(char* t, int w, int cap = 128) {
  punct(t);
  if (u8g2.getUTF8Width(t) <= w) return;
  int n = strlen(t);
  while (n > 0) {
    do n--; while (n > 0 && ((uint8_t)t[n] & 0xC0) == 0x80);
    char keep = t[n]; t[n] = 0;
    char tmp[128]; snprintf(tmp, sizeof(tmp), "%s..", t);
    t[n] = keep;
    if (u8g2.getUTF8Width(tmp) <= w) { snprintf(t, cap, "%s", tmp); return; }
  }
}
void line(const uint8_t* f, int x, int y, const char* s, int w = 128) {
  char b[128]; snprintf(b, sizeof(b), "%s", s);
  u8g2.setFont(f); fit(b, w - x); u8g2.drawUTF8(x, y, b);
}
void center(const uint8_t* f, int y, const char* s) {
  char b[128]; snprintf(b, sizeof(b), "%s", s);
  u8g2.setFont(f); fit(b, 128); u8g2.drawUTF8((128 - u8g2.getUTF8Width(b)) / 2, y, b);
}

// ---- the boot screen: the SICH-S3's (os::boot in ui_os.inc) in one colour, 128 x 64 (heltec_boot.inc) ----
// The same parts: the bar "SICH MESH ... S/N", the emblem block, the SELF-TEST block whose lines appear as
// their parts come up, LOADING with the percentage and the dotted bar; the same steps and timing as the S3's
// setup(). What does not fit 64 lines: PEOPLE'S NON-COMMERCIAL PROJECT and the scanlines.
#include "heltec_boot.inc"
namespace boot {
struct Line { const char* name; char res[8]; bool ok; };
Line s_ln[6];
int  s_n = 0, s_pct = 0;
const uint8_t* F_T = u8g2_font_4x6_tr;                            // the S3's small font, at this size
void corners(int x0, int y0, int x1, int y1) {
  u8g2.drawHLine(x0, y0, 4); u8g2.drawVLine(x0, y0, 4); u8g2.drawHLine(x1 - 3, y0, 4); u8g2.drawVLine(x1, y0, 4);
  u8g2.drawHLine(x0, y1, 4); u8g2.drawVLine(x0, y1 - 3, 4); u8g2.drawHLine(x1 - 3, y1, 4); u8g2.drawVLine(x1, y1 - 3, 4);
}
void frame() {
  if (!s_ok) return;
  u8g2.clearBuffer();
  u8g2.setDrawColor(1); u8g2.setFont(F_S);                         // the bar: the S3's bright text on its dark panel
  u8g2.drawStr(1, 7, "SICH MESH");                                // (the version: not room for it here)
  char b[16]; snprintf(b, sizeof(b), "S/N %s", os::sn()); u8g2.drawStr(127 - u8g2.getStrWidth(b), 7, b);
  for (int x = 0; x < 128; x += 4) u8g2.drawHLine(x, 10, 2);       // the hazard stripe
  corners(0, 12, 46, 50);                                          // the emblem block
  corners(49, 12, 127, 50);                                        // the self-test block
  u8g2.drawXBMP(23 - BOOT_LOGO_W / 2, 14, BOOT_LOGO_W, BOOT_LOGO_H, BOOT_LOGO);
  u8g2.drawXBMP(23 - BOOT_WORD_W / 2, 46 - BOOT_WORD_H + 2, BOOT_WORD_W, BOOT_WORD_H, BOOT_WORD);
  u8g2.setFont(F_T);
  u8g2.drawStr(52, 19, "SELF-TEST");
  for (int i = 0; i < s_n; i++) {
    const int y = 26 + i * 6;
    char nm[16]; snprintf(nm, sizeof(nm), "%s", s_ln[i].name);
    int k = strlen(nm); while (k < 11) nm[k++] = '.'; nm[k] = 0;
    u8g2.drawStr(52, y, nm);
    char r[10];
    if (s_ln[i].ok && !strcmp(s_ln[i].res, "OK")) snprintf(r, sizeof(r), "[ OK ]"); else snprintf(r, sizeof(r), "%s", s_ln[i].res);
    u8g2.drawStr(126 - u8g2.getStrWidth(r), y, r);
  }
  u8g2.drawStr(1, 57, "LOADING");
  snprintf(b, sizeof(b), "%d%%", s_pct); u8g2.drawStr(127 - u8g2.getStrWidth(b), 57, b);
  u8g2.drawStr(0, 64, "["); u8g2.drawStr(124, 64, "]");
  const int lit = s_pct * 29 / 100;                                // the dotted bar: lit columns full, the rest a dot
  for (int i = 0; i < 29; i++) {
    const int x = 6 + i * 4;
    if (i < lit) { u8g2.drawHLine(x, 59, 2); u8g2.drawHLine(x, 61, 2); u8g2.drawHLine(x, 63, 2); }
    else u8g2.drawPixel(x, 61);
  }
  u8g2.sendBuffer();
}
// a self-test line, shown with its result
void result(const char* name, const char* res, bool ok) {
  if (s_n >= 5) { for (int i = 0; i < s_n - 1; i++) s_ln[i] = s_ln[i + 1]; s_n--; }   // 5 lines fit: the oldest scrolls away
  s_ln[s_n].name = name; snprintf(s_ln[s_n].res, sizeof(s_ln[s_n].res), "%s", res); s_ln[s_n].ok = ok; s_n++;
  frame();
}
void progress(int pct, int ms = 0) {
  const int from = s_pct;
  if (ms <= 0 || pct <= from) { s_pct = pct; frame(); return; }
  const uint32_t t0 = millis();
  for (;;) {
    const uint32_t t = millis() - t0;
    if (t >= (uint32_t)ms) break;
    s_pct = from + (pct - from) * (int)t / ms;
    frame();
    delay(16);
  }
  s_pct = pct; frame();
}
void fadeIn() {                                                    // the S3's backlight fade: the OLED's contrast
  frame();
  if (!s_ok) return;
  for (int c = 0; c <= 100; c += 6) { contrast(c * qs::s_bright / 100); delay(12); }
  contrast(qs::s_bright);
}
}  // namespace boot
// the title bar: inverted, the page dots on the right
// the bar on top: a title on the left, a short text on the right (the battery, "3/12")
void title(const char* t, bool dots = true, const char* right = nullptr) {
  (void)dots;
  u8g2.setDrawColor(1); u8g2.drawBox(0, 0, 128, 11);
  u8g2.setDrawColor(0);
  u8g2.setFont(F_S);
  int rw = right && right[0] ? u8g2.getUTF8Width(right) : 0;
  if (rw) u8g2.drawUTF8(126 - rw, 8, right);
  char b[64]; snprintf(b, sizeof(b), "%s", t);
  fit(b, rw ? 120 - rw : 124, sizeof(b)); u8g2.drawUTF8(2, 8, b);
  u8g2.setDrawColor(1);
}
// a text over several lines (word wrap by bytes that fit), up to `rows`
void wrap(const uint8_t* f, int y0, int dy, int rows, const char* s) {
  u8g2.setFont(f);
  char all[mesh::MAX_TEXT * 3 + 1]; snprintf(all, sizeof(all), "%s", s); punct(all);
  const char* p = all;
  for (int r = 0; r < rows && *p; r++) {
    char b[128]; int n = 0, lastSp = -1;
    while (p[n] && n < 120) {
      int k = 1; while (p[n + k] && ((uint8_t)p[n + k] & 0xC0) == 0x80) k++;
      memcpy(b, p, n + k); b[n + k] = 0;
      if (u8g2.getUTF8Width(b) > 126) break;
      if (p[n] == ' ') lastSp = n;
      n += k;
    }
    int take = (p[n] && lastSp > 0) ? lastSp : n;
    if (take <= 0) take = n > 0 ? n : 1;
    memcpy(b, p, take); b[take] = 0;
    if (r == rows - 1 && p[take]) {                // more than fits: the last line ends with ".."
      fit(b, 116, sizeof(b));
      int n = strlen(b); if (n < 2 || strcmp(b + n - 2, "..")) snprintf(b + n, sizeof(b) - n, "..");
    }
    u8g2.drawUTF8(1, y0 + r * dy, b);
    p += take; while (*p == ' ') p++;
  }
}

// the phone link in one or two words (after "Phone:" on the status page, alone on the phone page)
const char* btText() {
  switch (phonelink::state()) {
    case phonelink::OFF:       return phonelink::failed() ? os::L("Bluetooth failed", "помилка Bluetooth") : os::L("Bluetooth off", "Bluetooth вимкн.");
    case phonelink::WAITING:   return phonelink::hasBond() ? os::L("waiting", "чекаю") : os::L("not paired", "не спарено");
    case phonelink::CONNECTED: return os::L("connecting", "з'єднується");
    case phonelink::PAIRING:   return os::L("pairing", "парування");
    case phonelink::READY:     return os::L("connected", "підключено");
  }
  return "";
}
// "2 nodes" / "2 вузли" (Ukrainian: 1 вузол, 2-4 вузли, 5+ вузлів)
void nodesText(int n, char* o, int len) {
  const int t = n % 100, u = n % 10;
  const char* ua = (t >= 11 && t <= 14) ? "вузлів" : u == 1 ? "вузол" : (u >= 2 && u <= 4) ? "вузли" : "вузлів";
  snprintf(o, len, "%d %s", n, os::L(n == 1 ? "node" : "nodes", ua));
}
void ageText(uint32_t ms, char* o, int n) {
  uint32_t s = ms / 1000;
  if (s < 60) snprintf(o, n, "%lus", (unsigned long)s);
  else if (s < 3600) snprintf(o, n, "%lum", (unsigned long)(s / 60));
  else snprintf(o, n, "%luh", (unsigned long)(s / 3600));
}

// an SOS heard: who, how long ago (a press or a hold: back to the drum)
void pageSos() {
  title("SOS", false);
  char nm[32]; mesh::nodeName(s_msgFrom, nm, sizeof(nm));
  char ag[12]; ageText(millis() - s_msgAt, ag, sizeof(ag));
  line(F_M, 1, 24, nm, 100);
  u8g2.setFont(F_S); u8g2.drawUTF8(127 - u8g2.getUTF8Width(ag), 23, ag);
  wrap(F_M, 38, 13, 2, s_msgText);
}

// ---- the drum: the app's revolver in 3D. The rows stand on a cylinder turning about a level axis: each row is
// drawn flat into a strip, then put on the screen squeezed by its angle (cos) and by perspective, and faded by
// an ordered dither the further it turns away (the app's alpha). A press turns it one row (ANIM_MS, eased);
// the row in the middle sits in a fixed frame between two arrows, as in the app.
constexpr int RH = 22;                                          // a row, flat: the name (13 px) + a line about it (8)
constexpr int CY = 38;                                          // the cylinder's axis on the screen
constexpr float RAD = 34, STEP_DEG = 38, PERSP = 100;           // its radius, degrees between rows, the eye's distance
// a padlock 7 x 8: closed = our network's channel, open = the open network
const uint8_t LOCK_C[8] = {0x1C, 0x22, 0x22, 0x7F, 0x77, 0x77, 0x7F, 0x00};
const uint8_t LOCK_O[8] = {0x0E, 0x11, 0x01, 0x7F, 0x77, 0x77, 0x7F, 0x00};   // the shackle lifted off its right side
const uint8_t* F_B = u8g2_font_6x13B_t_cyrillic;                // a row's name: bold
float animE() {                                                 // 0 at the press .. 1 at rest (eased out)
  uint32_t t = millis() - s_animAt;
  if (t >= (uint32_t)ANIM_MS) return 1;
  float x = (float)t / ANIM_MS;
  return 1 - (1 - x) * (1 - x) * (1 - x);
}
bool animating() { return millis() - s_animAt < (uint32_t)ANIM_MS; }

// the frame buffer (SSD1306 layout: a byte = 8 pixels down) and flat strips (16 bytes a line, 8 pixels across)
inline bool fbPx(const uint8_t* b, int x, int y) { return b[(y >> 3) * 128 + x] >> (y & 7) & 1; }
inline void fbSet(uint8_t* b, int x, int y, bool on) { uint8_t m = 1 << (y & 7); uint8_t& c = b[(y >> 3) * 128 + x]; c = on ? (c | m) : (c & ~m); }
inline bool stripPx(const uint8_t* s, int x, int y) { return s[y * 16 + (x >> 3)] >> (x & 7) & 1; }
void grab(uint8_t* strip, int y0, int h) {                      // lines y0.. of the frame -> a strip
  const uint8_t* b = u8g2.getBufferPtr();
  memset(strip, 0, h * 16);
  for (int y = 0; y < h; y++) for (int x = 0; x < 128; x++) if (fbPx(b, x, y0 + y)) strip[y * 16 + (x >> 3)] |= 1 << (x & 7);
}
// how much of a row still shows, 0..1 -> which pixels of it are lit (a 4 x 4 ordered dither: the app's alpha)
inline bool shade(int x, int y, float c) {
  static const uint8_t B[4][4] = {{0, 8, 2, 10}, {12, 4, 14, 6}, {3, 11, 1, 9}, {15, 7, 13, 5}};
  return c * 16 > B[y & 3][x & 3];
}
// a strip h lines tall onto the screen: centred on yc, sy tall per line of the strip, sx wide (about x 64); the lines
// it covers are cleared first (a nearer row hides a further one); only y0..y1 of the screen are touched
void blit(const uint8_t* strip, int h, float yc, float sy, float sx, float c, int y0 = 12, int y1 = 63) {
  int dh = (int)(h * sy + 0.5f); if (dh < 1) return;
  int top = (int)(yc - dh / 2.0f + 0.5f);
  uint8_t* b = u8g2.getBufferPtr();
  for (int d = 0; d < dh; d++) {
    int y = top + d; if (y < y0 || y > y1) continue;
    int ly = d * h / dh;
    for (int x = 0; x < 128; x++) {
      int lx = 64 + (int)((x - 64) / sx + (x >= 64 ? 0.5f : -0.5f));
      bool on = lx >= 0 && lx < 128 && stripPx(strip, lx, ly) && shade(x, y, c);
      fbSet(b, x, y, on);
    }
  }
}

struct Row { char name[48]; char sub[64]; char right[16]; const uint8_t* icon; uint8_t act; };   // act: 1 = a hold does it, 2 = a 3 s hold
enum { A_NONE = 0, A_HOLD, A_SURE };
typedef void (*RowFn)(int i, Row& r);
void rowFlat(const Row& r) {                                    // a row at the top of a clear buffer
  int x = 12;
  if (r.icon) { u8g2.drawXBMP(x, 3, 7, 8, r.icon); x += 11; }
  int rw = 0;
  if (r.right[0]) { u8g2.setFont(F_M); rw = u8g2.getUTF8Width(r.right); u8g2.drawUTF8(116 - rw, 11, r.right); rw += 5; }   // on the name's line
  char b[64]; snprintf(b, sizeof(b), "%s", r.name);
  u8g2.setFont(F_B); fit(b, 116 - x - rw, sizeof(b)); u8g2.drawUTF8(x, 11, b);
  if (r.sub[0]) { snprintf(b, sizeof(b), "%s", r.sub); u8g2.setFont(F_S); fit(b, 104, sizeof(b)); u8g2.drawUTF8(12, 20, b); }   // the whole width
}
// the frame in the middle: cut corners, an arrow on each side pointing in
void drumFrame() {
  const int t = CY - 12, bt = CY + 12;
  u8g2.drawHLine(5, t, 118); u8g2.drawHLine(5, bt, 118);
  u8g2.drawVLine(1, t + 4, bt - t - 7); u8g2.drawVLine(126, t + 4, bt - t - 7);
  for (int k = 1; k < 4; k++) { u8g2.drawPixel(5 - k, t + k); u8g2.drawPixel(122 + k, t + k); u8g2.drawPixel(5 - k, bt - k); u8g2.drawPixel(122 + k, bt - k); }
  for (int k = 0; k < 4; k++) { u8g2.drawVLine(4 + k, CY - 3 + k, 7 - 2 * k); u8g2.drawVLine(123 - k, CY - 3 + k, 7 - 2 * k); }
}
void drum(int n, int sel, RowFn f, const char* ttl, const char* right) {
  if (n <= 0) return;
  static uint8_t strips[5][RH * 16];
  float pos = sel - (1 - animE());                              // turning: from the row before up to this one
  struct Vis { int k; float d; } v[5]; int nv = 0;
  for (int k = -2; k <= 2; k++) {
    if (n < 3 && k < 0) continue;                               // two or one: none above (it would be the one below)
    if (n < 2 && k) continue;
    float d = (sel + k) - pos;
    if (fabsf(d * STEP_DEG) >= 84) continue;
    v[nv++] = {k, d};
  }
  uint8_t act = A_NONE;
  for (int j = 0; j < nv; j++) {                                // each row flat, into its strip
    Row r = {}; f(((sel + v[j].k) % n + n) % n, r);
    if (!v[j].k) act = r.act;
    u8g2.clearBuffer(); rowFlat(r); grab(strips[j], 0, RH);
  }
  u8g2.clearBuffer();
  title(ttl, false, right);
  // the furthest first: a nearer row covers it
  int ord[5]; for (int j = 0; j < nv; j++) ord[j] = j;
  for (int a = 0; a < nv; a++) for (int b2 = a + 1; b2 < nv; b2++) if (fabsf(v[ord[b2]].d) > fabsf(v[ord[a]].d)) { int t = ord[a]; ord[a] = ord[b2]; ord[b2] = t; }
  for (int q = 0; q < nv; q++) {
    int j = ord[q];
    float th = v[j].d * STEP_DEG * 0.0174533f, cs = cosf(th);
    float z = RAD * cs - RAD, sp = PERSP / (PERSP - z);         // perspective: smaller as it turns away
    float c = (cs - 0.5f) / 0.3f;                               // whole while it faces us, fading as it turns past ~37 degrees
    if (c > 1) c = 1;
    blit(strips[j], RH, CY + RAD * sinf(th) * sp, cs * sp, sp, c);
  }
  drumFrame();
  if (act == A_SURE && btn::s_down && fresh() && !animating()) {   // a 3 s hold: the frame's lower edge fills
    uint32_t h = millis() - btn::s_pressAt; if (h > btn::SURE_MS) h = btn::SURE_MS;
    u8g2.drawBox(5, CY + 10, 118 * h / btn::SURE_MS, 2);
  }
}

// the drum's items (the S3's menu: a name, a line about it, a value on the right)
const char* secName(int i) {
  switch (i) {
    case S_CHATS: return os::L("CHATS", "ЧАТИ");
    case S_NODES: return os::L("NODES", "ВУЗЛИ");
    case S_SOS:   return "SOS";
    case S_RADIO: return os::L("RADIO", "РАДІО");
    default:      return os::L("DEVICE", "ПРИСТРІЙ");
  }
}
const char* sosName(int t) { return t == 1 ? os::L("MEDICAL", "МЕДИЧНИЙ") : t == 2 ? os::L("UNDER FIRE", "ПІД ОБСТРІЛОМ") : os::L("GENERAL", "ЗАГАЛЬНИЙ"); }
// the network in a word: its name, "own" (founded here, alone in it: its name is the node's), "no keys"
void netText(char* o, int n) {
  if (!mid::ready()) snprintf(o, n, "%s", os::L("no keys", "немає ключів"));
  else if (mid::founder() && !strcmp(mid::netName(), mesh::ownerName())) snprintf(o, n, "%s", os::L("own", "власна"));
  else snprintf(o, n, "%s", mid::netName());
}
// the newest SOS heard and still on (30 min), its sender
bool sosHeard(sos::In& e) {
  for (int k = 0; k < sos::inCount(); k++) if (sos::inGet(k, e) && !e.cancelled && millis() - e.lastMs < 1800000UL) return true;
  return false;
}
void secRow(int i, Row& r) {
  snprintf(r.name, sizeof(r.name), "%s", secName(i));
  switch (i) {
    case S_CHATS: {
      int u = chat::unread(), nc = chat::convCount();
      if (u) snprintf(r.sub, sizeof(r.sub), "%d %s", u, u > 1 ? os::L("new messages", "нових повідомлень") : os::L("new message", "нове повідомлення"));
      else snprintf(r.sub, sizeof(r.sub), "%s", os::L("no new messages", "нових немає"));
      snprintf(r.right, sizeof(r.right), "%02d", nc > 99 ? 99 : nc);
    } break;
    case S_NODES: {
      int c = mesh::nodeCount();
      if (mesh::isEnabled()) snprintf(r.sub, sizeof(r.sub), "%d %s", c, os::L("heard \xC2\xB7 last 15 min", "чутно \xC2\xB7 за 15 хв"));
      else snprintf(r.sub, sizeof(r.sub), "%s", os::L("radio off", "радіо вимкнене"));
      snprintf(r.right, sizeof(r.right), "%02d", c > 99 ? 99 : c);
    } break;
    case S_SOS: {
      sos::In e;
      if (sos::active()) { snprintf(r.sub, sizeof(r.sub), "%s \xC2\xB7 %s", os::L("ACTIVE \xC2\xB7 on air", "АКТИВНИЙ \xC2\xB7 в ефірі"), sosName(sos::type())); snprintf(r.right, sizeof(r.right), "ON"); }
      else if (sosHeard(e)) { char nm[24]; mesh::nodeName(e.from, nm, sizeof(nm)); snprintf(r.sub, sizeof(r.sub), "%s: %s", os::L("HEARD", "ЧУТИ"), nm); snprintf(r.right, sizeof(r.right), "!!"); }
      else { snprintf(r.sub, sizeof(r.sub), "%s", os::L("emergency broadcast", "екстрений сигнал")); snprintf(r.right, sizeof(r.right), "!"); }
    } break;
    case S_RADIO:
      if (mesh::isEnabled()) { snprintf(r.sub, sizeof(r.sub), "%.3f MHz \xC2\xB7 SF%d", mesh::freqMHz(), mesh::sf()); snprintf(r.right, sizeof(r.right), "ON"); }
      else { snprintf(r.sub, sizeof(r.sub), "%s", os::L("off", "вимкнено")); snprintf(r.right, sizeof(r.right), "--"); }
      break;
    default: {
      char nt[32]; netText(nt, sizeof(nt));
      snprintf(r.sub, sizeof(r.sub), "%s %s", os::L("network", "мережа"), nt);
      if (g_battPct >= 0) snprintf(r.right, sizeof(r.right), "%d%%", g_battPct);
    } break;
  }
}
void pageDrum() {
  char b[16] = ""; if (g_battPct >= 0) snprintf(b, sizeof(b), "%d%%", g_battPct);
  drum(S_N, s_sec, secRow, mesh::ownerName(), b);
}

// ---- the chats: the open network (when on), our network's channel, the personal ones; then BACK
bool isChannel(uint32_t p) { return p == chat::ALL || p == mesh::OPEN_CH; }
void hhmmText(uint32_t ts, char* o, int n) {
  if (!ts) { snprintf(o, n, "--:--"); return; }
  struct tm m; gps::toLocal((time_t)ts, m); snprintf(o, n, "%02d:%02d", m.tm_hour, m.tm_min);   // the S3's clock: its zone
}
int chatsN() { return chat::convCount() + 1; }
void chatRow(int i, Row& r) {
  chat::Conv c;
  if (i >= chat::convCount() || !chat::conv(i, c)) {
    snprintf(r.name, sizeof(r.name), "< %s", os::L("BACK", "НАЗАД"));
    snprintf(r.sub, sizeof(r.sub), "%s", os::L("to the menu", "до меню"));
    return;
  }
  chat::peerName(c.peer, r.name, sizeof(r.name));
  r.icon = c.peer == chat::ALL ? LOCK_C : c.peer == mesh::OPEN_CH ? LOCK_O : nullptr;
  if (!c.count && c.peer == chat::ALL)
    snprintf(r.sub, sizeof(r.sub), "%s \xC2\xB7 %s", os::L("private network", "приватна мережа"), mid::founder() ? os::L("created", "створена") : os::L("joined", "приєднано"));
  else if (!c.count && c.peer == mesh::OPEN_CH) snprintf(r.sub, sizeof(r.sub), "%s", os::L("anyone can read \xC2\xB7 receive only", "читає будь-хто \xC2\xB7 лише прийом"));
  else if (!c.count) snprintf(r.sub, sizeof(r.sub), "%s", os::L("no messages yet", "ще немає повідомлень"));
  else if (c.lastKind == chat::VOICE) snprintf(r.sub, sizeof(r.sub), "%s%s %d %s", c.lastMine ? os::L("you: ", "ви: ") : "", os::L("voice", "голос"), (c.lastDurMs + 500) / 1000, os::L("s", "с"));
  else snprintf(r.sub, sizeof(r.sub), "%s%s", c.lastMine ? os::L("you: ", "ви: ") : "", c.preview);
  if (c.unread) snprintf(r.right, sizeof(r.right), "+%d", c.unread > 99 ? 99 : c.unread);
  else if (c.count && c.lastTs) hhmmText(c.lastTs, r.right, sizeof(r.right));
}
uint32_t chatPeerAt(int i) { chat::Conv c; return i < chat::convCount() && chat::conv(i, c) ? c.peer : 0; }
void chatsSel(int i) { s_chSel = i; s_chPeer = chatPeerAt(i); }
void pageChats() {
  if (s_chPeer) { int i = chat::convIndex(s_chPeer); if (i >= 0) s_chSel = i; else s_chPeer = 0; }   // a newer message moved it
  int n = chatsN(); if (s_chSel >= n) chatsSel(n - 1);
  char b[16]; snprintf(b, sizeof(b), "%d/%d", s_chSel + 1, n);
  drum(n, s_chSel, chatRow, os::L("CHATS", "ЧАТИ"), b);
}

// ---- one chat: a card at a time, the newest first; after the oldest DELETE (hold 3 s), then BACK.
// A press turns the cards like the faces of a prism: the one going tips away upwards, the next one comes up.
// a text in the font that shows it whole: 4 lines of 13 px, else 6 lines of 8 px, under the bar
void cardText(const char* t) {
  char all[mesh::MAX_TEXT * 3 + 1]; snprintf(all, sizeof(all), "%s", t); punct(all);
  for (char* c = all; *c; c++) if (*c == '\n' || *c == '\r' || *c == '\t') *c = ' ';
  u8g2.setFont(F_M);
  int w = u8g2.getUTF8Width(all);
  if (w <= 4 * 112) wrap(F_M, 23, 13, 4, all);
  else wrap(F_S, 20, 8, 6, all);
}
// the bar over a card: who wrote it, when, and where we are (a message); the chat's name (DELETE, BACK)
void cardBar(int k, int n) {
  char nm[48], rt[24] = "";
  chat::Entry e;
  if (k < n && chat::get(s_thPeer, n - 1 - k, e)) {
    if (e.mine) snprintf(nm, sizeof(nm), "%s", os::L("you", "ви"));
    else chat::peerName(e.from, nm, sizeof(nm));
    char tm[8]; hhmmText(e.ts, tm, sizeof(tm));
    const char* st = !e.mine ? "" : e.status == chat::DELIVERED ? " ok" : e.status == chat::FAILED ? " !"
                   : (e.status == chat::QUEUED || e.status == chat::SENDING) ? " ..." : "";
    snprintf(rt, sizeof(rt), "%s%s %d/%d", tm, st, k + 1, n);
  } else chat::peerName(s_thPeer, nm, sizeof(nm));
  title(nm, false, rt);
}
int thN(int n) { return n ? n + 2 : 2; }                        // the cards: the messages, DELETE, BACK; or "none yet", BACK
bool thDel(int k, int n) { return n && k == n; }
void card(int k, int n) {                                       // card k (0 = the newest .. n-1, n = DELETE, n+1 = BACK), y 12..63
  if (!n && k == 0) {                                           // no messages: nothing to read, nothing to delete
    center(F_B, 36, os::L("NO MESSAGES YET", "ЩЕ НЕМАЄ ПОВІДОМЛЕНЬ"));
    return;
  }
  if (k < n) {                                                  // a message
    chat::Entry e;
    if (!chat::get(s_thPeer, n - 1 - k, e)) return;
    if (e.kind == chat::VOICE) {
      char b[48]; snprintf(b, sizeof(b), "%s %d %s", os::L("(voice)", "(голос)"), (e.durMs + 500) / 1000, os::L("s", "с"));
      center(F_B, 40, b);
    } else cardText(e.text);
  } else if (thDel(k, n)) {                                     // DELETE: a 3 s hold, the bar fills while held
    center(F_B, 30, isChannel(s_thPeer) ? os::L("CLEAR THE HISTORY", "ОЧИСТИТИ ІСТОРІЮ") : os::L("DELETE THE CHAT", "ВИДАЛИТИ ЧАТ"));
    center(F_S, 44, os::L("HOLD 3 s", "УТРИМАЙТЕ 3 с"));
    u8g2.drawFrame(14, 50, 100, 6);
    if (btn::s_down && fresh()) {
      uint32_t h = millis() - btn::s_pressAt; if (h > btn::SURE_MS) h = btn::SURE_MS;
      u8g2.drawBox(16, 52, 96 * h / btn::SURE_MS, 2);
    }
  } else {                                                      // BACK
    char b[32]; snprintf(b, sizeof(b), "< %s", os::L("BACK", "НАЗАД"));
    center(F_B, 36, b);
    center(F_S, 52, s_thFrom == V_NODES ? os::L("HOLD: to the nodes", "УТРИМАЙТЕ: до вузлів") : os::L("HOLD: to the chats", "УТРИМАЙТЕ: до чатів"));
  }
}
void pageThread() {
  int n = chat::count(s_thPeer);
  if (s_thSel > thN(n) - 1) s_thSel = thN(n) - 1;
  if (chat::unread(s_thPeer)) chat::markRead(s_thPeer);
  float e = animE();
  if (e < 1) {                                                  // turning: the last card tips away, this one comes up
    static uint8_t was[52 * 16], now[52 * 16];
    int prev = (s_thSel + thN(n) - 1) % thN(n);
    u8g2.clearBuffer(); card(prev, n); grab(was, 12, 52);
    u8g2.clearBuffer(); card(s_thSel, n); grab(now, 12, 52);
    u8g2.clearBuffer();
    cardBar(s_thSel, n);
    float a = e * 1.5708f, co = cosf(a), si = sinf(a), k = 1 / (co + si);   // the prism turns 90 degrees (both faces fit)
    float hOut = 52 * co * k, hIn = 52 * si * k;
    blit(was, 52, 12 + hOut / 2, co * k, 0.8f + 0.2f * co, 0.15f + 0.85f * co, 12, 63);      // the face turning away: also narrower
    blit(now, 52, 12 + hOut + hIn / 2, si * k, 0.8f + 0.2f * si, 0.15f + 0.85f * si, 12, 63);
    return;
  }
  cardBar(s_thSel, n);
  card(s_thSel, n);
}
void openThread(uint32_t peer, int from = V_CHATS) {
  s_thPeer = peer; s_thSel = 0; s_view = V_THREAD; s_animAt = 0; s_thFrom = from;
  setMode(M_PAGES);                                              // (a hold begun before never answers DELETE)
  chat::markRead(peer);
}

// ---- the sections: each one a drum of rows like the menu's (a name, a line about it, a value on the right);
// the last row is BACK. A hold does what a row offers (its line says how), a 3 s hold what cannot be taken back.
void goView(int v) { s_view = v; s_lsSel = 0; s_ndId = 0; s_animAt = 0; setMode(M_PAGES); }   // (the hold that opened it answers nothing)
void backRow(Row& r) { snprintf(r.name, sizeof(r.name), "< %s", os::L("BACK", "НАЗАД")); snprintf(r.sub, sizeof(r.sub), "%s", os::L("to the menu", "до меню")); r.act = A_HOLD; }
// NODES: heard in the last 15 min, the newest first; a hold = a personal chat with it
int nodeIds(uint32_t* ids, int maxN) {
  struct NV { uint32_t id, age; } all[48]; int n = 0, total = mesh::nodeAll();
  for (int i = 0; i < total && n < 48; i++) { mesh::NodeInfo ni; if (mesh::nodeGet(i, ni) && ni.ageMs <= 15UL * 60 * 1000) all[n++] = {ni.id, ni.ageMs}; }
  for (int i = 1; i < n; i++) { NV t = all[i]; int j = i - 1; while (j >= 0 && all[j].age > t.age) { all[j + 1] = all[j]; j--; } all[j + 1] = t; }
  if (n > maxN) n = maxN;
  for (int i = 0; i < n; i++) ids[i] = all[i].id;
  return n;
}
uint32_t s_ids[32]; int s_idN = 0;                               // the nodes as last listed (a row = an id)
int nodesN() { s_idN = nodeIds(s_ids, 32); return (s_idN ? s_idN : 1) + 1; }
// the row follows its node when a newer packet sorts the list again (after nodesN())
void nodesFollow() {
  if (s_ndId) { for (int i = 0; i < s_idN; i++) if (s_ids[i] == s_ndId) { s_lsSel = i; return; } }
  s_ndId = s_lsSel < s_idN ? s_ids[s_lsSel] : 0;
}
void nodeRow(int i, Row& r) {
  if (i >= (s_idN ? s_idN : 1)) { backRow(r); return; }
  if (!s_idN) {
    snprintf(r.name, sizeof(r.name), "%s", os::L("NOBODY HEARD", "НІКОГО НЕ ЧУТНО"));
    snprintf(r.sub, sizeof(r.sub), "%s", mesh::isEnabled() ? os::L("in the last 15 min", "за останні 15 хв") : os::L("the radio is off", "радіо вимкнене"));
    return;
  }
  mesh::NodeInfo ni; if (!mesh::nodeFind(s_ids[i], ni)) return;
  mesh::nodeName(ni.id, r.name, sizeof(r.name));
  char ag[12]; ageText(ni.ageMs, ag, sizeof(ag));
  int hp = ni.hops == 0xFF ? -1 : ni.hops + 1;
  if (hp > 0) snprintf(r.sub, sizeof(r.sub), "%s \xC2\xB7 %d %s \xC2\xB7 SNR %+d", ag, hp, os::L("hop", "хоп"), ni.snr);
  else snprintf(r.sub, sizeof(r.sub), "%s \xC2\xB7 SNR %+d", ag, ni.snr);
  snprintf(r.right, sizeof(r.right), "%d", ni.rssi);
  r.act = A_HOLD;
}
// SOS: ours (a type, held 3 s) or, while it is on, its cancel (held 3 s); an SOS heard shows who
int sosN() { sos::In e; return (sos::active() ? 1 : 3) + (sosHeard(e) ? 1 : 0) + 1; }
void sosRow(int i, Row& r) {
  sos::In e; bool heard = sosHeard(e);
  int own = sos::active() ? 1 : 3;
  if (i < own && sos::active()) {
    snprintf(r.name, sizeof(r.name), "SOS %s", sosName(sos::type())); snprintf(r.right, sizeof(r.right), "ON");
    snprintf(r.sub, sizeof(r.sub), "%s", os::L("hold 3 s: cancel", "3 с: скасувати"));
    r.act = A_SURE; return;
  }
  if (i < own) {
    snprintf(r.name, sizeof(r.name), "SOS %s", sosName(i));
    if (mesh::isEnabled()) { snprintf(r.sub, sizeof(r.sub), "%s", os::L("hold 3 s: send", "3 с: надіслати")); r.act = A_SURE; }
    else snprintf(r.sub, sizeof(r.sub), "%s", os::L("the radio is off", "радіо вимкнене"));
    return;
  }
  if (heard && i == own) {
    char nm[24], ag[12]; mesh::nodeName(e.from, nm, sizeof(nm)); ageText(millis() - e.lastMs, ag, sizeof(ag));
    snprintf(r.name, sizeof(r.name), "%s: %s", os::L("HEARD", "ЧУТИ"), nm); snprintf(r.right, sizeof(r.right), "!!");
    snprintf(r.sub, sizeof(r.sub), "%s \xC2\xB7 %s", sosName(e.type), ag);
    return;
  }
  backRow(r);
}
// RADIO: on / off (a hold), then what it runs with
constexpr int RADIO_N = 6;
void radioRow(int i, Row& r) {
  bool on = mesh::isEnabled();
  switch (i) {
    case 0:
      snprintf(r.name, sizeof(r.name), "%s", os::L("RADIO", "РАДІО")); snprintf(r.right, sizeof(r.right), on ? "ON" : "OFF");
      snprintf(r.sub, sizeof(r.sub), "%s", on && !mesh::radioOk() ? os::L("not running", "не працює") : on ? os::L("hold: turn off", "утримайте: вимкнути") : os::L("hold: turn on", "утримайте: увімкнути"));
      r.act = A_HOLD; break;
    case 1: snprintf(r.name, sizeof(r.name), "%s", os::L("FREQUENCY", "ЧАСТОТА")); snprintf(r.right, sizeof(r.right), "%.3f", mesh::freqMHz());
            snprintf(r.sub, sizeof(r.sub), "MHz \xC2\xB7 %s %s", os::L("profile", "профіль"), mesh::profileName()); break;
    case 2: snprintf(r.name, sizeof(r.name), "%s", os::L("MODULATION", "МОДУЛЯЦІЯ")); snprintf(r.right, sizeof(r.right), "SF%d", mesh::sf());
            snprintf(r.sub, sizeof(r.sub), "BW %g kHz", mesh::bwKHz()); break;
    case 3: snprintf(r.name, sizeof(r.name), "%s", os::L("POWER", "ПОТУЖНІСТЬ")); snprintf(r.right, sizeof(r.right), "%d", mesh::txPowerOut());
            snprintf(r.sub, sizeof(r.sub), "%s \xC2\xB7 %s", os::L("dBm at the antenna", "dBm на антені"), mesh::femName()); break;
    case 4: snprintf(r.name, sizeof(r.name), "%s", os::L("AIRTIME", "ЕФІР")); snprintf(r.right, sizeof(r.right), "%lu/%lu", (unsigned long)(mesh::airUsedMs() / 1000), (unsigned long)(mesh::airLimitMs() / 1000));
            snprintf(r.sub, sizeof(r.sub), "%s", os::L("seconds in the last hour", "секунд за годину")); break;
    default: backRow(r);
  }
}
// DEVICE: the network, this node, Bluetooth (a hold: on / off), the language (a hold: the other), battery, firmware
constexpr int DEV_N = 7;
void devRow(int i, Row& r) {
  switch (i) {
    case 0: { char nt[32]; netText(nt, sizeof(nt));
      snprintf(r.name, sizeof(r.name), "%s", os::L("NETWORK", "МЕРЕЖА")); int c = mesh::nodeCount(); snprintf(r.right, sizeof(r.right), "%02d", c > 99 ? 99 : c);
      snprintf(r.sub, sizeof(r.sub), mid::ready() ? "%s \xC2\xB7 %s" : "%s", nt, mid::founder() ? os::L("created", "створена") : os::L("joined", "приєднано")); } break;
    case 1: snprintf(r.name, sizeof(r.name), "%s", os::L("NODE", "ВУЗОЛ"));
            snprintf(r.sub, sizeof(r.sub), "%s \xC2\xB7 !%08x", mesh::ownerName(), (unsigned)mesh::nodeId()); break;
    case 2: snprintf(r.name, sizeof(r.name), "BLUETOOTH"); snprintf(r.right, sizeof(r.right), phonelink::isOn() ? "ON" : "OFF");
            if (phonelink::state() == phonelink::READY && phonelink::phoneName()[0]) snprintf(r.sub, sizeof(r.sub), "%s", phonelink::phoneName());
            else snprintf(r.sub, sizeof(r.sub), "%s", phonelink::isOn() ? btText() : os::L("hold: turn on", "утримайте: увімкнути"));
            r.act = A_HOLD; break;
    case 3: snprintf(r.name, sizeof(r.name), "%s", os::L("LANGUAGE", "МОВА")); snprintf(r.right, sizeof(r.right), os::g_ua ? "UA" : "EN");
            snprintf(r.sub, sizeof(r.sub), "%s", os::g_ua ? "утримайте: English" : "hold: українська"); r.act = A_HOLD; break;
    case 4: snprintf(r.name, sizeof(r.name), "%s", os::L("BATTERY", "БАТАРЕЯ"));
            if (g_battPct >= 0) snprintf(r.right, sizeof(r.right), "%d%%", g_battPct); else snprintf(r.right, sizeof(r.right), "--"); break;
    case 5: snprintf(r.name, sizeof(r.name), "%s", os::L("FIRMWARE", "ПРОШИВКА")); snprintf(r.sub, sizeof(r.sub), "SICH MESH %s", FW_VERSION); break;
    default: backRow(r);
  }
}
// ONE NODE (a hold on it in NODES): one card, as the S3 scanner's node details: id, when heard, signal, route,
// battery, position. A press or a hold: back to the nodes, on it.
void kl(int y, const char* k, const char* v) {                 // one line (y = its baseline): the label left, the value right
  char b[40];
  u8g2.setFont(F_S); u8g2.drawUTF8(1, y, k);
  snprintf(b, sizeof(b), "%s", v); fit(b, 126 - u8g2.getUTF8Width(k) - 4, sizeof(b)); u8g2.drawUTF8(127 - u8g2.getUTF8Width(b), y, b);
}
void pageNode() {
  char nm[48], a[40], b[24];
  mesh::NodeInfo ni; bool have = mesh::nodeFind(s_ndId, ni);
  snprintf(nm, sizeof(nm), "ID !%08lx", (unsigned long)s_ndId);              // the bar: its id, when last heard
  if (have) ageText(ni.ageMs, b, sizeof(b)); else b[0] = 0;
  title(nm, false, b);
  if (!have) { center(F_M, 40, os::L("not heard any more", "більше не чути")); return; }
  // what it is in our network (its certificate), and whether a personal message to it can be sealed end to end
  uint8_t role = mesh::nodeRole(ni.id);
  kl(19, os::L("TYPE", "ТИП"), role == 3 ? os::L("founder", "засновник") : role == 2 ? os::L("admin", "адмін")
                             : role == 1 ? os::L("member", "учасник") : os::L("not certified", "не підтв."));
  kl(28, os::L("ENCRYPTION", "ШИФРУВАННЯ"), mesh::nodeDmKey(ni.id) ? os::L("yes", "так") : os::L("key pending", "чекаю ключ"));
  snprintf(a, sizeof(a), "%d dBm  %+d dB", ni.rssi, ni.snr); kl(37, os::L("SIGNAL", "СИГНАЛ"), a);
  if (ni.hops == 0xFF) snprintf(a, sizeof(a), "?"); else snprintf(a, sizeof(a), "%d", ni.hops);
  kl(46, os::L("HOPS", "СТРИБКИ"), a);
  if (ni.hasPos) snprintf(a, sizeof(a), "%.4f, %.4f", ni.lat, ni.lon); else snprintf(a, sizeof(a), "%s", os::L("not shared", "не ділився"));
  kl(55, os::L("POSITION", "ПОЗИЦІЯ"), a);
  if (ni.battery == 101) snprintf(b, sizeof(b), "USB"); else if (ni.battery >= 0) snprintf(b, sizeof(b), "%d%%", ni.battery); else snprintf(b, sizeof(b), "--");
  kl(64, os::L("BATTERY", "БАТАРЕЯ"), b);
}
int listN(int v) { return v == V_NODES ? nodesN() : v == V_SOSOUT ? sosN() : v == V_RADIO ? RADIO_N : DEV_N; }
RowFn listFn(int v) { return v == V_NODES ? nodeRow : v == V_SOSOUT ? sosRow : v == V_RADIO ? radioRow : devRow; }
void pageList() {
  int n = listN(s_view);
  if (s_view == V_NODES) nodesFollow();
  if (s_lsSel >= n) s_lsSel = n - 1;
  char b[16]; snprintf(b, sizeof(b), "%d/%d", s_lsSel + 1, n);
  drum(n, s_lsSel, listFn(s_view), secName(s_view == V_NODES ? S_NODES : s_view == V_SOSOUT ? S_SOS : s_view == V_RADIO ? S_RADIO : S_DEV), b);
}
// a hold (or a 3 s hold) on the row in the middle
void listDo(int ev) {
  int n = listN(s_view);
  if (s_view == V_NODES) nodesFollow();                          // the one in the frame, even if the list was sorted again
  Row r = {}; listFn(s_view)(s_lsSel, r);
  if (s_lsSel == n - 1) { if (ev == btn::LONG && fresh()) { int sec = s_view == V_NODES ? S_NODES : s_view == V_SOSOUT ? S_SOS : s_view == V_RADIO ? S_RADIO : S_DEV; goView(V_DRUM); s_sec = sec; } return; }
  if (!fresh() || !((r.act == A_HOLD && ev == btn::LONG) || (r.act == A_SURE && ev == btn::SURE))) return;
  switch (s_view) {
    case V_NODES:                                               // a node: what we know of it (its messages are in the chats)
      if (s_lsSel < s_idN) { s_ndId = s_ids[s_lsSel]; s_view = V_NODE; s_animAt = 0; setMode(M_PAGES); }   // (s_lsSel kept)
      break;
    case V_SOSOUT:
      if (sos::active()) sos::stop(); else sos::start(s_lsSel);
      setMode(M_PAGES); s_lsSel = 0; break;                     // (the same hold never answers the next row)
    case V_RADIO: mesh::setEnabled(!mesh::isEnabled()); break;
    case V_DEV:
      if (s_lsSel == 2) phonelink::setOn(!phonelink::isOn());
      else if (s_lsSel == 3) { os::g_ua = !os::g_ua; os::saveLang(); }
      break;
  }
}
void pageBt() {
  char b[64];
  title(os::L("PHONE", "ТЕЛЕФОН"));
  uint32_t pk = phonelink::passkey();
  if (phonelink::state() == phonelink::PAIRING && pk) {
    center(F_S, 20, os::L("enter it on the phone", "введіть код на телефоні"));
    snprintf(b, sizeof(b), "%06lu", (unsigned long)pk);
    u8g2.setFont(u8g2_font_logisoso24_tn); u8g2.drawStr((128 - u8g2.getStrWidth(b)) / 2, 52, b);
    return;
  }
  line(F_M, 1, 25, btText());
  if (phonelink::state() == phonelink::READY && phonelink::phoneName()[0]) line(F_M, 1, 39, phonelink::phoneName());
  else if (phonelink::state() != phonelink::OFF) {                  // how to reach it from the phone
    line(F_S, 1, 38, os::L("SICH Mesh app:", "застосунок SICH Mesh:"));
    line(F_S, 1, 47, os::L("FIND DEVICE", "ЗНАЙТИ ПРИСТРІЙ"));
  }
  if (phonelink::state() == phonelink::OFF) line(F_S, 1, 62, os::L("HOLD: turn on", "УТРИМАЙ: увімкнути"));
}
void pageLock() {
  title(os::L("KEYS", "КЛЮЧІ"), false);
  const char* why = ks::state() == ks::LOCKED ? os::L("a PIN is set: no keypad here", "є PIN: тут не ввести")
                  : ks::hmacError() ? os::L("chip key: no answer", "ключ чипа не відповів")
                  : ks::state() == ks::FOREIGN ? os::L("keys from another chip", "ключі з іншого чипа")
                  : os::L("key records damaged", "записи ключів пошкоджені");
  line(F_M, 1, 24, os::L("do not open:", "не відкриваються:"));
  wrap(F_M, 36, 12, ks::hmacError() ? 1 : 2, why);
  if (ks::hmacError()) line(F_S, 1, 54, os::L("PRESS: restart", "НАТИСНІТЬ: перезапуск"));
  line(F_S, 1, 63, os::L("HOLD 3 s: erase all", "УТРИМ. 3 с: стерти все"));
}
void pageWipe() {
  title(os::L("ERASE EVERYTHING?", "СТЕРТИ ВСЕ?"), false);
  line(F_M, 1, 25, os::L("keys, chats, network", "ключі, чати, мережа"));
  line(F_M, 1, 38, os::L("cannot be undone", "не повернути"));
  line(F_S, 1, 54, os::L("HOLD 3 s = ERASE", "УТРИМАЙТЕ 3 с = СТЕРТИ"));
  line(F_S, 1, 63, os::L("PRESS = NO", "НАТИСНІТЬ = НІ"));
}

void draw() {
  if (!s_ok) return;
  u8g2.clearBuffer();
  if (phonelink::state() == phonelink::PAIRING && phonelink::passkey()) {
    pageBt();                                        // the pairing code before anything that asks (it times out)
  } else switch (s_mode) {
    case M_LOCK:  pageLock(); break;
    case M_WIPE:  pageWipe(); break;
    default:
      switch (s_view) {
        case V_CHATS:  pageChats(); break;
        case V_THREAD: pageThread(); break;
        case V_NODES: case V_SOSOUT: case V_RADIO: case V_DEV: pageList(); break;
        case V_NODE:  pageNode(); break;
        case V_SOS:    pageSos(); break;
        default:       pageDrum(); break;
      }
  }
  u8g2.sendBuffer();
}

// a message came in: its chat opens on the newest card (an SOS: its own page); never over a question or the pairing code
void message(uint32_t from, uint32_t peer, const char* t, bool sos) {
  s_msgFrom = from; s_msgPeer = peer; s_msgAt = millis(); s_msgSos = sos;
  snprintf(s_msgText, sizeof(s_msgText), "%s", t);
  for (char* c = s_msgText; *c; c++) if (*c == '\n' || *c == '\r' || *c == '\t') *c = ' ';   // one flowing text on the screen
  if (s_mode == M_PAGES && phonelink::state() != phonelink::PAIRING) {
    if (sos) { s_view = V_SOS; setMode(M_PAGES); }
    else if (!(s_view == V_THREAD && s_thPeer == peer && btn::s_down)) openThread(peer);   // (a hold on that chat goes on)
  }
  wake();
}

void button(btn::Ev ev) {
  if (ev == btn::NONE) return;
  Serial.printf("BUTTON: %s (mode %d, view %d%s)\n", ev == btn::SHORT ? "press" : ev == btn::LONG ? "hold" : "hold 3 s", s_mode, s_view, s_dark ? ", dark" : "");
  if (s_dark) { wake(); s_modeAt = millis(); return; }   // a dark screen: the press only wakes it; the hold that woke it does nothing more (a pocket: never an SOS)
  wake();
  if (phonelink::state() == phonelink::PAIRING && phonelink::passkey())
    return;                                           // the pairing code covers the page: the button never answers what is not seen
  switch (s_mode) {
    case M_LOCK:
      if (ev == btn::SHORT && ks::hmacError()) { ESP.restart(); return; }   // the chip key did not answer: a restart may help
      if (ev == btn::SURE && fresh()) setMode(M_WIPE);
      return;
    case M_WIPE:
      if (ev == btn::SHORT) { setMode(M_LOCK); return; }
      if (ev != btn::SURE || !fresh()) return;
      u8g2.clearBuffer(); title(os::L("ERASING...", "СТИРАННЯ..."), false); u8g2.sendBuffer();
      ks::wipe();                                     // restarts
      return;
    default:
      switch (s_view) {
        case V_DRUM:                                  // a press turns the drum, a hold opens the item in the middle
          if (ev == btn::SHORT) { s_sec = (s_sec + 1) % S_N; s_animAt = millis(); }
          else if (ev == btn::LONG) {
            if (s_sec == S_CHATS) { goView(V_CHATS); chatsSel(0); }
            else goView(s_sec == S_NODES ? V_NODES : s_sec == S_SOS ? V_SOSOUT : s_sec == S_RADIO ? V_RADIO : V_DEV);
          }
          return;
        case V_CHATS:
          if (ev == btn::SHORT) { chatsSel((s_chSel + 1) % chatsN()); s_animAt = millis(); }
          else if (ev == btn::LONG) {                 // the one in the window (followed by its peer, not its place)
            if (s_chPeer && chat::convIndex(s_chPeer) >= 0) openThread(s_chPeer);
            else if (s_chSel >= chat::convCount()) { goView(V_DRUM); s_sec = S_CHATS; }
          }
          return;
        case V_THREAD: {
          int n = chat::count(s_thPeer);
          if (ev == btn::SHORT) { s_thSel = (s_thSel + 1) % thN(n); s_animAt = millis(); return; }
          if (ev == btn::LONG && !thDel(s_thSel, n) && fresh()) {   // a message or BACK: back where it was opened, on it
            if (s_thFrom == V_NODES) { s_view = V_NODES; s_animAt = 0; setMode(M_PAGES); return; }   // (the row follows its node)
            int i = chat::convIndex(s_thPeer); s_view = V_CHATS; chatsSel(i < 0 ? 0 : i); return;
          }
          if (ev == btn::SURE && thDel(s_thSel, n) && fresh()) {    // DELETE, held 3 s
            chat::clearConv(s_thPeer);                                // back to the list: a channel stays on its row (empty)
            int i = chat::convIndex(s_thPeer);
            s_view = V_CHATS; chatsSel(i < 0 ? 0 : i);
          }
          return;
        }
        case V_NODE:                                  // one node's card: a press or a hold = back to the nodes, on it
          if (ev == btn::SHORT || (ev == btn::LONG && fresh())) { s_view = V_NODES; s_animAt = 0; setMode(M_PAGES); }
          return;
        case V_SOS:                                   // an SOS heard: any press = back to the drum
          if (ev == btn::SHORT || ev == btn::LONG) goView(V_DRUM);
          return;
        default:                                      // a section: a press turns, a hold does what the row offers
          if (ev == btn::SHORT) {
            s_lsSel = (s_lsSel + 1) % listN(s_view); s_animAt = millis();
            if (s_view == V_NODES) s_ndId = s_lsSel < s_idN ? s_ids[s_lsSel] : 0;
          } else listDo(ev);
      }
  }
}

void tick() {
  // the screen timeout of the S3's settings darkens the OLED (0 = never); a pairing code keeps it on
  uint32_t to = os::settings::screenMs();
  bool keepOn = phonelink::state() == phonelink::PAIRING || s_mode != M_PAGES;
  if (s_ok && !s_dark && to && !keepOn && millis() - s_lastInput > to) { s_dark = true; u8g2.setPowerSave(1); }
  if (s_ok && s_dark && keepOn) wake();
  { static bool covered = false;                     // the pairing code came over a question or went: a hold begun
    bool c = phonelink::state() == phonelink::PAIRING && phonelink::passkey();
    if (c != covered) { covered = c; s_modeAt = millis(); } }   // before that never answers the question now on screen
  static uint32_t tRef = 0; static uint32_t seenSeq = 0; static int seenSt = -1;
  uint32_t sq = phonelink::seq(); int st = (int)phonelink::state();
  if (st != seenSt) { seenSt = st; wake(); }                        // (the pairing code covers any view: draw())
  if (sq != seenSeq) { seenSeq = sq; s_dirty = true; }
  if (millis() - tRef > 1000) { tRef = millis(); s_dirty = true; }     // ages, counters
  { static int seenN = -1; static uint32_t seenPeer = 0;            // the cards moved under a held button (a message came,
    if (!btn::s_down || s_view != V_THREAD) seenN = -1;               // the phone sent one): that hold answers nothing now,
    else {                                                            // so BACK never turns into DELETE under the finger
      int n = chat::count(s_thPeer);
      if (seenN >= 0 && (n != seenN || s_thPeer != seenPeer)) s_modeAt = millis();
      seenN = n; seenPeer = s_thPeer;
    } }
  bool live = animating() || (btn::s_down && s_view != V_DRUM && s_view != V_CHATS);   // a turn; a 3 s bar filling
  if (live) s_dirty = true;
  static uint32_t tDraw = 0;                          // at most 10 frames a second (one frame = ~25 ms of I2C), 30 while it moves
  if (s_dirty && !s_dark && millis() - tDraw >= (live ? 30u : 100u)) { s_dirty = false; tDraw = millis(); draw(); }
}
}  // namespace oledui

void drawFrame() { oledui::s_dirty = true; }

// ============================================================ setup / loop
static void* tlsCalloc(size_t n, size_t size) {        // as main.cpp: bigger mbedTLS blocks in PSRAM
  const size_t total = n * size;
  if (size && total / size != n) return nullptr;
  const uint32_t ext = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, in = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
  void* p = heap_caps_calloc(n, size, total >= 1024 ? ext : in);
  return p ? p : heap_caps_calloc(n, size, total >= 1024 ? in : ext);
}

// Bluetooth bonds another firmware left in NVS (Meshtastic's NimBLE keeps them in the same namespace, in records of
// another size): NimBLE cannot read them nor save ours next to them ("NVS data size mismatch"), so pairing never
// sticks. Checked at every start (Meshtastic may have been flashed in between): records of a size that is not ours
// = all of them go (the phones pair again).
static void bondsCheck() {
  nvs_handle_t h;
  if (nvs_open("nimble_bond", NVS_READWRITE, &h) != ESP_OK) return;
  bool foreign = false;
  nvs_iterator_t it = nullptr;
  esp_err_t e = nvs_entry_find(NVS_DEFAULT_PART_NAME, "nimble_bond", NVS_TYPE_BLOB, &it);
  while (e == ESP_OK && it && !foreign) {
    nvs_entry_info_t info; nvs_entry_info(it, &info);
    if (!strncmp(info.key, "our_sec", 7) || !strncmp(info.key, "peer_sec", 8)) {
      size_t n = 0;
      if (nvs_get_blob(h, info.key, nullptr, &n) == ESP_OK && n != sizeof(ble_store_value_sec)) foreign = true;
    }
    e = nvs_entry_next(&it);
  }
  nvs_release_iterator(it);
  if (foreign) { nvs_erase_all(h); nvs_commit(h); Serial.println("PHONE LINK: Bluetooth bonds of another firmware cleared"); }
  nvs_close(h);
}

void setup() {
  heap_caps_malloc_extmem_enable(512);
  mbedtls_platform_set_calloc_free(tlsCalloc, heap_caps_free);
  Serial.begin(115200);
  crumbBoot();
  dumpBoot();
  delay(300);
  Serial.println("SICH firmware " FW_VERSION " \xE2\x80\x94 " FW_BOARD);
  pinMode(pin::BUTTON, INPUT_PULLUP);
  pinMode(pin::LED, OUTPUT); digitalWrite(pin::LED, LOW);
  pinMode(pin::VBAT_CTRL, OUTPUT); digitalWrite(pin::VBAT_CTRL, LOW);
  analogSetPinAttenuation(pin::VBAT_ADC, ADC_2_5db);   // the divider is high-impedance (Meshtastic variant.h: ADC_ATTEN_DB_2_5)

  os::loadLang();
  os::settings::load();
  qs::load();
  Wire.begin(pin::I2C_SDA, pin::I2C_SCL);
  oledui::begin();
  oledui::boot::fadeIn();                                          // the S3's boot screen, its steps and timing
  oledui::boot::result("DISPLAY", oledui::s_ok ? "OK" : "NONE", oledui::s_ok);
  oledui::boot::progress(8);

  // modules this board has no hardware for still start: their settings load and what the mesh, the chat, SOS
  // and the API read from them is ready (gps::hasFix() takes a mutex made in gps::begin(): a call before = a crash)
  gps::begin();                  // no GPS pins: it never powers anything; the time zone and the last fix load
  buzzer::begin();               // no buzzer / speaker pins: silent; the sound settings load
  mesh::begin();                 // the FEM, the SX1262, background RX
  oledui::boot::result("LORA 868MHZ", mesh::has868() ? "OK" : "NONE", mesh::has868());
  oledui::boot::progress(30, 200);
  sdcard::begin();               // no card here: the internal flash (chat history)
  webpkg::init();
  ks::setBeforeRestart([] { fwupd::confirmNow(); mid::flush(); });
  ks::setBeforeWipe([] { mid::stop(); });
  ks::begin();
  if (mid::begin()) mesh::identityReady();
  oledui::boot::result("STORAGE", sdcard::state() != sdcard::MOUNTED ? "NONE" : (sdcard::internal() ? "FLASH" : "SD"), sdcard::state() == sdcard::MOUNTED);
  oledui::boot::progress(45, 150);
  fwupd::boot();
  chat::begin();
  dev::begin();
  sos::begin();
  mesh::setBatteryFn(batteryCached);
  orlyk::begin();                // ORLYK through the phone (no Wi-Fi here)
  websrv::loadAuth();
  radiotrial::boot();            // radio settings tried from the app and never kept: the old ones back
  bondsCheck();                  // Bluetooth bonds of another firmware (Meshtastic) go before NimBLE starts
  phonelink::begin(webapi::phoneApi, webapi::push, wifinet::apSsid());
  if (!phonelink::isOn()) phonelink::setOn(true);   // the app is the only control: Bluetooth is always on
  oledui::boot::progress(62, 150);
  oledui::boot::result("BLUETOOTH", phonelink::isOn() ? "ON" : "OFF", phonelink::isOn());
  oledui::boot::progress(80, 150);
  oledui::boot::result("MESH", mesh::radioOk() ? "ON" : "OFF", mesh::radioOk());
  oledui::boot::progress(100, 500);
  delay(700);                                                      // (the S3 plays its boot chord here)
  batteryPoll();

  if (ks::locked()) oledui::setMode(oledui::M_LOCK);
  oledui::wake();
  Serial.println("Heltec V4: up, entering loop");
}

void loop() {
  batteryPoll();
  oledui::button(btn::poll());
  fwupd::tick();
  webctl::tick();                // API calls queued by the web server (none here), the radio trial, a restart asked for
  phonelink::tick();             // the phone app: its API calls and events
  mesh::consumeNew();
  if (!ks::locked()) {
    dev::tick();
    mid::tick();
    chat::tick();
    orlyk::tick();
  }
  {
    chat::Entry e;
    while (chat::takeIncoming(e)) {
      if (ks::locked()) continue;
      char t[mesh::MAX_TEXT + 1];
      if (e.kind == chat::VOICE) snprintf(t, sizeof(t), "%s", os::L("(voice)", "(голос)"));
      else snprintf(t, sizeof(t), "%s", e.text);
      oledui::message(e.from, e.peer, t, false);
      digitalWrite(pin::LED, HIGH);
    }
    uint32_t from;
    while (sos::takeAlarm(from)) { if (!ks::locked()) oledui::message(from, chat::ALL, "SOS", true); digitalWrite(pin::LED, HIGH); }
    while (sos::takeCancel(from)) {}
  }
  { static uint32_t tLed = 0; static bool was = false;          // the LED: a short blink for what came in
    bool on = digitalRead(pin::LED) == HIGH;
    if (on && !was) tLed = millis();
    if (on && millis() - tLed > 150) digitalWrite(pin::LED, LOW);
    was = digitalRead(pin::LED) == HIGH; }
  { static bool chosen = [] { Preferences p; p.begin("ui", true); bool k = p.isKey("ua"); p.end(); return k; }();
    if (!chosen && phonelink::state() == phonelink::READY) {   // never set (no menu here): the screen takes the app's language
      const char* l = phonelink::phoneLang();
      Preferences p; p.begin("ui", true); chosen = p.isKey("ua"); p.end();   // set from the app meanwhile: that one stays
      if (!chosen && (!strcmp(l, "uk") || !strcmp(l, "en"))) { os::g_ua = l[0] == 'u'; os::saveLang(); chosen = true; drawFrame(); }
    } }
  oledui::tick();
  delay(2);
}
