// ============================================================
//  ui_scan.inc  -  THE AIR > LORA SCANNER: who else is on the air (scan.h)
//
//  NODES   the nodes of other networks: Meshtastic, MeshCore, LoRaWAN; a row opens its details
//  HEARD   the last packets, also the ones nobody here can read
//  CHANNELS every channel the scanner walks and how busy it was; a row = listen only there
//  BAND    868 + 433 / 433 / 868. On 868 the mesh pauses; 433 never touches the mesh.
//  SCAN / STOP  the scanner runs on the device from SCAN until STOP, here or in the phone app (op "scan"):
//  opening or leaving this screen, the screen asleep, the phone asleep or gone change nothing. Only an SOS
//  takes 868 back to the mesh while it lasts. After a restart it is off.
//  Included into main.cpp after ui_nav.inc.
// ============================================================
namespace os {
namespace scanui {

using namespace dv;                      // the list rows and detail panel of the developer pages
int  s_view = 0;                         // 0 NODES, 1 HEARD, 2 CHANNELS
int  s_bands = 0;                        // bit 0: 868, bit 1: 433 (0: off, as after a restart)
int  s_last = 3;                         // the bands chosen (SCAN starts those)
enum { F_BAND = 3, F_SCAN = 4, F_LIST = 5 };
int  s_focus = F_SCAN;                   // 0..2 the view buttons, then BAND, SCAN / STOP, the list
int  s_detail = -1;                      // NODES: the open row (followed by its node: the list re-sorts as packets come)
uint8_t s_detProto = 0; uint32_t s_detId = 0;
scan::Node (&s_ns)[scan::MAX_NODES] = psArray<scan::Node, scan::MAX_NODES>(); int s_nn = 0;   // this frame's copy of the nodes
void snap() {
  s_nn = scan::nodes(s_ns, scan::MAX_NODES);
  if (s_detail < 0) return;
  s_detail = -1;
  for (int i = 0; i < s_nn; i++) if (s_ns[i].proto == s_detProto && s_ns[i].id == s_detId) { s_detail = i; break; }
}
void openDetail(int i) {
  snap();
  if (i < 0 || i >= s_nn) { s_detail = -1; return; }
  s_detail = i; s_detProto = s_ns[i].proto; s_detId = s_ns[i].id;
}
Rows rows;
constexpr int Y0_ROWS = 74;

const char* bandText(int b) { return b == 3 ? "868+433" : (b == 2 ? "433" : (b == 1 ? "868" : L("OFF", "ВИМК"))); }
int bandsHere(int b) { if (!mesh::has433()) b &= 1; if (!mesh::has868()) b &= 2; return b; }

// the scanner runs on s_bands until turned off by hand; 868 (the mesh pauses) never while an SOS runs or its
// screen is open. Called from loop().
void tick() {
  int b = bandsHere(s_bands);
  if (sos::active() || g_screen == SCR_SOS) b &= ~1;
  if (scan::on(scan::B868) != (bool)(b & 1)) scan::setOn(scan::B868, b & 1);
  if (scan::on(scan::B433) != (bool)(b & 2)) scan::setOn(scan::B433, b & 2);
}
bool running() { return bandsHere(s_bands) != 0; }
// from the phone app: start on these bands (or change them), stop
void start(int bands) { s_bands = bands & 3; if (s_bands) s_last = s_bands; tick(); }
void stop() { s_bands = 0; scan::setFocus(scan::B868, -1); scan::setFocus(scan::B433, -1); tick(); }

void open() { s_detail = -1; s_focus = running() ? F_LIST : F_SCAN; rows.sel = 0; rows.off = 0; rows.vis = 5; rows.step = 29; tick(); }
void leave() { s_detail = -1; scan::setFocus(scan::B868, -1); scan::setFocus(scan::B433, -1); }

int listN() { return s_view == 0 ? s_nn : (s_view == 1 ? scan::heardCount() : scan::targetCount(scan::B868) + scan::targetCount(scan::B433)); }
// CHANNELS row i: which band and channel
void chanAt(int i, int& band, int& t) {
  int n868 = scan::targetCount(scan::B868);
  if (i < n868) { band = scan::B868; t = i; } else { band = scan::B433; t = i - n868; }
}

void ago(uint32_t ms, char* o, int n) {
  if (!ms) { snprintf(o, n, "--"); return; }
  uint32_t s = (millis() - ms) / 1000;
  if (s < 60) snprintf(o, n, "%lu %s", (unsigned long)s, L("s", "с"));
  else if (s < 3600) snprintf(o, n, "%lu %s", (unsigned long)(s / 60), L("min", "хв"));
  else snprintf(o, n, "%lu %s", (unsigned long)(s / 3600), L("h", "год"));
}
void idText(const scan::Node& nd, char* o, int n) {
  if (nd.proto == foreign::P_MESHTASTIC) snprintf(o, n, "!%08lx", (unsigned long)nd.id);
  else if (nd.proto == foreign::P_LORAWAN && nd.kind == foreign::K_LW_JOIN) snprintf(o, n, "%016llX", (unsigned long long)nd.eui);
  else snprintf(o, n, "%08lX", (unsigned long)nd.id);
}
void nodeTitle(const scan::Node& nd, char* o, int n) {
  if (nd.name[0]) snprintf(o, n, "%s", nd.name);
  else if (nd.proto == foreign::P_LORAWAN && nd.kind == foreign::K_LW_JOIN) snprintf(o, n, "DevEUI %016llX", (unsigned long long)nd.eui);
  else if (nd.proto == foreign::P_LORAWAN) snprintf(o, n, "DevAddr %08lX", (unsigned long)nd.id);
  else { char id[20]; idText(nd, id, sizeof(id)); snprintf(o, n, "%s", id); }
}
const char* kindText(const scan::Node& nd) {
  switch (nd.kind) {
    case foreign::K_MC_CHAT: return L("chat", "чат");
    case foreign::K_MC_REPEATER: return L("repeater", "ретранслятор");
    case foreign::K_MC_ROOM: return L("room", "кімната");
    case foreign::K_MC_SENSOR: return L("sensor", "датчик");
    case foreign::K_LW_JOIN: return L("joining", "приєднується");
    case foreign::K_LW_UP: return L("device", "пристрій");
    default:
      if (nd.proto != foreign::P_MESHTASTIC) return "";
      if (nd.defaultKey) return L("default channel", "стандартний канал");
      return nd.direct ? L("direct message", "особисте повідомлення") : L("private channel", "приватний канал");
  }
}
// "MT LongFast · 869.525" (a LoRaWAN label already has its frequency and SF)
void chanText(int band, int t, char* o, int n) {
  const scan::Target& tg = scan::target(band, t);
  if (tg.proto == foreign::P_LORAWAN) { snprintf(o, n, "%s", tg.label); return; }
  char f[16]; snprintf(f, sizeof(f), "%.4f", tg.freq); int k = strlen(f); while (k > 0 && f[k - 1] == '0') f[--k] = 0;
  snprintf(o, n, "%s \xC2\xB7 %s", tg.label, f);
}

void header() {
  hdr();
  char r[32];
  if (scan::on(scan::B868)) snprintf(r, sizeof(r), "%s", L("mesh paused", "меш на паузі"));
  else if (!running()) snprintf(r, sizeof(r), "%s", L("off", "вимкнено"));
  else snprintf(r, sizeof(r), "%s", L("mesh works", "меш працює"));
  sub(L("LORA SCANNER", "СКАНЕР LORA"), r);
  static const char* V_EN[3] = {"NODES", "HEARD", "CHANNELS"}; static const char* V_UA[3] = {"ВУЗЛИ", "ЕФІР", "КАНАЛИ"};
  static const int BX[3] = {4, 64, 116}, BW[3] = {58, 50, 66};
  for (int i = 0; i < 3; i++) fbtn(BX[i], 47, BW[i], 20, g_ua ? V_UA[i] : V_EN[i], s_focus == i, s_view == i);
  bool none = !bandsHere(3);
  int b = bandsHere(running() ? s_bands : s_last); if (!b) b = bandsHere(3);
  fbtn(186, 47, 64, 20, none ? "--" : bandText(b), s_focus == F_BAND, false, none || bandsHere(3) != 3);
  fbtn(254, 47, 62, 20, running() ? L("STOP", "СТОП") : L("SCAN", "СКАН"), s_focus == F_SCAN, running(), none);
}

void composeNodes() {
  int cw = rowsW(rows); bool lf = s_focus == F_LIST;
  for (int j = 0; j < rows.vis; j++) {
    int i = rows.off + j, y = Y0_ROWS + j * rows.step;
    if (i >= rows.n) break;
    const scan::Node& nd = s_ns[i];
    rowCard(rows, y, i, lf && s_detail < 0, i == s_detail);
    canvas.drawRect(8, y + 5, 22, 13, nd.proto == foreign::P_MESHTASTIC ? AC : FG);
    txt(foreign::protoTag(nd.proto), 19, y + 15, fS, nd.proto == foreign::P_MESHTASTIC ? AC : FG, 0);
    char t[48]; nodeTitle(nd, t, sizeof(t)); fit(t, 150, fS);
    txt(t, 36, y + 11, fS, FG);
    char s2[48]; snprintf(s2, sizeof(s2), "%s%s", kindText(nd), nd.hasPos ? L(" \xC2\xB7 position", " \xC2\xB7 позиція") : ""); fit(s2, 150, fS);
    txt(s2, 36, y + 22, fS, DIM);
    char v[16]; snprintf(v, sizeof(v), "%d", nd.rssi); txt(v, 236, y + 11, fS, nd.rssi > -100 ? FG : DIM, 1);
    ago(nd.lastMs, v, sizeof(v)); txt(v, cw - 4, y + 11, fS, DIM, 1);
    snprintf(v, sizeof(v), "x%lu", (unsigned long)nd.count); txt(v, cw - 4, y + 22, fS, DIM, 1);
  }
}
void composeHeard() {
  int cw = rowsW(rows); bool lf = s_focus == F_LIST;
  for (int j = 0; j < rows.vis; j++) {
    int i = rows.off + j, y = Y0_ROWS + j * rows.step;
    if (i >= rows.n) break;
    scan::Heard h; if (!scan::heard(i, h)) continue;
    rowCard(rows, y, i, lf, false);
    bool known = h.f.proto != foreign::P_LORA;
    canvas.drawRect(8, y + 5, 22, 13, known ? FG : AC);
    txt(foreign::protoTag(h.f.proto), 19, y + 15, fS, known ? FG : AC, 0);
    char t[48];
    if (!known) snprintf(t, sizeof(t), "%s", L("LoRa, not read", "LoRa, не розібрано"));
    else {
      scan::Node nd;
      if (h.f.id && scan::nodeById(h.f.proto, h.f.id, nd)) nodeTitle(nd, t, sizeof(t));
      else if (h.f.id) snprintf(t, sizeof(t), "%08lX", (unsigned long)h.f.id);
      else snprintf(t, sizeof(t), "%s", foreign::protoName(h.f.proto));
    }
    fit(t, 150, fS); txt(t, 36, y + 11, fS, FG);
    const char* w = foreign::whatName(h.f, g_ua);
    char c[48]; chanText(h.band, h.target, c, sizeof(c));
    char s2[64]; snprintf(s2, sizeof(s2), "%s%s%s", w ? w : "", w ? " \xC2\xB7 " : "", c); fit(s2, 196, fS);
    txt(s2, 36, y + 22, fS, DIM);
    char v[16]; snprintf(v, sizeof(v), "%d", h.rssi); txt(v, 236, y + 11, fS, h.rssi > -100 ? FG : DIM, 1);
    ago(h.ms, v, sizeof(v)); txt(v, cw - 4, y + 11, fS, DIM, 1);
  }
}
void composeChannels() {
  int cw = rowsW(rows); bool lf = s_focus == F_LIST;
  for (int j = 0; j < rows.vis; j++) {
    int i = rows.off + j, y = Y0_ROWS + j * rows.step;
    if (i >= rows.n) break;
    int band, t; chanAt(i, band, t);
    scan::Activity a = scan::activity(band, t);
    bool foc = scan::focus(band) == t, on = scan::on(band);
    rowCard(rows, y, i, lf, foc);
    char c[48]; chanText(band, t, c, sizeof(c)); fit(c, 190, fS);
    txt(c, 8, y + 11, fS, !on ? DIM : (a.lastMs ? AC : FG));
    char s2[48];
    if (foc) snprintf(s2, sizeof(s2), "%s", L("listening only here", "слухаю лише тут"));
    else if (!on) snprintf(s2, sizeof(s2), "%s %s", band == scan::B868 ? "868" : "433", L("is off", "вимкнено"));
    else snprintf(s2, sizeof(s2), "CAD %lu \xC2\xB7 %s %lu", (unsigned long)a.cad, L("packets", "пакетів"), (unsigned long)a.pkts);
    txt(s2, 8, y + 22, fS, DIM);
    char v[16];
    if (a.pkts) { snprintf(v, sizeof(v), "%d", a.rssi); txt(v, 236, y + 11, fS, FG, 1); }
    ago(a.lastMs, v, sizeof(v)); txt(v, cw - 4, y + 11, fS, DIM, 1);
  }
}

void composeDetail() {
  if (s_detail < 0 || s_detail >= s_nn) { s_detail = -1; return; }
  const scan::Node& nd = s_ns[s_detail];
  char t[64], a[40], b[40], c[24], e[24];
  nodeTitle(nd, a, sizeof(a));
  if (nd.shortName[0]) snprintf(t, sizeof(t), "%s \xC2\xB7 %s (%s)", foreign::protoName(nd.proto), a, nd.shortName);
  else snprintf(t, sizeof(t), "%s \xC2\xB7 %s", foreign::protoName(nd.proto), a);
  detailPanel(70, t);
  idText(nd, a, sizeof(a));
  kv(6, 106, "ID", a, FG, 150);
  kv(160, 106, L("KIND", "ТИП"), kindText(nd), FG, 150);
  snprintf(a, sizeof(a), "%d dBm", nd.rssi); snprintf(b, sizeof(b), "%.1f dB", nd.snr);
  if (nd.hops >= 0) snprintf(c, sizeof(c), "%d", nd.hops); else snprintf(c, sizeof(c), "?");
  snprintf(e, sizeof(e), "%lu", (unsigned long)nd.count);
  kv(6, 134, "RSSI", a, FG, 72); kv(82, 134, "SNR", b, FG, 72); kv(158, 134, L("HOPS", "СТРИБКИ"), c, FG, 72); kv(234, 134, L("PACKETS", "ПАКЕТИ"), e, FG, 80);
  chanText(nd.band, nd.target, a, sizeof(a));
  ago(nd.lastMs, b, sizeof(b));
  if (nd.proto == foreign::P_MESHTASTIC) { char hh[60]; snprintf(hh, sizeof(hh), "%s \xC2\xB7 #%02X", a, nd.chHash); snprintf(a, sizeof(a), "%s", hh); }
  kv(6, 162, L("CHANNEL", "КАНАЛ"), a, FG, 226); kv(234, 162, L("LAST", "ОСТАННІЙ"), b, FG, 80);
  if (nd.hasPos) {
    snprintf(a, sizeof(a), "%.5f, %.5f", nd.latE7 / 1e7, nd.lonE7 / 1e7);
    double la, lo; float km, deg;
    if (myPos(la, lo)) { distBearing(la, lo, nd.latE7 / 1e7, nd.lonE7 / 1e7, km, deg); char dd[16]; distText(km, dd, sizeof(dd));
      snprintf(b, sizeof(b), "%s \xC2\xB7 %03d\xC2\xB0 %s", dd, (int)lroundf(deg) % 360, cardinal(deg)); }
    else snprintf(b, sizeof(b), "%s", L("no own GPS", "немає свого GPS"));
    kv(6, 190, L("POSITION", "ПОЗИЦІЯ"), a, FG, 150); kv(160, 190, L("FROM HERE", "ВІД НАС"), b, FG, 150);
  } else txt(L("no position in its packets", "у його пакетах немає позиції"), 6, 200, fS, DIM);
  foot(L("\xE2\x96\xB2\xE2\x96\xBC NEXT  \xE2\x8F\x8E CLOSE", "\xE2\x96\xB2\xE2\x96\xBC ДАЛІ  \xE2\x8F\x8E ЗАКРИТИ"), L("receive only", "лише прийом"));
}

void compose() {
  tick();
  snap();
  canvas.fillScreen(BG);
  header();
  rows.n = listN(); rows.fix();
  if (s_view == 0 && s_detail >= 0) { composeDetail(); return; }
  if (s_view == 0) composeNodes(); else if (s_view == 1) composeHeard(); else composeChannels();
  rowsBar(rows, Y0_ROWS);
  if (!rows.n) {
    if (!bandsHere(3)) txt(L("no LoRa module answers", "жоден LoRa-модуль не відповідає"), 160, 150, fS, AC, 0);
    else if (!running()) txt(L("the scanner is off: SCAN starts it", "сканер вимкнено: натисніть СКАН"), 160, 150, fS, DIM, 0);
    else {
      txt(s_view == 0 ? L("listening\xE2\x80\xA6 no other networks yet", "слухаю\xE2\x80\xA6 інших мереж ще не чути")
                      : L("listening\xE2\x80\xA6 nothing heard yet", "слухаю\xE2\x80\xA6 ще нічого не чути"), 160, 140, fS, DIM, 0);
      char b[48]; snprintf(b, sizeof(b), "%s: 868 %lu \xC2\xB7 433 %lu", L("rounds", "обходів"), (unsigned long)scan::sweeps(scan::B868), (unsigned long)scan::sweeps(scan::B433));
      txt(b, 160, 156, fS, DIM, 0);
    }
  }
  const char* hint = s_focus < 3 ? L("\xE2\x96\xB2\xE2\x96\xBC MOVE  \xE2\x8F\x8E SHOW", "\xE2\x96\xB2\xE2\x96\xBC ПЕРЕХІД  \xE2\x8F\x8E ПОКАЗАТИ")
                   : s_focus == F_BAND ? L("\xE2\x8F\x8E BAND: 868 PAUSES THE MESH", "\xE2\x8F\x8E ДІАПАЗОН: 868 СТАВИТЬ МЕШ НА ПАУЗУ")
                   : s_focus == F_SCAN ? (running() ? L("\xE2\x8F\x8E STOP: THE MESH COMES BACK", "\xE2\x8F\x8E СТОП: МЕШ ПОВЕРТАЄТЬСЯ")
                                                    : L("\xE2\x8F\x8E SCAN: RUNS UNTIL STOP", "\xE2\x8F\x8E СКАН: ПРАЦЮЄ ДО СТОП"))
                   : s_view == 2 ? L("\xE2\x96\xB2\xE2\x96\xBC ROW  \xE2\x8F\x8E LISTEN ONLY HERE", "\xE2\x96\xB2\xE2\x96\xBC РЯДОК  \xE2\x8F\x8E СЛУХАТИ ЛИШЕ ТУТ")
                   : s_view == 0 ? L("\xE2\x96\xB2\xE2\x96\xBC ROW  \xE2\x8F\x8E DETAILS", "\xE2\x96\xB2\xE2\x96\xBC РЯДОК  \xE2\x8F\x8E ДЕТАЛІ")
                                 : L("\xE2\x96\xB2\xE2\x96\xBC ROW", "\xE2\x96\xB2\xE2\x96\xBC РЯДОК");
  char pos[16]; snprintf(pos, sizeof(pos), "%d", rows.n);
  foot(hint, pos);
}

// the buttons above, then the list: one detent at a time
void step(int d) {
  snap();
  if (s_detail >= 0) { openDetail(clampi(s_detail + d, 0, s_nn - 1)); rows.n = listN(); rows.sel = s_detail < 0 ? 0 : s_detail; rows.fix(); return; }
  rows.n = listN();
  for (int k = d < 0 ? -d : d, u = d < 0 ? -1 : 1; k > 0; k--) {
    if (s_focus < F_LIST) { if (s_focus + u > F_LIST) break; s_focus = clampi(s_focus + u, 0, F_LIST); if (s_focus == F_LIST) { rows.sel = 0; rows.fix(); } continue; }
    if (u < 0 && rows.sel == 0) { s_focus = F_SCAN; continue; }
    rows.sel += u; rows.fix();
  }
}
void press() {
  if (s_detail >= 0) { s_detail = -1; return; }
  if (s_focus < 3) { if (s_view != s_focus) { s_view = s_focus; rows.sel = 0; rows.off = 0; } buzzer::click(); return; }
  if (s_focus == F_BAND) {                                // 868+433 > 433 > 868 > ... (applied now if running)
    if (bandsHere(3) != 3) { buzzer::error(); return; }   // one module (or none): nothing to choose
    int b = bandsHere(running() ? s_bands : s_last); if (!b) b = 3;
    b = b == 3 ? 2 : (b == 2 ? 1 : 3);
    s_last = b; if (running()) s_bands = b;
    scan::setFocus(scan::B868, -1); scan::setFocus(scan::B433, -1);
    tick(); buzzer::click(); return;
  }
  if (s_focus == F_SCAN) {
    if (!bandsHere(3)) { buzzer::error(); return; }
    if (running()) stop();
    else { s_bands = bandsHere(s_last) ? s_last : bandsHere(3); tick(); }
    buzzer::click(); return;
  }
  if (!rows.n) return;
  if (s_view == 0) { openDetail(rows.sel); buzzer::click(); return; }
  if (s_view == 2) {
    int band, t; chanAt(rows.sel, band, t);
    if (!scan::on(band)) { buzzer::error(); return; }
    scan::setFocus(band, scan::focus(band) == t ? -1 : t);
    buzzer::click();
  }
}
// back: the detail closes first
bool back() { if (s_detail >= 0) { s_detail = -1; return true; } return false; }

}  // namespace scanui
}  // namespace os
