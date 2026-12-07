// ============================================================
//  SICH-S3 firmware (C++)  -  SICH OS on the ESP32-S3 communicator
//  ESP32-S3 N16R8 devkit + 2 x E22 LoRa + ST7789 2" 320x240 + KY-040 encoder
//  on an MCP23017 + CardKB + M100-5883 GPS/compass + INMP441 / MAX98357A.
//  Arduino-ESP32 3.3 (pioarduino) / LovyanGFX / RadioLib.
//
//  Shares its screens and logic with the SICH-P4 firmware.
//
//  No touch panel: turn the knob = select, press = open / change,
//  hold = back (CardKB: arrows, Enter, Esc).
// ============================================================
#include <Arduino.h>
#include <esp_heap_caps.h>
#include "psstack.h"
#ifndef SIM_HOST
#include "mbedtls/platform.h"
#endif
#include <U8g2lib.h>            // provides u8g2 cyrillic font data
#include "config.h"
#include "LGFX_SICH.hpp"
#include "lora_mesh.h"
#include "gps.h"
#include "compass.h"
#include "crumb.h"
extern char g_lastCrash[96];        // why the last start was not a normal one (set in crumbBoot)
extern bool g_mapCrashed;
extern char g_dump1[64], g_dump2[64];   // the core dump of the last crash: task, address, cause / call chain
#include <esp_attr.h>
#include <esp_core_dump.h>
#include "keyboard.h"
#include "touch.h"
#include "mcpx.h"
#include "oled.h"
#include "sdcard.h"
#include "mapview.h"
#include "map3d.h"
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
#include <dirent.h>
#include <sys/stat.h>
#include "webpkg.h"
#include "websrv.h"
#include <ArduinoJson.h>
#include <WiFi.h>
#include <Preferences.h>
#include <Wire.h>
#include <esp_system.h>         // esp_reset_reason(): a power-dip restart is shown on SETTINGS > RADIO
#include "splash.h"
#include "audio.h"
#include "wifinet.h"
#include "captlog.h"
#include "orlyk.h"
#include "phonelink.h"
#include "buzzer.h"
#include "logo.h"
#include "sich_word.h"
#include "px565.h"
extern "C" {
#include <qrcode.h>
}

void drawFrame();
void present();
static LGFX_SICH   lcd;
static LGFX_Sprite canvas(&lcd);            // off-screen frame buffer (PSRAM)

// Full Cyrillic incl. Ukrainian (і ї є ґ). 16px, monospace, very legible.
static lgfx::U8g2font ukFont(u8g2_font_unifont_t_cyrillic);
#define UI_FONT (&ukFont)
// SICH OS fonts: small 6x13 (with Cyrillic), large 10x20, the home clock digits
static lgfx::U8g2font fontSmall(u8g2_font_6x13_t_cyrillic);
static lgfx::U8g2font fontLarge(u8g2_font_10x20_t_cyrillic);
static lgfx::U8g2font fontClock(u8g2_font_inb46_mn);   // S3: 2" 320x240 — the 46 px digits fit with the seconds
static lgfx::U8g2font fontSec(u8g2_font_inr16_mn);
static lgfx::U8g2font fontOledClock(u8g2_font_logisoso28_tn);   // the small 128x32 screen: 28 px digits
constexpr int LINE_H = 17;

// ------------------------------------------------------------
//  Rotary encoder KY-040 on the MCP23017 (mcpx.cpp decodes it in its own
//  task, woken by INTA). The UI loop takes ready events only.
// ------------------------------------------------------------
int  readEncoder() { return mcpx::takeSteps(); }   // detents since the last loop (+ = clockwise)
bool readButton()  { return mcpx::takePress(); }   // short press = OK / open
bool readLongPress() { return mcpx::takeLong(); }  // long press = BACK

// ------------------------------------------------------------
//  UI model
// ------------------------------------------------------------
enum Screen { SCR_MAIN, SCR_MESSAGES, SCR_SETTINGS, SCR_LORA, SCR_LOCATION, SCR_GPS, SCR_COMPASS, SCR_TIME, SCR_VOICE,
              SCR_WIFI, SCR_WIFI_SCAN, SCR_WIFI_PASS,
              SCR_DEVINFO, SCR_COMPONENTS, SCR_FIRMWARE, SCR_NODES,
              SCR_SD, SCR_SD_CONFIRM, SCR_MAP, SCR_RADAR, SCR_RADIO, SCR_AUDIO, SCR_SCAN,
              SCR_MENU, SCR_SCREEN, SCR_ABOUT, SCR_SOS, SCR_EW, SCR_CHATS, SCR_PICK, SCR_THREAD, SCR_NODE, SCR_NAME,
              SCR_MAPXY, SCR_MAPSEND,
              SCR_DEVUNLOCK, SCR_DEV, SCR_SNIF, SCR_LINK, SCR_DWIFI, SCR_DBLE, SCR_SURVEY, SCR_WEB, SCR_NET, SCR_BT,
              SCR_LOCK, SCR_SEC, SCR_GRP };
Screen g_screen = SCR_MAIN;
int    g_sel = 0;
int    g_top = 0;               // first visible list row (scrolling)
int    g_scrollY = 0;           // pixel scroll offset (components / firmware)
int    g_scrollMax = 0;         // its limit, set by the compose function of that screen
float  g_listY = 0;             // pixel scroll of the card lists (main menu, settings, Wi-Fi networks)
bool   g_followSel = true;      // keys/encoder moved the selection -> scroll it into view
int    g_msgScroll = 0;

// Скільки карток влазить: рахуємо від висоти вмісту, а не жорстким числом.
// Крок картки 46 px; при 240-піксельному екрані це 3, при 320 було 5.
constexpr int MENU_VIS = ((disp::H - 40 - 30 - 2) - 6) / 46;

// LoRa settings editing: -1 = not editing, else field index (1=freq,2=sf,3=bw)
int   g_loraEdit = -1;
float e_freq = 0; int e_sf = 0; float e_bw = 0; int e_txp = 0;


// wifi password entry
String g_wifiSsid = "";           // network being configured
String g_wifiPass = "";           // password being typed
int    g_charSel  = 0;            // current position in the char ring
bool   g_upper    = false;        // letter case
float  g_ringPos  = 0;            // animated ring position (char units)
float  g_ringTarget = 0;          // target position the ring eases toward

// captive-portal QR (encodes WIFI:S:...;T:WPA;P:...;;)
QRCode g_qr;
uint8_t g_qrData[256];
bool   g_qrReady = false;

// ring layout: [0..25] letters, [26..35] digits, [36..] symbols, then ABC(shift), DEL, OK
const char* PASS_SYMS = ".-_@!#$%& ";
int passSymN()    { return (int)strlen(PASS_SYMS); }
int passShiftIdx(){ return 36 + passSymN(); }
int passDelIdx()  { return passShiftIdx() + 1; }
int passOkIdx()   { return passShiftIdx() + 2; }
int passTotal()   { return passShiftIdx() + 3; }

enum { IC_MSG, IC_PIN, IC_COMPASS, IC_SOS, IC_GEAR,
       IC_WIFI, IC_BLE, IC_GPS, IC_LORA, IC_CLOCK, IC_LANG, IC_BACK,
       IC_MIC, IC_PLAY, IC_SEARCH, IC_TRASH, IC_CHIP, IC_INFO, IC_NODES };
struct Item { const char* label; uint8_t icon; uint16_t accent; };
const Item MAIN_ITEMS[] = {
  {"ПОВІДОМЛЕННЯ", IC_MSG,     col::GOLD},
  {"КАРТА",        IC_PIN,     col::GOLD},     // P4: офлайн-карта (GPS-сторінку замінено)
  {"КОМПАС",       IC_COMPASS, col::GOLD},
  {"ГОЛОС",        IC_MIC,     col::GOLD},
  {"SOS",          IC_SOS,     col::SOSC},
  {"ВУЗЛИ",        IC_NODES,   col::GOLD},
  {"НАЛАШТУВАННЯ", IC_GEAR,    col::GOLD},
};
const int MAIN_N = sizeof(MAIN_ITEMS) / sizeof(MAIN_ITEMS[0]);

const char* SET_ITEMS[] = {"WI-FI", "BLE", "GPS", "LORA", "ЧАС", "МОВА", "ДЕВАЙС", "КАРТА SD", "АУДІО", "НАЗАД"};
const uint8_t SET_ICONS[] = {IC_WIFI, IC_BLE, IC_GPS, IC_LORA, IC_CLOCK, IC_LANG, IC_CHIP, IC_INFO, IC_MIC, IC_BACK};
constexpr int SET_AUDIO = 8;        // index of "АУДІО"
constexpr int SET_SD = 7;           // index of "КАРТА SD" (for coming back to it)
const int SET_N = sizeof(SET_ITEMS) / sizeof(SET_ITEMS[0]);

// ---- device components list (category + model) ----
struct Comp { const char* cat; const char* model; };
const Comp COMPONENTS[] = {
  {"MCU",         "ESP32-S3 N16R8"},
  {"Дисплей",     "ST7789V 240x320 2\""},
  {"LoRa 868",    "E22-900M30S SX1262"},
  {"LoRa 433",    "E22-400M30S SX1268"},
  {"GPS",         "HGLRC M100-5883"},
  {"Клавіатура",  "M5Stack CardKB"},
  {"Енкодер",     "KY-040 + MCP23017"},
  {"Аудіо",       "INMP441 + MAX98357A"},
};
const int COMP_N = sizeof(COMPONENTS) / sizeof(COMPONENTS[0]);

int menuLen() {
  if (g_screen == SCR_SETTINGS) return SET_N;
  if (g_screen == SCR_LORA)     return 8;
  if (g_screen == SCR_GPS)      return 1;
  if (g_screen == SCR_VOICE)    return 3;
  if (g_screen == SCR_WIFI)     return 4;
  if (g_screen == SCR_WIFI_SCAN)return wifinet::scanCount() > 0 ? wifinet::scanCount() : 1;
  if (g_screen == SCR_DEVINFO)  return 3;
  if (g_screen == SCR_COMPONENTS) return COMP_N;
  if (g_screen == SCR_SD) return 1;
  if (g_screen == SCR_SD_CONFIRM) return 2;
  return MAIN_N;
}

// ------------------------------------------------------------
//  Layout
// ------------------------------------------------------------
constexpr int STATUS_H = 43;            // SICH OS header + the sub-header with the page title
constexpr int FOOTER_H = 19;
constexpr int CONTENT_Y = STATUS_H + 2;
constexpr int CONTENT_H = disp::H - STATUS_H - FOOTER_H - 2;

// ---- card lists scrolled by pixels (touch build: follows the finger, flings) ----
constexpr int LIST_TOP = CONTENT_Y + 6, LIST_ROW = 46, LIST_CARD = 42;
constexpr int LIST_VIEW = CONTENT_Y + CONTENT_H - LIST_TOP;      // visible height
float listMax(int n) { float m = (float)(n * LIST_ROW - (LIST_ROW - LIST_CARD) - LIST_VIEW); return m > 0 ? m : 0; }

// ---- microSD card: result of the last format, shown on the STORAGE page ----
String g_sdMsg = "";
bool   g_sdOk = false;
constexpr int SD_ROWS_Y = CONTENT_Y + 124;   // shared with touchRow()

// ============================================================
//  КАРТА — офлайн TAC-карта з SD (файл .smap від sich-map)
// ============================================================
#include "ui_home.inc"           // radio page, standby, old helpers
#include "ui_os.inc"             // SICH OS shell: header, boot, home, menu, settings, shade
#include "ui_set.inc"            // S3: radio / GPS / time / Wi-Fi / storage pages in the same look

// ---- WI-FI password entry (rotary character picker) ----
String entryStr(int idx) {
  if (idx < 26) return String((char)((g_upper ? 'A' : 'a') + idx));
  if (idx < 36) return String((char)('0' + (idx - 26)));
  if (idx < passShiftIdx()) return String(PASS_SYMS[idx - 36]);
  if (idx == passShiftIdx()) return g_upper ? "abc" : "ABC";   // case toggle
  if (idx == passDelIdx())   return "DEL";
  return "OK";
}


void composeWifiPass() {
  using namespace os;
  setp::frame(L("PASSWORD", "ПАРОЛЬ"));
  { char t[64]; snprintf(t, sizeof(t), "%s: %s", L("network", "мережа"), g_wifiSsid.c_str());
    fit(t, 304, fS); txt(t, 8, 60, fS, DIM); }
  cc(6, 66, 308, 26, 5, BG, AC, 2);                              // the password typed so far
  { String shown = g_wifiPass.length() ? g_wifiPass : String("");
    if (shown.length() > 34) shown = shown.substring(shown.length() - 34);
    int w = txt(shown.c_str(), 14, 85, fM, FG);
    if ((millis() / 500) & 1) canvas.fillRect(16 + w, 73, 7, 14, AC); }
  if (keyboard::present()) {                                     // CardKB: just type
    txt(L("type the password on the keyboard", "надрукуйте пароль на клавіатурі"), 160, 132, fS, DIM, 0);
    txt(L("Enter = connect", "Enter = підключити"), 160, 150, fS, AC, 0);
  } else {                                                       // knob: the character ring
    int total = passTotal();
    const int cx = disp::W / 2, cy = 152, R = 50, visN = 15;
    const float stepA = 6.2831853f / visN;
    int centerIdx = (int)lroundf(g_ringPos);
    for (int k = -(visN / 2); k <= visN / 2; k++) {
      int i = centerIdx + k;
      float rel = (float)i - g_ringPos, ad = fabsf(rel);
      if (ad < 0.5f || ad > visN / 2.0f + 0.5f) continue;        // the top slot is drawn big in the centre
      float ang = -1.5707963f + rel * stepA;
      int idx = ((i % total) + total) % total;
      uint16_t c = ad <= 1.5f ? FG : ad <= 3.5f ? mix(BG, FG, 0.6f) : DIM;
      txt(entryStr(idx).c_str(), cx + (int)(cosf(ang) * R), cy + (int)(sinf(ang) * R) + 4, fS, c, 0);
    }
    canvas.fillTriangle(cx - 5, cy - R - 13, cx + 5, cy - R - 13, cx, cy - R - 4, AC);   // pointer at the top
    String sel = entryStr(((centerIdx % total) + total) % total);
    txt(sel.c_str(), cx, cy + 8, sel.length() > 1 ? fM : fL, AC, 0);
  }
  foot(keyboard::present() ? L("type \xC2\xB7 \xE2\x8F\x8E connect", "друкуйте \xC2\xB7 \xE2\x8F\x8E підключити")
                           : L("\xE2\x96\xB2\xE2\x96\xBC CHARACTER  \xE2\x8F\x8E ADD", "\xE2\x96\xB2\xE2\x96\xBC СИМВОЛ  \xE2\x8F\x8E ДОДАТИ"));
}

// ---- end of the password page ----

// back to the menu / the settings list with that row selected
void toMenu(int i)     { g_screen = SCR_MENU; os::menu::mSel = i; os::menu::clampOff(); drawFrame(); }
void toSettings(int i) { g_screen = SCR_SETTINGS; os::settings::goTo(i); os::settings::clampOff(); drawFrame(); }
void openThread(uint32_t peer, bool typing);
void openMapNode(uint32_t id);
void openMapPoint(double lat, double lon, int ret);
bool sosShadeTap(int h);
int batteryCached();

