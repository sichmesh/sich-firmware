// ============================================================
//  ui_set.inc  -  SICH-S3: the settings pages in the SICH OS look
//
//  RADIO, RADIO PROFILE, GPS, TIME, WI-FI, WI-FI NETWORKS, STORAGE.
//  They replace the older card pages (still in main.cpp for the P4 build)
//  and keep their row numbers, so handlePress() in main.cpp stays as is;
//  only the "BACK" rows are gone: holding the knob goes back everywhere.
//  Included by main.cpp after ui_os.inc.
// ============================================================
namespace os {
namespace setp {

constexpr int Y0 = 47, STEP = 34, VIS = 5, RH = 31;
enum Kind : uint8_t { K_VAL, K_TOG, K_GO, K_OFF };

// first visible row so that `sel` is on the screen
int offFor(int sel, int n, int& off) {
  if (sel < off) off = sel;
  if (sel > off + VIS - 1) off = sel - VIS + 1;
  if (off > n - VIS) off = n - VIS;
  if (off < 0) off = 0;
  return off;
}
// one row: name (+ a small line under it), value / switch / arrow on the right
void row(int y, const char* name, const char* sub, const char* val, Kind k, bool on, bool sel, bool edit) {
  uint16_t fill = edit ? FG30 : (sel ? FG12 : BG);
  cc(4, y, 300, RH, 5, fill, sel ? AC : DIM, edit ? 2 : 1);
  bool dim = k == K_OFF;
  if (sub && *sub) {
    txt(name, 12, y + 14, fM, dim ? DIM : (sel ? AC : FG));
    char s2[96]; snprintf(s2, sizeof(s2), "%s", sub); fit(s2, k == K_GO ? 270 : 200, fS);
    txt(s2, 12, y + 27, fS, DIM);
  } else txt(name, 12, y + 21, fM, dim ? DIM : (sel ? AC : FG));
  switch (k) {
    case K_TOG: {
      int x = 248;
      cc(x, y + 7, 48, 17, 3, on ? FG20 : BG, on ? AC : DIM);
      txt(on ? L("ON", "УВІМК") : L("OFF", "ВИМК"), x + 24, y + 20, fS, on ? AC : DIM, 0);
    } break;
    case K_GO:
      if (val && *val) txt(val, 284, y + 21, fS, sel ? AC : FG, 1);
      txt("\xE2\x80\xBA", 296, y + 21, fM, sel ? AC : DIM, 1);
      break;
    case K_VAL:
      if (edit) { txt("\xE2\x97\x80", 196, y + 21, fM, AC); txt(val, 250, y + 21, fM, AC, 0); txt("\xE2\x96\xB6", 298, y + 21, fM, AC, 1); }
      else txt(val, 296, y + 21, fM, sel ? AC : FG, 1);
      break;
    case K_OFF:
      txt(val && *val ? val : "--", 296, y + 21, fS, DIM, 1);
      break;
  }
}
void scrollbar(int n, int off) {
  if (n <= VIS) return;
  int Hs = VIS * STEP - 3, th = Hs * VIS / n, ty = Y0 + (Hs - th) * off / (n - VIS);
  canvas.fillRect(309, Y0, 4, Hs, DIM35);
  canvas.fillRect(309, ty, 4, th, FG);
}
void frame(const char* title, const char* right = "") { canvas.fillScreen(BG); hdr(); sub(title, right); }

// ---------------------------------------------------------------- RADIO
uint32_t s_freeArm = 0;                          // FREE region asked once: a second press within 4 s takes it
// rows: 0 radio on/off, 1 region (legal bands + power cap), 2 frequency, 3 SF, 4 bandwidth, 5 power, 6 relay, 7 433 receiver
void radio(int sel, int edit, float eF, int eSf, float eBw, int eTx) {
  frame(L("RADIO", "РАДІО"), mesh::paused() ? "EW" : (mesh::radioOk() ? L("receiving", "приймає") : (mesh::isEnabled() ? L("FAIL", "ПОМИЛКА") : L("off", "вимк"))));
  static int off = 0; offFor(sel, 8, off);
  for (int j = 0; j < VIS; j++) {
    int i = off + j, y = Y0 + j * STEP; bool s = i == sel, e = edit == i;
    char v[32] = "";
    switch (i) {
      case 0: {                                    // the state line: on / off, or why it failed, or a power-dip restart
        const char* d = mesh::isEnabled() ? L("mesh on the air", "меш в ефірі") : L("off: no messages", "вимкнено: повідомлень немає");
        if (mesh::isEnabled() && !mesh::radioOk() && !mesh::paused() && mesh::failReason()[0]) d = mesh::failReason();
        else if (esp_reset_reason() == ESP_RST_BROWNOUT) d = L("restarted: power dip (brownout)", "перезапуск: просіло живлення");
        row(y, L("RADIO", "РАДІО"), d, "", K_TOG, mesh::isEnabled(), s, false); } break;
      case 1: {
                const int rg = mesh::region();
                const char* d = s_freeArm && millis() - s_freeArm < 4000 ? L("\xE2\x8F\x8E again: I take the responsibility", "\xE2\x8F\x8E ще раз: відповідаю сам")
                    : rg == mesh::REG_868M ? "868.0-868.6 MHz \xC2\xB7 25 mW" : rg == mesh::REG_EU ? "865-868.6 \xC2\xB7 869.4-869.65 MHz"
                    : rg == mesh::REG_UK ? "868.0-868.6 \xC2\xB7 869.4-869.65 MHz" : L("850-930 MHz \xC2\xB7 own responsibility", "850-930 MHz \xC2\xB7 власна відповідальність");
                row(y, L("REGION", "РЕГІОН"), d,
                    rg == mesh::REG_868M ? "UA/EU/UK" : rg == mesh::REG_EU ? "EU" : rg == mesh::REG_UK ? "UK" : L("FREE", "ВІЛЬНИЙ"), K_GO, false, s, false); } break;
      case 2: snprintf(v, sizeof(v), "%.3f", e ? eF : mesh::freqMHz()); row(y, L("FREQUENCY, MHz", "ЧАСТОТА, МГц"), "", v, K_VAL, false, s, e); break;
      case 3: snprintf(v, sizeof(v), "%d", e ? eSf : mesh::sf()); row(y, L("SPREADING (SF)", "РОЗШИРЕННЯ (SF)"), "", v, K_VAL, false, s, e); break;
      case 4: snprintf(v, sizeof(v), "%.0f", e ? eBw : mesh::bwKHz()); row(y, L("BANDWIDTH, kHz", "СМУГА, кГц"), "", v, K_VAL, false, s, e); break;
      case 5: { snprintf(v, sizeof(v), "%d dBm", (e ? eTx : mesh::txPower()) + mesh::PA_GAIN_DB);
              char lim[40]; snprintf(lim, sizeof(lim), "%s %d dBm", L("max here", "макс. тут"), mesh::txOutMax());
              row(y, L("POWER", "ПОТУЖНІСТЬ"), lim, v, K_VAL, false, s, e); } break;
      case 6: row(y, L("RELAY", "РЕТРАНСЛЯЦІЯ"), L("pass on others' messages", "передавати чужі повідомлення"), "", K_TOG, mesh::relayOn(), s, false); break;
      case 7: if (mesh::has433()) row(y, L("433 RECEIVER", "ПРИЙМАЧ 433"), L("EW scanner \xC2\xB7 listens only", "сканер РЕБ \xC2\xB7 лише слухає"), "", K_TOG, ew::scan433On(), s, false);
              else row(y, L("433 RECEIVER", "ПРИЙМАЧ 433"), !radio_cfg::USE_433 ? L("off \xC2\xB7 no antenna yet", "вимкнено \xC2\xB7 ще немає антени")
                                                                                : L("no 433 module found", "модуль 433 не знайдено"), "", K_OFF, false, s, false); break;
    }
  }
  scrollbar(8, off);
  foot(edit >= 0 ? L("\xE2\x96\xB2\xE2\x96\xBC CHANGE  \xE2\x8F\x8E SAVE", "\xE2\x96\xB2\xE2\x96\xBC ЗМІНИТИ  \xE2\x8F\x8E ЗБЕРЕГТИ")
                 : L("\xE2\x96\xB2\xE2\x96\xBC SELECT  \xE2\x8F\x8E CHANGE", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E ЗМІНИТИ"));
}

// ---------------------------------------------------------------- GPS
void gpsPage(int sel) {
  frame("GPS");
  const char* st = !gps::isEnabled() ? L("off", "вимкнено") : (gps::hasFix() ? L("position fixed", "позиція є") : L("searching for satellites", "шукає супутники"));
  row(Y0, "GPS", st, "", K_TOG, gps::isEnabled(), sel == 0, false);
  char b[64];
  if (!gps::isEnabled()) { txt(L("turn GPS on to see the satellites", "увімкніть GPS, щоб бачити супутники"), 160, 130, fS, DIM, 0); foot(L("\xE2\x8F\x8E ON / OFF", "\xE2\x8F\x8E УВІМК / ВИМК")); return; }
  nmeasky::Sky k; gps::sky(k);
  int used = 0, heard = 0; for (int i = 0; i < k.n; i++) { used += k.s[i].used; heard += k.s[i].snr >= 0; }
  // the summary: used in the fix / heard / in view, fix type, HDOP
  snprintf(b, sizeof(b), "%s %d \xC2\xB7 %s %d \xC2\xB7 %s %d", L("fix", "у фіксі"), used, L("heard", "чути"), heard, L("in view", "видно"), k.n);
  txt(b, 12, 92, fS, FG);
  if (k.fix >= 2) { if (k.hdop > 0) snprintf(b, sizeof(b), "%s HDOP %.1f", k.fix == 3 ? "3D" : "2D", k.hdop); else snprintf(b, sizeof(b), "%s", k.fix == 3 ? "3D" : "2D"); }
  else snprintf(b, sizeof(b), "%s", L("no fix", "без фіксу"));
  txt(b, 308, 92, fS, k.fix >= 2 ? AC : DIM, 1);
  if (gps::hasFix()) snprintf(b, sizeof(b), "%.5f\xC2\xB0  %.5f\xC2\xB0  %.0f %s", gps::lat(), gps::lon(), gps::altM(), L("m", "м"));
  else snprintf(b, sizeof(b), "%s", L("no position: 4 satellites in the fix are needed", "позиції немає: треба 4 супутники у фіксі"));
  fit(b, 296, fS); txt(b, 12, 108, fS, gps::hasFix() ? FG : DIM);
  // the module setup and the saved orbits (a fix in seconds after a restart), damaged lines if any
  { gps::Diag d; gps::diag(d); char a[128] = "";
    if (d.restoring) snprintf(a, sizeof(a), "%s", L("giving the saved orbits back...", "повертаю збережені орбіти..."));
    else if (d.restored > 0 && !gps::hasFix()) snprintf(a, sizeof(a), "%s %d", L("saved orbits given back:", "орбіти повернуто:"), d.restored);
    else if (d.saved && d.savedMinAgo >= 0 && d.savedMinAgo < 120) snprintf(a, sizeof(a), "%s %ld %s", L("orbits saved", "орбіти збережено"), d.savedMinAgo, L("min ago", "хв тому"));
    else if (d.saved && d.savedMinAgo >= 120) snprintf(a, sizeof(a), "%s %ld %s", L("orbits saved", "орбіти збережено"), d.savedMinAgo / 60, L("h ago", "год тому"));
    else if (d.saved) snprintf(a, sizeof(a), "%s", L("orbits saved", "орбіти збережено"));
    else if (d.setupDone && !d.configured) snprintf(a, sizeof(a), "%s", L("the module did not take the setup", "модуль не прийняв налаштування"));
    else snprintf(a, sizeof(a), "%s", L("orbits not saved yet (after a fix)", "орбіти ще не збережено (після фіксу)"));
    if (d.lineErrors) { char e[48]; snprintf(e, sizeof(e), " \xC2\xB7 %s %lu", L("line errors", "збоїв лінії"), (unsigned long)d.lineErrors); strncat(a, e, sizeof(a) - strlen(a) - 1); }
    fit(a, 296, fS); txt(a, 12, 121, fS, DIM); }
  // the satellites: one bar each, its signal (dB-Hz, 0..50); bright = used in the fix
  const int BASE = 186, HMAX = 50, X0 = 10, WMAX = 300;
  canvas.drawFastHLine(X0, BASE + 1, WMAX, DIM35);
  if (!k.n) { txt(L("no satellites in view yet", "супутників ще не видно"), 160, 150, fS, DIM, 0); txt(L("go outside, under the open sky", "вийдіть надвір, під відкрите небо"), 160, 166, fS, DIM, 0); }
  int n = k.n > 20 ? 20 : k.n, cw = n > 10 ? WMAX / n : 30, bw = cw - 3 > 18 ? 18 : cw - 3;
  for (int i = 0; i < n; i++) {
    const nmeasky::Sat& s = k.s[i];
    int x = X0 + i * cw + (cw - bw) / 2, cx = x + bw / 2;
    if (s.snr >= 0) {
      int h = (s.snr > 50 ? 50 : s.snr) * HMAX / 50; if (h < 2) h = 2;
      if (s.used) canvas.fillRect(x, BASE - h, bw, h, AC); else { canvas.fillRect(x, BASE - h, bw, h, FG12); canvas.drawRect(x, BASE - h, bw, h, FG); }
      snprintf(b, sizeof(b), "%d", s.snr); txt(b, cx, BASE - h - 3, fS, s.used ? AC : FG, 0);
    } else canvas.drawFastHLine(x, BASE, bw, DIM);
    char sy[2] = {s.sys, 0}; txt(sy, cx, BASE + 12, fS, s.used ? AC : DIM, 0);
    snprintf(b, sizeof(b), "%d", s.prn); txt(b, cx, BASE + 23, fS, s.used ? AC : DIM, 0);
  }
  if (k.n > 20) { snprintf(b, sizeof(b), "+%d", k.n - 20); txt(b, 308, 120, fS, DIM, 1); }
  foot(L("\xE2\x8F\x8E ON / OFF", "\xE2\x8F\x8E УВІМК / ВИМК"), L("G GPS R GLO E GAL C BDS", "G GPS R ГЛН E GAL C BDS"));
}

// ---------------------------------------------------------------- TIME
void timePage() {
  frame(L("TIME", "ЧАС"));
  char zn[24], v[16]; gps::zoneName(gps::zone(), g_ua, zn, sizeof(zn));
  snprintf(v, sizeof(v), "UTC%+d", gps::tzOffset());
  row(Y0, L("TIME ZONE", "ЧАСОВИЙ ПОЯС"), "", v, K_VAL, false, true, true);
  txt(zn, 160, 106, fM, AC, 0);                                   // the zone by name (the row holds its offset now)
  char hm[6]; gps::localHHMM(hm);
  txt(hm, 160, 134, fL, AC, 0);
  txt(gps::timeValid() ? L("time comes from GPS", "час береться з GPS") : L("no GPS time yet: the clock is not set", "часу з GPS ще немає: годинник не встановлено"), 160, 154, fS, DIM, 0);
  if (gps::zoneHasSummer(gps::zone()))
    txt(gps::summerAt(time(nullptr)) ? L("summer time now \xC2\xB7 changes by itself", "зараз літній час \xC2\xB7 перехід сам") : L("winter time now \xC2\xB7 changes by itself", "зараз зимовий час \xC2\xB7 перехід сам"), 160, 172, fS, FG, 0);
  else txt(L("a fixed offset: no summer time", "сталий зсув: без літнього часу"), 160, 172, fS, DIM, 0);
  foot(L("\xE2\x96\xB2\xE2\x96\xBC ZONE  \xE2\x8F\x8E DONE", "\xE2\x96\xB2\xE2\x96\xBC ПОЯС  \xE2\x8F\x8E ГОТОВО"));
}

// ---------------------------------------------------------------- WI-FI
// rows: 0 Wi-Fi on/off, 1 networks, 2 web panel (hotspot), 3 forget the saved network
void wifiPage(int sel) {
  frame("WI-FI", wifinet::isConnected() ? wifinet::ip() : "");
  char st[64];
  if (wifinet::isConnected()) snprintf(st, sizeof(st), "%s %s", L("connected to", "підключено до"), wifinet::savedSsid());
  else if (wifinet::isEnabled()) snprintf(st, sizeof(st), "%s", strlen(wifinet::savedSsid()) ? L("connecting\xE2\x80\xA6", "підключаюсь\xE2\x80\xA6") : L("on \xC2\xB7 no network saved", "увімк \xC2\xB7 мережу не збережено"));
  else snprintf(st, sizeof(st), "%s", L("off", "вимкнено"));
  row(Y0, "WI-FI", st, "", K_TOG, wifinet::isEnabled(), sel == 0, false);
  row(Y0 + STEP, L("NETWORKS", "МЕРЕЖІ"), L("search and connect", "пошук і підключення"), "", K_GO, false, sel == 1, false);
  row(Y0 + 2 * STEP, L("WEB PANEL", "ВЕБПАНЕЛЬ"), L("own hotspot for a phone", "власна точка для телефона"), "", K_GO, false, sel == 2, false);
  const char* sv = wifinet::savedSsid();
  row(Y0 + 3 * STEP, L("FORGET NETWORK", "ЗАБУТИ МЕРЕЖУ"), *sv ? sv : L("nothing saved", "нічого не збережено"), "", *sv ? K_GO : K_OFF, false, sel == 3, false);
  foot(L("\xE2\x96\xB2\xE2\x96\xBC SELECT  \xE2\x8F\x8E OPEN", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E ВІДКРИТИ"));
}

// ---------------------------------------------------------------- WI-FI NETWORKS
void wifiScan(int sel) {
  int n = wifinet::scanCount();
  char r[32]; snprintf(r, sizeof(r), "%d %s", n, L("found", "знайдено"));
  frame(L("WI-FI NETWORKS", "МЕРЕЖІ WI-FI"), r);
  if (!n) {
    cc(16, 84, 288, 70, 8, BG, DIM);
    txt(L("NO NETWORKS FOUND", "МЕРЕЖ НЕ ЗНАЙДЕНО"), 160, 114, fM, AC, 0);
    txt(L("press to go back and search again", "натисніть, щоб повернутись і шукати знову"), 160, 136, fS, DIM, 0);
    foot("");
    return;
  }
  static int off = 0; offFor(sel, n, off);
  for (int j = 0; j < VIS && off + j < n; j++) {
    int i = off + j, y = Y0 + j * STEP;
    char sb[48]; snprintf(sb, sizeof(sb), "%d dBm \xC2\xB7 %s", wifinet::scanRssi(i), wifinet::scanLocked(i) ? L("password", "з паролем") : L("open", "відкрита"));
    row(y, wifinet::scanSsid(i), sb, "", K_GO, false, i == sel, false);
    bars(244, y + 22, wifinet::scanRssi(i));
  }
  scrollbar(n, off);
  foot(L("\xE2\x96\xB2\xE2\x96\xBC SELECT  \xE2\x8F\x8E CONNECT", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E ПІДКЛЮЧИТИ"));
}

// ---------------------------------------------------------------- STORAGE
void bytesText(uint64_t b, char* o, int n) {
  if (b >= 1000000000ULL) snprintf(o, n, "%.1f GB", b / 1e9);
  else if (b >= 1000000ULL) snprintf(o, n, "%.1f MB", b / 1e6);
  else snprintf(o, n, "%llu KB", (unsigned long long)(b / 1000));
}
void storage(int sel, const char* msg, bool msgOk) {
  frame(L("STORAGE", "ПАМ'ЯТЬ"));
  bool on = sdcard::state() == sdcard::MOUNTED;
  bool in = on && sdcard::internal();
  const char* what = !on ? L("NOTHING MOUNTED", "НІЧОГО НЕ ПІДКЛЮЧЕНО") : (in ? L("INTERNAL MEMORY", "ВНУТРІШНЯ ПАМ'ЯТЬ") : L("SD CARD", "SD-КАРТА"));
  txt(what, 12, 64, fM, AC);
  if (on) {
    uint64_t t = sdcard::totalBytes(), u = sdcard::usedBytes();
    char a[24], b[24], l[64]; bytesText(u, a, sizeof(a)); bytesText(t, b, sizeof(b));
    snprintf(l, sizeof(l), "%s %s %s", a, L("of", "з"), b);
    txt(l, 304, 64, fS, FG, 1);
    int pct = t ? (int)(u * 100 / t) : 0;
    canvas.fillRect(12, 72, 292, 6, DIM35); canvas.fillRect(12, 72, 292 * pct / 100, 6, pct > 90 ? AC : FG);
    txt(in ? L("no microSD fitted: the files live in the flash", "microSD немає: файли лежать у флеш-пам'яті")
           : sdcard::typeName(), 12, 94, fS, DIM);
    txt(in ? L("a card wired to the SPI bus is used instead", "якщо підключити карту, прошивка візьме її") : L("chat history, tracks, maps, web panel", "історія чату, треки, карти, вебпанель"), 12, 108, fS, DIM);
  } else txt(L("the storage did not mount", "пам'ять не підключилась"), 12, 94, fS, DIM);
  if (msg && *msg) txt(msg, 12, 128, fS, msgOk ? AC : col::RED);
  row(Y0 + 3 * STEP + 4, L("FORMAT", "ФОРМАТУВАТИ"), L("erase everything on it", "стерти все на ній"), "", K_GO, false, sel == 0, false);
  foot(L("\xE2\x8F\x8E FORMAT", "\xE2\x8F\x8E ФОРМАТУВАТИ"));
}
void storageConfirm(int sel) {
  frame(L("STORAGE", "ПАМ'ЯТЬ"));
  txt(L("FORMAT: ARE YOU SURE?", "ФОРМАТУВАТИ: ТОЧНО?"), 12, 66, fM, AC);
  txt(L("Every file will be erased: chat history,", "Буде стерто всі файли: історію чату,"), 12, 86, fS, FG);
  txt(L("tracks, maps and the web panel copy.", "треки, карти і копію вебпанелі."), 12, 100, fS, FG);
  txt(L("This cannot be undone.", "Скасувати це неможливо."), 12, 114, fS, DIM);
  row(Y0 + 3 * STEP - 6, L("CANCEL", "СКАСУВАТИ"), "", "", K_VAL, false, sel == 0, false);
  row(Y0 + 4 * STEP - 6, L("YES, ERASE ALL", "ТАК, СТЕРТИ ВСЕ"), "", "!", K_VAL, false, sel == 1, false);
  foot(L("\xE2\x96\xB2\xE2\x96\xBC SELECT  \xE2\x8F\x8E OK", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E OK"));
}

void busy() {
  frame(L("STORAGE", "ПАМ'ЯТЬ"));
  txt(L("FORMATTING\xE2\x80\xA6", "ФОРМАТУВАННЯ\xE2\x80\xA6"), 160, 114, fM, AC, 0);
  txt(L("do not switch off", "не вимикайте живлення"), 160, 136, fS, DIM, 0);
  foot("", "", false);
}
}  // namespace setp
}  // namespace os
