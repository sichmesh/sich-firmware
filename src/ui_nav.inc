// ============================================================
//  ui_nav.inc  -  SICH-S3 (320 x 240, knob + CardKB) pages that were planned on P4:
//    NAVIGATION: COMPASS | LOCATION (knob turn = next tab)
//    RADAR: our nodes and the other networks' nodes (the LoRa scanner) by distance and bearing
//    LORA: the live radio monitor (settings, airtime, the last packets heard)
//    ALL MESSAGES: every text the mesh delivered, one feed
//    MIC + SPEAKER TEST (SETTINGS > SOUND)
//    DEVICE: COMPONENTS (found / not found, live) and FIRMWARE
//  Included into main.cpp after ui_dev.inc (uses its sniffer helpers).
// ============================================================
namespace os {

// ---------------------------------------------------------------- shared bits
// cardinal of a heading, in the UI language
const char* cardinal(float h) {
  static const char* EN[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
  static const char* UA[8] = {"Пн", "ПнСх", "Сх", "ПдСх", "Пд", "ПдЗх", "Зх", "ПнЗх"};
  int i = (int)((h + 22.5f) / 45.0f) % 8; if (i < 0) i += 8;
  return g_ua ? UA[i] : EN[i];
}
// "1.2 km" / "350 m"
void distText(float km, char* o, int n) {
  if (km < 1.0f) snprintf(o, n, "%d %s", (int)lroundf(km * 1000), L("m", "м"));
  else if (km < 10.0f) snprintf(o, n, "%.1f %s", km, L("km", "км"));
  else snprintf(o, n, "%d %s", (int)lroundf(km), L("km", "км"));
}
// small tab buttons in the sub-header row (as on the EW page)
void subTabs(const char* const* t, int n, int sel, int x0, int w) {
  for (int i = 0; i < n; i++) {
    int x = x0 + i * (w + 4); bool on = i == sel;
    cc(x, SUB_Y + 2, w, 16, 4, on ? FG20 : PN, on ? AC : DIM, on ? 2 : 1);
    char b[24]; snprintf(b, sizeof(b), "%s", t[i]); fit(b, w - 4, fS);
    txt(b, x + w / 2, SUB_Y + 14, fS, on ? AC : DIM, 0);
  }
}

// ================================================================= NAVIGATION
namespace nav {
int      s_tab = 0;                 // 0 COMPASS, 1 LOCATION
char     s_msg[48] = ""; uint32_t s_msgT = 0;
uint32_t s_calArm = 0;              // compass: first press arms "calibrate again"
int      s_range = 0;               // radar: 0 auto, else index into RANGES
const float RANGES[5] = {0, 1, 5, 20, 100};
float    s_head = -1; uint32_t s_headT = 0;

void note(const char* m) { snprintf(s_msg, sizeof(s_msg), "%s", m); s_msgT = millis(); }
bool noteOn() { return s_msg[0] && millis() - s_msgT < 3000; }
// the compass heading (the compass task keeps it fresh); one value per frame, so the
// rose, the number and the radar agree; -1 = no compass
float head() {
  if (millis() - s_headT > 15 || s_headT == 0) { s_headT = millis(); s_head = compass::heading(); }
  return s_head;
}
// the main loop asks this up to 25 times a second on COMPASS / RADAR: true = draw again,
// the needle moved half a degree (or the compass came or went)
bool headMoved() {
  static uint32_t t = 0; static float drawn = -2;
  if (millis() - t < 40) return false;
  t = millis();
  float h = compass::heading();
  if ((h < 0) != (drawn < 0)) { drawn = h; return true; }
  if (h < 0) return false;
  float d = fabsf(h - drawn); if (d > 180) d = 360 - d;
  if (d < 0.5f) return false;
  drawn = h; return true;
}
bool headUsable() { return head() >= 0 && compass::calibrated(); }

void header() {
  hdr();
  sub(L("NAVIGATION", "НАВІГАЦІЯ"));
  const char* T[2] = {L("COMPASS", "КОМПАС"), L("LOCATION", "ЛОКАЦІЯ")};
  subTabs(T, 2, s_tab, 194, 58);
}

// --- COMPASS: a rose that turns, the heading on the right, heard nodes on the ring
void compass() {
  const int CX = 92, CY = 134, R = 74;
  float h = head();
  if (h < 0) {
    cc(16, 84, 288, 74, 8, BG, DIM);
    txt(L("COMPASS NOT FOUND", "КОМПАС НЕ ЗНАЙДЕНО"), 160, 112, fM, AC, 0);
    txt(compass::available() ? L("no answer from the chip", "чип не відповідає") : L("QMC5883L/P on I2C (SDA 21, SCL 47)", "QMC5883L/P на I2C (SDA 21, SCL 47)"), 160, 132, fS, DIM, 0);
    txt(L("the GPS course is used when moving", "у русі береться курс з GPS"), 160, 146, fS, DIM, 0);
    return;
  }
  canvas.drawCircle(CX, CY, R, DIM);
  canvas.drawCircle(CX, CY, R - 1, DIM35);
  for (int b = 0; b < 360; b += 10) {
    float a = (b - h) * 0.0174533f; int l = b % 90 == 0 ? 10 : (b % 30 == 0 ? 6 : 3);
    canvas.drawLine(CX + sinf(a) * (R - l), CY - cosf(a) * (R - l), CX + sinf(a) * R, CY - cosf(a) * R, b % 30 == 0 ? FG : DIM);
  }
  static const char* EN4[4] = {"N", "E", "S", "W"}; static const char* UA4[4] = {"Пн", "Сх", "Пд", "Зх"};
  for (int k = 0; k < 4; k++) {
    float a = (k * 90 - h) * 0.0174533f;
    txt(g_ua ? UA4[k] : EN4[k], CX + (int)(sinf(a) * (R - 22)), CY - (int)(cosf(a) * (R - 22)) + 4, k == 0 ? fM : fS, k == 0 ? AC : FG, 0);
  }
  // heard nodes with a position: a mark on the ring at their bearing
  double la, lo; bool me = myPos(la, lo);
  if (me) for (int i = 0; i < mesh::nodeAll(); i++) {
    mesh::NodeInfo ni; float km, deg;
    if (!mesh::nodeGet(i, ni) || !nodeVector(ni, km, deg)) continue;
    float a = (deg - h) * 0.0174533f;
    canvas.fillRect(CX + (int)(sinf(a) * (R + 5)) - 2, CY - (int)(cosf(a) * (R + 5)) - 2, 5, 5, ni.ageMs < 15UL * 60000 ? AC : DIM);
  }
  // the fixed lubber line (where the device points)
  canvas.fillTriangle(CX, CY - R - 2, CX - 6, CY - R + 10, CX + 6, CY - R + 10, AC);
  canvas.drawFastVLine(CX, CY - R + 10, R - 18, mix(BG, AC, 0.5f));
  canvas.fillCircle(CX, CY, 3, AC);
  // right panel
  char b[32]; snprintf(b, sizeof(b), "%03d\xC2\xB0", (int)lroundf(h) % 360);
  txt(b, 246, 92, fL, AC, 0);
  txt(cardinal(h), 246, 112, fM, FG, 0);
  canvas.drawFastHLine(186, 122, 120, DIM35);
  bool cal = compass::calibrated();
  txt(cal ? L("calibrated", "відкалібровано") : L("not calibrated", "не відкалібровано"), 246, 138, fS, cal ? FG : AC, 0);
  if (!cal) txt(L("turn it slowly in a circle", "поверніть повільно по колу"), 246, 152, fS, DIM, 0);
  if (gps::hasFix() && gps::speedKmh() > 3) { snprintf(b, sizeof(b), "GPS %.0f %s", gps::speedKmh(), L("km/h", "км/год")); txt(b, 246, 168, fS, DIM, 0); }
  int nPos = 0; for (int i = 0; i < mesh::nodeAll(); i++) { mesh::NodeInfo ni; float km, deg; if (mesh::nodeGet(i, ni) && nodeVector(ni, km, deg)) nPos++; }
  snprintf(b, sizeof(b), "%d %s", nPos, L("nodes on the ring", "вузлів на колі")); txt(b, 246, 184, fS, nPos ? FG : DIM, 0);
  bool arm = s_calArm && millis() - s_calArm < 3000;
  { char h2[48]; snprintf(h2, sizeof(h2), "%s", arm ? L("\xE2\x8F\x8E again = recalibrate", "\xE2\x8F\x8E ще раз = калібрувати") : L("\xE2\x8F\x8E \xC3\x97" "2 = recalibrate", "\xE2\x8F\x8E \xC3\x97" "2 = калібрувати"));
    fit(h2, 128, fS); txt(h2, 246, 204, fS, arm ? AC : DIM, 0); }
}

// --- LOCATION: our GPS position, as big as it fits
void location() {
  char b[48];
  if (!gps::isEnabled()) {
    cc(16, 84, 288, 74, 8, BG, DIM);
    txt(L("GPS IS OFF", "GPS ВИМКНЕНО"), 160, 112, fM, AC, 0);
    txt(L("turn it on in SETTINGS > GPS", "увімкніть у НАЛАШТУВАННЯ > GPS"), 160, 134, fS, DIM, 0);
    return;
  }
  bool fix = gps::hasFix();
  cc(4, 47, 312, 22, 5, fix ? FG12 : BG, fix ? AC : DIM, fix ? 2 : 1);
  snprintf(b, sizeof(b), "%s", fix ? L("FIX", "ФІКС") : L("SEARCHING\xE2\x80\xA6", "ПОШУК\xE2\x80\xA6"));
  txt(b, 12, 63, fM, AC);
  snprintf(b, sizeof(b), "%d %s", gps::sats(), L("satellites", "супутників")); txt(b, 308, 62, fS, FG, 1);
  double la = 0, lo = 0; bool have = fix;
  if (fix) { la = gps::lat(); lo = gps::lon(); }
  else if (gps::hasLastFix()) { la = gps::lastLat(); lo = gps::lastLon(); }
  if (fix || gps::hasLastFix()) {
    txt(L("LATITUDE", "ШИРОТА"), 12, 88, fS, DIM);
    snprintf(b, sizeof(b), "%.5f\xC2\xB0 %s", fabs(la), la >= 0 ? L("N", "Пн") : L("S", "Пд")); txt(b, 308, 92, fL, have ? AC : DIM, 1);
    txt(L("LONGITUDE", "ДОВГОТА"), 12, 114, fS, DIM);
    snprintf(b, sizeof(b), "%.5f\xC2\xB0 %s", fabs(lo), lo >= 0 ? L("E", "Сх") : L("W", "Зх")); txt(b, 308, 118, fL, have ? AC : DIM, 1);
    canvas.drawFastHLine(8, 128, 304, DIM35);
  }
  if (fix) {
    snprintf(b, sizeof(b), "%.0f %s", gps::altM(), L("m", "м"));
    txt(L("ALTITUDE", "ВИСОТА"), 12, 146, fS, DIM); txt(b, 150, 146, fS, FG, 1);
    snprintf(b, sizeof(b), "%.1f %s", gps::speedKmh(), L("km/h", "км/год"));
    txt(L("SPEED", "ШВИДКІСТЬ"), 170, 146, fS, DIM); txt(b, 308, 146, fS, FG, 1);
  } else if (gps::hasLastFix()) {
    txt(L("the last fix (saved) \xC2\xB7 go outside", "остання точка (збережена) \xC2\xB7 вийдіть надвір"), 160, 146, fS, DIM, 0);
  } else {
    txt(L("no position yet: go outside,", "позиції ще немає: вийдіть надвір,"), 160, 100, fS, DIM, 0);
    txt(L("the first fix takes 1-3 min", "перший фікс займає 1-3 хв"), 160, 114, fS, DIM, 0);
  }
  char t[6]; gps::localHHMM(t);
  { char zn[24]; gps::zoneName(gps::zone(), g_ua, zn, sizeof(zn));
    snprintf(b, sizeof(b), "%s %s \xC2\xB7 %s (UTC%+d)", L("GPS time", "час GPS"), gps::timeValid() ? t : "--:--", zn, gps::tzOffset()); fit(b, 296, fS); }
  txt(b, 12, 166, fS, DIM);
  txt(L("SHARE POSITION", "ДІЛИТИСЬ ПОЗИЦІЄЮ"), 12, 184, fS, DIM);
  txt(mesh::sharePos() ? L("on \xC2\xB7 every 15 min", "увімк \xC2\xB7 раз на 15 хв") : L("off", "вимк"), 308, 184, fS, mesh::sharePos() ? FG : AC, 1);
  cc(60, 192, 200, 24, 5, FG20, AC, 2);
  txt(L("\xE2\x8F\x8E SEND MY POSITION NOW", "\xE2\x8F\x8E НАДІСЛАТИ ПОЗИЦІЮ ЗАРАЗ"), 160, 208, fS, AC, 0);
}

// --- RADAR (its own screen, THE AIR): our nodes and the nodes the LoRa scanner found, by distance and
// bearing (heading up with a calibrated compass, else north up). Ours: filled squares; others: diamonds.
int s_show = 0;                     // 0 all, 1 ours, 2 others
struct RP { float km, deg; uint32_t id, age; bool other; uint8_t proto; char nm[16]; };
int radarPoints(RP* ps, int max, int& noPos) {
  int n = 0; noPos = 0;
  double la, lo; bool me = myPos(la, lo);
  if (s_show != 2) for (int i = 0; i < mesh::nodeAll() && n < max; i++) {
    mesh::NodeInfo ni; float km, deg;
    if (!mesh::nodeGet(i, ni)) continue;
    if (me && nodeVector(ni, km, deg)) { RP& p = ps[n++]; p = RP(); p.km = km; p.deg = deg; p.id = ni.id; p.age = ni.ageMs; mesh::nodeName(ni.id, p.nm, sizeof(p.nm)); }
    else noPos++;
  }
  static scan::Node (&ns)[scan::MAX_NODES] = psArray<scan::Node, scan::MAX_NODES>();
  int nn = s_show != 1 ? scan::nodes(ns, scan::MAX_NODES) : 0;
  for (int i = 0; i < nn && n < max; i++) {
    const scan::Node& sn = ns[i];
    if (!sn.hasPos || !me) { noPos++; continue; }
    RP& p = ps[n++]; p = RP();
    distBearing(la, lo, sn.latE7 / 1e7, sn.lonE7 / 1e7, p.km, p.deg);
    p.id = sn.id; p.age = millis() - sn.lastMs; p.other = true; p.proto = sn.proto;
    if (sn.shortName[0]) copyCut(p.nm, sizeof(p.nm), sn.shortName);
    else if (sn.name[0]) copyCut(p.nm, sizeof(p.nm), sn.name);
    else snprintf(p.nm, sizeof(p.nm), "%s %08lx", foreign::protoTag(sn.proto), (unsigned long)sn.id);
  }
  return n;
}
float autoRange() {
  RP ps[32]; int noPos; int n = radarPoints(ps, 32, noPos);
  float far = 0;                                     // another network's node far away (a wrong or a far position) sits on the edge
  for (int i = 0; i < n; i++) if (ps[i].km > far && (!ps[i].other || ps[i].km <= 300)) far = ps[i].km;
  static const float S[] = {0.5f, 1, 2, 5, 10, 20, 50, 100, 200, 500};
  for (float s : S) if (far * 1.15f <= s) return s;
  return 1000;
}
void radar() {
  const int CX = 96, CY = 134, R = 80;
  float rng = s_range ? RANGES[s_range] : autoRange();
  bool hu = headUsable(); float rot = hu ? head() : 0;
  canvas.drawCircle(CX, CY, R, DIM);
  for (int k = 1; k <= 2; k++) { int r = R * k / 3; for (int a = 0; a < 360; a += 6) { float t = a * 0.0174533f; canvas.drawPixel(CX + (int)(cosf(t) * r), CY + (int)(sinf(t) * r), DIM); } }
  canvas.drawFastHLine(CX - R, CY, 2 * R + 1, DIM35); canvas.drawFastVLine(CX, CY - R, 2 * R + 1, DIM35);
  { float a = -rot * 0.0174533f; txt(g_ua ? "Пн" : "N", CX + (int)(sinf(a) * (R - 10)), CY - (int)(cosf(a) * (R - 10)) + 4, fS, AC, 0); }
  float sw = (millis() % 3000) / 3000.0f * 6.28318f;
  canvas.drawWideLine(CX, CY, CX + cosf(sw) * R, CY + sinf(sw) * R, 1.2f, mix(BG, AC, 0.6f));
  double la, lo; bool me = myPos(la, lo);
  RP ps[32]; int noPos; int n = radarPoints(ps, 32, noPos);
  for (int i = 0; i < n; i++)                        // nearest first (for the list)
    for (int j = i + 1; j < n; j++) if (ps[j].km < ps[i].km) { RP t = ps[i]; ps[i] = ps[j]; ps[j] = t; }
  canvas.setClipRect(0, CY0, 182, FOOT_Y - CY0);        // names stay inside the radar, off the list
  static int bx[3], by[3], bw[3];
  for (int i = 0; i < n; i++) {
    float f = ps[i].km / rng; bool out = f > 1; if (out) f = 1;
    float a = (ps[i].deg - rot) * 0.0174533f;
    int x = CX + (int)(sinf(a) * f * (R - 3)), y = CY - (int)(cosf(a) * f * (R - 3));
    uint16_t c = ps[i].age < 15UL * 60000 ? AC : DIM;
    if (ps[i].other) {                               // another network: a diamond
      c = ps[i].age < 15UL * 60000 ? FG : DIM;
      if (out) { canvas.drawLine(x, y - 3, x + 3, y, c); canvas.drawLine(x + 3, y, x, y + 3, c); canvas.drawLine(x, y + 3, x - 3, y, c); canvas.drawLine(x - 3, y, x, y - 3, c); }
      else canvas.fillTriangle(x - 3, y, x, y - 3, x + 3, y, c), canvas.fillTriangle(x - 3, y, x, y + 3, x + 3, y, c);
    } else if (out) canvas.drawRect(x - 2, y - 2, 5, 5, c); else canvas.fillRect(x - 2, y - 2, 5, 5, c);
    if (i < 3) {                                     // the 3 nearest get a name, unless it would cover another one
      char nm[10]; copyCut(nm, sizeof(nm), ps[i].nm); canvas.setFont(fS); int w = strW(nm);
      bool clash = false;
      for (int q = 0; q < i && q < 3; q++) if (x + 5 < bx[q] + bw[q] && bx[q] < x + 5 + w && abs((y - 3) - by[q]) < 11) clash = true;
      bx[i] = x + 5; by[i] = y - 3; bw[i] = clash ? 0 : w;
      if (!clash) txt(nm, x + 5, y - 3, fS, c);
    }
  }
  canvas.clearClipRect();
  canvas.fillTriangle(CX, CY - 5, CX - 4, CY + 4, CX + 4, CY + 4, FG);
  // right panel
  char b[40], d[16];
  distText(rng, d, sizeof(d));
  snprintf(b, sizeof(b), "%s %s", s_range ? L("RANGE", "ДАЛЬНІСТЬ") : L("AUTO", "АВТО"), d); txt(b, 186, 60, fS, AC);
  txt(hu ? L("heading up", "курс угору") : L("north up", "північ угору"), 186, 74, fS, DIM);
  canvas.drawFastHLine(186, 82, 128, DIM35);
  if (!me) {
    txt(L("no own position:", "немає своєї позиції:"), 186, 100, fS, AC);
    txt(L("waiting for GPS", "чекаємо GPS"), 186, 114, fS, DIM);
  } else if (!n) {
    txt(L("no node has sent", "жоден вузол ще не"), 186, 100, fS, DIM);
    txt(L("its position yet", "надіслав позицію"), 186, 114, fS, DIM);
  }
  for (int i = 0; i < n && i < 5; i++) {
    int y = 98 + i * 22;
    uint16_t c = ps[i].age < 15UL * 60000 ? FG : DIM;
    char nm[24]; snprintf(nm, sizeof(nm), "%s", ps[i].nm); fit(nm, 118, fS);
    if (ps[i].other) { canvas.fillTriangle(186, y - 4, 190, y - 8, 194, y - 4, c); canvas.fillTriangle(186, y - 4, 190, y, 194, y - 4, c); }
    else canvas.fillRect(187, y - 7, 6, 6, c);
    txt(nm, 198, y, fS, c);
    distText(ps[i].km, d, sizeof(d));
    snprintf(b, sizeof(b), "%s \xC2\xB7 %03d\xC2\xB0 %s", d, (int)lroundf(ps[i].deg) % 360, cardinal(ps[i].deg));
    txt(b, 186, y + 11, fS, DIM);
  }
  if (noPos) { snprintf(b, sizeof(b), "+%d %s", noPos, L("without position", "без позиції")); txt(b, 186, 210, fS, DIM); }
}
void radarCompose() {
  canvas.fillScreen(BG);
  hdr();
  static const char* SHOW_EN[3] = {"ALL", "OURS", "OTHERS"}; static const char* SHOW_UA[3] = {"УСІ", "НАШІ", "ЧУЖІ"};
  sub(L("RADAR", "РАДАР"), g_ua ? SHOW_UA[s_show] : SHOW_EN[s_show]);
  radar();
  foot(L("\xE2\x96\xB2\xE2\x96\xBC RANGE  \xE2\x8F\x8E ALL / OURS / OTHERS", "\xE2\x96\xB2\xE2\x96\xBC ДАЛЬНІСТЬ  \xE2\x8F\x8E УСІ / НАШІ / ЧУЖІ"),
       gps::hasFix() ? "GPS" : L("no GPS", "без GPS"));
}
void radarStep(int d) { s_range = ((s_range + d) % 5 + 5) % 5; }
void radarPress() { s_show = (s_show + 1) % 3; buzzer::click(); }

void compose() {
  s_tab = g_screen == SCR_LOCATION ? 1 : 0;
  canvas.fillScreen(BG);
  header();
  if (s_tab == 0) compass(); else location();
  const char* hint = s_tab == 1 ? L("\xE2\x96\xB2\xE2\x96\xBC TAB  \xE2\x8F\x8E SEND", "\xE2\x96\xB2\xE2\x96\xBC ВКЛАДКА  \xE2\x8F\x8E НАДІСЛАТИ")
                                : L("\xE2\x96\xB2\xE2\x96\xBC TAB", "\xE2\x96\xB2\xE2\x96\xBC ВКЛАДКА");
  foot(noteOn() ? s_msg : hint, gps::hasFix() ? "GPS" : L("no GPS", "без GPS"));
}
// knob turn: the next / previous tab
int screenOf(int t) { return t == 1 ? SCR_LOCATION : SCR_COMPASS; }
void step(int d) { s_tab = ((s_tab + d) % 2 + 2) % 2; g_screen = (Screen)screenOf(s_tab); s_calArm = 0; }
void press() {
  if (s_tab == 0) {
    if (head() < 0) { buzzer::error(); return; }
    if (s_calArm && millis() - s_calArm < 3000) { s_calArm = 0; compass::resetCal(); buzzer::confirm(); note(L("turn the device slowly in a full circle", "поверніть пристрій повільно по колу")); }
    else s_calArm = millis();
  } else if (s_tab == 1) {
    if (!gps::hasFix()) { buzzer::error(); note(L("no GPS fix yet", "ще немає GPS-фіксу")); return; }
    if (!mesh::radioOk()) { buzzer::error(); note(L("LoRa is off", "LoRa вимкнено")); return; }
    if (!mesh::sharePos()) { buzzer::error(); note(L("turn on SHARE POSITION in SETTINGS", "увімкніть ДІЛИТИСЬ ПОЗИЦІЄЮ")); return; }
    mesh::announceNow(); buzzer::confirm(); note(L("position sent to all", "позицію надіслано всім"));
  }
}
}  // namespace nav

// ================================================================= LORA: the live radio monitor
namespace lora {
int s_off = 0;                       // scroll in the packet list
constexpr int LY = 112, LH = 21, LV = 5;
void compose() {
  canvas.fillScreen(BG);
  hdr();
  char b[64], f[16];
  snprintf(f, sizeof(f), "%.3f", mesh::freqMHz()); { int k = strlen(f); while (k > 0 && f[k - 1] == '0') f[--k] = 0; if (k > 0 && f[k - 1] == '.') f[--k] = 0; }
  bool on = mesh::radioOk();
  snprintf(b, sizeof(b), "%s MHz", f);
  sub(L("LORA ON AIR", "ЕФІР LORA"), b);
  // state + settings
  cc(4, 47, 312, 36, 5, on ? FG12 : BG, on ? AC : DIM, on ? 2 : 1);
  const char* st = !mesh::isEnabled() ? L("OFF", "ВИМК") : (on ? (mesh::paused() ? L("SWEEP", "СКАН") : L("RECEIVING", "ПРИЙОМ")) : L("FAILED", "ЗБІЙ"));
  txt(st, 12, 63, fM, AC);
  snprintf(b, sizeof(b), "%s", mesh::profileName()); txt(b, 308, 62, fS, FG, 1);
  snprintf(b, sizeof(b), "SF%d \xC2\xB7 BW%d \xC2\xB7 CR4/%d \xC2\xB7 %d dBm", mesh::sf(), (int)lroundf(mesh::bwKHz()), mesh::cr(), mesh::txPowerOut());
  txt(b, 12, 77, fS, DIM);
  if (!mesh::isEnabled() || !on) {
    const char* why = mesh::isEnabled() ? mesh::failReason() : "";
    txt(mesh::isEnabled() ? L("the radio did not start", "радіо не запустилось") : L("LoRa is turned off", "LoRa вимкнено"), 160, 120, fM, AC, 0);
    if (why && why[0]) { char w[64]; snprintf(w, sizeof(w), "%s", why); fit(w, 300, fS); txt(w, 160, 138, fS, DIM, 0); }
    txt(L("\xE2\x8F\x8E open SETTINGS > LORA RADIO", "\xE2\x8F\x8E відкрити НАЛАШТУВАННЯ > РАДІО LORA"), 160, 160, fS, DIM, 0);
    foot(L("\xE2\x8F\x8E RADIO SETTINGS", "\xE2\x8F\x8E НАЛАШТУВАННЯ РАДІО"));
    return;
  }
  // counters + airtime of the last hour
  snprintf(b, sizeof(b), "RX %lu \xC2\xB7 CRC %lu \xC2\xB7 %s %d", (unsigned long)mesh::sniffTotal(), (unsigned long)mesh::sniffCrcErrors(), L("nodes", "вузлів"), mesh::nodeCount());
  txt(b, 8, 97, fS, FG);
  uint32_t used = mesh::airUsedMs(), lim = mesh::airLimitMs();
  int pct = lim ? (int)((uint64_t)used * 100 / lim) : 0; if (pct > 100) pct = 100;
  txt(L("AIR", "ЕФІР"), 190, 97, fS, DIM);
  canvas.drawRect(216, 89, 64, 10, DIM); canvas.fillRect(218, 91, 60 * pct / 100, 6, pct > 80 ? AC : FG);
  snprintf(b, sizeof(b), "%d%%", pct); txt(b, 312, 97, fS, pct > 80 ? AC : FG, 1);
  canvas.drawFastHLine(4, 104, 312, DIM35);
  // the last packets, newest first
  int n = mesh::sniffCount();
  if (s_off > n - LV) s_off = n - LV; if (s_off < 0) s_off = 0;
  if (!n) {
    txt(L("no packets heard yet", "ще не чути жодного пакета"), 160, 146, fM, DIM, 0);
    txt(L("another SICH node with the same radio settings", "інший вузол SICH з тими ж параметрами радіо"), 160, 164, fS, DIM, 0);
  }
  for (int j = 0; j < LV && s_off + j < n; j++) {
    mesh::SniffPkt k; if (!mesh::sniffGet(s_off + j, k)) continue;
    int y = LY + j * LH;
    char ag[12]; ageText(millis() - k.ms, ag, sizeof(ag));
    char nm[14]; if (k.hdr) mesh::nodeName(k.from, nm, sizeof(nm)); else snprintf(nm, sizeof(nm), "?");
    fit(nm, 92, fS);
    const char* ty = dv::snif::typeOf(k);
    bool fresh = millis() - k.ms < 5000;
    if (fresh) canvas.fillRect(4, y - 1, 3, LH - 4, AC);
    txt(ag, 10, y + 11, fS, DIM);
    txt(nm, 56, y + 11, fS, k.crcOk ? FG : AC);
    snprintf(b, sizeof(b), "%d dBm", k.rssi); txt(b, 210, y + 11, fS, FG, 1);
    snprintf(b, sizeof(b), "%+.1f", k.snr); txt(b, 252, y + 11, fS, DIM, 1);
    txt(ty, 312, y + 11, fS, k.crcOk ? AC : DIM, 1);
    canvas.drawFastHLine(10, y + LH - 4, 302, DIM35);
  }
  char r[16]; if (n) snprintf(r, sizeof(r), "%d-%d / %d", s_off + 1, s_off + LV < n ? s_off + LV : n, n); else r[0] = 0;
  foot(L("\xE2\x96\xB2\xE2\x96\xBC SCROLL  \xE2\x8F\x8E SETTINGS", "\xE2\x96\xB2\xE2\x96\xBC ГОРТАТИ  \xE2\x8F\x8E НАЛАШТУВАННЯ"), r);
}
void open() { s_off = 0; }
void step(int d) { s_off += d; if (s_off < 0) s_off = 0; }   // the end is clamped in compose()
}  // namespace lora

// ================================================================= ALL MESSAGES: one feed of every text heard
namespace feed {
int s_off = 0;
constexpr int Y0 = 48, RH = 34, V = 5;
void compose() {
  canvas.fillScreen(BG);
  hdr();
  int n = mesh::count();
  char b[160]; snprintf(b, sizeof(b), "%d %s", n, L("TOTAL", "УСЬОГО"));
  sub(L("ALL MESSAGES", "УСІ ПОВІДОМЛЕННЯ"), b);
  if (s_off > n - V) s_off = n - V; if (s_off < 0) s_off = 0;
  if (!n) {
    txt(L("nothing received yet", "ще нічого не прийшло"), 160, 118, fM, DIM, 0);
    txt(L("every text from the mesh shows up here", "сюди потрапляє кожен текст з мережі"), 160, 136, fS, DIM, 0);
  }
  for (int j = 0; j < V && s_off + j < n; j++) {
    mesh::Message m; if (!mesh::get(n - 1 - (s_off + j), m)) continue;     // newest first
    int y = Y0 + j * RH;
    cc(4, y, 312, RH - 3, 5, BG, DIM);
    char nm[16]; mesh::nodeName(m.from, nm, sizeof(nm));
    txt(nm, 10, y + 12, fS, AC);
    snprintf(b, sizeof(b), "%d dBm \xC2\xB7 %+d dB", m.rssi, m.snr); txt(b, 308, y + 12, fS, DIM, 1);
    snprintf(b, sizeof(b), "%s", m.text); fit(b, 296, fS);
    txt(b, 10, y + 25, fS, FG);
  }
  char r[16]; if (n) snprintf(r, sizeof(r), "%d-%d / %d", s_off + 1, s_off + V < n ? s_off + V : n, n); else r[0] = 0;
  foot(L("\xE2\x96\xB2\xE2\x96\xBC SCROLL", "\xE2\x96\xB2\xE2\x96\xBC ГОРТАТИ"), r);
}
void open() { s_off = 0; mesh::markAllRead(); }
void step(int d) { s_off += d; if (s_off < 0) s_off = 0; }
}  // namespace feed

// ================================================================= MIC + SPEAKER TEST (SETTINGS > SOUND)
namespace vtest {
int   s_sel = 0;                     // 0 RECORD 3 s, 1 PLAY AGAIN
int   s_state = 0;                   // 0 idle, 1 recording, 2 playing
int   s_peak = 0; float s_prog = 0;
void compose() {
  canvas.fillScreen(BG);
  hdr();
  sub(L("MIC + SPEAKER TEST", "ТЕСТ МІКРОФОНА І ДИНАМІКА"));
  txt(L("INMP441 microphone \xC2\xB7 MAX98357A speaker", "мікрофон INMP441 \xC2\xB7 динамік MAX98357A"), 160, 62, fS, DIM, 0);
  // level meter
  const int X = 20, Y = 78, WW = 280, HH = 22;
  canvas.drawRect(X, Y, WW, HH, DIM);
  int lv = s_state == 1 ? s_peak * (WW - 4) / 32767 : 0; if (lv > WW - 4) lv = WW - 4;
  canvas.fillRect(X + 2, Y + 2, lv, HH - 4, lv > (WW - 4) * 85 / 100 ? AC : FG);
  for (int k = 1; k < 10; k++) canvas.drawFastVLine(X + WW * k / 10, Y + HH, 3, DIM);
  // progress
  canvas.drawFastHLine(X, Y + 34, WW, DIM35);
  if (s_state) canvas.fillRect(X, Y + 33, (int)(WW * s_prog), 3, AC);
  const char* st = s_state == 1 ? L("RECORDING\xE2\x80\xA6 speak now", "ЗАПИС\xE2\x80\xA6 говоріть") : s_state == 2 ? L("PLAYING\xE2\x80\xA6", "ВІДТВОРЕННЯ\xE2\x80\xA6")
                 : audio::hasRecording() ? L("ready", "готово") : L("press RECORD and say something", "натисніть ЗАПИС і скажіть щось");
  txt(st, 160, 134, fM, s_state ? AC : FG, 0);
  const char* lb[2] = {L("RECORD 3 s", "ЗАПИС 3 с"), L("PLAY AGAIN", "ПРОГРАТИ ЩЕ")};
  for (int i = 0; i < 2; i++) {
    int x = i == 0 ? 20 : 166, y = 156; bool f = i == s_sel, dis = i == 1 && !audio::hasRecording();
    cc(x, y, 134, 30, 5, f ? FG30 : FG12, f ? AC : mix(DIM, AC, 0.4f), f ? 2 : 1);
    txt(lb[i], x + 67, y + 20, fM, dis ? DIM : (f ? AC : FG), 0);
  }
  foot(L("\xE2\x96\xB2\xE2\x96\xBC SELECT  \xE2\x8F\x8E START", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E ПОЧАТИ"), L("voice: bit/s", "голос: біт/с"));
}
void open() { s_sel = 0; s_state = 0; s_peak = 0; s_prog = 0; }
void step(int d) { if (!s_state) s_sel = ((s_sel + d) % 2 + 2) % 2; }
}  // namespace vtest

// ================================================================= DEVICE: components + firmware
namespace devinfo {
int s_sel = 0;                       // 0 COMPONENTS, 1 FIRMWARE, 2 ABOUT SICH
constexpr int ROWS = 3;
void compose() {
  canvas.fillScreen(BG);
  hdr();
  sub(L("DEVICE", "ПРИСТРІЙ"), "SICH-S3");
  const char* nm[ROWS] = {L("COMPONENTS", "КОМПОНЕНТИ"), L("FIRMWARE", "ПРОШИВКА"), L("ABOUT SICH", "ПРО SICH")};
  const char* sb[ROWS] = {L("what is on the board and whether it answers", "що стоїть на платі і чи воно відповідає"),
                          L("version, chip, memory, uptime", "версія, чип, пам'ять, час роботи"),
                          L("the project, the website, who makes it", "проєкт, сайт, хто робить")};
  for (int i = 0; i < ROWS; i++) {
    int y = 52 + i * 44; bool on = i == s_sel;
    if (on) cc(4, y, 312, 38, 5, FG12, AC, 1); else cc(4, y, 312, 38, 5, BG, DIM);
    txt(nm[i], 12, y + 16, fM, on ? AC : FG);
    txt(sb[i], 12, y + 31, fS, DIM);
    txt("\xE2\x80\xBA", 306, y + 23, fM, on ? AC : DIM, 1);
  }
  foot(L("\xE2\x96\xB2\xE2\x96\xBC SELECT  \xE2\x8F\x8E OPEN", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E ВІДКРИТИ"));
}
// one row: name, model, live state (ok = the part answers)
void row(int y, const char* what, const char* model, const char* state, bool ok) {
  txt(what, 8, y, fS, DIM);
  txt(model, 86, y, fS, FG);
  txt(state, 312, y, fS, ok ? AC : mix(DIM, AC, 0.5f), 1);
}
void components() {
  canvas.fillScreen(BG);
  hdr();
  sub(L("COMPONENTS", "КОМПОНЕНТИ"), "SICH-S3");
  char s[24]; int y = 60; const int D = 15;
  const char* OK = L("OK", "OK"); const char* NO = L("not found", "немає");
  row(y, "MCU", "ESP32-S3 N16R8", OK, true); y += D;
  row(y, L("Display", "Дисплей"), "ST7789V 2\" 320x240", OK, true); y += D;
  if (mesh::has868()) snprintf(s, sizeof(s), "%s", mesh::radioOk() ? L("on air", "в ефірі") : L("found \xC2\xB7 off", "є \xC2\xB7 вимк"));
  row(y, "LoRa 868", "E22-900M30S SX1262", mesh::has868() ? s : NO, mesh::has868()); y += D;
  row(y, "LoRa 433", "E22-400M30S SX1268", mesh::has433() ? L("found", "є") : NO, mesh::has433()); y += D;
  if (!gps::isEnabled()) snprintf(s, sizeof(s), "%s", L("off", "вимк"));
  else snprintf(s, sizeof(s), "%d %s", gps::sats(), L("sats", "суп."));
  row(y, "GPS", "HGLRC M100-5883", s, gps::isEnabled()); y += D;
  row(y, L("Compass", "Компас"), compass::available() ? compass::chipName() : "QMC5883L/P, IST8310", compass::available() ? (compass::calibrated() ? L("calibrated", "відкаліб.") : L("found", "є")) : NO, compass::available()); y += D;
  row(y, L("Knob", "Ручка"), "KY-040 + MCP23017", mcpx::present() ? OK : NO, mcpx::present()); y += D;
  row(y, L("Keyboard", "Клавіатура"), "M5Stack CardKB", keyboard::present() ? OK : NO, keyboard::present()); y += D;
  row(y, L("Audio", "Аудіо"), "INMP441 + MAX98357A", L("I2S", "I2S"), true); y += D;
  bool sd = sdcard::state() == sdcard::MOUNTED;
  if (sd) snprintf(s, sizeof(s), "%.1f GB", sdcard::totalBytes() / 1e9);
  row(y, "microSD", L("SPI, CS = GPIO0", "SPI, CS = GPIO0"), sd ? s : L("no card", "немає карти"), sd); y += D;
  { char sc[80]; snprintf(sc, sizeof(sc), "I2C: %s", compass::i2cScan()[0] ? compass::i2cScan() : L("nothing answered", "ніхто не відповів"));
    fit(sc, 304, fS); txt(sc, 8, y, fS, DIM); }
  foot(L("live: checked every second", "наживо: перевірка щосекунди"));
}
void firmware() {
  canvas.fillScreen(BG);
  hdr();
  sub(L("FIRMWARE", "ПРОШИВКА"), FW_VERSION);
  char v[48]; int y = 58; const int D = 13;
  auto line = [&](const char* k, const char* val) { txt(k, 8, y, fS, DIM); txt(val, 312, y, fS, FG, 1); y += D; };
  snprintf(v, sizeof(v), "SICH MESH %s", FW_VERSION); line(L("Version", "Версія"), v);
  snprintf(v, sizeof(v), "%s %s", __DATE__, __TIME__); line(L("Build", "Збірка"), v);
  snprintf(v, sizeof(v), "%s rev %d \xC2\xB7 %d MHz", ESP.getChipModel(), ESP.getChipRevision(), ESP.getCpuFreqMHz()); line(L("Chip", "Чип"), v);
  snprintf(v, sizeof(v), "%u MB flash \xC2\xB7 %u MB PSRAM", (unsigned)(ESP.getFlashChipSize() >> 20), (unsigned)(ESP.getPsramSize() >> 20)); line(L("Memory", "Пам'ять"), v);
  snprintf(v, sizeof(v), "%u KB %s \xC2\xB7 %u KB PSRAM", (unsigned)(ESP.getFreeHeap() >> 10), L("free", "вільно"), (unsigned)(ESP.getFreePsram() >> 10)); line(L("Free", "Вільно"), v);
  snprintf(v, sizeof(v), "%u KB / %u KB", (unsigned)(ESP.getSketchSize() >> 10), (unsigned)((ESP.getSketchSize() + ESP.getFreeSketchSpace()) >> 10)); line(L("App slot", "Слот програми"), v);
  uint32_t up = millis() / 1000;
  snprintf(v, sizeof(v), "%lu d %02lu:%02lu:%02lu", (unsigned long)(up / 86400), (unsigned long)(up / 3600 % 24), (unsigned long)(up / 60 % 60), (unsigned long)(up % 60)); line(L("Uptime", "Час роботи"), v);
  uint32_t pv = webpkg::version();
  if (pv) snprintf(v, sizeof(v), "v%u.%02u", (unsigned)(pv / 100), (unsigned)(pv % 100)); else snprintf(v, sizeof(v), "%s", L("not installed", "не встановлена"));
  line(L("Web panel", "Вебпанель"), v);
  snprintf(v, sizeof(v), "!%08x", (unsigned)mesh::nodeId()); line("Mesh ID", v);
  { char lc[96]; snprintf(lc, sizeof(lc), "%s", g_lastCrash[0] ? g_lastCrash : L("normal", "звичайний"));
    txt(L("Last restart", "Останній перезапуск"), 8, y, fS, DIM); fit(lc, 190, fS); txt(lc, 312, y, fS, g_lastCrash[0] ? AC : FG, 1); y += D; }
  if (g_dump1[0]) { char d1[64]; snprintf(d1, sizeof(d1), "%s", g_dump1); fit(d1, 304, fS); txt(d1, 8, y, fS, AC); y += D;
                    char d2[64]; snprintf(d2, sizeof(d2), "%s", g_dump2); fit(d2, 304, fS); txt(d2, 8, y, fS, AC); y += D; }
  foot("");                            // the website and who makes it: ABOUT SICH
}
}  // namespace devinfo

}  // namespace os