#include "ui_map.inc"             // MAP: green offline map, nodes, POINT
#include "ui_dev.inc"             // DEVELOPER: unlock, sniffer, link test, scans, survey
#include "ui_sos.inc"             // SOS: send / cancel, heard from others
#include "ui_oled.inc"            // the small 128x32 status screen on I2C
#include "ui_ew.inc"              // EW: jamming monitor, waterfall, log
#include "ui_nav.inc"             // NAVIGATION (compass / location), RADAR, LORA monitor, all messages, mic test, device
#include "ui_scan.inc"            // THE AIR > LORA SCANNER: the other networks
#include "join.h"
#include "web_api.inc"            // SICH WEB: on / off, what the browser panel reads and changes
#include "ui_bt.inc"              // SETTINGS > BLUETOOTH: the SICH Mesh phone app
#include "ui_net.inc"             // ORLYK: the anonymous chat over the internet
#include "ui_web.inc"             // SETTINGS > WEB PANEL
#include "ui_sec.inc"             // the key store: LOCKED at boot, SETTINGS > SECURITY
#include "ui_grp.inc"             // SETTINGS > SICH NETWORK: joining, certificates
#include "ui_upd.inc"             // online update: the window, the progress, SETTINGS > UPDATES


// where Back from the map goes: the menu, the node card or the chat it was opened from
static int g_mapRet = SCR_MENU;
// where Back from a node card goes: the NODES list or the map
static int g_nodeRet = SCR_NODES;
static uint32_t g_mapRetNode = 0;              // the card to go back to when g_mapRet == SCR_NODE

static void openMapNoDraw() {
  if (sdcard::state() != sdcard::MOUNTED) sdcard::refresh();
  crumbUi(CR_MAP_OPEN);
  mapview::open();
  crumbUi(CR_MAP_OPENED);
  if (mapview::isOpen() && !mapui::loaded) { crumbUi(CR_MAP_LOAD); mapui::load(); mapui::loaded = true; }
  if (mapview::isOpen()) Serial.printf("Map view: %.5f %.5f z%.2f\n", mapui::c.lat, mapui::c.lon, mapui::z);
  mapui::invalidate(); mapui::menuOn = false;
  g_screen = SCR_MAP;
}
void openMap() {                               // from the menu
  g_mapRet = SCR_MENU; mapui::focusId = 0;
  if (g_mapCrashed) { mapui::gate = true; g_screen = SCR_MAP; drawFrame(); return; }   // say why first, open on a press
  openMapNoDraw();
  drawFrame();
}
// the node card's MAP: centred on the node, ring around it
void openMapNode(uint32_t id) {
  mesh::NodeInfo n;
  if (!mesh::nodeFind(id, n) || !n.hasPos) return;
  if (g_screen == SCR_NODE && g_nodeRet == SCR_MAP) g_nodeRet = SCR_NODES;    // card opened from the map: back to that map
  else { g_mapRet = SCR_NODE; g_mapRetNode = id; }
  openMapNoDraw();
  if (mapview::isOpen()) { mapui::focusId = id; mapui::centreOn({n.lat, n.lon}); }
  drawFrame();
}
// a POINT from the chat: it becomes our POINT, centred
void openMapPoint(double lat, double lon, int ret) {
  g_mapRet = ret; mapui::focusId = 0;
  openMapNoDraw();
  if (mapview::isOpen()) { mapui::setPoint({lat, lon}); mapui::centreOn({lat, lon}); }
  drawFrame();
}
void closeMap() {
  crumbUi(CR_NONE);
  mapui::gate = false;
  if (mapui::loaded && mapview::isOpen()) mapui::save();    // never save a view of "no map"
  int r = g_mapRet; g_mapRet = SCR_MENU;
  if (r == SCR_NODE && g_mapRetNode) { os::node::open(g_mapRetNode); g_nodeRet = SCR_NODES; g_screen = SCR_NODE; drawFrame(); return; }
  if (r == SCR_THREAD) { g_screen = SCR_THREAD; drawFrame(); return; }
  if (r == SCR_SOS)    { g_screen = SCR_SOS; drawFrame(); return; }
  toMenu(os::menu::M_MAP);
}

// one action of the map's list (knob press / Enter on it); false = it left the map
bool mapAct(uint8_t a) {
  using namespace mapui;
  switch (a) {
    case A_ME:    if (goMe()) buzzer::click(); else buzzer::error(); menuOn = false; break;
    case A_POINT: setPoint(fromScr(MW / 2, MY0 + MH / 2)); buzzer::click(); menuOn = false; break;
    case A_SEND:  buzzer::click(); menuOn = false; save(); os::mapsend::open(pt.lat, pt.lon); g_screen = SCR_MAPSEND; drawFrame(); return false;
    case A_CLEAR: clearPoint(); buzzer::back(); menuOn = false; break;
    case A_XY:    buzzer::click(); menuOn = false; save(); os::mapxy::open(); g_screen = SCR_MAPXY; drawFrame(); return false;
    case A_MODE:  setMode(mode == M_2D ? M_3D : M_2D); buzzer::click(); menuOn = false; break;
    case A_KNOB:  knob = (knob + 1) % 3; buzzer::click(); break;                       // the list stays open: see the new one
    case A_REL:   toggleRel(); buzzer::click(); break;
    case A_NORTH: northUp(); buzzer::click(); menuOn = false; break;
    default: {
      uint32_t id = nodeAtCentre();
      if (!id) { buzzer::error(); break; }
      buzzer::click(); menuOn = false; save(); os::node::open(id); g_nodeRet = SCR_MAP; g_screen = SCR_NODE; drawFrame(); return false;
    }
  }
  return true;
}

// all input on the map screen (S3: knob + CardKB); returns true if a redraw is needed
bool mapInput() {
  using namespace mapui;
  bool dirty = false;
  int  step = readEncoder();
  bool press = readButton(), hold = readLongPress();
  uint8_t k = keyboard::read();
  if (step || press || hold || k) standby::poke();
  if (gate) {                                    // the "it restarted last time" page
    if (press || k == keyboard::K_ENTER) { gate = false; g_mapCrashed = false; openMapNoDraw(); return true; }
    if (hold || k == keyboard::K_ESC || k == keyboard::K_BKSP) { closeMap(); return false; }
    return false;
  }
  // CardKB keys as knob events where they mean the same
  bool kStep = false;
  if (k == keyboard::K_ENTER || k == keyboard::K_SPACE || k == '.') { press = true; k = 0; }
  else if (k == keyboard::K_ESC || k == keyboard::K_BKSP) { hold = true; k = 0; }
  else if ((menuOn || os::shade::takesInput() || os::upd::s_open || os::otpui::on()) && (k == keyboard::K_UP || k == keyboard::K_DOWN || k == keyboard::K_LEFT || k == keyboard::K_RIGHT)) {
    step += (k == keyboard::K_UP || k == keyboard::K_LEFT) ? -1 : 1; k = 0; kStep = true;
  }
  // an SOS / EW shade first, then the update window, then a message shade take the knob while they are up
  bool sosUp = os::shade::isSos() || os::shade::isEw();
  if (!sosUp && os::otpui::on() && (step || press || hold)) { if (press || hold) os::otpui::hide(); return true; }   // a turn does nothing under it
  if (!sosUp && os::upd::s_open && (step || press || hold)) { os::upd::input(step, press, hold); return true; }
  if (os::shade::takesInput() && (step || press || hold)) {
    if (step) os::shade::focusStep(step);
    int h = press ? os::shade::s_focus + 1 : (hold ? 3 : 0);
    if (h) {
      if (os::shade::s_sos) { if (sosShadeTap(h)) return false; }
      else if (h == 1 || h == 2) {
        save(); buzzer::click(); os::shade::s_on = false; g_mapRet = SCR_MENU;
        openThread(os::shade::s_peer, h == 2); return false;
      } else { buzzer::back(); os::shade::close(); }
    }
    return true;
  }
  if (!mapview::isOpen()) {                                                // "no map" page: Back only
    if (hold) { buzzer::back(); closeMap(); }
    return false;
  }
  if (menuOn) {                                                            // the action list
    uint8_t a[A_N]; int n = acts(a);
    if (step) { menuSel = ((menuSel + step) % n + n) % n; if (!kStep) buzzer::click(); dirty = true; }
    if (hold) { menuOn = false; buzzer::back(); return true; }
    if (press && menuSel < n) { if (!mapAct(a[menuSel])) return false; dirty = true; }
    if (k == keyboard::K_DEL && havePt) { clearPoint(); buzzer::back(); menuOn = false; dirty = true; }
    return dirty;
  }
  if (hold) { buzzer::back(); closeMap(); return false; }
  if (press) { menuOn = true; menuSel = 0; buzzer::click(); return true; }
  if (step) {                                                              // the knob: zoom / turn / tilt
    buzzer::click();
    if (mode != M_3D || knob == K_ZOOM) zoomBy(step);
    else if (knob == K_TURN) { bearing = wrap360(bearing + step * 15); save(); }
    else { pitch = fminf(fmaxf(pitch + step * 5, 0), map3d::MAX_PITCH); save(); }
    inputT = millis(); dirty = true;
  }
  if (k) {
    const int P = 60;
    const float X = MW / 2.0f, Y = MY0 + MH / 2.0f;
    switch (k) {
      case keyboard::K_LEFT:  dragView(X, Y, X + P, Y); inputT = millis(); save(); dirty = true; break;
      case keyboard::K_RIGHT: dragView(X, Y, X - P, Y); inputT = millis(); save(); dirty = true; break;
      case keyboard::K_UP:    dragView(X, Y, X, Y + P); inputT = millis(); save(); dirty = true; break;
      case keyboard::K_DOWN:  dragView(X, Y, X, Y - P); inputT = millis(); save(); dirty = true; break;
      case '+': case '=':     zoomBy(+1); buzzer::click(); dirty = true; break;
      case '-': case '_':     zoomBy(-1); buzzer::click(); dirty = true; break;
      case 'm': case 'M':     setMode(mode == M_2D ? M_3D : M_2D); buzzer::click(); dirty = true; break;
      case 'n': case 'N':     northUp(); buzzer::click(); dirty = true; break;
      case 'r': case 'R':     if (mode == M_3D) { toggleRel(); buzzer::click(); dirty = true; } break;
      case 'h': case 'H':     if (goMe()) buzzer::click(); else buzzer::error(); dirty = true; break;
      case 'p': case 'P':     setPoint(fromScr(MW / 2, MY0 + MH / 2)); buzzer::click(); dirty = true; break;
      case 'x': case 'X':     buzzer::click(); save(); os::mapxy::open(); g_screen = SCR_MAPXY; drawFrame(); return false;
      case 'q': case 'Q':     bearing = wrap360(bearing - 15); inputT = millis(); save(); dirty = true; break;
      case 'e': case 'E':     bearing = wrap360(bearing + 15); inputT = millis(); save(); dirty = true; break;
      case 'w': case 'W':     if (mode != M_2D) { pitch = fminf(pitch + 5, map3d::MAX_PITCH); inputT = millis(); save(); dirty = true; } break;
      case 's': case 'S':     if (mode != M_2D) { pitch = fmaxf(pitch - 5, 0); inputT = millis(); save(); dirty = true; } break;
      case keyboard::K_DEL:   if (havePt) { clearPoint(); buzzer::back(); dirty = true; } break;
      default: break;
    }
  }
  // after the knob stops: the same view again in full quality (bilinear)
  if (!dirty && lastFast && millis() - inputT >= 300) dirty = true;
  // tiles arrived from the SD card -> show them (at most ~8 times a second)
  static uint32_t seenLoaded = 0, lastTileDraw = 0;
  if (!dirty && mapview::loadedCount() != seenLoaded && millis() - lastTileDraw > 120) {
    seenLoaded = mapview::loadedCount(); lastTileDraw = millis(); dirty = true;
  }
  // our position pulses (GPS fix); nodes / clock / toast refresh once a second
  static uint32_t tPulse = 0, tSec = 0;
  if (!dirty && meVisible && gps::hasFix() && mode == M_2D && millis() - tPulse > 60) { tPulse = millis(); dirty = true; }
  if (!dirty && millis() - tSec > 1000) { tSec = millis(); dirty = true; }
  static bool toastOn = false;
  bool t = msg[0] && millis() - msgT < 1900;
  if (t || toastOn) dirty = true;
  toastOn = t;
  return dirty;
}

// ------------------------------------------------------------
//  Compose the whole frame into the canvas, then push once
// ------------------------------------------------------------
// push the composed frame: the drop-down shade on top, then the scan lines
void present() {
  if (os::upd::progressOn()) {                      // a firmware is being written: only an SOS / EW alert over it
    os::upd::progress();
    if (os::shade::isSos() || os::shade::isEw()) os::shade::draw();
    os::scanlines(); canvas.pushSprite(0, 0); return;
  }
  os::shade::draw();
  if (os::otpui::on()) os::otpui::draw();           // the web panel login code (over the update window's place)
  else os::upd::draw();                             // "update available" / "update failed" window, over everything
  os::scanlines();
  canvas.pushSprite(0, 0);
}

// ---- SICH-S3 bring-up: which screens already have their 320x240 + knob version.
//      The rest show a "coming in stage N" page until they are ported, and take
//      no input except BACK (so nothing happens there that you cannot see). ----
void drawFrame() {
  switch (g_screen) {
    case SCR_MAP:      mapui::compose(); present(); return;
    case SCR_MAIN:     os::home::compose(); present(); return;
    case SCR_MENU:     os::menu::compose(); present(); return;
    case SCR_COMPASS:
    case SCR_LOCATION: os::nav::compose(); present(); return;
    case SCR_RADAR:    os::nav::radarCompose(); present(); return;
    case SCR_SCAN:     os::scanui::compose(); present(); return;
    case SCR_RADIO:    os::lora::compose(); present(); return;
    case SCR_MESSAGES: os::feed::compose(); present(); return;
    case SCR_VOICE:    os::vtest::compose(); present(); return;
    case SCR_DEVINFO:  os::devinfo::compose(); present(); return;
    case SCR_COMPONENTS: os::devinfo::components(); present(); return;
    case SCR_FIRMWARE: os::devinfo::firmware(); present(); return;
    case SCR_SETTINGS: os::settings::compose(); present(); return;
    case SCR_SCREEN:   os::screenset::compose(); present(); return;
    case SCR_AUDIO:    os::soundset::compose(); present(); return;
    case SCR_ABOUT:    os::about::compose(); present(); return;
    case SCR_SOS:      os::sosui::compose(); present(); return;
    case SCR_EW:       os::ewui::compose(); present(); return;
    case SCR_WEB:      os::webui::compose(); present(); return;
    case SCR_NET:      os::net::compose(); present(); return;
    case SCR_BT:       os::btui::compose(); present(); return;
    case SCR_SEC:      os::secui::compose(); present(); return;
    case SCR_GRP:      os::grpui::compose(); present(); return;
    case SCR_LOCK:     os::lockui::compose(); os::scanlines(); canvas.pushSprite(0, 0); return;   // nothing over it
    case SCR_CHATS:    os::chats::compose(); present(); return;
    case SCR_PICK:     os::pick::compose(); present(); return;
    case SCR_NODES:    os::nodesui::compose(); present(); return;
    case SCR_NODE:     os::node::compose(); present(); return;
    case SCR_NAME:     os::nameedit::compose(); present(); return;
    case SCR_MAPXY:    os::mapxy::compose(); present(); return;
    case SCR_MAPSEND:  os::mapsend::compose(); present(); return;
    case SCR_DEVUNLOCK: os::dv::unlock::compose(); present(); return;
    case SCR_DEV:      os::dv::tools::compose(); present(); return;
    case SCR_SNIF:     os::dv::snif::compose(); present(); return;
    case SCR_LINK:     os::dv::link::compose(); present(); return;
    case SCR_DWIFI:    os::dv::wifi::compose(); present(); return;
    case SCR_DBLE:     os::dv::ble::compose(); present(); return;
    case SCR_SURVEY:   os::dv::survey::compose(); present(); return;
    case SCR_THREAD:   os::thread::compose(); present(); return;
    case SCR_LORA:     os::setp::radio(g_sel, g_loraEdit, e_freq, e_sf, e_bw, e_txp); present(); return;
    case SCR_GPS:      os::setp::gpsPage(g_sel); present(); return;
    case SCR_TIME:     os::setp::timePage(); present(); return;
    case SCR_WIFI:     os::setp::wifiPage(g_sel); present(); return;
    case SCR_WIFI_SCAN: os::setp::wifiScan(g_sel); present(); return;
    case SCR_SD:       os::setp::storage(g_sel, g_sdMsg.c_str(), g_sdOk); present(); return;
    case SCR_SD_CONFIRM: os::setp::storageConfirm(g_sel); present(); return;
    case SCR_WIFI_PASS: composeWifiPass(); present(); return;
    default: break;
  }
  present();
}

