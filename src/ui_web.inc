// ============================================================
//  ui_web.inc  -  SETTINGS > WEB PANEL on the device (SICH OS look)
//
//  Turn the browser panel on / off, see how to reach it (hotspot name + password,
//  address, QR codes), the login password made by the device, the panel package
//  on the card. Logic: web_api.inc (webctl), websrv.cpp, webpkg.cpp.
// ============================================================

namespace os {
namespace webui {

int      s_qrKind = 0;                  // 0 = join the hotspot, 1 = open the page
uint32_t s_arm = 0; int s_armWhat = 0;  // a "new password" button tapped once (second tap within 3 s does it)
QRCode   s_qr; uint8_t s_qrBuf[160]; char s_qrText[96] = ""; bool s_qrOk = false;

const char* url(char* b, int n) {
  if (wifinet::apActive()) snprintf(b, n, "http://%s", wifinet::apIp());
  else if (wifinet::isConnected()) snprintf(b, n, "http://%s", wifinet::ip());
  else snprintf(b, n, "-");
  return b;
}
void makeQr() {
  char t[96], u[48];
  if (s_qrKind == 0 && wifinet::apActive()) snprintf(t, sizeof(t), "WIFI:S:%s;T:WPA;P:%s;;", wifinet::apSsid(), wifinet::apPass());
  else snprintf(t, sizeof(t), "%s/", url(u, sizeof(u)));
  if (s_qrOk && !strcmp(t, s_qrText)) return;
  snprintf(s_qrText, sizeof(s_qrText), "%s", t);
  s_qrOk = qrcode_initText(&s_qr, s_qrBuf, 4, ECC_LOW, t) == 0;
}
void drawQr(int x, int y, int ms, int q = -1) {
  int sz = s_qr.size, w = sz * ms;
  if (q < 0) q = ms * 2;
  canvas.fillRect(x - q, y - q, w + 2 * q, w + 2 * q, AC);         // light quiet zone, dark modules: every camera reads it
  for (int yy = 0; yy < sz; yy++)
    for (int xx = 0; xx < sz; xx++)
      if (qrcode_getModule(&s_qr, xx, yy)) canvas.fillRect(x + xx * ms, y + yy * ms, ms, ms, BG);
}

// ---------------------------------------------------------------- S3: 320 x 240, knob + keys
//  left: the switch, how to reach the panel, three buttons      right: the QR code
//  focus (knob): 0 TURN ON/OFF  1 HOTSPOT  2 NEW LOGIN  3 NEW WI-FI  4 QR (other code)
int s_focus = 0;
constexpr int NF = 5;

void line(int y, const char* k, const char* v, uint16_t c = FG) {
  txt(k, 6, y, fS, DIM);
  char b[64]; snprintf(b, sizeof(b), "%s", v); fit(b, 132, fS);
  txt(b, 64, y, fS, c);
}
void sbtn(int x, int y, int w, const char* l, bool focus, bool lit) {       // small button (fS label)
  cc(x, y, w, 22, 4, focus ? FG30 : (lit ? FG20 : FG12), focus ? AC : mix(DIM, AC, 0.4f), focus ? 2 : 1);
  char b[24]; snprintf(b, sizeof(b), "%s", l); fit(b, w - 6, fS);
  txt(b, x + w / 2, y + 15, fS, focus ? AC : FG, 0);
}

void compose() {
  canvas.fillScreen(BG);
  hdr();
  int st = webctl::s_state;
  bool on = st == webctl::ON;
  char r[32]; snprintf(r, sizeof(r), "%s", webctl::stateText());
  sub(L("WEB PANEL", "ВЕБПАНЕЛЬ"), r);

  // the switch + what it does now
  {
    bool f = s_focus == 0, lit = on || st == webctl::STARTING;
    cc(4, 48, 194, 26, 5, f ? FG30 : (lit ? FG20 : FG12), f ? AC : mix(DIM, AC, 0.4f), f ? 2 : 1);
    txt(lit ? L("TURN OFF", "ВИМКНУТИ") : L("TURN ON", "УВІМКНУТИ"), 101, 66, fM, f ? AC : FG, 0);
  }
  char s[64];
  bool step = false;
  if (st == webctl::FAILED) snprintf(s, sizeof(s), "%s", webctl::s_why[0] ? webctl::s_why : webctl::stateText());   // why it failed
  else if (on) {
    snprintf(s, sizeof(s), "%d %s \xC2\xB7 %d %s", wifinet::apClients(), L("joined", "підключено"), websrv::clients(), L("open", "відкрито"));
    // a phone joining the hotspot: its last step (DNS name, probe page, ...) for 15 s, live (captlog.h)
    int n = wifinet::apActive() ? captlog::count() : 0; captlog::Entry e;
    if (n && captlog::get(n - 1, e) && millis() - e.ms < 15000) { captlog::shortLine(e, s, sizeof(s)); step = true; }
  }
  else if (st == webctl::OFF) snprintf(s, sizeof(s), "%s", L("phone / PC browser control", "керування з браузера"));
  else snprintf(s, sizeof(s), "%s", webctl::stateText());
  fit(s, 192, fS);
  txt(s, 6, 88, fS, st == webctl::FAILED ? AC : step ? FG : DIM);

  // how to reach it
  char v[64];
  int y = 104;
  if (webctl::s_hot) {
    line(y, "WI-FI", wifinet::apSsid(), AC); y += 13;
    line(y, L("PASS", "ПАРОЛЬ"), wifinet::apPass()); y += 13;
  } else { line(y, "WI-FI", L("hotspot off", "точка вимкнена"), DIM); y += 13; }
  if (on && wifinet::apActive()) { snprintf(v, sizeof(v), "http://%s", wifinet::apIp()); line(y, L("OPEN", "АДРЕСА"), v, AC); y += 13; }
  if (on && wifinet::isConnected()) { snprintf(v, sizeof(v), "http://%s", wifinet::ip()); line(y, L("HOME", "ДОМ. МЕР."), v, AC); y += 13; }
  { char c[8]; uint32_t cl = 0;                                   // the live login code (also after its window was hidden)
    if (on && websrv::otpPeek(c, cl)) { snprintf(v, sizeof(v), "%.3s %.3s \xC2\xB7 %u:%02u", c, c + 3, (unsigned)(cl / 60000), (unsigned)(cl / 1000 % 60)); line(y, L("CODE", "КОД"), v, AC); }
    else line(y, L("LOGIN", "ВХІД"), on ? L("code appears here", "код з'явиться тут") : L("code on this screen", "код на цьому екрані"), on ? DIM : AC); }
  y += 13;
  uint32_t left;
  if (webctl::s_msg[0] && millis() - webctl::s_msgT < 8000) {
    char m[96]; snprintf(m, sizeof(m), "%s", webctl::s_msg); fit(m, 192, fS); txt(m, 6, y, fS, AC);
  } else if (websrv::lockedOut(left)) {
    snprintf(v, sizeof(v), "%s %u:%02u \xC2\xB7 %d %s", L("locked", "блок"), (unsigned)(left / 60000), (unsigned)(left / 1000 % 60), websrv::failedLogins(), L("wrong", "невірних"));
    line(y, "", v, AC);
  } else if (webpkg::installed()) {
    bool sd = webpkg::source() == 1 || (webpkg::source() == 0 && webpkg::onSd());
    snprintf(v, sizeof(v), "v%u.%02u \xC2\xB7 %s", (unsigned)(webpkg::version() / 100), (unsigned)(webpkg::version() % 100),
             sd ? L("encrypted on SD", "зашифр. на SD") : L("device memory", "пам'ять пристрою"));
    line(y, L("PANEL", "ПАНЕЛЬ"), v);
  } else line(y, L("PANEL", "ПАНЕЛЬ"), L("not installed", "не встановлена"), AC);

  // buttons
  bool armL = s_arm && millis() - s_arm < 3000 && s_armWhat == 1, armW = s_arm && millis() - s_arm < 3000 && s_armWhat == 2;
  sbtn(4, 192, 62, webctl::s_hot ? L("HOTSPOT \xE2\x9C\x93", "ТОЧКА \xE2\x9C\x93") : L("HOTSPOT \xE2\x9C\x95", "ТОЧКА \xE2\x9C\x95"), s_focus == 1, webctl::s_hot);
  sbtn(70, 192, 62, armL ? L("AGAIN=OUT", "ЩЕ РАЗ") : L("LOG OUT", "ВИХІД"), s_focus == 2, armL);
  sbtn(136, 192, 62, armW ? L("AGAIN=NEW", "ЩЕ РАЗ") : L("NEW WI-FI", "НОВ.WI-FI"), s_focus == 3, armW);

  // QR
  bool fq = s_focus == 4;
  cc(204, 48, 112, 168, 6, BG, fq ? AC : DIM, fq ? 2 : 1);
  if (on && (wifinet::apActive() || wifinet::isConnected())) {
    if (!wifinet::apActive()) s_qrKind = 1;
    makeQr();
    if (s_qrOk) drawQr(260 - s_qr.size * 3 / 2, 62, 3, 3);      // a 3 px light margin: stays inside the frame
    txt(s_qrKind == 0 ? L("1. join Wi-Fi", "1. до Wi-Fi") : L("2. open the panel", "2. відкрити"), 260, 184, fS, AC, 0);
    if (wifinet::apActive()) txt(L("\xE2\x8F\x8E other code", "\xE2\x8F\x8E інший код"), 260, 200, fS, fq ? AC : DIM, 0);
  } else {
    txt(L("QR codes", "QR-коди"), 260, 124, fS, DIM, 0);
    txt(L("when it runs", "коли працює"), 260, 140, fS, DIM, 0);
  }
  char u[48];
  foot(on ? L("\xE2\x96\xB2\xE2\x96\xBC SELECT  \xE2\x8F\x8E OK", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E OK") : L("works with no internet", "працює без інтернету"), url(u, sizeof(u)));
}

void open() { s_focus = 0; s_arm = 0; }
void step(int d) { s_focus = ((s_focus + d) % NF + NF) % NF; }

// the knob / Enter on the focused element
void press() {
  int st = webctl::s_state;
  switch (s_focus) {
    case 0: {
      if (st == webctl::STOPPING || st == webctl::STARTING) { buzzer::error(); return; }   // wait until it is up / down
      bool on = st == webctl::ON || st == webctl::STARTING;
      webctl::setOn(!on); return;
    }
    case 1:
      if (webctl::s_hot && !wifinet::isConnected() && st == webctl::ON) { buzzer::error(); webctl::note(L("connect to Wi-Fi first", "спершу підключіть Wi-Fi мережу")); return; }
      webctl::setHot(!webctl::s_hot); return;
    case 2: case 3: {
      int what = s_focus - 1;
      if (s_arm && millis() - s_arm < 3000 && s_armWhat == what) {
        s_arm = 0;
        if (what == 1) { websrv::newPassword(); webctl::note(L("everyone logged out", "усіх вийдено з панелі")); }
        else {
          wifinet::apNewPassword(); s_qrOk = false;
          if (webctl::s_state == webctl::ON && webctl::s_hot) webctl::restart();
          webctl::note(L("new Wi-Fi password \xC2\xB7 join again", "новий пароль Wi-Fi"));
        }
        buzzer::confirm();
      } else { s_arm = millis(); s_armWhat = what; }
      return;
    }
    default:
      if (st == webctl::ON && wifinet::apActive()) s_qrKind ^= 1; else buzzer::error();
      return;
  }
}

// 0 nothing, 1 redraw
int tap(int x, int y) {
  int st = webctl::s_state;
  if (y >= 64 && y < 96 && x >= 10 && x < 130) {
    bool on = st == webctl::ON || st == webctl::STARTING;
    if (st == webctl::STOPPING) return 0;
    buzzer::click(); webctl::setOn(!on); return 1;
  }
  if (y >= 254 && y < 286) {
    if (x >= 10 && x < 104) {
      if (webctl::s_hot && !wifinet::isConnected() && st == webctl::ON) { buzzer::error(); webctl::note(L("connect to a Wi-Fi network first", "спершу підключіть Wi-Fi мережу")); return 1; }
      buzzer::click(); webctl::setHot(!webctl::s_hot); return 1;
    }
    int what = x >= 110 && x < 208 ? 1 : x >= 214 && x < 312 ? 2 : 0;
    if (!what) return 0;
    if (s_arm && millis() - s_arm < 3000 && s_armWhat == what) {
      s_arm = 0;
      if (what == 1) { websrv::newPassword(); webctl::note(L("new login password \xC2\xB7 everyone logged out", "новий пароль входу \xC2\xB7 усіх вийдено")); }
      else {
        wifinet::apNewPassword(); s_qrOk = false;
        if (webctl::s_state == webctl::ON && webctl::s_hot) webctl::restart();   // comes back up with it
        webctl::note(L("new Wi-Fi password \xC2\xB7 join again", "новий пароль Wi-Fi \xC2\xB7 підключіться знову"));
      }
      buzzer::confirm();
    } else { s_arm = millis(); s_armWhat = what; buzzer::click(); }
    return 1;
  }
  if (x >= 322 && y >= 64 && y < 284 && st == webctl::ON && wifinet::apActive()) { buzzer::click(); s_qrKind ^= 1; return 1; }
  return 0;
}

bool onTouch(touch::Gesture& g) {
  if (g.type != touch::TAP) return false;
  return tap(g.x, g.y) != 0;
}

}  // namespace webui

// ---------------------------------------------------------------- the one-time login code window
// A phone joined the hotspot / opened the login page: the 6-digit code it types instead of the password.
namespace otpui {
char     s_c[8] = "";
uint32_t s_left = 0;
// screens where a press / typed key must not go to the window (SOS countdown, recording, typing, unlocking):
// the code waits there and the window comes up when the user leaves them
bool deferred() {
  return g_screen == SCR_SOS || g_screen == SCR_THREAD || g_screen == SCR_WIFI_PASS || g_screen == SCR_NAME ||
         g_screen == SCR_DEVUNLOCK || g_screen == SCR_SEC || g_screen == SCR_LOCK || g_screen == SCR_MAPXY || g_screen == SCR_SD_CONFIRM || g_loraEdit >= 0 ||
         (g_screen == SCR_NET && os::net::s_mode != os::net::LIST);
}
// a phone pairing over Bluetooth shows its code here too: it cannot wait (the phone gives up after ~30 s)
uint32_t s_btHid = 0;                                           // the pairing code the user hid
bool btOn() { return g_screen != SCR_SOS && phonelink::state() == phonelink::PAIRING && s_btHid != phonelink::seq(); }
bool on() { return btOn() || (!deferred() && websrv::otpCode(s_c, s_left)); }
void drawBt() {
  for (int y = 0; y < H; y += 2) canvas.drawFastHLine(0, y, W, BG);
  cc(16, 34, W - 32, 172, 8, PN, AC, 2);
  hazard(36, 4);
  txt(L("BLUETOOTH PAIRING", "ПАРУВАННЯ BLUETOOTH"), W / 2, 64, fM, AC, 0);
  txt(L("type this code on the phone", "введіть цей код на телефоні"), W / 2, 82, fS, FG, 0);
  char c[8]; snprintf(c, sizeof(c), "%06u", (unsigned)phonelink::passkey());
  char a[4] = {c[0], c[1], c[2], 0}, b[4] = {c[3], c[4], c[5], 0};
  canvas.setFont(&fontClock); canvas.setTextDatum(textdatum_t::baseline_center); canvas.setTextColor(AC);
  canvas.drawString(a, W / 2 - 64, 146); canvas.drawString(b, W / 2 + 64, 146);
  txt(L("not you? hide it, turn Bluetooth off", "не ви? сховайте й вимкніть Bluetooth"), W / 2, 172, fS, FG, 0);
  txt(L("SICH Mesh app \xC2\xB7 SETTINGS > LINK > BLUETOOTH", "застосунок \xC2\xB7 НАЛАШТ. > ЗВ'ЯЗОК > BLUETOOTH"), W / 2, 192, fS, DIM, 0);
}
void draw() {
  if (!on() || shade::isSos() || shade::isEw()) return;          // an SOS / EW alert comes first
  if (btOn()) { drawBt(); return; }
  for (int y = 0; y < H; y += 2) canvas.drawFastHLine(0, y, W, BG);
  cc(16, 34, W - 32, 172, 8, PN, AC, 2);
  hazard(36, 4);
  txt(L("WEB PANEL LOGIN", "ВХІД У ВЕБПАНЕЛЬ"), W / 2, 64, fM, AC, 0);
  txt(L("type this code in the browser", "введіть цей код у браузері"), W / 2, 82, fS, FG, 0);
  char a[4] = {s_c[0], s_c[1], s_c[2], 0}, b[4] = {s_c[3], s_c[4], s_c[5], 0};
  canvas.setFont(&fontClock); canvas.setTextDatum(textdatum_t::baseline_center); canvas.setTextColor(AC);
  canvas.drawString(a, W / 2 - 64, 146); canvas.drawString(b, W / 2 + 64, 146);
  char t[48]; snprintf(t, sizeof(t), "%s %u:%02u \xC2\xB7 %s", L("valid", "діє"), (unsigned)(s_left / 60000), (unsigned)(s_left / 1000 % 60), L("works once", "один раз"));
  txt(t, W / 2, 172, fS, FG, 0);
  txt(L("press = hide", "натиск = сховати"), W / 2, 192, fS, DIM, 0);
}
void hide() { if (btOn()) s_btHid = phonelink::seq(); else websrv::otpHide(); }
}  // namespace otpui
}  // namespace os

namespace os { namespace settings {
void webValue(char* v) {
  int st = webctl::s_state;
  if (st == webctl::ON) {
    if (wifinet::apActive()) snprintf(v, 96, "%s \xC2\xB7 %s \xC2\xB7 http://%s", L("on", "увімк"), wifinet::apSsid(), wifinet::apIp());
    else snprintf(v, 96, "%s \xC2\xB7 http://%s", L("on", "увімк"), wifinet::ip());
  } else if (st == webctl::FAILED) snprintf(v, 96, "%s \xC2\xB7 %s", L("failed", "помилка"), webctl::s_why);
  else snprintf(v, 96, "%s \xC2\xB7 %s", webctl::stateText(), L("control from a phone or PC browser", "керування з браузера телефона чи ПК"));
}
} }
