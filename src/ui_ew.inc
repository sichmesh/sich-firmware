// ============================================================
//  ui_ew.inc  -  EW screen of SICH OS, SICH-S3 layout (320 x 240, knob + CardKB)
//
//  OVERVIEW: the overall state, a card per band (state, noise, 2-min graph with the
//  threshold, baseline / peak / busy), ALERTS on/off, REPORT.
//  WATERFALL: 433 (always swept by the 433 module) or 868 (lends the mesh radio for
//  at most 2 min, mesh paused, shown on screen). Spectrum (live + peak) and 128 rows.
//  LOG: what happened, newest first. The logic is in ew.cpp.
//  Included by main.cpp after ui_sos.inc (uses mapui's colour ramp).
// ============================================================

namespace os {
namespace ewui {
// SICH-S3 (320 x 240, knob + CardKB). Focus ring: the three tabs first, then the
// elements of the open tab. Turn = move the focus, press = open the tab / do it,
// hold = back. Overview: ALERTS, REPORT. Waterfall: 868, 433, START SWEEP.
int  s_tab = 0;                 // 0 overview, 1 waterfall, 2 log
int  s_band = ew::B868;         // waterfall band (433 is off on S3 until it has an antenna)
int  s_focus = 0;               // 0..2 tabs, 3.. the tab's elements
char s_msg[64] = ""; uint32_t s_msgT = 0;

bool on433() { return radio_cfg::USE_433 && mesh::has433(); }       // the 433 module is in use at all
bool need868() { return s_band == ew::B868 && !ew::wf868Active(); }  // the sweep is not running: START is offered
int  ringN() {
  if (s_tab == 0) return 5;                                          // tabs + ALERTS + REPORT
  if (s_tab == 1) return need868() ? 6 : 5;                          // tabs + 868 + 433 (+ START)
  return 3;                                                          // the log: tabs only
}
bool foc(int i) { return s_focus == i; }

void tabs() {
  const char* T[3] = {L("OVERVIEW", "ОГЛЯД"), L("WATERFALL", "ВОДОСПАД"), L("LOG", "ЖУРНАЛ")};
  const int X[3] = {118, 184, 254}, WD[3] = {62, 66, 58};
  for (int i = 0; i < 3; i++) {
    bool on = i == s_tab, f = foc(i);
    cc(X[i], SUB_Y + 2, WD[i], 16, 4, on ? FG20 : PN, f ? AC : (on ? mix(DIM, AC, 0.5f) : DIM), f ? 2 : 1);
    char t[32]; snprintf(t, sizeof(t), "%s", T[i]); fit(t, WD[i] - 4, fS);
    txt(t, X[i] + WD[i] / 2, SUB_Y + 14, fS, on || f ? AC : DIM, 0);
  }
}
uint16_t stCol(int st) { return st == ew::CLEAR ? FG : (st == ew::NODATA ? DIM : AC); }
void fbtn(int x, int y, int w, int h, const char* l, bool focus, bool lit) {
  cc(x, y, w, h, 5, focus ? FG30 : (lit ? FG20 : FG12), focus ? AC : mix(DIM, AC, 0.4f), focus ? 2 : 1);
  char b[32]; snprintf(b, sizeof(b), "%s", l); fit(b, w - 8, fM);
  txt(b, x + w / 2, y + h / 2 + 5, fM, focus ? AC : FG, 0);
}

// one band: x..x+154, y 70..176
void card(int band, int x) {
  const int w = 154, y = 70, h = 106;
  bool own = band == ew::B868;
  bool off = !own && !radio_cfg::USE_433;
  int st = ew::state(band); bool av = !off && ew::available(band);
  cc(x, y, w, h, 6, BG, st == ew::JAM && av ? AC : DIM, st == ew::JAM && av ? 2 : 1);
  txt(own ? "868 MHz" : "433 MHz", x + 8, y + 16, fM, AC);
  const char* sn = off ? L("OFF", "ВИМК") : av ? ewName(st) : (own ? L("LoRa OFF", "LoRa ВИМК") : L("NO MODULE", "НЕМАЄ"));
  if (st == ew::JAM && av) { canvas.fillRect(x + w - 64, y + 5, 58, 14, AC); txt(sn, x + w - 35, y + 16, fS, BG, 0); }
  else { canvas.drawRect(x + w - 64, y + 5, 58, 14, st == ew::CLEAR || !av ? DIM : AC); txt(sn, x + w - 35, y + 16, fS, av ? stCol(st) : DIM, 0); }
  if (off) {
    txt(L("off \xC2\xB7 no antenna yet", "вимк \xC2\xB7 ще немає антени"), x + w / 2, y + 56, fS, DIM, 0);
    txt(L("nothing is measured", "нічого не вимірюється"), x + w / 2, y + 72, fS, DIM, 0);
    return;
  }
  float nz, bs; bool hn = ew::noise(band, nz), hb = ew::baseline(band, bs);
  txt(L("NOISE", "ШУМ"), x + 8, y + 33, fS, DIM);
  char v[32]; if (hn) snprintf(v, sizeof(v), "%d dBm", (int)lroundf(nz)); else snprintf(v, sizeof(v), "--");
  txt(v, x + w - 8, y + 33, fM, st == ew::JAM ? AC : FG, 1);
  // 2-min graph, -125 .. -75 dBm, threshold = baseline + 15 dB
  const int X0 = x + 8, WW = w - 16, GY1 = y + 74, GH = 34;
  auto Y = [&](float d) { float t = (d + 125) / 50.0f; if (t < 0) t = 0; if (t > 1) t = 1; return (int)(GY1 - t * GH); };
  if (hb) { int ty = Y(bs + 15); for (int xx = X0; xx < X0 + WW; xx += 6) canvas.drawFastHLine(xx, ty, 3, mix(BG, AC, 0.5f)); }
  float hh[ew::HIST_N]; int n = ew::history(band, hh, ew::HIST_N);
  int px = -1, py = 0;
  for (int k = 0; k < n; k++) {
    int xx = X0 + (ew::HIST_N - n + k) * WW / (ew::HIST_N - 1), yy = Y(hh[k]);
    if (px >= 0) canvas.drawLine(px, py, xx, yy, st == ew::JAM ? AC : FG);
    px = xx; py = yy;
  }
  if (!n) txt(av ? L("measuring\xE2\x80\xA6", "вимірюю\xE2\x80\xA6") : L("no data", "немає даних"), x + w / 2, y + 60, fS, DIM, 0);
  char a[32], b[40];
  if (own) {
    if (hb) snprintf(a, sizeof(a), "%d dBm", (int)lroundf(bs)); else snprintf(a, sizeof(a), "%s", L("learning", "вчиться"));
    char f[16]; snprintf(f, sizeof(f), "%.3f", mesh::freqMHz()); int k = strlen(f); while (k > 0 && f[k - 1] == '0') f[--k] = 0;
    snprintf(b, sizeof(b), "%s \xC2\xB7 %s", f, mesh::paused() ? L("SWEEP", "СКАН") : "MESH");
    txt(L("BASE", "ФОН"), x + 8, y + 88, fS, DIM); txt(a, x + w - 8, y + 88, fS, FG, 1);
    txt("CH", x + 8, y + 100, fS, DIM); txt(b, x + w - 8, y + 100, fS, AC, 1);
  } else {
    float pf; float pk = ew::peak433(pf);
    if (av && pk > -127) snprintf(a, sizeof(a), "%d @ %.2f", (int)lroundf(pk), pf); else snprintf(a, sizeof(a), "--");
    snprintf(b, sizeof(b), "%d%%", ew::busy433());
    txt(L("PEAK", "ПІК"), x + 8, y + 88, fS, DIM); txt(a, x + w - 8, y + 88, fS, FG, 1);
    txt(L("BUSY", "ЗАЙНЯТО"), x + 8, y + 100, fS, DIM); txt(b, x + w - 8, y + 100, fS, ew::busy433() > 20 ? AC : FG, 1);
  }
}

void composeOverview() {
  int es = ew::overall(); bool J = es == ew::JAM;
  cc(4, 46, 312, 21, 5, J ? AC : BG, es == ew::CLEAR ? DIM : AC, 2);
  txt(ewName(es), 12, 62, fM, J ? BG : AC);
  char r[48];
  if (mesh::paused()) snprintf(r, sizeof(r), "%s", L("868 SWEEP \xC2\xB7 mesh paused", "СКАН 868 \xC2\xB7 меш на паузі"));
  else if (mesh::radioOk()) snprintf(r, sizeof(r), "MESH \xC2\xB7 %.3f MHz", mesh::freqMHz());
  else snprintf(r, sizeof(r), "%s", L("LoRa is off", "LoRa вимкнено"));
  fit(r, 200, fS);
  txt(r, 310, 61, fS, J ? BG : FG, 1);
  card(ew::B868, 4); card(ew::B433, 162);
  fbtn(4, 182, 154, 26, ew::alerts() ? L("ALERTS: ON", "ТРИВОГА: УВІМК") : L("ALERTS: OFF", "ТРИВОГА: ВИМК"), foc(3), ew::alerts());
  fbtn(162, 182, 154, 26, L("REPORT", "ЗВІТ"), foc(4), false);
  bool msg = s_msg[0] && millis() - s_msgT < 3000;
  foot(msg ? s_msg : L("\xE2\x96\xB2\xE2\x96\xBC SELECT  \xE2\x8F\x8E OK", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E OK"),
       on433() ? "868 + 433" : L("868 own ch", "868 свій кан."));
}

void composeWaterfall() {
  for (int i = 0; i < 2; i++) {
    int b = i == 0 ? ew::B868 : ew::B433, x = i == 0 ? 4 : 48; bool on = s_band == b, f = foc(3 + i);
    cc(x, 47, 40, 16, 4, on ? FG20 : BG, f ? AC : (on ? mix(DIM, AC, 0.5f) : DIM), f ? 2 : 1);
    txt(b == ew::B868 ? "868" : "433", x + 20, 59, fS, on || f ? AC : DIM, 0);
  }
  if (s_band == ew::B433 && !on433()) {
    txt(L("433 OFF \xC2\xB7 NO ANTENNA YET", "433 ВИМК \xC2\xB7 ЩЕ НЕМАЄ АНТЕНИ"), W / 2, 130, fM, AC, 0);
    txt(L("not used until an antenna is fitted", "не працює, доки немає антени"), W / 2, 152, fS, DIM, 0);
    foot(L("\xE2\x96\xB2\xE2\x96\xBC SELECT  \xE2\x8F\x8E OK", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E OK"));
    return;
  }
  float f0, st; ew::wfAxis(s_band, f0, st);
  int bins = ew::wfBins(s_band); if (!bins) bins = s_band == ew::B868 ? 140 : 70;
  float f1 = f0 + st * (bins - 1);
  char r[40]; snprintf(r, sizeof(r), "%.2f-%.2f MHz", f0, f1); txt(r, 94, 59, fS, DIM);
  int bst = ew::state(s_band); txt(ewName(bst), 316, 59, fS, stCol(bst), 1);
  if (need868()) {
    cc(4, 68, 312, 146, 8, BG, AC);
    txt(L("868 SWEEP PAUSES THE MESH", "СКАН 868 СТАВИТЬ МЕШ НА ПАУЗУ"), W / 2, 92, fM, AC, 0);
    txt(L("the mesh radio scans 863-870 MHz", "радіо меша сканує 863-870 МГц"), W / 2, 112, fS, FG, 0);
    txt(L("instead of receiving; messages wait", "замість прийому; повідомлення"), W / 2, 126, fS, FG, 0);
    txt(L("in the queue \xC2\xB7 at most 2 minutes", "чекають у черзі \xC2\xB7 не довше 2 хв"), W / 2, 140, fS, FG, 0);
    const char* why = ew::wf868Why();
    if (why[0]) { char wb[64]; snprintf(wb, sizeof(wb), "%s", why); fit(wb, 296, fS); txt(wb, W / 2, 158, fS, AC, 0); }
    fbtn(80, 176, 160, 28, L("START SWEEP", "ПОЧАТИ СКАН"), foc(5), false);
    foot(L("\xE2\x96\xB2\xE2\x96\xBC SELECT  \xE2\x8F\x8E OK", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E OK"));
    return;
  }
  // spectrum: live (smoothed) + peak, -125 .. -67 dBm
  const int SX = 4, SW = 288, SY0 = 68, SY1 = 100;
  auto Yd = [&](float d) { float t = (d + 125) / 58.0f; if (t < 0) t = 0; if (t > 1) t = 1; return (int)(SY1 - t * (SY1 - SY0)); };
  canvas.drawRect(SX - 1, SY0 - 1, SW + 2, SY1 - SY0 + 2, DIM);
  for (int d : {-120, -100, -80}) { int y = Yd(d); for (int xx = SX; xx < SX + SW; xx += 6) canvas.drawFastHLine(xx, y, 2, DIM50); char t[8]; snprintf(t, sizeof(t), "%d", d); txt(t, 318, y + 3, fS, DIM, 1); }
  if (s_band == ew::B868) {                                     // our mesh channel
    int x = SX + (int)((mesh::freqMHz() - f0) / (f1 - f0) * SW);
    if (x >= SX && x < SX + SW) { for (int y = SY0; y < SY1; y += 5) canvas.drawFastVLine(x, y, 2, AC); canvas.fillTriangle(x - 3, SY0 - 4, x + 3, SY0 - 4, x, SY0, AC); }
  }
  float avg[140], pk[140]; ew::wfSpectrum(s_band, avg, pk);
  if (ew::wfRows(s_band)) {
    int pa = -1, pp = 0, qa = 0;
    for (int xx = 0; xx < SW; xx++) {
      int i = xx * bins / SW; if (i >= bins) i = bins - 1;
      int ya = Yd(avg[i]), yp = Yd(pk[i]);
      canvas.drawFastVLine(SX + xx, ya, SY1 - ya, mix(BG, FG, 0.16f));
      if (pa >= 0) { canvas.drawLine(SX + xx - 1, qa, SX + xx, ya, FG); canvas.drawLine(SX + xx - 1, pp, SX + xx, yp, mix(BG, AC, 0.45f)); }
      pa = xx; qa = ya; pp = yp;
    }
  }
  // waterfall: newest row on top
  const int WY = 103, WH = 99;
  canvas.drawRect(SX - 1, WY - 1, SW + 2, WH + 2, DIM);
  if (!mapui::s_lutOk) mapui::makeLut();
  uint16_t* fb = (uint16_t*)canvas.getBuffer();
  int8_t row[140]; int rows = ew::wfRows(s_band);
  if (fb) for (int r2 = 0; r2 < WH && r2 < rows; r2++) {
    if (!ew::wfRow(s_band, r2, row)) break;
    uint16_t* d = fb + (WY + r2) * W + SX;
    for (int xx = 0; xx < SW; xx++) {
      int i = xx * bins / SW; if (i >= bins) i = bins - 1;
      int v = (int)((row[i] + 125) * 255 / 58); if (v < 0) v = 0; if (v > 255) v = 255;
      d[xx] = mapui::s_lut[v];
    }
  }
  if (!rows) txt(L("waiting for the first sweep\xE2\x80\xA6", "чекаю перший прохід\xE2\x80\xA6"), SX + SW / 2, WY + 50, fS, DIM, 0);
  txt("0s", 318, WY + 9, fS, DIM, 1);
  // axis
  for (int k = 0; k <= 4; k++) {
    float f = f0 + (f1 - f0) * k / 4; int x = SX + (SW - 1) * k / 4;
    canvas.drawFastVLine(x, 203, 3, DIM);
    char t[12]; snprintf(t, sizeof(t), s_band == ew::B868 ? "%.1f" : "%.2f", f);
    txt(t, x, 216, fS, DIM, k == 0 ? -1 : (k == 4 ? 1 : 0));
  }
  char ft[64], rt[24];
  if (s_band == ew::B868) snprintf(ft, sizeof(ft), "\xE2\x96\xB2 %s %.2f \xC2\xB7 %d s", L("YOU", "ВИ"), mesh::freqMHz(), (int)(ew::wf868LeftMs() / 1000));
  else snprintf(ft, sizeof(ft), "%s", L("433 module, all the time", "модуль 433, постійно"));
  snprintf(rt, sizeof(rt), "RBW %d kHz", s_band == ew::B868 ? 47 : 23);
  foot(ft, rt);
}

void composeLog() {
  int n = ew::logCount();
  for (int i = 0; i < 10 && i < n; i++) {
    uint32_t utc, ms; char t[64]; if (!ew::logGet(i, utc, ms, t, sizeof(t))) continue;
    int y = 60 + i * 16; char tm[12];
    if (utc) { struct tm m; gps::toLocal((time_t)utc, m); snprintf(tm, sizeof(tm), "%02d:%02d:%02d", m.tm_hour, m.tm_min, m.tm_sec); }
    else { uint32_t a = (millis() - ms) / 1000; if (a < 60) snprintf(tm, sizeof(tm), "-%lus", (unsigned long)a); else snprintf(tm, sizeof(tm), "-%lum", (unsigned long)(a / 60)); }
    txt(tm, 4, y, fS, DIM);
    bool hot = strstr(t, "JAMMING") || strstr(t, "SUSPECT");
    fit(t, 258, fS); txt(t, 58, y, fS, hot ? AC : FG);
    for (int xx = 4; xx < 316; xx += 4) canvas.drawPixel(xx, y + 4, DIM50);
  }
  if (!n) txt(L("no events yet", "подій ще немає"), W / 2, 130, fS, DIM, 0);
  char r[32]; snprintf(r, sizeof(r), "%d %s", n, L("events", "подій"));
  foot(L("newest first", "нові зверху"), r);
}

void compose() {
  canvas.fillScreen(BG);
  hdr();
  sub(L("EW", "РЕБ"));
  if (s_focus >= ringN()) s_focus = ringN() - 1;
  tabs();
  if (s_tab == 0) composeOverview(); else if (s_tab == 1) composeWaterfall(); else composeLog();
}

void say(const char* m) { snprintf(s_msg, sizeof(s_msg), "%s", m); s_msgT = millis(); }
void leave() { if (ew::wf868Active()) ew::wfOpen868(false); }
void open() { s_tab = 0; s_focus = 0; }
bool doReport() {
  if (ew::report()) { buzzer::tx(); say(L("REPORT sent to the network", "REPORT надіслано в мережу")); return true; }
  buzzer::error(); say(L("LoRa is off", "LoRa вимкнено")); return false;
}
void setTab(int t) { if (t == s_tab) return; if (s_tab == 1) leave(); s_tab = t; }
void setBand(int b) { if (b == s_band) return; if (s_band == ew::B868) leave(); s_band = b; }

// knob / arrows
void step(int d) { int n = ringN(); s_focus = ((s_focus + d) % n + n) % n; }
// knob press / Enter on the focused element
void press() {
  if (s_focus < 3) { setTab(s_focus); return; }
  if (s_tab == 0) {
    if (s_focus == 3) ew::setAlerts(!ew::alerts());
    else doReport();
    return;
  }
  if (s_tab == 1) {
    if (s_focus == 3) { setBand(ew::B868); return; }
    if (s_focus == 4) { setBand(ew::B433); if (!on433()) buzzer::error(); return; }   // shown as "off · no antenna", nothing starts
    if (s_focus == 5 && need868()) {
      ew::wfOpen868(true);
      if (!ew::wf868Active()) buzzer::error();
      s_focus = 3;                                    // START is gone once the sweep runs
    }
  }
}
bool onTouch(const touch::Gesture&) { return false; }   // (no touch on S3)
}  // namespace ewui
}  // namespace os