// MIC + SPEAKER TEST: record 3 s with the live meter, then play it back (or play the last one again)
void vtestCb(int pk, float prog) { os::vtest::s_peak = pk; os::vtest::s_prog = prog; drawFrame(); }
void vtestRun() {
  using namespace os::vtest;
  if (s_sel == 1 && !audio::hasRecording()) { buzzer::error(); return; }
  if (s_sel == 0) {
    s_state = 1; s_peak = 0; s_prog = 0; drawFrame();
    audio::beep(1200, 90);
    audio::record(3, vtestCb);
  }
  s_state = 2; s_peak = 0; s_prog = 1; drawFrame();
  audio::playLast();
  s_state = 0; s_peak = 0; s_prog = 0; drawFrame();
}

// transient hint shown when an action needs WI-FI enabled first
void wifiNeedOn() {
  os::cc(30, 96, 260, 52, 6, os::PN, os::AC, 2);
  os::txt(os::L("TURN WI-FI ON FIRST", "СПЕРШУ УВІМКНІТЬ WI-FI"), 160, 118, os::fM, os::AC, 0);
  os::txt(os::L("the first row of this page", "перший рядок цієї сторінки"), 160, 136, os::fS, os::FG, 0);
  canvas.pushSprite(0, 0);
  delay(1100);
  drawFrame();
}

// a button of the SOS shade (1 MAP, 2 ACK, 3 close); true = the screen changed
bool ewShadeTap(int h) {
  if (h == 1) {
    buzzer::click(); os::shade::close();
    if (g_screen == SCR_MAP) { if (mapui::loaded && mapview::isOpen()) mapui::save(); g_mapRet = SCR_MENU; }
    os::ewui::open(); g_screen = SCR_EW; drawFrame(); return true;
  }
  if (h == 2) { os::ewui::doReport(); os::shade::close(); return false; }
  if (h == 3) { buzzer::back(); os::shade::close(); }
  return false;
}
bool sosShadeTap(int h) {
  if (os::shade::s_ew) return ewShadeTap(h);
  uint32_t from = os::shade::s_peer;
  sos::In e; bool have = sos::inFind(from, e);
  if (h == 1) {
    if (!have || !e.hasPos) { buzzer::error(); return false; }
    sos::dismiss(from);                                       // seen on the map: no more siren / no comeback
    buzzer::click(); os::shade::close();
    openMapPoint(e.lat, e.lon, g_screen == SCR_SOS || g_screen == SCR_THREAD ? g_screen : SCR_MENU);
    return true;
  }
  if (h == 2) { if (have && !e.acked) { sos::ack(from); buzzer::tx(); } os::shade::close(); return false; }
  if (h == 3) { sos::dismiss(from); buzzer::back(); os::shade::close(); }
  return false;
}

void openMessages() {                         // CHAT: the conversation list
  g_screen = SCR_CHATS;
  os::kb::s_open = false; os::kb::s_num = false; os::kb::s_shift = false;
  drawFrame();
}
void openThread(uint32_t peer, bool typing) {
  (void)typing;                                  // S3: the CardKB types straight into the input row
  os::thread::open(peer);
  os::kb::s_open = false; os::kb::s_num = false;
  g_screen = SCR_THREAD;
  drawFrame();
}

void openDevTool(int i) {
  static const Screen S[5] = {SCR_SNIF, SCR_LINK, SCR_DWIFI, SCR_DBLE, SCR_SURVEY};
  if (i < 0 || i > 4 || !dev::unlocked()) return;
  os::dv::tools::sel = i;
  if (i == 0) { os::dv::snif::s_detail = -1; os::dv::snif::rows.off = 0; }
  if (i == 2) { os::dv::wifi::s_detail = -1; if (dev::wifiScanState() == 0) dev::wifiScanStart(); }   // the radio starts in its own task
  if (i == 3) { os::dv::ble::s_detail = -1; if (dev::bleScanState() == 0) dev::bleScanStart(12); }
  if (i == 4) os::dv::survey::s_detail = -1;
  os::dv::opened(i);                               // S3: where the knob focus starts
  g_screen = S[i]; drawFrame();
}

// XY: OK -> the POINT there, centred, flat view
void mapXyOk() {
  double la, lo;
  if (!os::parseLL(os::mapxy::s_draft, la, lo)) { os::mapxy::s_err = os::L("INVALID FORMAT \xC2\xB7 use lat, lon", "НЕВІРНИЙ ФОРМАТ \xC2\xB7 шир, довг"); buzzer::error(); drawFrame(); return; }
  if (!mapui::inMap({la, lo})) { os::mapxy::s_err = os::L("OUT OF MAP AREA", "ПОЗА МЕЖАМИ КАРТИ"); buzzer::error(); drawFrame(); return; }
  os::kb::s_open = false; os::kb::s_num = false;
  mapui::setPoint({la, lo}); mapui::c = {la, lo}; mapui::setMode(mapui::M_2D); mapui::focusId = 0;
  buzzer::confirm();
  g_screen = SCR_MAP; drawFrame();
}
// SEND POINT: a chat text to # ALL or a node, then that conversation (delivery is shown there)
void mapSendTo(uint32_t peer) {
  if (!peer) return;
  char t[48]; os::pointText(os::mapsend::s_la, os::mapsend::s_lo, t, sizeof(t));
  if (!chat::sendText(peer, t)) { buzzer::error(); return; }
  buzzer::tx();
  g_mapRet = SCR_MENU;
  openThread(peer, false);
}

// after the thread took a press / a key: a chosen POINT opens the map, else redraw
void threadAfter() {
  if (os::thread::s_gone) { os::thread::s_gone = false; os::chats::nav.sel = 0; g_screen = SCR_CHATS; drawFrame(); return; }   // deleted
  if (os::thread::s_openPt) { os::thread::s_openPt = false; openMapPoint(os::thread::s_ptLa, os::thread::s_ptLo, SCR_THREAD); return; }
  drawFrame();
}

