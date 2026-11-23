// ============================================================
//  ui_upd.inc  -  online update on the screen (SICH-S3, 320 x 240)
//    - the window "UPDATE AVAILABLE": what is new + UPDATE / LATER
//    - the window "UPDATE FAILED": the reason + RETRY / CLOSE
//    - the full-screen progress while a firmware is written (from the
//      internet or from the browser) and the countdown to the restart
//  Included into main.cpp after ui_os.inc (uses its palette and helpers).
// ============================================================
namespace os {
namespace upd {

bool        s_open = false;        // a window is on the screen and takes the knob / keys
int         s_focus = 0;           // 0 = UPDATE / RETRY, 1 = LATER / CLOSE
const char* s_msg = nullptr;       // why UPDATE could not start (shown in the window)
uint32_t    s_msgT = 0;

bool failed() { return fwnet::state() == fwnet::FAILED; }
void open() { s_open = true; s_focus = 0; s_msg = nullptr; }
void close() { s_open = false; s_msg = nullptr; }

// the window, drawn over the composed frame (from present())
void draw() {
  if (!s_open) return;
  if (!failed() && fwnet::state() != fwnet::AVAILABLE) { s_open = false; return; }   // gone meanwhile (a new check)
  if (shade::isSos() || shade::isEw()) return;                   // an SOS / EW alert wins: hidden (not closed), back after it
  for (int y = 0; y < H; y += 2) canvas.drawFastHLine(0, y, W, BG);                    // dim what is behind
  const int X = 10, Y = 26, WW = W - 20, HH = 188;
  cc(X, Y, WW, HH, 8, PN, AC, 2);
  hazard(Y + 2, 4);
  char b[96];
  if (failed()) {
    txt(L("UPDATE FAILED", "ОНОВЛЕННЯ НЕ ВДАЛОСЯ"), W / 2, Y + 30, fM, AC, 0);
    snprintf(b, sizeof(b), "%s", fwnet::error()); fit(b, WW - 24, fS);
    txt(b, W / 2, Y + 56, fS, FG, 0);
    txt(L("The device still runs", "Пристрій і далі працює"), W / 2, Y + 84, fS, DIM, 0);
    snprintf(b, sizeof(b), "%s %s.", L("on", "на"), FW_VERSION);
    txt(b, W / 2, Y + 98, fS, DIM, 0);
  } else {
    txt(L("UPDATE AVAILABLE", "ДОСТУПНЕ ОНОВЛЕННЯ"), W / 2, Y + 30, fM, AC, 0);
    snprintf(b, sizeof(b), "%s  \xE2\x80\xBA  %s", FW_VERSION, fwnet::newVersion());
    txt(b, W / 2, Y + 50, fS, FG, 0);
    canvas.drawFastHLine(X + 12, Y + 58, WW - 24, DIM35);
    int n = fwnet::noteCount();
    if (!n) txt(L("Fixes and improvements.", "Виправлення та покращення."), X + 14, Y + 76, fS, FG);
    for (int i = 0; i < n; i++) {
      snprintf(b, sizeof(b), "\xE2\x80\xBA %s", fwnet::note(i, g_ua)); fit(b, WW - 28, fS);
      txt(b, X + 14, Y + 76 + i * 15, fS, FG);
    }
  }
  if (s_msg && millis() - s_msgT < 4000) txt(s_msg, W / 2, Y + 142, fS, AC, 0);
  else if (failed()) txt(L("check Wi-Fi and try again", "перевірте Wi-Fi і спробуйте ще"), W / 2, Y + 142, fS, DIM, 0);
  else txt(L("takes about a minute \xC2\xB7 do not switch off", "близько хвилини \xC2\xB7 не вимикайте"), W / 2, Y + 142, fS, DIM, 0);
  const char* a = failed() ? L("RETRY", "ЩЕ РАЗ") : L("UPDATE", "ОНОВИТИ");
  const char* c = failed() ? L("CLOSE", "ЗАКРИТИ") : L("LATER", "ПІЗНІШЕ");
  const int BY = Y + HH - 38, BW = 132;
  for (int i = 0; i < 2; i++) {
    int x = i == 0 ? X + 12 : X + WW - 12 - BW; bool f = i == s_focus;
    cc(x, BY, BW, 28, 5, f ? FG30 : FG12, f ? AC : mix(DIM, AC, 0.4f), f ? 2 : 1);
    txt(i == 0 ? a : c, x + BW / 2, BY + 19, fM, f ? AC : FG, 0);
  }
}

// knob / keys while the window is open: step moves the focus, press acts, back = LATER / CLOSE
// returns true when the frame needs a redraw
bool input(int step, bool press, bool back) {
  if (!s_open) return false;
  if (shade::isSos() || shade::isEw()) return false;             // the alert has the keys
  if (step) { s_focus = ((s_focus + step) % 2 + 2) % 2; return true; }
  if (back || (press && s_focus == 1)) {
    if (failed()) fwnet::dismiss(); else fwnet::later();
    close(); return true;
  }
  if (press) {
    int r = fwnet::install();
    if (r) { buzzer::error(); s_msg = fwnet::why(r, g_ua); s_msgT = millis(); return true; }
    close(); return true;
  }
  return false;
}

// full screen while a firmware is written: from the internet (fwnet) or from the browser (fwupd)
bool progressOn() { fwnet::State s = fwnet::state(); return s == fwnet::DOWNLOADING || (s == fwnet::DONE && !fwnet::waitingSos()) || fwupd::active(); }
void progress() {
  canvas.fillScreen(BG);
  hazard(0, 6);
  cc(16, 40, W - 32, 160, 10, PN, AC, 2);
  txt(L("FIRMWARE UPDATE", "ОНОВЛЕННЯ ПРОШИВКИ"), W / 2, 72, fM, AC, 0);
  bool net = fwnet::state() == fwnet::DOWNLOADING || fwnet::state() == fwnet::DONE;
  const char* to = net ? fwnet::newVersion() : fwupd::upVersion();
  char b[64]; snprintf(b, sizeof(b), "%s  \xE2\x80\xBA  %s", FW_VERSION, to[0] ? to : "\xE2\x80\xA6");
  txt(b, W / 2, 94, fS, FG, 0);
  int p = net ? fwnet::percent() : fwupd::percent();
  if (p < 0) p = 0; if (p > 100) p = 100;
  canvas.drawRect(36, 110, W - 72, 16, AC);
  canvas.fillRect(39, 113, (W - 78) * p / 100, 10, FG);
  snprintf(b, sizeof(b), "%d%%", p);
  txt(b, W / 2, 146, fM, AC, 0);
  uint32_t left = fwnet::restartInMs();
  if (fwnet::state() == fwnet::DONE) {
    snprintf(b, sizeof(b), "%s %u\xE2\x80\xA6", L("done \xC2\xB7 restarting in", "готово \xC2\xB7 перезапуск через"), (unsigned)(left / 1000 + 1));
    txt(b, W / 2, 172, fS, AC, 0);
  } else {
    txt(net && !fwupd::active() ? L("connecting\xE2\x80\xA6", "з'єднання\xE2\x80\xA6") : L("do not switch the device off", "не вимикайте пристрій"),
        W / 2, 172, fS, DIM, 0);
    if (fwnet::state() == fwnet::DOWNLOADING) txt(L("hold = cancel", "утримати = скасувати"), W / 2, 188, fS, DIM, 0);
  }
  hazard(H - 6, 6);
}

// SETTINGS > UPDATES: the row text
void value(char* v) {
  using fwnet::State;
  switch (fwnet::state()) {
    case fwnet::CHECKING:    snprintf(v, 96, "%s", L("checking\xE2\x80\xA6", "перевірка\xE2\x80\xA6")); break;
    case fwnet::UPTODATE:    snprintf(v, 96, "%s \xC2\xB7 %s", FW_VERSION, L("up to date", "найновіша")); break;
    case fwnet::AVAILABLE:   snprintf(v, 96, "%s %s \xC2\xB7 %s", fwnet::newVersion(), L("available", "доступна"), L("press to install", "натисніть, щоб встановити")); break;
    case fwnet::NOFEED:      if (fwnet::error()[0]) snprintf(v, 96, "%s %s", L("server:", "сервер:"), fwnet::error());   // the reason, to tell what is wrong
                             else snprintf(v, 96, "%s \xC2\xB7 %s", FW_VERSION, L("update server did not answer", "сервер оновлень не відповів"));
                             break;
    case fwnet::DOWNLOADING: snprintf(v, 96, "%s %d%%", L("downloading", "завантаження"), fwnet::percent()); break;
    case fwnet::DONE:        snprintf(v, 96, "%s", fwnet::waitingSos() ? L("installed \xC2\xB7 restart after the SOS", "встановлено \xC2\xB7 перезапуск після SOS")
                                                                         : L("restarting\xE2\x80\xA6", "перезапуск\xE2\x80\xA6")); break;
    case fwnet::FAILED:      snprintf(v, 96, "%s: %s", L("failed", "помилка"), fwnet::error()); break;
    default:
      if (wifinet::isConnected()) snprintf(v, 96, "%s \xC2\xB7 %s", FW_VERSION, L("press to check", "натисніть, щоб перевірити"));
      else snprintf(v, 96, "%s \xC2\xB7 %s", FW_VERSION, L("checked over Wi-Fi", "перевіряється через Wi-Fi"));
      break;
  }
}

// SETTINGS > UPDATES pressed: show the window, or ask the server now
void press() {
  if (fwnet::state() == fwnet::AVAILABLE || failed()) { buzzer::click(); open(); return; }
  if (!wifinet::isConnected()) { buzzer::error(); return; }
  if (!fwnet::checkNow()) buzzer::error();      // a newer one found: the main loop opens the window
}

}  // namespace upd
}  // namespace os
