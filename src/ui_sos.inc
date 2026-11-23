// ============================================================
//  ui_sos.inc  -  SOS screen of SICH OS (look of the prototype)
//
//  Idle: GENERAL / MEDICAL / UNDER FIRE, the SOS button, what will be sent
//  (position / last fix / none), SOS heard from others.
//  Active: banner with the time, broadcasts, next in, interval, airtime, our position,
//  the ACK list with distances, the CANCEL button.
//  SICH-S3 knob: turn = the type, press = arm, press again within 3 s = send
//  (the same for cancel); hold = back (or disarm).
//  The logic is in sos.cpp. Included by main.cpp after ui_dev.inc.
// ============================================================

namespace os {

// title + line of the SOS shade (declared before the shade in ui_os.inc)
void sosShadeText(uint32_t from, char* title, int tn, char* line, int ln, bool& hasPos, bool& acked) {
  sos::In e; char nm[26]; mesh::nodeName(from, nm, sizeof(nm));
  if (!sos::inFind(from, e)) { snprintf(title, tn, "\xE2\x9A\xA0 SOS"); snprintf(line, ln, "%s", nm); hasPos = acked = false; return; }
  snprintf(title, tn, "\xE2\x9A\xA0 SOS \xC2\xB7 %s", sosName(e.type));
  hasPos = e.hasPos; acked = e.acked;
  char where[48] = "", hops[16] = "";
  mesh::NodeInfo n; if (mesh::nodeFind(from, n)) hopsLabel(n.hops, hops, sizeof(hops));
  double la, lo;
  if (!e.hasPos) snprintf(where, sizeof(where), "%s", L("position unknown", "позиція невідома"));
  else if (myPos(la, lo)) {
    float km, deg; distBearing(la, lo, e.lat, e.lon, km, deg);
    char k[16]; kmText(km, k, sizeof(k));
    snprintf(where, sizeof(where), "%s \xC2\xB7 %d\xC2\xB0 %s%s", k, (int)lroundf(deg), dirName(deg), e.lastFix ? L(" (last fix)", " (ост. фікс)") : "");
  } else llText(e.lat, e.lon, where, sizeof(where), 4);
  snprintf(line, ln, "%s \xC2\xB7 %s%s%s", nm, where, hops[0] ? " \xC2\xB7 " : "", hops);
}

namespace sosui {
int s_type = sos::GENERAL;
uint32_t s_arm = 0;                          // first press (start / cancel): a second one within ARM_MS does it
constexpr uint32_t ARM_MS = 3000;
constexpr int CX = 160, CY = 132, R = 44;
char s_msg[64] = ""; uint32_t s_msgT = 0;

bool armed() { return s_arm && millis() - s_arm < ARM_MS; }
int  armLeft() { return armed() ? (int)((ARM_MS - (millis() - s_arm) + 999) / 1000) : 0; }
void mmss(uint32_t ms, char* o, int n) { uint32_t s = ms / 1000; snprintf(o, n, "%02lu:%02lu", (unsigned long)(s / 60), (unsigned long)(s % 60)); }

// the newest SOS heard from someone that is still on (for the strip under the button)
bool heard(sos::In& out) {
  for (int i = 0; i < sos::inCount(); i++) if (sos::inGet(i, out) && !out.cancelled && millis() - out.lastMs < 1800000UL) return true;
  return false;
}

void composeIdle() {
  sub("SOS");
  bool arm = armed();
  for (int i = 0; i < sos::TYPE_N; i++) {
    int x = 4 + i * 105; bool on = i == s_type;
    if (on) cc(x, 48, 102, 24, 5, FG20, AC, 2); else cc(x, 48, 102, 24, 5, BG, DIM);
    { const char* nm = sosName(i); canvas.setFont(fM); bool big = strW(nm) <= 96;     // "ПІД ОБСТРІЛОМ" is too wide for fM here
      txt(nm, x + 51, big ? 65 : 64, big ? fM : fS, on ? AC : DIM, 0); }
  }
  // what goes out: position
  txt(L("POSITION", "ПОЗИЦІЯ"), 6, 92, fS, DIM);
  if (gps::hasFix()) {
    char a[24], b[24]; snprintf(a, sizeof(a), "%.5f\xC2\xB0%c", fabs(gps::lat()), gps::lat() < 0 ? 'S' : 'N'); snprintf(b, sizeof(b), "%.5f\xC2\xB0%c", fabs(gps::lon()), gps::lon() < 0 ? 'W' : 'E');
    txt(a, 6, 106, fS, FG); txt(b, 6, 120, fS, FG);
    char s[24]; snprintf(s, sizeof(s), "GPS \xC2\xB7 %d %s", gps::sats(), L("sats", "суп.")); txt(s, 6, 134, fS, DIM);
  } else if (gps::hasLastFix()) {
    char a[24], b[24]; snprintf(a, sizeof(a), "%.5f\xC2\xB0%c", fabs(gps::lastLat()), gps::lastLat() < 0 ? 'S' : 'N'); snprintf(b, sizeof(b), "%.5f\xC2\xB0%c", fabs(gps::lastLon()), gps::lastLon() < 0 ? 'W' : 'E');
    txt(a, 6, 106, fS, FG); txt(b, 6, 120, fS, FG);
    txt(L("LAST FIX", "ОСТ. ФІКС"), 6, 134, fS, AC);
  } else { txt(L("NO POSITION", "НЕМАЄ ПОЗИЦІЇ"), 6, 106, fS, AC); txt(L("sent without", "піде без неї"), 6, 120, fS, DIM); }
  // radio
  txt("LoRa", 314, 92, fS, DIM, 1);
  txt(mesh::radioOk() ? L("ON", "УВІМК") : L("OFF", "ВИМК"), 314, 106, fS, mesh::radioOk() ? FG : AC, 1);
  char n[40]; snprintf(n, sizeof(n), "%d %s", mesh::nodeCount(), L("nodes heard", "вузлів чути")); txt(n, 314, 120, fS, DIM, 1);
  // the button: armed = lit ring + blinking face
  bool blink = arm && (millis() / 250) & 1;
  canvas.fillArc(CX, CY, R + 2, R - 3, 0, 360, arm ? AC : DIM35);
  canvas.fillCircle(CX, CY, R - 8, arm ? mix(PN, AC, blink ? 0.45f : 0.2f) : PN);
  canvas.drawCircle(CX, CY, R - 8, AC); canvas.drawCircle(CX, CY, R - 9, AC);
  canvas.setFont(&fonts::FreeSansBold12pt7b); canvas.setTextColor(AC); canvas.setTextDatum(textdatum_t::middle_center);
  canvas.drawString("SOS", CX, CY - 2);
  canvas.setTextDatum(textdatum_t::top_left);
  char h[64];
  if (arm) snprintf(h, sizeof(h), "%s \xC2\xB7 %d s", L("\xE2\x8F\x8E AGAIN TO SEND", "\xE2\x8F\x8E ЩЕ РАЗ = НАДІСЛАТИ"), armLeft());
  else snprintf(h, sizeof(h), "%s", L("\xE2\x8F\x8E PRESS TWICE TO SEND", "\xE2\x8F\x8E ДВІЧІ = НАДІСЛАТИ"));
  txt(h, CX, 194, arm ? fM : fS, arm ? AC : DIM, 0);
  // an SOS heard from someone
  sos::In e;
  if (heard(e)) {
    char t[64], l[96]; bool hp, ak; sosShadeText(e.from, t, sizeof(t), l, sizeof(l), hp, ak);
    char s2[160]; snprintf(s2, sizeof(s2), "%s \xC2\xB7 %s", t, l); fit(s2, 308, fS);
    canvas.fillRect(0, 202, W, 16, mix(BG, AC, 0.18f));
    txt(s2, 6, 214, fS, AC);
  }
  bool msg = s_msg[0] && millis() - s_msgT < 3000;
  if (msg) foot(s_msg);
  else foot(L("\xE2\x96\xB2\xE2\x96\xBC TYPE", "\xE2\x96\xB2\xE2\x96\xBC ТИП"), L("+ your position to all", "+ ваша позиція всім"));
}

void composeActive() {
  sub("SOS", L("ACTIVE", "АКТИВНИЙ"));
  canvas.fillRect(4, 46, 312, 22, AC);
  char b[64]; snprintf(b, sizeof(b), "\xE2\x9A\xA0 SOS %s \xC2\xB7 %s", L("ACTIVE", "АКТИВНИЙ"), sosName(sos::type()));
  txt(b, 10, 62, fM, BG);
  char t[12]; mmss(sos::elapsedMs(), t, sizeof(t)); txt(t, 310, 62, fM, BG, 1);
  // left: what it does
  char v[4][32];
  snprintf(v[0], 32, "#%d", sos::sent());
  const char* w = sos::waitReason();
  int32_t nx = sos::nextInMs();
  if (w[0]) snprintf(v[1], 32, "%s", strcmp(w, "LoRa is off") ? L("wait: airtime", "чекає: ефір") : L("LoRa is off", "LoRa вимк."));
  else snprintf(v[1], 32, "%d s", nx > 0 ? (int)((nx + 999) / 1000) : 0);
  snprintf(v[2], 32, "%d s", (int)(sos::intervalMs() / 1000));
  snprintf(v[3], 32, "%d / %d s", (int)(mesh::airUsedMs() / 1000), (int)(mesh::airLimitMs() / 1000));
  const char* K[4] = {L("BROADCAST", "ПЕРЕДАЧ"), L("NEXT IN", "НАСТУПНА"), L("INTERVAL", "ІНТЕРВАЛ"), L("AIR / H", "ЕФІР / ГОД")};
  for (int i = 0; i < 4; i++) { txt(K[i], 6, 86 + i * 14, fS, DIM); txt(v[i], 150, 86 + i * 14, fS, i == 1 && w[0] ? AC : FG, 1); }
  txt(L("POSITION", "ПОЗИЦІЯ"), 6, 148, fS, DIM);
  double la, lo;
  if (gps::hasFix()) { llText(gps::lat(), gps::lon(), b, sizeof(b), 4); fit(b, 146, fS); txt(b, 6, 162, fS, FG); }
  else if (myPos(la, lo)) { llText(la, lo, b, sizeof(b), 4); fit(b, 146, fS); txt(b, 6, 162, fS, FG); txt(L("last fix", "ост. фікс"), 150, 148, fS, AC, 1); }
  else txt(L("NONE: sent without", "НЕМАЄ: йде без неї"), 6, 162, fS, AC);
  canvas.drawFastVLine(158, 76, 92, DIM);
  // right: who answered
  snprintf(b, sizeof(b), "ACK \xC2\xB7 %d", sos::ackCount()); txt(b, 166, 86, fS, DIM);
  if (!sos::ackCount()) txt(L("waiting for an answer\xE2\x80\xA6", "чекаю відповіді\xE2\x80\xA6"), 166, 102, fS, FG);
  for (int i = 0; i < sos::ackCount() && i < 4; i++) {
    uint32_t id, age; if (!sos::ackGet(i, id, age)) continue;
    char nm[20], k[16] = "-"; mesh::nodeName(id, nm, sizeof(nm));
    mesh::NodeInfo n; float km, deg;
    if (mesh::nodeFind(id, n) && nodeVector(n, km, deg)) { char d[12]; kmText(km, d, sizeof(d)); snprintf(k, sizeof(k), "%s %s", d, dirName(deg)); }
    char l[32]; snprintf(l, sizeof(l), "\xE2\x9C\x93 %s", nm); fit(l, 84, fS);
    txt(l, 166, 102 + i * 14, fS, AC); txt(k, 314, 102 + i * 14, fS, FG, 1);
  }
  if (sos::ackCount() > 4) { snprintf(b, sizeof(b), "+%d", sos::ackCount() - 4); txt(b, 314, 160, fS, DIM, 1); }
  // cancel: press, then press again within 3 s
  bool arm = armed();
  cc(4, 174, 312, 40, 6, arm ? FG30 : FG12, AC, 2);
  char h[64];
  if (arm) snprintf(h, sizeof(h), "%s \xC2\xB7 %d s", L("\xE2\x8F\x8E AGAIN TO CANCEL", "\xE2\x8F\x8E ЩЕ РАЗ = СКАСУВАТИ"), armLeft());
  else snprintf(h, sizeof(h), "%s", L("\xE2\x8F\x8E PRESS TWICE TO CANCEL", "\xE2\x8F\x8E ДВІЧІ = СКАСУВАТИ"));
  txt(h, 160, 199, fM, AC, 0);
  char ft[64]; snprintf(ft, sizeof(ft), "%s %d s", L("repeating every", "повтор кожні"), (int)(sos::intervalMs() / 1000));
  foot(ft);
}

void compose() {
  canvas.fillScreen(BG);
  hdr();
  if (sos::active()) composeActive(); else composeIdle();
}
void open() { s_arm = 0; }
// the knob pressed: arm, or (armed) start / cancel
void press() {
  if (!armed()) { s_arm = millis(); return; }
  s_arm = 0;
  if (sos::active()) { sos::stop(); buzzer::confirm(); return; }
  if (sos::start(s_type)) buzzer::sos();
  else { buzzer::error(); snprintf(s_msg, sizeof(s_msg), "%s", L("LoRa is off: Settings > RADIO", "LoRa вимкнено: Налаштування > РАДІО")); s_msgT = millis(); }
}
// turned: the type (idle); any turn disarms
void step(int d) {
  s_arm = 0;
  if (!sos::active()) s_type = ((s_type + d) % sos::TYPE_N + sos::TYPE_N) % sos::TYPE_N;
}
// hold: disarm first (true = handled, stay here)
bool back() { if (!armed()) return false; s_arm = 0; return true; }
// polled on the SOS screen: true = redraw (the countdown, and once when it runs out)
bool tick() {
  static int last = -1;
  if (s_arm && !armed()) s_arm = 0;
  int now = armed() ? armLeft() * 2 + (int)((millis() / 250) & 1) : 0;
  if (now == last) return false;
  last = now; return true;
}
bool hold() { return false; }                                     // (touch build only)
bool holding() { return false; }
bool onTouch(const touch::Gesture&) { return false; }
}  // namespace sosui
}  // namespace os
