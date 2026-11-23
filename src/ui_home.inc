// ============================================================
//  ui_home.inc  -  small shared pieces under the SICH OS shell (ui_os.inc), included by main.cpp
//    ui::      colour helpers (rgb565, mix)
//    qs::      screen brightness (saved in NVS)
//    standby:: after a while without input the backlight dims; any input brings it back
//  The old P4 home screen, full-screen radar and pull-down quick settings that lived here were
//  replaced by the SICH OS screens (os::home, os::nav radar, SETTINGS > SCREEN) and are gone.
// ============================================================
void handlePress();
void handleBack();
void openMessages();
int  g_homeRet = -1;         // a settings page opened from a home tile -> back returns home

namespace ui {
constexpr uint16_t rgb(uint8_t r, uint8_t g, uint8_t b) {
  return (uint16_t)(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}
inline uint16_t mix(uint16_t a, uint16_t b, float t) {           // a -> b
  if (t < 0) t = 0; if (t > 1) t = 1;
  int ar = a >> 11, ag = (a >> 5) & 63, ab = a & 31, br = b >> 11, bg = (b >> 5) & 63, bb = b & 31;
  return (uint16_t)(((int)(ar + (br - ar) * t) << 11) | ((int)(ag + (bg - ag) * t) << 5) | (int)(ab + (bb - ab) * t));
}
}  // namespace ui

// ============================================================ screen brightness
namespace qs {
int s_bright = 100;                 // %

int blDuty() { int d = s_bright * 255 / 100; return d < 10 ? 10 : d; }
void apply() { splash::backlight(blDuty()); }
void load() {
  Preferences p; p.begin("sich", true);
  s_bright = p.getUChar("bl", 100);
  p.end();
  if (s_bright < 5 || s_bright > 100) s_bright = 100;
}
void save() {
  Preferences p; p.begin("sich", false);
  p.putUChar("bl", (uint8_t)s_bright);
  p.end();
  buzzer::saveVolume();
}
}  // namespace qs

// ============================================================ standby
namespace standby {
bool     s_on = false;
uint32_t s_lastInput = 0;
constexpr int BL_DIM = 40;                    // standby backlight (or the user's, if lower)

bool allowed() {             // screens where the device may dim
  return g_screen != SCR_MAP && g_screen != SCR_COMPASS && g_screen != SCR_RADAR &&   // live screens: no dim, no 1-fps redraw
         g_screen != SCR_WIFI_PASS &&
         g_screen != SCR_VOICE && g_screen != SCR_SD_CONFIRM && voice::state() == voice::IDLE;
}
void poke() { s_lastInput = millis(); }
void enter() { s_on = true; splash::backlight(qs::blDuty() < BL_DIM ? qs::blDuty() : BL_DIM); drawFrame(); }
void leave() { s_on = false; poke(); qs::apply(); drawFrame(); }
}  // namespace standby