void handlePress() {
  if (g_screen == SCR_SCREEN) { os::screenset::press(); drawFrame(); return; }
  if (g_screen == SCR_AUDIO)  { if (os::soundset::press()) { os::vtest::open(); g_screen = SCR_VOICE; } drawFrame(); return; }
  if (g_screen == SCR_COMPASS || g_screen == SCR_LOCATION) { os::nav::press(); drawFrame(); return; }
  if (g_screen == SCR_RADAR)  { os::nav::radarPress(); drawFrame(); return; }
  if (g_screen == SCR_SCAN)   { os::scanui::press(); drawFrame(); return; }
  if (g_screen == SCR_RADIO)  { g_screen = SCR_LORA; g_sel = 0; g_loraEdit = -1; drawFrame(); return; }
  if (g_screen == SCR_MESSAGES) return;
  if (g_screen == SCR_VOICE)  { vtestRun(); return; }
  if (g_screen == SCR_DEVINFO) {                       // COMPONENTS, FIRMWARE, ABOUT SICH
    if (os::devinfo::s_sel == 2) { os::about::open(); g_screen = SCR_ABOUT; }
    else g_screen = os::devinfo::s_sel == 0 ? SCR_COMPONENTS : SCR_FIRMWARE;
    drawFrame(); return;
  }
  if (g_screen == SCR_COMPONENTS || g_screen == SCR_FIRMWARE) return;
  if (g_screen == SCR_ABOUT)  { if (os::about::press() == 2) { os::dv::unlock::open(); g_screen = SCR_DEVUNLOCK; } drawFrame(); return; }
  if (g_screen == SCR_SOS) { os::sosui::press(); drawFrame(); return; }
  if (g_screen == SCR_WEB) { os::webui::press(); drawFrame(); return; }
  if (g_screen == SCR_NET) { os::net::press(); drawFrame(); return; }
  if (g_screen == SCR_BT) { os::btui::press(); drawFrame(); return; }
  if (g_screen == SCR_SEC) { os::secui::press(); drawFrame(); return; }
  if (g_screen == SCR_GRP) { os::grpui::press(); drawFrame(); return; }
  if (g_screen == SCR_EW) { os::ewui::press(); drawFrame(); return; }
  if (g_screen == SCR_MAIN) { g_screen = SCR_MENU; os::menu::clampOff(); drawFrame(); return; }
  if (g_screen == SCR_CHATS) {
    int nc = chat::convCount(), i = os::chats::nav.sel;
    if (i == nc) { os::feed::open(); g_screen = SCR_MESSAGES; drawFrame(); return; }      // ALL MESSAGES
    if (i > nc) { g_screen = SCR_PICK; os::pick::nav.sel = 0; os::pick::nav.off = 0; drawFrame(); return; }
    chat::Conv c; if (chat::conv(i, c)) openThread(c.peer, false);
    return;
  }
  if (g_screen == SCR_PICK) {
    uint32_t id = os::pick::idAt(os::pick::nav.sel);
    if (id) { openThread(id, false); os::chats::nav.sel = 0; }
    return;
  }
  if (g_screen == SCR_THREAD) { os::thread::press(); threadAfter(); return; }
  if (g_screen == SCR_NODES) {
    uint32_t id;
    if (os::nodesui::s_topo) id = os::nodesui::topoSelId();
    else if (os::nodesui::nav.sel == 0) { if (os::nodesui::nav.n) { os::nodesui::openTopo(); drawFrame(); } return; }
    else id = os::nodesui::idAt(os::nodesui::nav.sel);
    if (id) { os::node::open(id); g_nodeRet = SCR_NODES; g_screen = SCR_NODE; drawFrame(); }
    return;
  }
  if (g_screen == SCR_NODE) {
    int a = os::node::press();
    if (a == 1) { openThread(os::node::s_id, false); return; }
    if (a == 3) {
      mesh::NodeInfo n;
      if (mesh::nodeFind(os::node::s_id, n) && n.hasPos) { openMapNode(os::node::s_id); return; }
      buzzer::error();
    }
    drawFrame(); return;
  }
  if (g_screen == SCR_NAME) { mesh::setOwnerName(os::nameedit::s_draft); os::kb::s_open = false; toSettings(os::settings::S_NAME); return; }
  if (g_screen == SCR_MAPXY) { mapXyOk(); return; }
  if (g_screen == SCR_DEVUNLOCK) { dev::unlock(); os::menu::syncN(); buzzer::confirm(); g_screen = SCR_ABOUT; drawFrame(); return; }   // turn the developer tools on
  if (g_screen == SCR_DEV) { openDevTool(os::dv::tools::sel); return; }
  if (g_screen == SCR_SNIF)   { os::dv::snif::press(); drawFrame(); return; }
  if (g_screen == SCR_LINK)   { os::dv::link::press(); drawFrame(); return; }
  if (g_screen == SCR_DWIFI)  { os::dv::wifi::press(); drawFrame(); return; }
  if (g_screen == SCR_DBLE)   { os::dv::ble::press(); drawFrame(); return; }
  if (g_screen == SCR_SURVEY) { os::dv::survey::press(); drawFrame(); return; }
  if (g_screen == SCR_MAPSEND) { mapSendTo(os::mapsend::idAt(os::mapsend::nav.sel)); return; }
  if (g_screen == SCR_MENU) {
    using namespace os::menu;
    switch (os::menu::mSel) {
      case M_CHAT:  openMessages(); break;
      case M_NET:   os::net::open(); g_screen = SCR_NET; drawFrame(); break;
      case M_MAP:   openMap(); break;
      case M_NAV:   os::nav::s_tab = 0; g_screen = SCR_COMPASS; drawFrame(); break;
      case M_NODES: os::nodesui::open(); g_screen = SCR_NODES; g_scrollY = 0; drawFrame(); break;
      case M_SOS:   os::sosui::open(); g_screen = SCR_SOS; drawFrame(); break;
      case M_EW:    os::ewui::open(); g_screen = SCR_EW; drawFrame(); break;
      case M_SCAN:  os::scanui::open(); g_screen = SCR_SCAN; drawFrame(); break;
      case M_RADAR: g_screen = SCR_RADAR; drawFrame(); break;
      case M_SETTINGS: g_screen = SCR_SETTINGS; os::settings::s_grp = -1; g_sel = 0; os::settings::sOff = 0; drawFrame(); break;
      default: if (dev::unlocked()) { g_screen = SCR_DEV; drawFrame(); } break;
    }
    return;
  }
  if (g_screen == SCR_SETTINGS) {
    using namespace os::settings;
    int it;
    if (s_grp < 0) {                                    // the list of groups: a group of one opens its page
      int g = g_sel < 0 ? 0 : (g_sel >= G_N ? G_N - 1 : g_sel);
      if (groupLen(g) > 1) { s_grp = g; g_sel = 0; sOff = 0; drawFrame(); return; }
      it = GROUP[g][0];
    } else it = itemAt(g_sel);
    switch (it) {
      case S_LORAMON: os::lora::open(); g_screen = SCR_RADIO; drawFrame(); break;
      case S_RADIO:   g_screen = SCR_LORA; g_sel = 0; g_loraEdit = -1; drawFrame(); break;
      case S_NAME:    os::nameedit::open(); g_screen = SCR_NAME; drawFrame(); break;
      case S_SHAREPOS: mesh::setSharePos(!mesh::sharePos()); drawFrame(); break;
      case S_WIFI:    g_screen = SCR_WIFI; g_sel = 0; g_top = 0; drawFrame(); break;
      case S_WEB:     os::webui::open(); g_screen = SCR_WEB; drawFrame(); break;
      case S_BT:      os::btui::open(); g_screen = SCR_BT; drawFrame(); break;
      case S_SEC:     os::secui::open(); g_screen = SCR_SEC; drawFrame(); break;
      case S_GRP:     os::grpui::open(); g_screen = SCR_GRP; drawFrame(); break;
      case S_LANG:    os::g_ua = !os::g_ua; os::saveLang(); drawFrame(); break;
      case S_GPS:     g_screen = SCR_GPS; g_sel = 0; drawFrame(); break;
      case S_SOUND:   os::soundset::open(); g_screen = SCR_AUDIO; drawFrame(); break;
      case S_VOICE:   voice::setLengthIdx((voice::lengthIdx() + 1) % 3); drawFrame(); break;
      case S_SHADE:   s_shade = (s_shade + 1) % 3; save(); drawFrame(); break;
      case S_SCREEN:  os::screenset::open(); g_screen = SCR_SCREEN; drawFrame(); break;
      case S_TIME:    g_screen = SCR_TIME; drawFrame(); break;
      case S_STORAGE: sdcard::refresh(); g_sdMsg = ""; g_screen = SCR_SD; g_sel = 0; drawFrame(); break;
      case S_UPDATE:  os::upd::press(); drawFrame(); break;
      case S_DEVICE:  os::devinfo::s_sel = 0; g_screen = SCR_DEVINFO; drawFrame(); break;
      default:        break;
    }
    return;
  }
  if (false) {
    if (g_sel == 0)      openMessages();
    else if (g_sel == 1) { openMap(); }
    else if (g_sel == 2) { g_screen = SCR_COMPASS;  drawFrame(); }
    else if (g_sel == 3) { g_screen = SCR_RADIO; drawFrame(); }
    else if (g_sel == 5) { g_screen = SCR_NODES;    g_scrollY = 0; drawFrame(); }
    else if (g_sel == 6) { g_homeRet = -1; g_screen = SCR_SETTINGS; g_sel = 0; drawFrame(); }
    else if (g_sel == 7) { g_homeRet = 7; g_screen = SCR_WIFI; g_sel = 0; g_top = 0; drawFrame(); }
    else if (g_sel == 8) { g_homeRet = 8; sdcard::refresh(); g_sdMsg = ""; g_screen = SCR_SD; g_sel = 0; drawFrame(); }
    else if (g_sel == 9) { g_homeRet = 9; g_screen = SCR_DEVINFO; g_sel = 0; g_top = 0; drawFrame(); }
    // g_sel == 4 (SOS) — not implemented yet
  } else if (g_screen == SCR_GPS) {
    if (g_sel == 0) { gps::setEnabled(!gps::isEnabled()); drawFrame(); }
    else            toSettings(os::settings::S_GPS);
  } else if (g_screen == SCR_LORA) {
    if (g_loraEdit >= 0) {                       // confirm edit
      radiotrial::keep();                        // a change on the device itself ends a web trial (kept as is)
      if (g_loraEdit == 2) { if (mesh::freqAllowed(e_freq, mesh::bwKHz())) mesh::setFreqMHz(e_freq); else buzzer::error(); }
      else if (g_loraEdit == 3) mesh::setSf(e_sf);
      else if (g_loraEdit == 4) { if (mesh::freqAllowed(mesh::freqMHz(), e_bw)) mesh::setBwKHz(e_bw); else buzzer::error(); }
      else if (g_loraEdit == 5) mesh::setTxPower(e_txp);
      g_loraEdit = -1;
      drawFrame();
    } else if (g_sel == 0) {                      // toggle radio
      radiotrial::keep();
      mesh::setEnabled(!mesh::isEnabled());
      drawFrame();
    } else if (g_sel == 1) {                      // the next region (settings outside it go back to SICH's)
      radiotrial::keep();
      int next = (mesh::region() + 1) % mesh::regionCount();
      if (next == mesh::REG_FREE && !(os::setp::s_freeArm && millis() - os::setp::s_freeArm < 4000)) {
        os::setp::s_freeArm = millis();            // FREE: the user confirms with a second press (own responsibility)
        buzzer::error();
      } else { os::setp::s_freeArm = 0; mesh::setRegion(next); }
      drawFrame();
    } else if (g_sel >= 2 && g_sel <= 5) {        // enter edit
      g_loraEdit = g_sel;
      e_freq = mesh::freqMHz(); e_sf = mesh::sf(); e_bw = mesh::bwKHz(); e_txp = mesh::txPower();
      drawFrame();
    } else if (g_sel == 6) {                      // РЕТРАНСЛЯЦІЯ toggle
      radiotrial::keep(); mesh::setRelay(!mesh::relayOn());
      drawFrame();
    } else if (g_sel == 7) {                      // S3: the 433 receiver (EW scanner), off by default
      if (mesh::has433()) ew::setScan433(!ew::scan433On()); else buzzer::error();
      drawFrame();
    } else {                                      // НАЗАД
      toSettings(os::settings::S_RADIO);
    }
  } else if (g_screen == SCR_TIME) {
    toSettings(os::settings::S_TIME);
  } else if (g_screen == SCR_WIFI) {
    if (g_sel == 0) {                               // enable/disable toggle
      wifinet::setEnabled(!wifinet::isEnabled()); drawFrame();
    } else if (g_sel == 1) {                        // scan networks
      if (!wifinet::isEnabled()) { wifiNeedOn(); return; }
      os::setp::frame(os::L("WI-FI NETWORKS", "МЕРЕЖІ WI-FI"));
      os::txt(os::L("SEARCHING\xE2\x80\xA6", "ПОШУК\xE2\x80\xA6"), 160, 120, os::fM, os::AC, 0);
      os::foot("", "", false); os::scanlines();
      canvas.pushSprite(0, 0);
      wifinet::scan();
      g_screen = SCR_WIFI_SCAN; g_sel = 0; g_top = 0; drawFrame();
    } else if (g_sel == 2) {                        // hotspot + web config = the web panel now
      webctl::setOn(true);
      os::webui::open(); g_screen = SCR_WEB; drawFrame();
    } else if (g_sel == 3) {                        // forget
      wifinet::forget(); drawFrame();
    } else toSettings(os::settings::S_WIFI);   // back
  } else if (g_screen == SCR_WIFI_SCAN) {
    int nNet = wifinet::scanCount();
    if (g_sel < nNet) {
      g_wifiSsid = wifinet::scanSsid(g_sel);
      g_wifiPass = ""; g_charSel = 0; g_upper = false;
      g_ringPos = 0; g_ringTarget = 0;
      g_screen = SCR_WIFI_PASS; drawFrame();
    } else { g_screen = SCR_WIFI; g_sel = 1; g_top = 0; drawFrame(); }
  } else if (g_screen == SCR_WIFI_PASS) {
    int s = g_charSel;
    if (s < 26)                    g_wifiPass += (char)((g_upper ? 'A' : 'a') + s);
    else if (s < 36)               g_wifiPass += (char)('0' + (s - 26));
    else if (s < passShiftIdx())   g_wifiPass += PASS_SYMS[s - 36];
    else if (s == passShiftIdx())  g_upper = !g_upper;                 // toggle case
    else if (s == passDelIdx())  { if (g_wifiPass.length()) g_wifiPass.remove(g_wifiPass.length() - 1); }
    else {                                                             // OK -> connect
      wifinet::connect(g_wifiSsid.c_str(), g_wifiPass.c_str());
      g_screen = SCR_WIFI; g_sel = 0; drawFrame();
      return;
    }
    drawFrame();
  } else if (g_screen == SCR_SD) {
    if (g_sel == 0) { g_screen = SCR_SD_CONFIRM; g_sel = 0; drawFrame(); }          // cancel pre-selected
    else            toSettings(os::settings::S_STORAGE);
  } else if (g_screen == SCR_SD_CONFIRM) {
    if (g_sel == 1) {
      os::setp::busy(); os::scanlines(); canvas.pushSprite(0, 0);
      mapview::close();                       // the map file lives on this card
      bool ok = sdcard::format();
      sdcard::refresh();
      g_sdOk = ok;
      g_sdMsg = ok ? String(os::L("Formatted: the storage is empty", "Відформатовано: пам'ять порожня")) : String(os::L("Error: ", "Помилка: ")) + sdcard::lastError();
      if (ok) buzzer::confirm(); else buzzer::error();
    }
    g_screen = SCR_SD; g_sel = 0; drawFrame();
  }
}

// ------------------------------------------------------------
// ---- the "black box": what ran when the chip restarted (RTC memory survives a crash / watchdog / brown-out) ----
RTC_NOINIT_ATTR uint32_t g_crumbMagic;
RTC_NOINIT_ATTR volatile uint32_t g_crumbUi;
RTC_NOINIT_ATTR volatile uint32_t g_crumbLd;
char g_lastCrash[96] = "";          // "" = the last start was a normal one
bool g_mapCrashed = false;          // the map was running when it went down: ask before opening it again
const char* resetName(esp_reset_reason_t r) {
  switch (r) {
    case ESP_RST_PANIC:    return "CRASH (panic)";
    case ESP_RST_INT_WDT:  return "WATCHDOG (interrupt)";
    case ESP_RST_TASK_WDT: return "WATCHDOG (task)";
    case ESP_RST_WDT:      return "WATCHDOG";
    case ESP_RST_BROWNOUT: return "POWER DIP (brownout)";
    default:               return nullptr;            // power-on, reset button, software restart, USB
  }
}
const char* crumbName(uint32_t c) {
  switch (c) {
    case CR_MAP_OPEN: return "map: opening the file"; case CR_MAP_OPENED: return "map: file opened";
    case CR_MAP_LOAD: return "map: loading the view"; case CR_MAP_DRAW: return "map: drawing 2D";
    case CR_MAP_DRAWN: return "map: tinting"; case CR_MAP_3D: return "map: drawing 3D"; case CR_MAP_SHOWN: return "map: on screen";
    case CR_LD_READ: return "tiles: reading the card"; case CR_LD_INFLATE: return "tiles: unpacking";
    case CR_LD_JPEG: return "tiles: JPEG"; case CR_LD_DEM: return "tiles: relief";
  }
  return "";
}
// The chip writes a core dump to its own flash partition when it crashes. Read its short summary
// once, keep it in NVS (shown in SETTINGS > DEVICE > FIRMWARE and on the map gate page), then erase it.
char g_dump1[64] = "", g_dump2[64] = "";
void dumpBoot() {
  if (esp_core_dump_image_check() == ESP_OK) {
    esp_core_dump_summary_t* d = (esp_core_dump_summary_t*)calloc(1, sizeof(esp_core_dump_summary_t));
    if (d && esp_core_dump_get_summary(d) == ESP_OK) {
      d->exc_task[15] = 0;
      snprintf(g_dump1, sizeof(g_dump1), "%s @%08lx c%lu v%08lx %.6s", d->exc_task, (unsigned long)d->exc_pc,
               (unsigned long)d->ex_info.exc_cause, (unsigned long)d->ex_info.exc_vaddr, (const char*)d->app_elf_sha256);
      int n = 0;
      for (uint32_t i = 0; i < d->exc_bt_info.depth && i < 5 && n < (int)sizeof(g_dump2) - 10; i++)
        n += snprintf(g_dump2 + n, sizeof(g_dump2) - n, "%s%08lx", i ? " " : "", (unsigned long)d->exc_bt_info.bt[i]);
      Serial.printf("CORE DUMP: %s | %s%s\n", g_dump1, g_dump2, d->exc_bt_info.corrupted ? " (bt corrupted)" : "");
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

void crumbBoot() {
  esp_reset_reason_t r = esp_reset_reason();
  const char* rn = resetName(r);
  bool valid = g_crumbMagic == 0x51C4B0C5;
  uint32_t ui = valid ? g_crumbUi : 0, ld = valid ? g_crumbLd : 0;
  if (rn) {
    const char* where = ld ? crumbName(ld) : crumbName(ui);
    snprintf(g_lastCrash, sizeof(g_lastCrash), "%s%s%s", rn, where[0] ? " \xC2\xB7 " : "", where);
    g_mapCrashed = (ui >= CR_MAP_OPEN && ui <= CR_MAP_SHOWN) || ld != 0;
    Serial.printf("LAST RESTART: %s (ui %lu, loader %lu)\n", g_lastCrash, (unsigned long)ui, (unsigned long)ld);
  }
  g_crumbMagic = 0x51C4B0C5; g_crumbUi = 0; g_crumbLd = 0;
}

#ifndef SIM_HOST
// mbedTLS memory: blocks of 1 KB and more (the record buffers, certificates) in PSRAM, smaller ones inside;
// each falls back to the other place. Freed by heap_caps_free, which knows both.
static void* tlsCalloc(size_t n, size_t size) {
  const size_t total = n * size;
  if (size && total / size != n) return nullptr;
  const uint32_t ext = MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT, in = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
  void* p = heap_caps_calloc(n, size, total >= 1024 ? ext : in);
  return p ? p : heap_caps_calloc(n, size, total >= 1024 ? in : ext);
}
#endif

void setup() {
  // malloc()/new of 512 bytes or more go to the 8 MB PSRAM (the core's default is 4 KB): the internal RAM
  // stays for what must live there - Wi-Fi, TLS, Bluetooth, task stacks, DMA (those ask for it explicitly)
  heap_caps_malloc_extmem_enable(512);
  // TLS (update server, ORLYK relay): mbedTLS asks for its 2 x 16 KB record buffers in the INTERNAL RAM,
  // which Bluetooth has mostly taken - the handshake then fails. Its bigger blocks go to PSRAM instead
  // (what ESP-IDF's CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC does); small ones stay inside, both fall back.
#ifndef SIM_HOST
  mbedtls_platform_set_calloc_free(tlsCalloc, heap_caps_free);
#endif
  Serial.begin(115200);
  crumbBoot();
  dumpBoot();
  delay(300);
  Serial.println("SICH firmware " FW_VERSION " — " FW_BOARD);
  Serial.printf("Reset reason: %d%s\n", (int)esp_reset_reason(), esp_reset_reason() == ESP_RST_BROWNOUT ? " (BROWNOUT: the supply dipped)" : "");

  // I2C first: the MCP23017 holds the encoder and the power switches of the radios and GPS
  mcpx::busRecover();                        // a reset in the middle of an I2C read leaves the MCP holding SDA
  Wire.begin(pin::I2C_SDA, pin::I2C_SCL);
  Wire.setClock(100000);                     // CardKB (ATmega8A) is happiest at 100 kHz
  mcpx::begin();                             // power switches on, encoder task up

  if (pin::GPS_PWR >= 0) { pinMode(pin::GPS_PWR, OUTPUT); digitalWrite(pin::GPS_PWR, LOW); }

  buzzer::begin();             // звук піднімаємо першим — сплеш уже тріскотить
  // backlight is driven by the splash (PWM fade-in); do not force it HIGH here
  lcd.init();
  lcd.setRotation(disp::ROTATION);   // 1 = landscape (config.h)
  lcd.fillScreen(col::BG);

  // off-screen frame buffer у PSRAM (320x240x16bpp = ~150 КБ)
  canvas.setPsram(true);
  canvas.setColorDepth(16);
  canvas.createSprite(disp::W, disp::H);

  // ---- boot screen with a real self-test: every line appears when its part is up ----
  os::loadLang();
  os::settings::load();
  qs::load();
  {
    using namespace os::boot;
    fadeIn();
    result(add("DISPLAY"), "OK", true);
    progress(8);
    gps::begin();                // power GPS + start parse task (if enabled), cold start is slow
    Serial.println("init: LoRa");
    mesh::begin();               // power E22 + background RX
    result(add("LORA A 868MHz"), mesh::has868() ? "OK" : "NONE", mesh::has868());
    result(add("LORA B 433MHz"), !radio_cfg::USE_433 ? "OFF" : (mesh::has433() ? "OK" : "NONE"), mesh::has433());
    progress(30, 200);
    int iSd = add("STORAGE");
    sdcard::begin();             // microSD (map lives there)
    webpkg::init();              // locks of the web panel package
    ks::setBeforeRestart([] { fwupd::confirmNow(); mid::flush(); });   // the right PIN restarts: a firmware on probation is kept
    ks::setBeforeWipe([] { mid::stop(); });                              // a wipe: the mesh writes nothing more
    ks::begin();                 // device key (keystore.h: wrapped with the chip key / PIN; LOCKED = not in RAM yet): it seals the chat history, tracks, panel
    if (mid::begin()) mesh::identityReady();   // protocol v2 identity + network (needs the device key: not on a LOCKED boot)
    fwupd::boot();               // which firmware runs, a new one on probation, a rollback that happened
    fwnet::begin();              // online updates (asks the site only while on Wi-Fi)
    result(iSd, sdcard::state() != sdcard::MOUNTED ? "NONE" : (sdcard::internal() ? "FLASH" : "SD"), sdcard::state() == sdcard::MOUNTED);
    progress(45, 150);
    Serial.println("init: I2C / CardKB / Wi-Fi");
    compass::begin();            // QMC5883L on I2C
    keyboard::begin();           // CardKB on the same I2C bus (0x5F)
    result(add("KEYBOARD"), keyboard::present() ? "OK" : "NONE", keyboard::present());
    result(add("ENCODER"), mcpx::present() ? "OK" : "NONE", mcpx::present());
    oled::begin();               // SSD1306 128x32 on the same I2C bus (optional)
    oledui::begin();
    result(add("OLED"), oled::present() ? "OK" : "NONE", oled::present());
    progress(62, 150);
    audio::begin();              // allocate PSRAM audio buffer
    voice::begin();              // рація: Codec2 + LoRa voice packets
    chat::begin();               // conversations + history from the SD card
    dev::begin();                // DEVELOPER unlock flag
    ew::begin();                 // EW monitor: 868 own channel + 433 sweep
    sos::begin();                // SOS: chat filter, repeats; goes on with an SOS that was on before a restart
    mesh::setBatteryFn(batteryCached);
    result(add("AUDIO"), buzzer::audioReady() ? "OK" : "FAIL", buzzer::audioReady());
    wifinet::begin();            // load creds, auto-connect if enabled
    orlyk::begin();            // ORLYK: contacts + keys sealed on the card; talks to the relay while on Wi-Fi
    websrv::loadAuth();          // web panel login (first start: a random password shown in SETTINGS > WEB PANEL)
    websrv::setApi(webapi::api);
    phonelink::begin(webapi::phoneApi, webapi::push, wifinet::apSsid());   // Bluetooth for the SICH Mesh app (off unless the user turned it on)
    websrv::setPush(webapi::push);
    if (sdcard::state() == sdcard::MOUNTED && webpkg::pendingOnSd()) webpkg::installFromSd();   // a new panel copied to the card
    webctl::begin();             // the web panel, if it was on
    progress(80, 150);
    result(add("GPS"), !gps::isEnabled() ? "OFF" : (gps::hasFix() ? "FIX" : "SEARCH"), false);
    result(add("MESH"), mesh::radioOk() ? "ON" : "OFF", mesh::radioOk());
    progress(100, 500);
    buzzer::boot();
    for (int t = 0; t < 700; t += 4) { buzzer::update(); delay(4); }
  }
  qs::apply();              // user's screen brightness
  standby::poke();
  if (ks::locked()) { os::lockui::open(); g_screen = SCR_LOCK; }   // the PIN first (or: the keys are from another chip)
  else g_screen = SCR_MAIN;
  drawFrame();              // hand over to the UI
  Serial.println("UI up, entering loop");
}

// ------------------------------------------------------------
//  CardKB handling
// ------------------------------------------------------------

// typing on the Wi-Fi password page
void handlePassKey(uint8_t k) {
  if (keyboard::isPrintable(k)) {
    if (g_wifiPass.length() < 63) g_wifiPass += (char)k;
  } else if (k == keyboard::K_BKSP || k == keyboard::K_DEL) {
    if (g_wifiPass.length()) g_wifiPass.remove(g_wifiPass.length() - 1);
  } else if (k == keyboard::K_ENTER) {
    wifinet::connect(g_wifiSsid.c_str(), g_wifiPass.c_str());
    g_screen = SCR_WIFI; g_sel = 0; drawFrame();
    return;
  } else if (k == keyboard::K_ESC) {
    g_screen = SCR_WIFI_SCAN; g_sel = 0; g_top = 0; drawFrame();
    return;
  } else {
    return;                       // ignore anything else
  }
  drawFrame();
}

// Esc / back navigation from the keyboard
void handleBack() {
  using namespace os::settings;
  switch (g_screen) {
    case SCR_MAIN:        return;                                            // already home
    case SCR_MENU:        g_screen = SCR_MAIN; break;
    case SCR_SETTINGS:    if (s_grp >= 0) { g_sel = s_grp; s_grp = -1; clampOff(); break; }   // a group: back to the groups
                          toMenu(os::menu::M_SETTINGS); return;
    case SCR_SOS:         if (os::sosui::back()) break; toMenu(os::menu::M_SOS); return;
    case SCR_EW:          os::ewui::leave(); toMenu(os::menu::M_EW); return;
    case SCR_RADIO:       toSettings(S_LORAMON); return;
    case SCR_SCAN:        if (os::scanui::back()) break; os::scanui::leave(); toMenu(os::menu::M_SCAN); return;
    case SCR_AUDIO:       if (os::soundset::back()) break; toSettings(S_SOUND); return;
    case SCR_SCREEN:      if (os::screenset::back()) break; toSettings(S_SCREEN); return;
    case SCR_ABOUT:       g_screen = SCR_DEVINFO;  os::devinfo::s_sel = 2; break;   // ABOUT SICH lives in DEVICE
    case SCR_MESSAGES:    os::chats::nav.sel = chat::convCount(); g_screen = SCR_CHATS; break;
    case SCR_CHATS:       toMenu(os::menu::M_CHAT); return;
    case SCR_VOICE:       if (os::vtest::s_state) break; os::soundset::s_row = 6; g_screen = SCR_AUDIO; break;
    case SCR_PICK:        g_screen = SCR_CHATS; break;
    case SCR_THREAD:      if (os::thread::cancelRec()) break;                  // hold while recording = drop it
                          if (os::thread::busy()) voice::pttUp(true);
                          os::chats::nav.sel = chat::convIndex(os::thread::s_peer) < 0 ? 0 : chat::convIndex(os::thread::s_peer);
                          g_screen = SCR_CHATS; break;
    case SCR_RADAR:       toMenu(os::menu::M_RADAR); return;
    case SCR_LOCATION:
    case SCR_COMPASS:     toMenu(os::menu::M_NAV); return;
    case SCR_NODES:       if (os::nodesui::s_topo) { os::nodesui::s_topo = false; break; }
                          toMenu(os::menu::M_NODES); return;
    case SCR_NODE:        if (g_nodeRet == SCR_MAP) { g_nodeRet = SCR_NODES; g_screen = SCR_MAP; mapui::invalidate(); break; }
                          g_screen = SCR_NODES; break;
    case SCR_MAP:         closeMap(); return;                                  // (S3 before stage 4: the "not yet" page)
    case SCR_MAPXY:       os::kb::s_open = false; os::kb::s_num = false; g_screen = SCR_MAP; mapui::invalidate(); break;
    case SCR_MAPSEND:     g_screen = SCR_MAP; mapui::invalidate(); break;
    case SCR_DEVUNLOCK:   os::kb::s_open = false; os::kb::s_num = false; g_screen = SCR_ABOUT; break;
    case SCR_DEV:         toMenu(os::menu::M_DEV); return;
    case SCR_SNIF:        if (os::dv::snif::s_detail >= 0) { os::dv::snif::s_detail = -1; break; } g_screen = SCR_DEV; break;
    case SCR_LINK:        g_screen = SCR_DEV; break;
    case SCR_DWIFI:       if (os::dv::wifi::s_detail >= 0) { os::dv::wifi::s_detail = -1; break; } g_screen = SCR_DEV; break;
    case SCR_DBLE:        if (os::dv::ble::s_detail >= 0) { os::dv::ble::s_detail = -1; break; } g_screen = SCR_DEV; break;
    case SCR_SURVEY:      if (os::dv::survey::s_detail >= 0) { os::dv::survey::s_detail = -1; break; } g_screen = SCR_DEV; break;
    case SCR_NAME:        os::kb::s_open = false; toSettings(S_NAME); return;
    case SCR_LORA:        if (g_loraEdit >= 0) { g_loraEdit = -1; break; }   // hold while changing a value = cancel it
                          toSettings(S_RADIO); return;
    case SCR_GPS:         toSettings(S_GPS); return;
    case SCR_TIME:        toSettings(S_TIME); return;
    case SCR_WIFI:        toSettings(S_WIFI); return;
    case SCR_WIFI_SCAN:   g_screen = SCR_WIFI;     g_sel = 1; break;
    case SCR_WIFI_PASS:   g_screen = SCR_WIFI_SCAN; g_sel = 0; g_top = 0; break;
    case SCR_WEB:         toSettings(S_WEB); return;
    case SCR_BT:          toSettings(os::settings::S_BT); return;
    case SCR_SEC:         if (os::secui::back()) break; toSettings(os::settings::S_SEC); return;
    case SCR_GRP:         if (os::grpui::back()) break; toSettings(os::settings::S_GRP); return;
    case SCR_LOCK:        return;
    case SCR_NET:         if (os::net::back()) break; toMenu(os::menu::M_NET); return;
    case SCR_DEVINFO:     toSettings(S_DEVICE); return;
    case SCR_SD:          toSettings(S_STORAGE); return;
    case SCR_SD_CONFIRM:  g_screen = SCR_SD;       g_sel = 0; break;
    case SCR_COMPONENTS:  g_screen = SCR_DEVINFO;  os::devinfo::s_sel = 0; break;
    case SCR_FIRMWARE:    g_screen = SCR_DEVINFO;  os::devinfo::s_sel = 1; break;
    default:              toMenu(0); return;
  }
  g_top = 0;
  drawFrame();
}

// ------------------------------------------------------------
//  Touch: which list row is at UI y on the current screen?
//  Geometry mirrors the compose*() functions above.
//  Returns the item index, -1 if the tap missed every row, -2 if the
//  screen is not a list (then a tap acts like Enter).
// ------------------------------------------------------------
int touchRow(int y) {
  int top, rowH, n; bool scrolled = false;
  switch (g_screen) {
    case SCR_MAIN:         top = CONTENT_Y + 6;  rowH = 46; n = MAIN_N;   scrolled = true; break;
    case SCR_SETTINGS:     top = CONTENT_Y + 6;  rowH = 46; n = SET_N;    scrolled = true; break;
    case SCR_WIFI_SCAN:    top = CONTENT_Y + 6;  rowH = 46; n = menuLen(); scrolled = true; break;
    case SCR_WIFI:         top = CONTENT_Y + 6;  rowH = 46; n = 5; break;
    case SCR_LORA:         if (g_loraEdit >= 0) return -2;
                           top = CONTENT_Y + 30; rowH = 27; n = 8; break;
    case SCR_GPS:          top = CONTENT_Y + 40; rowH = 34; n = 2; break;
    case SCR_VOICE:        top = CONTENT_Y + 90; rowH = 44; n = 3; break;
    case SCR_DEVINFO:      top = CONTENT_Y + 8;  rowH = 48; n = 3; break;
    case SCR_SD:
    case SCR_SD_CONFIRM:   top = SD_ROWS_Y;      rowH = 46; n = 2; break;
    default:               return -2;
  }
  if (scrolled) {                                  // pixel-scrolled card list
    if (y < CONTENT_Y || y >= CONTENT_Y + CONTENT_H) return -1;
    int idx = (int)floorf((y - LIST_TOP + g_listY) / LIST_ROW);
    return (idx >= 0 && idx < n) ? idx : -1;
  }
  if (y < top) return -1;
  int slot = (y - top) / rowH;
  int idx = scrolled ? g_top + slot : slot;
  if (scrolled && slot >= MENU_VIS) return -1;
  return (idx >= 0 && idx < n) ? idx : -1;
}

// ---- phone-like scrolling of lists: the content follows the finger, a flick keeps
//      it gliding and slowing down (same decay as iOS/Android, ~325 ms) ----
namespace kin {
bool     fling = false;
float    v = 0;                  // px per ms, + = content moves up (towards the end)
uint32_t last = 0;
char     axis = 0;               // 'v' / 'h' once the drag direction is known
float    total = 0, frac = 0;
struct S { uint32_t t; float off; } smp[8];
int      ns = 0;

bool screen() {
  return g_screen == SCR_SETTINGS || g_screen == SCR_WIFI_SCAN ||
         g_screen == SCR_COMPONENTS || g_screen == SCR_FIRMWARE || g_screen == SCR_NODES;
}
// move the content by d px; returns true if it hit an end
bool scrollBy(float d) {
  if (g_screen == SCR_MAIN || g_screen == SCR_SETTINGS || g_screen == SCR_WIFI_SCAN) {
    float m = listMax(menuLen());
    g_listY += d;
    if (g_listY < 0) { g_listY = 0; return true; }
    if (g_listY > m) { g_listY = m; return true; }
    return false;
  }
  frac += d;
  int k = (int)frac; frac -= k;
  g_scrollY += k;
  if (g_scrollY < 0) { g_scrollY = 0; frac = 0; return true; }
  if (g_scrollY > g_scrollMax) { g_scrollY = g_scrollMax; frac = 0; return true; }
  return false;
}
void sample() {
  if (ns == 8) { memmove(smp, smp + 1, sizeof(S) * 7); ns--; }
  smp[ns++] = {millis(), total};
}
void startFling() {
  uint32_t now = millis();
  v = 0;
  if (ns >= 2 && now - smp[ns - 1].t < 90) {         // finger was still moving when it lifted
    int k = ns - 1;
    while (k > 0 && smp[ns - 1].t - smp[k - 1].t < 90) k--;
    uint32_t dt = smp[ns - 1].t - smp[k].t;
    if (dt > 0) v = (smp[ns - 1].off - smp[k].off) / dt;
  }
  if (v > 4) v = 4; if (v < -4) v = -4;
  fling = fabsf(v) > 0.2f;
  last = now;
  ns = 0;
}
}  // namespace kin

// ---- battery: 1S Li-ion through the 100k/100k divider on GPIO3 (ADC1_CH2). Read from the UI loop;
//      the radio task gets the cached value for its TELEMETRY. Nothing sensible on the pin
//      (no battery, divider not fitted) -> -1 = "unknown", nothing is shown ----
volatile int g_battPct = -1;
int batteryCached() { return g_battPct; }
void batteryPoll() {
  static uint32_t t = 0;
  if (t && millis() - t < 30000) return;
  t = millis();
  if (pin::VBAT_ADC < 0) { g_battPct = -1; return; }
  uint32_t mv = 0;
  for (int i = 0; i < 8; i++) mv += analogReadMilliVolts(pin::VBAT_ADC);
  mv = (uint32_t)(mv / 8 * pin::VBAT_DIV);
  if (mv < 3000 || mv > 4450) { g_battPct = -1; return; }
  // open-circuit curve of a typical 18650 cell (mV -> %)
  static const uint16_t MV[] = {3300, 3500, 3600, 3700, 3750, 3800, 3900, 4000, 4100, 4200};
  static const uint8_t  PC[] = {0,    5,    10,   30,   45,   55,   70,   82,   92,   100};
  int pct = 100;
  if (mv <= MV[0]) pct = 0;
  else for (int i = 1; i < 10; i++) if (mv <= MV[i]) { pct = PC[i - 1] + (int)((mv - MV[i - 1]) * (PC[i] - PC[i - 1]) / (MV[i] - MV[i - 1])); break; }
  g_battPct = pct;
}

// ---- touch on the SICH OS screens ----
bool isOsScreen() {
  return g_screen == SCR_MAIN || g_screen == SCR_MENU || g_screen == SCR_RADAR || g_screen == SCR_SETTINGS ||
         g_screen == SCR_SCREEN || g_screen == SCR_AUDIO || g_screen == SCR_ABOUT || g_screen == SCR_SOS || g_screen == SCR_EW ||
         g_screen == SCR_CHATS || g_screen == SCR_PICK || g_screen == SCR_THREAD ||
         g_screen == SCR_NODES || g_screen == SCR_NODE || g_screen == SCR_NAME || g_screen == SCR_MAPXY || g_screen == SCR_MAPSEND ||
         (g_screen >= SCR_DEVUNLOCK && g_screen <= SCR_SURVEY) || g_screen == SCR_WEB || g_screen == SCR_SCAN;
}
// a list row was tapped: show the highlight for a moment, then open it (as the prototype does)
void openRow() { drawFrame(); delay(140); handlePress(); }
// returns true when the screen needs a redraw; navigation calls draw by themselves
bool osTouch(touch::Gesture& g) {
  if (!isOsScreen() || g.type == touch::NONE) return false;
  static bool dragged = false;
  static int  acc = 0;
  if (g_screen == SCR_THREAD && os::thread::s_ptt) return false;       // a finger on MIC: nothing else
  if (g.type == touch::SWIPE_RIGHT && !dragged && g_screen != SCR_MAIN) { buzzer::back(); handleBack(); return false; }
  if (g.type == touch::TAP && g_screen != SCR_MAIN && os::hitBack(g.x, g.y) &&
      !(g_screen == SCR_THREAD && g.y >= 58) &&                        // the thread has no footer
      !(os::kb::s_open && g.y >= 158)) { buzzer::back(); handleBack(); return false; }   // the keyboard covers the footer
  switch (g_screen) {
    case SCR_MAIN:
      if (g.type == touch::TAP) {
        if (g.x >= 150 && g.x < 330 && g.y >= 256) { buzzer::click(); g_screen = SCR_MENU; os::menu::clampOff(); return true; }
        if (g.y >= 200 && g.y < 246 && g.x >= 20 && g.x < 160) { buzzer::click(); openMessages(); return false; }
        if (g.y >= 200 && g.y < 246 && g.x >= 170 && g.x < 310) { buzzer::click(); g_screen = SCR_NODES; g_scrollY = 0; return true; }
      } else if (g.type == touch::SWIPE_V && g.steps > 0) { buzzer::click(); g_screen = SCR_MENU; os::menu::clampOff(); return true; }
      return false;
    case SCR_MENU: {
      using namespace os::menu;
      auto fix = [&]() { if (mOff < 0) mOff = 0; if (mOff > N - VIS) mOff = N - VIS;
                         if (mSel < mOff) mSel = mOff; if (mSel > mOff + VIS - 1) mSel = mOff + VIS - 1; };
      if (g.type == touch::DRAG && g.x0 < 312) {
        dragged = true; acc -= g.dy;
        bool ch = false;
        while (acc >= STEP / 2) { mOff++; acc -= STEP; ch = true; }
        while (acc <= -STEP / 2) { mOff--; acc += STEP; ch = true; }
        fix(); return ch;
      }
      if (g.type == touch::SWIPE_V) { if (!dragged) { mOff += g.steps; fix(); } dragged = false; acc = 0; return true; }
      if (g.type != touch::TAP) { dragged = false; acc = 0; return false; }
      if (dragged) { dragged = false; acc = 0; return false; }
      if (g.x >= 298 && g.x < 312 && g.y >= 40 && g.y < 278) { buzzer::click(); mOff += g.y < 159 ? -1 : 1; fix(); return true; }
      if (g.x >= 316 && g.y >= 40 && g.y < 276) { buzzer::click(); g_screen = SCR_NODES; g_scrollY = 0; return true; }
      int r = rowAt(g.x, g.y);
      if (r >= 0 && r < N) { buzzer::click(); mSel = r; openRow(); }
      return false;
    }
    case SCR_SETTINGS: {
      using namespace os::settings;
      const int SN = listLen();
      auto fix = [&]() { if (sOff > SN - VIS) sOff = SN - VIS; if (sOff < 0) sOff = 0;
                         if (g_sel < sOff) g_sel = sOff; if (g_sel > sOff + VIS - 1) g_sel = sOff + VIS - 1; };
      if (g.type == touch::DRAG) {
        dragged = true; acc -= g.dy;
        bool ch = false;
        while (acc >= STEP / 2) { sOff++; acc -= STEP; ch = true; }
        while (acc <= -STEP / 2) { sOff--; acc += STEP; ch = true; }
        fix(); return ch;
      }
      if (g.type == touch::SWIPE_V) { if (!dragged) { sOff += g.steps; fix(); } dragged = false; acc = 0; return true; }
      if (g.type != touch::TAP) { dragged = false; acc = 0; return false; }
      if (dragged) { dragged = false; acc = 0; return false; }
      if (g.x >= 456 && g.y >= Y0 && g.y < Y0 + 160) { buzzer::click(); sOff += g.y < Y0 + 80 ? -1 : 1; fix(); return true; }
      int dt = devTap(g.x, g.y);                                         // firmware line x7 / LOCK DEV TOOLS
      if (dt == 2) { buzzer::confirm(); os::dv::unlock::open(); g_screen = SCR_DEVUNLOCK; return true; }
      if (dt == 1) { buzzer::click(); return true; }
      int r = rowAt(g.x, g.y);
      if (r >= 0 && r < SN) { buzzer::click(); g_sel = r; openRow(); }
      return false;
    }
    case SCR_CHATS: {
      int row = -1, r = os::listTouch(os::chats::nav, os::chats::Y0, g, &row);
      if (r == 2) { buzzer::click(); os::chats::nav.sel = row; openRow(); return false; }
      return r == 1;
    }
    case SCR_PICK: {
      int row = -1, r = os::listTouch(os::pick::nav, os::pick::Y0, g, &row);
      if (r == 2) { buzzer::click(); os::pick::nav.sel = row; openRow(); return false; }
      return r == 1;
    }
    case SCR_THREAD: {
      bool r = os::thread::onTouch(g);
      if (os::thread::s_openPt) { os::thread::s_openPt = false; openMapPoint(os::thread::s_ptLa, os::thread::s_ptLo, SCR_THREAD); return false; }
      return r;
    }
    case SCR_MAPXY: {
      if (g.type != touch::TAP) return false;
      int r = os::mapxy::tap(g.x, g.y);
      if (r == 2) { mapXyOk(); return false; }
      if (r) buzzer::click();
      return r != 0;
    }
    case SCR_DEVUNLOCK: {
      if (g.type != touch::TAP) return false;
      return false;
    }
    case SCR_DEV: {
      if (g.type != touch::TAP) return false;
      int r = os::dv::tools::rowAt(g.x, g.y);
      if (r >= 0) { buzzer::click(); os::dv::tools::sel = r; drawFrame(); delay(140); openDevTool(r); }
      return false;
    }
    case SCR_SOS:    return os::sosui::onTouch(g);
    case SCR_EW:     return os::ewui::onTouch(g);
    case SCR_WEB:    return os::webui::onTouch(g);
    case SCR_SNIF:   return os::dv::snif::onTouch(g);
    case SCR_LINK:   return os::dv::link::onTouch(g);
    case SCR_DWIFI:  return os::dv::wifi::onTouch(g);
    case SCR_DBLE:   return os::dv::ble::onTouch(g);
    case SCR_SURVEY: return os::dv::survey::onTouch(g);
    case SCR_MAPSEND: {
      int row = -1, r = os::listTouch(os::mapsend::nav, os::mapsend::Y0, g, &row);
      if (r == 2) { buzzer::click(); os::mapsend::nav.sel = row; openRow(); return false; }
      return r == 1;
    }
    case SCR_NODES: {
      if (g.type == touch::TAP && g.y >= 30 && g.y < 58 && g.x >= 326) {        // LIST / TOPOLOGY
        bool topo = g.x >= 392;
        if (topo != os::nodesui::s_topo) { os::nodesui::s_topo = topo; os::nodesui::s_tnN = 0; buzzer::click(); }
        return true;
      }
      if (os::nodesui::s_topo) {
        if (g.type == touch::TAP) { uint32_t id = os::nodesui::topoHit(g.x, g.y); if (id) { buzzer::click(); os::node::open(id); g_nodeRet = SCR_NODES; g_screen = SCR_NODE; return true; } }
        return false;
      }
      int row = -1, r = os::listTouch(os::nodesui::nav, os::nodesui::Y0, g, &row);
      if (r == 2) { buzzer::click(); os::nodesui::nav.sel = row; openRow(); return false; }
      return r == 1;
    }
    case SCR_NODE: {
      if (g.type != touch::TAP) return false;
      int a = os::node::tap(g.x, g.y);
      if (a == 1) { buzzer::click(); openThread(os::node::s_id, false); return false; }
      if (a == 2) { buzzer::click(); return true; }
      if (a == 3) {
        mesh::NodeInfo n;
        if (mesh::nodeFind(os::node::s_id, n) && n.hasPos) { buzzer::click(); openMapNode(os::node::s_id); }
        else buzzer::error();
        return false;
      }
      return false;
    }
    case SCR_NAME: {
      if (g.type != touch::TAP) return false;
      int r = os::nameedit::tap(g.x, g.y);
      if (r == 2) { buzzer::confirm(); handlePress(); return false; }
      if (r) buzzer::click();
      return r != 0;
    }
    case SCR_SCREEN: return g.type == touch::TAP && os::screenset::tap(g.x, g.y);
    case SCR_AUDIO:  return os::soundset::onTouch(g);
    default:         return false;
  }
}

// LOCKED (keystore.h): only the PIN screen; the mesh relays, an update on probation gets confirmed,
// the phone / web panel get "locked" and nothing else; messages are counted, never shown
void lockLoop() {
  bool dirty = false;
  fwupd::tick();
  wifinet::handle();
  webctl::tick();
  phonelink::tick();
  gps::tick();
  { static uint32_t tKb = 0;
    if (!keyboard::present() && millis() - tKb > 3000) { tKb = millis(); if (keyboard::retry()) dirty = true; } }
  { static uint32_t tMcp = 0;
    if (!mcpx::present() && millis() - tMcp > 2000) { tMcp = millis(); if (mcpx::retry()) {
      if (mesh::isEnabled() && !mesh::radioOk()) { delay(150); mesh::setEnabled(true); }
      dirty = true; } } }
  mesh::consumeNew();
  { chat::Entry e; while (chat::takeIncoming(e)) { os::lockui::s_newMsg++; buzzer::rx(); dirty = true; }
    uint32_t from;
    while (sos::takeAlarm(from)) { os::lockui::s_sos++; if (standby::s_on) standby::leave(); buzzer::alarm(); dirty = true; }
    while (sos::takeCancel(from)) {} }
  int st = readEncoder(); bool pr = readButton(), lg = readLongPress();
  uint8_t k = keyboard::read();
  if (st || pr || lg || k) {
    standby::poke();
    if (standby::s_on) { standby::leave(); return; }
    if (lg || k == keyboard::K_ESC) { buzzer::back(); os::lockui::back(); }
    else if (st) { buzzer::click(); os::lockui::step(st); }
    else if (pr) { buzzer::click(); os::lockui::press(); }
    else if (k == keyboard::K_UP || k == keyboard::K_LEFT) os::lockui::step(-1);
    else if (k == keyboard::K_DOWN || k == keyboard::K_RIGHT) os::lockui::step(1);
    else os::lockui::key(k);
    dirty = true;
  }
  static uint32_t tDr = 0;
  if (millis() - tDr > 500) { tDr = millis(); dirty = true; }      // cursor, the wait countdown
  uint32_t idle = os::settings::screenMs();
  if (!standby::s_on && idle && millis() - standby::s_lastInput > idle) { standby::enter(); return; }
  if (dirty) drawFrame();
  delay(2);
}

void loop() {
  bool dirty = false;

  buzzer::update();          // доводить багатотонові сигнали до кінця
  batteryPoll();
  if (g_screen == SCR_LOCK) { lockLoop(); return; }
  dev::tick();               // scans, link test, survey (also while other screens are open)
  mid::tick();               // protocol v2: time floor, epoch, prekeys
  ew::tick();                // EW: noise samples, states, alerts
  if (g_screen != SCR_EW && ew::wf868Active()) ew::wfOpen868(false);   // the 868 sweep only while its screen is open

  wifinet::handle();         // captive DNS of the web hotspot
  webctl::tick();            // web panel: start / stop, API calls from the browser, live status
  phonelink::tick();         // the phone app: its API calls, events, Bluetooth auto-off
  fwupd::tick();             // a new firmware on probation: confirmed after 30 s of running
  { static uint32_t tFw = 0; static bool was = false;          // firmware upload progress on the screen
    bool a = fwupd::active();
    if ((a && millis() - tFw > 400) || (was && !a)) { tFw = millis(); if (standby::s_on && a) standby::leave(); drawFrame(); }
    was = a; }
  { static int cl = 0; static bool wasOtp = false; static uint32_t tOtp = 0;      // a phone joined the hotspot: the login code on the screen
    int n = wifinet::apClients();
    if (n > cl && webctl::s_state == webctl::ON) websrv::otpShowNow();
    cl = n;
    char pc[8]; uint32_t pl;
    bool on = os::otpui::on() || (g_screen == SCR_WEB && websrv::otpPeek(pc, pl));   // the window, or the code line on WEB PANEL
    if (on != wasOtp || (on && millis() - tOtp > 1000)) { tOtp = millis(); if (os::otpui::on() && standby::s_on) standby::leave(); drawFrame(); }
    wasOtp = on; }
  { static uint32_t tSd = 0;                                     // SD card put in / pulled out without a restart
    bool eager = (g_screen == SCR_MAP && !mapview::isOpen()) || g_screen == SCR_SD;
    if (millis() - tSd > (eager ? 2000 : 4000) && !websrv::transferring() && !fwupd::active()) {
      tSd = millis();
      if (sdcard::poll(eager, [] { mapview::close(); mapui::loaded = false; })) {
        if (g_screen == SCR_MAP) openMapNoDraw();                  // the map appears by itself
        if (standby::s_on) standby::leave();
        drawFrame();
      }
    } }
  fwnet::tick();             // online update: asks the site while on Wi-Fi, restarts into a downloaded firmware
  chat::tick();              // the chat history to the card / internal flash (never from a task with its stack in PSRAM)
  orlyk::tick();             // ORLYK: seals the state when its network task asks
  gps::tick();               // GPS: loads / saves the module's orbits and the last fix
  { static uint32_t tUp = 0; static int stWas = -1;              // its progress on the screen, its state in SETTINGS
    int st = fwnet::state(); bool prog = os::upd::progressOn();
    if ((prog && millis() - tUp > 300) || st != stWas) {
      if (st == fwnet::FAILED && stWas == fwnet::DOWNLOADING) os::upd::open();    // say why, instead of silently going back
      tUp = millis(); stWas = st;
      if (prog && standby::s_on) standby::leave();
      drawFrame();
    }
    // a newer firmware: the window, unless something that must not be interrupted is on the screen
    if (fwnet::offer() && !os::upd::s_open && !os::shade::s_on && !sos::active() &&
        g_screen != SCR_SOS && g_screen != SCR_THREAD && g_screen != SCR_WIFI_PASS && g_screen != SCR_NAME &&
        g_screen != SCR_DEVUNLOCK && g_screen != SCR_SEC && g_screen != SCR_GRP && g_screen != SCR_MAPXY && g_screen != SCR_SD_CONFIRM && g_loraEdit < 0) {
      os::upd::open(); drawFrame();
    } }

  oledui::tick();                                  // the small screen (sends only when it changed)

  // incoming messages: the shade over any screen (the open conversation just shows it)
  static bool s_needDraw = false;
  { static uint32_t tCmp = 0;                      // the compass missed at boot (a GPS module that powered up later): keep looking
    if (!compass::available() && millis() - tCmp > 5000) { tCmp = millis(); compass::retry(); } }
  { static uint32_t tKb = 0;                       // the CardKB missed at boot (plugged in later, or slow to start): keep looking
    if (!keyboard::present() && millis() - tKb > 3000) { tKb = millis(); if (keyboard::retry()) s_needDraw = true; } }
  { static uint32_t tMcp = 0;                      // the expander (knob + power switches) missed at boot: keep looking
    if (!mcpx::present() && millis() - tMcp > 2000) { tMcp = millis(); if (mcpx::retry()) {
      Serial.println("MCP23017: found later, power switches set");
      if (mesh::isEnabled() && !mesh::radioOk()) { delay(150); mesh::setEnabled(true); }   // the radio had no power: bring it up now
      s_needDraw = true;
    } } }
  mesh::consumeNew();
  {
    chat::Entry e;
    while (chat::takeIncoming(e)) {
      { int ty; bool hp, lf, cn; double la, lo;
        if (e.kind == chat::TEXT && e.peer == chat::ALL && sos::parse(e.text, ty, hp, lf, la, lo, cn)) { s_needDraw = true; continue; } }   // SOS to all: its own shade below
      if (g_screen == SCR_THREAD && os::thread::s_peer == e.peer) { s_needDraw = true; continue; }
      char t[96];
      if (e.kind == chat::VOICE) snprintf(t, sizeof(t), "\xE2\x99\xAA %s 0:%02d%s", os::L("voice", "голос"), (e.durMs + 500) / 1000,
                                         e.pktsDone < e.pkts ? os::L(" (incomplete)", " (неповне)") : "");
      else {
        int n = strlen(e.text); if (n > (int)sizeof(t) - 1) { n = sizeof(t) - 1; while (n > 0 && ((uint8_t)e.text[n] & 0xC0) == 0x80) n--; }
        memcpy(t, e.text, n); t[n] = 0;
      }
      os::shade::show(e.from, e.peer, t, e.kind == chat::VOICE);
      oledui::message(e.from, e.peer, t);
      buzzer::rx();
      s_needDraw = true;
    }
    // SOS heard: a sticky shade + the siren (again every 20 s, 3 more times, until ACK / ✕)
    static uint32_t s_alarmT = 0, s_alarmFrom = 0; static int s_alarmLeft = 0;
    uint32_t from;
    while (sos::takeAlarm(from)) {
      if (standby::s_on) standby::leave();
      os::shade::showSos(from);
      buzzer::alarm();
      s_alarmFrom = from; s_alarmT = millis(); s_alarmLeft = 3;
      s_needDraw = true;
    }
    if (s_alarmLeft && millis() - s_alarmT > 20000) {
      sos::In ie;
      if (os::shade::isSos() && os::shade::s_peer == s_alarmFrom && sos::inFind(s_alarmFrom, ie) && !ie.acked && !ie.cancelled && !ie.dismissed) {
        if (standby::s_on) standby::leave(); else standby::poke();
        buzzer::alarm(); s_alarmT = millis(); s_alarmLeft--; s_needDraw = true;
      }
      else s_alarmLeft = 0;
    }
    int ewBand; static int s_ewPend = -1;
    while (ew::takeAlert(ewBand)) {                         // EW: a band just became JAMMING
      if (standby::s_on) standby::leave();
      if (os::shade::isSos()) s_ewPend = ewBand;            // an SOS is on the shade: show it after
      else { os::shade::showEw(ewBand); s_ewPend = -1; }
      buzzer::error(); buzzer::error();
      s_needDraw = true;
    }
    if (s_ewPend >= 0 && !os::shade::s_on) {
      if (ew::state(s_ewPend) == ew::JAM) { os::shade::showEw(s_ewPend); s_needDraw = true; }
      s_ewPend = -1;
    }
    while (sos::takeCancel(from)) {
      if (os::shade::isSos() && os::shade::s_peer == from) os::shade::close();
      if (from == s_alarmFrom) s_alarmLeft = 0;
      buzzer::rx();
      s_needDraw = true;
    }
    // an SOS shade replaced by another one (or closed by MAP elsewhere): the one not handled comes back
    static uint32_t s_pendT = 0;
    if ((!os::shade::s_on || os::shade::isEw()) && millis() - s_pendT > 1000) {
      s_pendT = millis();
      sos::In ie;
      for (int k = 0; k < sos::inCount(); k++)
        if (sos::inGet(k, ie) && !ie.cancelled && !ie.acked && !ie.dismissed && millis() - ie.lastMs < 1800000UL) { os::shade::showSos(ie.from); s_needDraw = true; break; }
    }
    static uint32_t s_chSeen = 0;
    if (chat::changed() != s_chSeen) {
      s_chSeen = chat::changed();
      if (g_screen == SCR_CHATS || g_screen == SCR_THREAD || g_screen == SCR_MAIN || g_screen == SCR_MENU) s_needDraw = true;
    }
  }

  // the shade slides / its timer bar runs: redraw (on the map only while it slides)
  static bool s_shadeWas = false;
  if (os::shade::s_on || s_shadeWas) {
    static uint32_t tSh = 0;
    bool anim = os::shade::animating();
    uint32_t every = g_screen == SCR_MAP ? 60 : (anim ? 30 : 120);
    bool still = (os::shade::isSos() || os::shade::isEw()) && !anim;      // a standing SOS / EW shade: nothing moves
    if (!still && (g_screen != SCR_MAP || anim || !os::shade::s_on) && millis() - tSh > every) { tSh = millis(); s_needDraw = true; }
    s_shadeWas = os::shade::s_on;
  }

  os::scanui::tick();                                       // the LoRa scanner: on until turned off by hand (also under the map)

  if (fwupd::active() || os::upd::progressOn()) {           // writing a firmware: the screen shows the progress
    uint8_t k = keyboard::read(); mcpx::takeSteps(); mcpx::takePress(); bool lg = mcpx::takeLong();
    if ((lg || k == keyboard::K_ESC) && fwnet::state() == fwnet::DOWNLOADING) {   // hold / Esc: stop the internet download
      standby::poke(); buzzer::back(); fwnet::cancel(); drawFrame();
    }
    if (lg || k) standby::poke();
    if (s_needDraw) { s_needDraw = false; drawFrame(); }    // an SOS / EW shade over the progress
    delay(2); return;
  }

  if (g_screen == SCR_MAP) {               // the map owns touch + keys
    standby::poke();
    if (mapInput() || s_needDraw) { s_needDraw = false; drawFrame(); }
    delay(2);
    return;
  }

  // SOS screen: the countdown of an armed press (start / cancel)
  if (g_screen == SCR_SOS && !standby::s_on && os::sosui::tick()) s_needDraw = true;

  // ---- encoder (KY-040 on the MCP23017): turn = step, press = OK, hold = BACK ----
  int  encStep  = readEncoder();
  bool encPress = readButton();
  bool encLong  = readLongPress();
  if (encStep || encPress || encLong) {
    standby::poke();
    if (standby::s_on) { standby::leave(); return; }      // the knob only wakes the screen
    if (encLong) buzzer::back();
    else if (encStep || encPress) buzzer::click();
  }

  // ---- CardKB input ----
  int  kbStep  = 0;         // arrows act like encoder rotation
  bool kbPress = false;     // Enter acts like the encoder button
  bool kbBack  = false;     // Esc goes back
  uint8_t key = keyboard::read();
  if (key) {
    standby::poke();
    if (standby::s_on) { standby::leave(); return; }       // a key only wakes the screen
    if ((os::upd::s_open || os::otpui::on()) && !os::shade::isSos() && !os::shade::isEw()) {   // the update / code window takes the keys (an SOS shade comes first)
      if (key == keyboard::K_UP || key == keyboard::K_LEFT) kbStep = -1;
      else if (key == keyboard::K_DOWN || key == keyboard::K_RIGHT) kbStep = 1;
      else if (key == keyboard::K_ENTER || key == keyboard::K_SPACE || key == '.') kbPress = true;
      else if (key == keyboard::K_ESC || key == keyboard::K_BKSP) kbBack = true;
      goto keysDone;
    }
    if (g_screen == SCR_WIFI_PASS) {
      handlePassKey(key);              // typing takes over this screen
      return;                          // frame already redrawn
    }
    if (g_screen == SCR_NAME && key != keyboard::K_ESC) {
      if (key == keyboard::K_ENTER) { buzzer::click(); handlePress(); return; }
      if (key == '.') {                                   // the keypad's Enter: short = '.', long = save
        if (os::kbl::dot(os::nameedit::s_draft, sizeof(os::nameedit::s_draft)) == 2) { buzzer::click(); handlePress(); return; }
        buzzer::click(); drawFrame(); return;
      }
      if (os::nameedit::onKey(key)) { buzzer::click(); drawFrame(); }
      return;
    }
    if (g_screen == SCR_SEC && os::secui::typing() && key != keyboard::K_ESC) { os::secui::key(key); drawFrame(); return; }
    if (g_screen == SCR_GRP && os::grpui::typing() && key != keyboard::K_ESC && key != keyboard::K_UP && key != keyboard::K_DOWN &&
        key != keyboard::K_LEFT && key != keyboard::K_RIGHT) { os::grpui::key(key); drawFrame(); return; }
    if (g_screen == SCR_DEVUNLOCK && key != keyboard::K_ESC) { if (key == keyboard::K_ENTER) { handlePress(); return; } drawFrame(); return; }
    if (g_screen == SCR_MAPXY && key != keyboard::K_ESC) {
      char* d = os::mapxy::s_draft; int l = strlen(d);
      if (key == keyboard::K_ENTER) { mapXyOk(); return; }
      if (key == keyboard::K_BKSP || key == keyboard::K_DEL) { while (l > 0) { l--; if (((uint8_t)d[l] & 0xC0) != 0x80) break; } d[l] = 0; }
      else if (keyboard::isPrintable(key) && l < (int)sizeof(os::mapxy::s_draft) - 1) { d[l] = (char)key; d[l + 1] = 0; os::mapxy::s_err = nullptr; }
      drawFrame(); return;
    }
    if (g_screen == SCR_NET && os::net::onKey(key)) { buzzer::click(); drawFrame(); return; }
    if (g_screen == SCR_THREAD && key != keyboard::K_ESC && key != keyboard::K_UP && key != keyboard::K_DOWN &&
        key != keyboard::K_LEFT && key != keyboard::K_RIGHT) {
      if (os::thread::onKey(key)) { buzzer::click(); threadAfter(); }
      return;
    }
    switch (key) {
      case keyboard::K_UP:
      case keyboard::K_LEFT:   kbStep  = -1;   buzzer::click();   break;
      case keyboard::K_DOWN:
      case keyboard::K_RIGHT:  kbStep  = +1;   buzzer::click();   break;
      case keyboard::K_ENTER:
      case keyboard::K_SPACE:  kbPress = true; buzzer::click();   break;
      case keyboard::K_ESC:
      case keyboard::K_BKSP:   kbBack  = true; buzzer::back();    break;
      default: break;
    }
  }
keysDone:

  // ---- touch: tap = select + Enter, swipe up/down = scroll,
  //      swipe right or tap on the status bar = back ----
  bool touchSwipe = false;
  if (false) {
  } else if (g_screen != SCR_WIFI_PASS) {
    touch::Gesture tg = touch::poll();
    if (tg.type != touch::NONE) standby::poke();
    if (standby::s_on) {                                    // any touch only wakes the screen
      if (tg.type != touch::NONE) { standby::leave(); return; }
    } else if (tg.type == touch::TAP && os::shade::hit(tg.x, tg.y)) {   // the drop-down shade
      int h = os::shade::hit(tg.x, tg.y);
      if (os::shade::s_sos) {
        if (h >= 1 && h <= 3 && sosShadeTap(h)) return;
        dirty = true; tg.type = touch::NONE;
      } else if (h == 1 || h == 2) {
        buzzer::click(); os::shade::s_on = false;
        openThread(os::shade::s_peer, h == 2);
        return;
      } else if (h == 3) { buzzer::back(); os::shade::close(); }
      tg.type = touch::NONE;
    } else if (osTouch(tg)) {
      dirty = true; tg.type = touch::NONE;
    } else if (isOsScreen()) {
      tg.type = touch::NONE;
    } else if (tg.type == touch::TAP && tg.y >= disp::H - FOOTER_H && tg.x < 110) {   // "◀ BACK" in the footer
      buzzer::back(); handleBack(); return;
    }
    if (g_screen == SCR_THREAD && !standby::s_on && os::thread::poll()) dirty = true;
    const bool kinScr = kin::screen();
    if (tg.type == touch::DRAG && kinScr) {
      int dy = tg.dy;
      if (!kin::axis) {                                 // first move: decide the direction,
        kin::axis = (abs(tg.dy) >= abs(tg.dx)) ? 'v' : 'h';
        kin::total = 0; kin::ns = 0;
        int sl = tcfg::TAP_SLOP;                        // ...and do not jump by the tap tolerance
        dy = dy > 0 ? (dy > sl ? dy - sl : 0) : (dy < -sl ? dy + sl : 0);
      }
      if (kin::axis == 'v') {
        kin::fling = false;
        kin::total -= dy;
        kin::scrollBy((float)-dy);
        kin::sample();
        g_followSel = false;
        dirty = true;
      }
    } else if (tg.type == touch::TAP) {
      bool dragged = kin::axis != 0;                    // finger scrolled and came back: not a tap
      kin::axis = 0;
      if (dragged) { kin::ns = 0; }
      else if (kin::fling) { kin::fling = false; }      // a tap on a gliding list only stops it
      else if (tg.y < STATUS_H) { kbBack = true; buzzer::back(); }
      else {
        int r = touchRow(tg.y);
        if (r >= 0)       { g_sel = r; kbPress = true; buzzer::click(); }
        else if (r == -2) { kbPress = true; buzzer::click(); }
      }
    } else if (tg.type == touch::SWIPE_V) {
      if (kinScr) { if (kin::axis == 'v') kin::startFling(); }
      else { kbStep += tg.steps; touchSwipe = true; buzzer::click(); }
      kin::axis = 0;
    } else if (tg.type == touch::SWIPE_RIGHT) {
      if (!kinScr || kin::axis != 'v') { kbBack = true; buzzer::back(); }
      else kin::startFling();
      kin::axis = 0;
    } else if (tg.type == touch::SWIPE_LEFT) {
      if (kinScr && kin::axis == 'v') kin::startFling();
      kin::axis = 0;
    }
    if (kin::fling) {                                   // glide
      uint32_t now = millis();
      float dt = (float)(now - kin::last);
      kin::last = now;
      bool end = kin::scrollBy(kin::v * dt);
      kin::v *= expf(-dt / 325.0f);
      if (end || fabsf(kin::v) < 0.02f || !kinScr) kin::fling = false;
      dirty = true;
    }
  }

  // the login code window: any press / hold / Esc hides it (an SOS shade comes first)
  if (!standby::s_on && os::otpui::on() && !os::shade::isSos() && !os::shade::isEw() && (encStep || kbStep || encPress || kbPress || encLong || kbBack)) {
    if (encPress || kbPress || encLong || kbBack) { os::otpui::hide(); drawFrame(); }   // a turn does nothing under it
    return;
  }
  // the update window takes the knob while it is open
  if (!standby::s_on && os::upd::s_open && !os::shade::isSos() && !os::shade::isEw() && (encStep || kbStep || encPress || kbPress || encLong || kbBack)) {
    if (os::upd::input(encStep + kbStep, encPress || kbPress, encLong || kbBack)) drawFrame();
    return;
  }

  // the drop-down shade (message / SOS / EW) takes the knob while it is down
  if (!standby::s_on && os::shade::takesInput() && !(g_screen == SCR_THREAD && os::thread::s_ptt) &&   // recording: the knob stays with it
      (encStep || kbStep || encPress || kbPress || encLong || kbBack)) {
    int d = encStep + kbStep;
    if (d) { os::shade::focusStep(d); dirty = true; }
    int h = (encPress || kbPress) ? os::shade::s_focus + 1 : ((encLong || kbBack) ? 3 : 0);
    if (h) {
      if (os::shade::s_sos) { if (sosShadeTap(h)) return; }
      else if (h == 1 || h == 2) { buzzer::click(); os::shade::s_on = false; openThread(os::shade::s_peer, h == 2); return; }
      else { buzzer::back(); os::shade::close(); }
      dirty = true;
    }
    encStep = kbStep = 0; encPress = kbPress = encLong = kbBack = false;
  }

  int step = encStep + kbStep;
  if (step) {
    if (g_screen == SCR_LORA && g_loraEdit >= 0) {
      if (g_loraEdit == 2) {                       // frequency (25 kHz steps, E22 hardware range)
        e_freq += step * 0.025f;
        if (e_freq < 850.0f) e_freq = 850.0f;
        if (e_freq > 930.0f) e_freq = 930.0f;
      } else if (g_loraEdit == 3) {                // spreading factor 7..12
        e_sf += step;
        if (e_sf < 7)  e_sf = 7;
        if (e_sf > 12) e_sf = 12;
      } else if (g_loraEdit == 4) {                // bandwidth 125/250/500
        const float opts[3] = {125, 250, 500};
        int idx = 1;
        for (int k = 0; k < 3; k++) if ((int)e_bw == (int)opts[k]) idx = k;
        idx += step; if (idx < 0) idx = 0; if (idx > 2) idx = 2;
        e_bw = opts[idx];
      } else if (g_loraEdit == 5) {                // TX power -9..22 dBm
        e_txp += step;
        if (e_txp < -9) e_txp = -9;
        if (e_txp > 22) e_txp = 22;
        { int cap = mesh::txChipMax(mesh::freqMHz(), mesh::bwKHz()); if (cap != -128 && e_txp > cap) e_txp = cap; }   // the legal cap
      }
    } else if (g_screen == SCR_MAIN) {
      g_screen = SCR_MENU; os::menu::clampOff();
    } else if (g_screen == SCR_MENU) {
      os::menu::mSel = (((os::menu::mSel + step) % os::menu::N) + os::menu::N) % os::menu::N; os::menu::clampOff();
    } else if (g_screen == SCR_CHATS) {
      os::chats::nav.sel += step; os::chats::nav.fixOff();
    } else if (g_screen == SCR_PICK) {
      os::pick::nav.sel += step; os::pick::nav.fixOff();
    } else if (g_screen == SCR_NODES) {
      if (os::nodesui::s_topo) os::nodesui::topoStep(step);
      else { os::nodesui::nav.sel += step; os::nodesui::nav.fixOff(); }
    } else if (g_screen == SCR_NODE) {
      os::node::step(step);
    } else if (g_screen == SCR_WEB) {
      os::webui::step(step);
    } else if (g_screen == SCR_NET) {
      os::net::step(step);
    } else if (g_screen == SCR_BT) {
      os::btui::step(step);
    } else if (g_screen == SCR_GRP) {
      os::grpui::step(step);
    } else if (g_screen == SCR_SEC) {
      os::secui::step(step);
    } else if (g_screen == SCR_SOS) {
      os::sosui::step(step);
    } else if (g_screen == SCR_MAPSEND) {
      os::mapsend::nav.sel += step; os::mapsend::nav.fixOff();
    } else if (g_screen == SCR_DEV) {
      os::dv::tools::sel = (((os::dv::tools::sel + step) % os::dv::tools::N) + os::dv::tools::N) % os::dv::tools::N;
    } else if (g_screen == SCR_SNIF) {
      os::dv::snif::step(step);
    } else if (g_screen == SCR_DWIFI) {
      os::dv::wifi::step(step);
    } else if (g_screen == SCR_DBLE) {
      os::dv::ble::step(step);
    } else if (g_screen == SCR_LINK) {
      os::dv::link::step(step);
    } else if (g_screen == SCR_SURVEY) {
      os::dv::survey::step(step);
    } else if (g_screen == SCR_NAME || g_screen == SCR_MAPXY || g_screen == SCR_DEVUNLOCK) {
    } else if (g_screen == SCR_THREAD) {
      os::thread::step(step);
    } else if (g_screen == SCR_SETTINGS) {
      g_sel += step; os::settings::clampOff();
    } else if (g_screen == SCR_SCREEN) {
      os::screenset::step(step);
    } else if (g_screen == SCR_AUDIO) {
      os::soundset::step(step);
    } else if (g_screen == SCR_EW) {
      os::ewui::step(step);
    } else if (g_screen == SCR_COMPASS || g_screen == SCR_LOCATION) {
      os::nav::step(step > 0 ? 1 : -1);
    } else if (g_screen == SCR_RADAR) {
      os::nav::radarStep(step > 0 ? 1 : -1);
    } else if (g_screen == SCR_SCAN) {
      os::scanui::step(step);
    } else if (g_screen == SCR_RADIO) {
      os::lora::step(step);
    } else if (g_screen == SCR_MESSAGES) {
      os::feed::step(step);
    } else if (g_screen == SCR_VOICE) {
      os::vtest::step(step);
    } else if (g_screen == SCR_DEVINFO) {
      os::devinfo::s_sel = ((os::devinfo::s_sel + step) % os::devinfo::ROWS + os::devinfo::ROWS) % os::devinfo::ROWS;
    } else if (g_screen == SCR_ABOUT) {
      // nothing to step through
    } else if (g_screen == SCR_TIME) {
      gps::zoneStep(step);
    } else if (g_screen == SCR_WIFI_PASS) {
      int t = passTotal();
      g_ringTarget += step;
      g_charSel = (((int)lroundf(g_ringTarget)) % t + t) % t;
    } else if (g_screen == SCR_COMPONENTS || g_screen == SCR_FIRMWARE) {
      // one page, nothing to scroll
    } else {
      int n = menuLen();
      g_followSel = true; kin::fling = false;
      if (touchSwipe) {
        // swipe: move through the list and stop at its ends (no wrap-around,
        // otherwise a long swipe jumps past the bottom back to the top)
        g_sel += step;
        if (g_sel < 0) g_sel = 0;
        if (g_sel > n - 1) g_sel = n - 1;
      } else {
        g_sel = (((g_sel + step) % n) + n) % n;   // keys/encoder keep wrapping
      }
    }
    dirty = true;
  }

  if (encPress || kbPress) { handlePress(); }
  if (kbBack || encLong) { handleBack(); }

  // smooth ring spin on the password page
  if (g_screen == SCR_WIFI_PASS) {
    float dp = g_ringTarget - g_ringPos;
    if (fabsf(dp) > 0.01f) {
      g_ringPos += dp * 0.3f;
      if (fabsf(g_ringTarget - g_ringPos) < 0.02f) g_ringPos = g_ringTarget;
      dirty = true;
    }
  }

  if (s_needDraw) { s_needDraw = false; dirty = true; }

  // periodic redraw for the blinking envelope + live location
  static uint32_t tBlink = 0;
  if (millis() - tBlink > 200) {
    tBlink = millis();
    if (mesh::unread() > 0 || g_screen == SCR_NODES || g_screen == SCR_LOCATION || g_screen == SCR_COMPASS ||
        g_screen == SCR_RADAR || g_screen == SCR_RADIO || g_screen == SCR_MESSAGES || g_screen == SCR_SCAN ||
        g_screen == SCR_WIFI || g_screen == SCR_WIFI_PASS) dirty = true;      // (the password cursor blinks)
  }
  // clock tick (updates HH:MM in the status bar everywhere)
  static uint32_t tSec = 0;
  if (millis() - tSec > 1000) { tSec = millis(); dirty = true; }

  // screen timeout: the backlight dims (the screen stays as it is); a touch or key brings it back
  uint32_t idle = os::settings::screenMs();
  if (!standby::s_on && idle && standby::allowed() && millis() - standby::s_lastInput > idle) { standby::enter(); return; }
  if (standby::s_on) {
    static uint32_t tSb = 0;
    dirty = s_needDraw || millis() - tSb > 1000;
    if (dirty) tSb = millis();
  } else if (g_screen == SCR_MENU && !os::shade::s_on) {
    static uint32_t tAnim = 0;                              // the radar sweep
    if (!dirty && millis() - tAnim > 40) { tAnim = millis(); os::menu::animate(); }
  } else if (g_screen == SCR_COMPASS || g_screen == SCR_RADAR) {
    if (!dirty && os::nav::headMoved()) dirty = true;      // the rose follows the needle (up to 25 frames a second)
  } else if (g_screen == SCR_NODES && os::nodesui::s_topo) {
    static uint32_t tTo = 0;
    if (millis() - tTo > 45) { tTo = millis(); dirty = true; }
  } else if (g_screen == SCR_BT) {
    if (os::btui::needsRedraw()) dirty = true;
  } else if (g_screen == SCR_NET) {
    if (os::net::needsRedraw()) dirty = true;               // a message / a pairing step / the countdown, the cursor
  } else if (g_screen == SCR_WEB) {
    static uint32_t tWb = 0, seenCl = 0;
    if (millis() - tWb > 1000 || captlog::seq() != seenCl) { tWb = millis(); seenCl = captlog::seq(); dirty = true; }
  } else if (g_screen == SCR_EW) {
    static uint32_t tEw = 0, seen = 0;
    uint32_t sq = os::ewui::s_tab == 1 ? ew::wfSeq(os::ewui::s_band) : 0;
    if ((sq != seen && millis() - tEw > 100) || millis() - tEw > 1000) { seen = sq; tEw = millis(); dirty = true; }
  } else if (g_screen == SCR_SNIF) {
    static uint32_t tSn = 0;
    if (os::dv::snif::changed() || millis() - tSn > 1000) { tSn = millis(); dirty = true; }
  } else if (g_screen == SCR_LINK || g_screen == SCR_DWIFI || g_screen == SCR_DBLE || g_screen == SCR_SURVEY) {
    static uint32_t tDv = 0, lastN = 0; static int lastSt = 99;
    int st = g_screen == SCR_DWIFI ? dev::wifiScanState() : g_screen == SCR_DBLE ? dev::bleScanState()
           : g_screen == SCR_LINK ? (dev::linkRunning() ? 1 : 0) : 0;   // SURVEY: redraw on new points / once a second
    uint32_t n = g_screen == SCR_SURVEY ? dev::svCount() : g_screen == SCR_LINK ? dev::linkSent() * 1000 + dev::linkGot() : g_screen == SCR_DBLE ? dev::bleCount() : 0;
    bool live = st == 1 || st == 3 || (g_screen != SCR_DWIFI && st == 2) || (g_screen == SCR_DBLE && os::dv::ble::s_radar);
    uint32_t every = live ? (g_screen == SCR_DBLE && os::dv::ble::s_radar ? 60 : 150) : 1000;
    if (st != lastSt || n != lastN || millis() - tDv > every) { lastSt = st; lastN = n; tDv = millis(); dirty = true; }
  } else if (g_screen == SCR_SETTINGS && os::settings::s_verTaps > 0 && millis() - os::settings::s_verT < 3500) {
    static uint32_t tVt = 0;
    if (millis() - tVt > 500) { tVt = millis(); dirty = true; }
  } else if (g_screen == SCR_GRP) {                               // joining: the state changes by itself
    static uint32_t tGr = 0;
    if (millis() - tGr > (os::grpui::live() ? 300 : 1000)) { tGr = millis(); dirty = true; }
  } else if (g_screen == SCR_NODE || g_screen == SCR_NAME || g_screen == SCR_MAPXY || g_screen == SCR_DEVUNLOCK || g_screen == SCR_SEC) {
    static uint32_t tNd = 0;
    if (millis() - tNd > (os::kb::flashing() ? 40 : 500)) { tNd = millis(); dirty = true; }
  } else if (g_screen == SCR_THREAD) {
    static uint32_t tTh = 0;
    static uint8_t lastSt = 0;
    uint8_t st = (uint8_t)voice::state();
    if (st != lastSt) { lastSt = st; dirty = true; }
    bool live = os::thread::busy() || os::kb::flashing() || voice::playingId();
    if (live) standby::poke();
    if (millis() - tTh > (live ? 50 : 500)) { tTh = millis(); dirty = true; }   // cursor blink, levels
  }

  if (dirty) drawFrame();
  delay(2);
}
