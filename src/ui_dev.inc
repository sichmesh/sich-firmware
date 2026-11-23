// ============================================================
//  ui_dev.inc  -  DEVELOPER screens of SICH OS, S3 version (320 x 240, knob + CardKB)
//
//  UNLOCK (code bound to this node id), the tool list, SNIFFER, LINK TEST,
//  WI-FI SCAN, BLE SCAN, SITE SURVEY. The work itself is in devtools.cpp and
//  lora_mesh (sniffer); this file draws and maps the knob / keys.
//  Passive / own-network tools only.
//
//  Controls (every tool): turn = move the focus (buttons first, then the list),
//  press = act on the focused thing (open a row's details, start / stop, toggle),
//  hold (or Esc) = back: closes an open detail first (main.cpp handleBack).
//  While a detail is open, turning steps to the next / previous row.
//  Included by main.cpp after ui_map.inc (SURVEY draws on the offline map).
// ============================================================

namespace os {
namespace dv {

// ---------------------------------------------------------------- shared
constexpr int CB = 218;                                     // last content row (the footer starts at 221)

// a list with a selected row, `vis` rows of `step` px
struct Rows {
  int off = 0, sel = 0, n = 0;
  int vis = 5, step = 26;
  void fix() {
    if (sel > n - 1) sel = n - 1; if (sel < 0) sel = 0;
    if (sel < off) off = sel; if (sel > off + vis - 1) off = sel - vis + 1;
    if (off > n - vis) off = n - vis; if (off < 0) off = 0;
  }
};
void rowsBar(Rows& r, int y0) {
  if (r.n <= r.vis) return;
  int Hh = r.vis * r.step - 2, th = Hh * r.vis / r.n, ty = y0 + (Hh - th) * r.off / (r.n - r.vis);
  canvas.fillRect(309, y0, 4, Hh, DIM35); canvas.fillRect(309, ty, 4, th, FG);
}
int rowsW(const Rows& r) { return r.n > r.vis ? 302 : 312; }  // card width (room for the bar)
// one list card; the chosen one (when the list has the focus) is filled + outlined
void rowCard(const Rows& r, int y, int i, bool listFocus, bool open) {
  bool sel = listFocus && i == r.sel;
  int h = r.step - 2, cw = rowsW(r);
  cc(4, y, cw, h, 4, open ? FG14 : (sel ? FG12 : BG), open || sel ? AC : DIM, sel ? 2 : 1);
}
// a small button with the knob focus
void fbtn(int x, int y, int w, int h, const char* l, bool focus, bool lit = false, bool off = false) {
  cc(x, y, w, h, 4, focus ? FG30 : (lit ? FG20 : (off ? BG : FG12)), focus ? AC : (off ? DIM35 : mix(DIM, AC, 0.4f)), focus ? 2 : 1);
  char b[28]; snprintf(b, sizeof(b), "%s", l); fit(b, w - 6, fS);
  txt(b, x + w / 2, y + h / 2 + 5, fS, focus ? AC : (off ? DIM : FG), 0);
}
// two-part switch (LIST / RADAR ...): the lit part is the current one, the outline is the knob focus
void seg2(int x, int y, int w1, int w2, const char* a, const char* b, bool second, bool focus) {
  cc(x, y, w1, 20, 4, second ? BG : FG20, second ? DIM : AC);
  txt(a, x + w1 / 2, y + 14, fS, second ? DIM : AC, 0);
  cc(x + w1 + 2, y, w2, 20, 4, second ? FG20 : BG, second ? AC : DIM);
  txt(b, x + w1 + 2 + w2 / 2, y + 14, fS, second ? AC : DIM, 0);
  if (focus) ccLine(x - 2, y - 2, w1 + w2 + 6, 24, 5, AC, 1);
}
// "a3:f2:..:01"
void macText(const uint8_t* m, char* o, int n) { snprintf(o, n, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]); }
// the overlay with details: dark panel from y0 down to the footer line, hazard stripe on top
void detailPanel(int y0, const char* title) {
  canvas.fillRect(0, y0, W, FOOT_Y - y0, BG);
  canvas.drawFastHLine(0, y0, W, AC); canvas.drawFastHLine(0, y0 + 1, W, AC);
  hazard(y0 + 2, 3);
  char t[48]; snprintf(t, sizeof(t), "%s", title); fit(t, 280, fM);
  txt(t, 6, y0 + 20, fM, AC);
  txt("\xE2\x9C\x95", 314, y0 + 19, fS, AC, 1);
}
void kv(int x, int y, const char* k, const char* v, uint16_t vc = FG, int maxw = 96) {
  txt(k, x, y, fS, DIM);
  char b[48]; snprintf(b, sizeof(b), "%s", v); fit(b, maxw, fS);
  txt(b, x, y + 13, fS, vc);
}
// a ring that fills (scan progress)
void ring(float f, const char* line) {
  const int CX = 160, CY = 128;
  canvas.drawCircle(CX, CY, 30, DIM); canvas.drawCircle(CX, CY, 29, DIM);
  if (f > 0) canvas.fillArc(CX, CY, 31, 28, -90, -90 + 360 * (f > 1 ? 1 : f), AC);
  char p[8]; snprintf(p, sizeof(p), "%d%%", (int)(100 * (f > 1 ? 1 : f)));
  txt(p, CX, CY + 6, fM, AC, 0);
  char l[64]; snprintf(l, sizeof(l), "%s", line); fit(l, 308, fS);
  txt(l, CX, 184, fS, DIM, 0);
}
// a centred two-line note in the content area
void note2(const char* a, const char* b, uint16_t ca = FG) {
  char x[64]; snprintf(x, sizeof(x), "%s", a); fit(x, 308, fM); txt(x, 160, 128, fM, ca, 0);
  char y[80]; snprintf(y, sizeof(y), "%s", b); fit(y, 308, fS); txt(y, 160, 148, fS, DIM, 0);
}
int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
// a maker we could not name: unknown, or the list is not on the card (sich/vendors.bin)
const char* unknownMaker() { return dev::vendorsWhy()[0] ? "no maker list" : "unknown"; }

// ================================================================ DEVELOPER TOOLS: turn on
//  reached with 7 presses on SETTINGS > ABOUT; press = turn on, hold = back
namespace unlock {
void open() {}
void compose() {
  canvas.fillScreen(BG);
  hdr();
  sub(L("DEVELOPER TOOLS", "ІНСТРУМЕНТИ РОЗРОБНИКА"));
  txt(L("Turn on?", "Увімкнути?"), 160, 104, fL, FG, 0);
  txt("SNIFFER \xC2\xB7 LINK TEST \xC2\xB7 WI-FI \xC2\xB7 BLE \xC2\xB7 SURVEY", 160, 136, fS, DIM, 0);
  foot(L("\xE2\x8F\x8E TURN ON   HOLD = BACK", "\xE2\x8F\x8E УВІМКНУТИ   УТРИМ. = НАЗАД"));
}
int tap(int, int) { return 0; }             // (touch build only)
}  // namespace unlock

// ================================================================ tool list
namespace tools {
constexpr int N = 5;
int sel = 0;
const char* name(int i) { static const char* T[N] = {"SNIFFER", "LINK TEST", "WI-FI SCAN", "BLE SCAN", "SITE SURVEY"}; return T[i]; }
const char* info(int i) {
  switch (i) {
    case 0: return L("LoRa packet monitor \xC2\xB7 RX only", "монітор LoRa-пакетів \xC2\xB7 лише прийом");
    case 1: return L("ping RTT \xC2\xB7 delivery \xC2\xB7 signal both ways", "RTT пінгу \xC2\xB7 доставка \xC2\xB7 сигнал");
    case 2: return L("2.4 GHz access points \xC2\xB7 passive", "точки доступу 2.4 ГГц \xC2\xB7 пасивно");
    case 3: return L("Bluetooth LE devices \xC2\xB7 listen only", "пристрої Bluetooth LE \xC2\xB7 лише слухати");
    default: return L("own-network coverage walk \xC2\xB7 GPS + ping", "покриття своєї мережі \xC2\xB7 GPS + пінг");
  }
}
void compose() {
  canvas.fillScreen(BG);
  hdr();
  sub("DEVELOPER", L("passive tools", "пасивні інструменти"));
  for (int i = 0; i < N; i++) {
    int y = 47 + i * 34; bool on = i == sel;
    cc(4, y, 312, 31, 5, on ? FG12 : BG, on ? AC : DIM, on ? 2 : 1);
    txt(name(i), 12, y + 14, fM, on ? AC : FG);
    char t[64]; snprintf(t, sizeof(t), "%s", info(i)); fit(t, 280, fS);
    txt(t, 12, y + 27, fS, DIM);
    txt("\xE2\x80\xBA", 308, y + 20, fM, on ? AC : DIM, 1);
  }
  foot(L("\xE2\x96\xB2\xE2\x96\xBC SELECT  \xE2\x8F\x8E OPEN", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E ВІДКРИТИ"));
}
int rowAt(int, int) { return -1; }          // (touch build only)
}  // namespace tools

// ================================================================ SNIFFER
//  focus: 0 START/STOP, 1 FILTER, 2 the packet list
namespace snif {
Rows rows;
bool s_run = true;
int  s_filt = 0;
int  s_focus = 2;
const char* const FILT[] = {"ALL", "MINE", "TEXT", "VOICE", "POS"};
mesh::SniffPkt (&s_shown)[64] = psArray<mesh::SniffPkt, 64>(); int s_shownN = 0;              // what the list shows (frozen while paused)
int  s_detail = -1;                                          // index into s_shown
uint32_t s_seenTotal = 0;
constexpr int Y0 = 90;

const char* typeOf(const mesh::SniffPkt& k) {
  if (!k.crcOk) return "CRC";
  if (!k.hdr) return "FOREIGN";
  if (k.type < 0) return "ENC";
  switch (k.type) {
    case mesh::T_TEXT: return "TEXT"; case mesh::T_POS: return "POS"; case mesh::T_NODE: return "INFO"; case mesh::T_ACK: return "ACK";
    case mesh::T_TELE: return "TELE"; case mesh::T_TRACE: return "TRACE";
    case mesh::T_APP: return k.voice ? "VOICE" : "SICH";
  }
  static char b[8]; snprintf(b, sizeof(b), "T%d", k.type); return b;
}
bool pass(const mesh::SniffPkt& k) {
  uint32_t me = mesh::nodeId();
  switch (s_filt) {
    case 1: return k.hdr && (k.from == me || k.to == me);
    case 2: return k.type == mesh::T_TEXT;
    case 3: return k.voice;
    case 4: return k.type == mesh::T_POS;
    default: return true;
  }
}
void refill() {
  s_shownN = 0;
  for (int i = 0; i < mesh::sniffCount() && s_shownN < 64; i++) {
    mesh::SniffPkt k; if (mesh::sniffGet(i, k) && pass(k)) s_shown[s_shownN++] = k;
  }
  rows.n = s_shownN; rows.fix();
  s_seenTotal = mesh::sniffTotal();
}
void refresh() { if (s_run && s_detail < 0) refill(); }       // paused / a packet is open: the list holds still
void timeText(const mesh::SniffPkt& k, char* o) {
  if (k.utc) { struct tm m; gps::toLocal((time_t)k.utc, m); snprintf(o, 10, "%02d:%02d:%02d", m.tm_hour, m.tm_min, m.tm_sec); }
  else { uint32_t s = k.ms / 1000; snprintf(o, 10, "+%02lu:%02lu", (unsigned long)(s / 60 % 100), (unsigned long)(s % 60)); }
}
void who(uint32_t id, char* o, int n) { if (id == mesh::nodeId()) snprintf(o, n, "%s", sn()); else mesh::nodeName(id, o, n); }
void open() { s_detail = -1; rows.off = 0; rows.sel = 0; s_focus = 2; rows.vis = 5; rows.step = 26; }
void compose() {
  refresh();
  canvas.fillScreen(BG);
  hdr();
  char f[16]; snprintf(f, sizeof(f), "%.3f", mesh::freqMHz());
  int k = strlen(f); while (k > 0 && f[k - 1] == '0') f[--k] = 0; if (k > 0 && f[k - 1] == '.') f[--k] = 0;
  char sb[48]; snprintf(sb, sizeof(sb), "%s MHz \xC2\xB7 SF%d \xC2\xB7 BW%d", f, mesh::sf(), (int)mesh::bwKHz());
  sub("SNIFFER", mesh::radioOk() ? sb : L("LoRa is off", "LoRa вимкнено"));
  char n[16];
  txt("RX", 6, 62, fS, DIM); snprintf(n, sizeof(n), "%lu", (unsigned long)mesh::sniffTotal()); txt(n, 22, 63, fM, FG);
  txt("CRC", 84, 62, fS, DIM); snprintf(n, sizeof(n), "%lu", (unsigned long)mesh::sniffCrcErrors()); txt(n, 106, 63, fM, mesh::sniffCrcErrors() ? AC : FG);
  fbtn(176, 47, 62, 20, s_run ? "STOP" : "START", s_focus == 0, s_run);
  char fl[16]; snprintf(fl, sizeof(fl), "\xE2\x96\xBC %s", FILT[s_filt]);
  fbtn(242, 47, 74, 20, fl, s_focus == 1);
  canvas.fillRect(4, 72, 312, 15, PN);
  txt("TIME", 8, 83, fS, DIM); txt(L("SRC > DST", "ВІД > КОМУ"), 62, 83, fS, DIM); txt("TYPE", 204, 83, fS, DIM);
  txt("RSSI", 250, 83, fS, DIM); txt("LEN", 312, 83, fS, DIM, 1);
  int cw = rowsW(rows);
  bool lf = s_focus == 2;
  for (int j = 0; j < rows.vis; j++) {
    int i = rows.off + j, y = Y0 + j * rows.step;
    if (i >= rows.n) { cc(4, y, cw, rows.step - 2, 4, BG, DIM35); continue; }
    rowCard(rows, y, i, lf && s_detail < 0, i == s_detail);
    const mesh::SniffPkt& p = s_shown[i];
    char t[12]; timeText(p, t);
    txt(t, 8, y + 11, fS, p.hdr ? FG : DIM);
    char sq[16]; snprintf(sq, sizeof(sq), "#%lu", (unsigned long)p.seq); txt(sq, 8, y + 22, fS, DIM);
    char line[64], a[26], b[26];
    if (p.hdr) { who(p.from, a, sizeof(a)); who(p.to, b, sizeof(b)); snprintf(line, sizeof(line), "%s \xE2\x80\xBA %s", a, b); }
    else snprintf(line, sizeof(line), "%s", p.crcOk ? L("not a mesh packet", "не меш-пакет") : L("damaged (CRC)", "пошкоджений (CRC)"));
    fit(line, 136, fS);
    txt(line, 62, y + 11, fS, (s_run && i == 0) ? AC : FG);
    char sub2[40];
    if (p.hdr) {
      char h[12]; if (p.hops == 0xFF) snprintf(h, sizeof(h), "hop ?"); else snprintf(h, sizeof(h), "hop %d", p.hops + 1);
      snprintf(sub2, sizeof(sub2), "%s%s", h, p.hdr && p.type < 0 ? L(" \xC2\xB7 encrypted", " \xC2\xB7 шифровано") : "");
    } else snprintf(sub2, sizeof(sub2), "%s", L("foreign", "чужий"));
    fit(sub2, 136, fS);
    txt(sub2, 62, y + 22, fS, DIM);
    const char* ty = typeOf(p);
    bool hot = !p.crcOk || !p.hdr;
    canvas.drawRect(202, y + 3, 42, 12, hot ? AC : DIM);
    txt(ty, 223, y + 13, fS, hot ? AC : FG, 0);
    char v[12]; snprintf(v, sizeof(v), "%d", p.rssi); txt(v, 250, y + 11, fS, p.rssi > -95 ? FG : DIM);
    snprintf(v, sizeof(v), "%.1f", p.snr); txt(v, 250, y + 22, fS, DIM);
    snprintf(v, sizeof(v), "%d", p.len); txt(v, cw - 2, y + 11, fS, FG, 1);
  }
  rowsBar(rows, Y0);
  if (!rows.n) txt(mesh::radioOk() ? L("listening\xE2\x80\xA6 no packets yet", "слухаю\xE2\x80\xA6 пакетів ще немає") : L("LoRa is off: Settings > RADIO", "LoRa вимкнено: Налаштування > РАДІО"), 160, 154, fS, DIM, 0);
  if (s_detail >= 0 && s_detail < s_shownN) {
    const mesh::SniffPkt& p = s_shown[s_detail];
    char t[48]; snprintf(t, sizeof(t), "PACKET #%lu \xC2\xB7 %s", (unsigned long)p.seq, typeOf(p));
    detailPanel(70, t);
    char a[26], b[26], c[16], d[16];
    if (p.hdr) {
      who(p.from, a, sizeof(a)); who(p.to, b, sizeof(b));
      if (p.hops == 0xFF) snprintf(c, sizeof(c), "? (left %d)", p.hopLimit); else snprintf(c, sizeof(c), "%d (left %d)", p.hops + 1, p.hopLimit);
      snprintf(d, sizeof(d), "%08lX", (unsigned long)p.id);
      kv(6, 128, "FROM", a, FG, 72); kv(82, 128, "TO", b, FG, 72); kv(158, 128, "HOP", c, FG, 72); kv(234, 128, "ID", d, FG, 80);
    }
    snprintf(a, sizeof(a), "%d dBm", p.rssi); snprintf(b, sizeof(b), "%.1f dB", p.snr); snprintf(c, sizeof(c), "%d B", p.len);
    kv(6, 156, "RSSI", a, FG, 72); kv(82, 156, "SNR", b, FG, 72); kv(158, 156, "LEN", c, FG, 72); kv(234, 156, "CRC", p.crcOk ? "OK" : "FAIL", p.crcOk ? FG : AC, 80);
    txt("PAYLOAD", 6, 188, fS, DIM);
    if (p.hdr && p.type < 0) txt(L("encrypted \xC2\xB7 not decoded", "шифровано \xC2\xB7 не розшифровано"), 314, 188, fS, DIM, 1);
    else if (!p.hdr) txt(L("foreign \xC2\xB7 not decoded", "чужий \xC2\xB7 не розібрано"), 314, 188, fS, DIM, 1);
    for (int l = 0; l < 2; l++) {
      char hx[64] = ""; int o = 0;
      for (int q = l * 16; q < l * 16 + 16 && q < p.rawN; q++) o += snprintf(hx + o, sizeof(hx) - o, "%02X ", p.raw[q]);
      if (o) txt(hx, 6, 202 + l * 13, fS, FG);
    }
    foot(L("\xE2\x96\xB2\xE2\x96\xBC NEXT  \xE2\x8F\x8E CLOSE", "\xE2\x96\xB2\xE2\x96\xBC ДАЛІ  \xE2\x8F\x8E ЗАКРИТИ"), s_run ? "LIVE" : L("PAUSED", "ПАУЗА"));
    return;
  }
  foot(L("\xE2\x96\xB2\xE2\x96\xBC ROW  \xE2\x8F\x8E DETAILS \xC2\xB7 RX only", "\xE2\x96\xB2\xE2\x96\xBC РЯДОК  \xE2\x8F\x8E ДЕТАЛІ \xC2\xB7 прийом"), s_run ? "LIVE" : L("PAUSED", "ПАУЗА"));
}
void step(int d) {
  if (s_detail >= 0) { s_detail = clampi(s_detail + d, 0, s_shownN - 1); rows.sel = s_detail; rows.fix(); return; }
  if (s_focus < 2) { s_focus = clampi(s_focus + d, 0, 2); if (s_focus == 2) { rows.sel = 0; rows.fix(); } return; }
  if (d < 0 && rows.sel == 0) { s_focus = 1; return; }
  rows.sel += d; rows.fix();
}
void press() {
  if (s_detail >= 0) { s_detail = -1; return; }
  if (s_focus == 0) { s_run = !s_run; if (s_run) { rows.off = 0; rows.sel = 0; } return; }
  if (s_focus == 1) { s_filt = (s_filt + 1) % 5; rows.off = 0; rows.sel = 0; refill(); return; }
  if (rows.n) { s_detail = rows.sel; } else buzzer::error();
}
bool onTouch(const touch::Gesture&) { return false; }        // (touch build only)
bool changed() { return s_run && s_detail < 0 && mesh::sniffTotal() != s_seenTotal; }
}  // namespace snif

// ================================================================ LINK TEST
//  focus: 0 TEST / SWEEP, 1 PEER, 2 COUNT, 3 START / STOP (TEST only; PEER / COUNT not while it runs)
namespace link {
bool s_sweep = false;
int  s_cntI = 2;
int  s_focus = 3;
uint32_t s_peerId = 0;                                         // the chosen node (the list order changes as nodes are heard)
const int CNT[] = {5, 10, 20, 50, 100};
NV (&s_nv)[24] = psArray<NV, 24>(); int s_n = 0;
int peerIndex() { for (int i = 0; i < s_n; i++) if (s_nv[i].id == s_peerId) return i; return -1; }
void refreshPeers() { s_n = nodes(s_nv, 24, 24UL * 3600 * 1000); if (peerIndex() < 0) s_peerId = s_n ? s_nv[0].id : 0; }
uint32_t peer() { return dev::linkRunning() ? dev::linkPeer() : s_peerId; }
// packet of one ping on the air: header 16 + Data(portnum, empty payload, want_response) ~ 22 B
uint32_t airMs() { return mesh::airtimeMs(22); }
void stats(float& avg, int& mn, int& mx, float& jit, float& dn, float& up, bool& hasUp, int& lost) {
  int k = 0; double s = 0, s2 = 0; mn = 0; mx = 0; dn = 0; up = 0; hasUp = false; lost = 0; int nu = 0;
  int done = dev::linkSent() - (dev::linkWaiting() ? 1 : 0);
  for (int i = 0; i < done; i++) {
    int r = dev::linkRtt(i);
    if (r <= 0) { if (r == 0) lost++; continue; }
    s += r; s2 += (double)r * r; k++;
    if (!mn || r < mn) mn = r;
    if (r > mx) mx = r;
    dn += dev::linkRssi(i);
    if (dev::linkHasUp(i)) { up += dev::linkUp(i); nu++; }
  }
  avg = k ? s / k : 0; jit = k > 1 ? sqrt(fmax(0, s2 / k - (s / k) * (s / k))) : 0; dn = k ? dn / k : 0;
  if (nu) { up /= nu; hasUp = true; }
}
void composeTest() {
  // parameters: PEER and COUNT change with the knob; SIZE, SF, PWR are the current radio settings
  char v[5][26];
  if (peer()) mesh::nodeName(peer(), v[0], sizeof(v[0])); else snprintf(v[0], 26, "%s", L("none heard", "нікого"));
  snprintf(v[1], 26, "%d", CNT[s_cntI]);
  snprintf(v[2], 26, "22 B");
  snprintf(v[3], 26, "SF%d", mesh::sf());
  snprintf(v[4], 26, "%d dBm", mesh::txPowerOut());
  const char* K[5] = {"PEER", "COUNT", "SIZE", "SF", "PWR"};
  const int X[5] = {4, 100, 158, 210, 260}, WD[5] = {92, 54, 48, 46, 56};
  bool run = dev::linkRunning();
  for (int i = 0; i < 5; i++) {
    bool ed = i < 2 && !run, f = ed && s_focus == i + 1;
    cc(X[i], 70, WD[i], 28, 4, f ? FG20 : BG, f ? AC : (ed ? mix(DIM, AC, 0.4f) : DIM), f ? 2 : 1);
    txt(K[i], X[i] + 5, 81, fS, DIM);
    if (ed) txt("\xE2\x96\xB6", X[i] + WD[i] - 4, 81, fS, f ? AC : DIM, 1);
    char t[26]; snprintf(t, sizeof(t), "%s", v[i]); fit(t, WD[i] - 8, fS);
    txt(t, X[i] + 5, 94, fS, i < 2 ? FG : DIM);
  }
  // RTT graph
  const int GX = 4, GY = 102, GW = 312, GH = 50;
  canvas.fillRect(GX, GY, GW, GH, mix(BG, PN, 0.4f)); canvas.drawRect(GX, GY, GW, GH, DIM);
  txt("RTT ms", GX + 4, GY + 12, fS, DIM);
  int done = dev::linkSent() - (dev::linkWaiting() ? 1 : 0), cnt = dev::linkCount() ? dev::linkCount() : CNT[s_cntI];
  int mx = 1000; for (int i = 0; i < done; i++) if (dev::linkRtt(i) > mx) mx = dev::linkRtt(i);
  mx = (mx + 999) / 1000 * 1000;
  for (int k = 1; k <= 2; k++) {
    int y = GY + GH - k * GH / 2;
    for (int xx = GX; xx < GX + GW; xx += 6) canvas.drawPixel(xx, y, DIM50);
    char t[12]; snprintf(t, sizeof(t), "%d", mx * k / 2); txt(t, GX + GW - 4, y + 11, fS, DIM, 1);
  }
  if (done) {
    float step = (float)(GW - 8) / (cnt > 1 ? cnt - 1 : 1); int px = -1, py = 0;
    for (int i = 0; i < done; i++) {
      int r = dev::linkRtt(i), x = GX + 4 + (int)(i * step);
      if (r <= 0) { txt("\xC3\x97", x, GY + GH - 3, fS, AC, 0); px = -1; continue; }   // lost
      int y = GY + GH - 2 - (int)((float)r / mx * (GH - 6));
      if (px >= 0) canvas.drawLine(px, py, x, y, FG);
      canvas.fillRect(x - 1, y - 1, 3, 3, AC); px = x; py = y;
    }
  } else {
    char m[64]; snprintf(m, sizeof(m), "%s", dev::linkError()[0] ? dev::linkError() : (run ? L("waiting for the answer\xE2\x80\xA6", "чекаю відповідь\xE2\x80\xA6") : L("press START to measure", "натисніть START")));
    fit(m, 300, fS);
    txt(m, GX + GW / 2, GY + GH / 2 + 8, fS, dev::linkError()[0] ? AC : DIM, 0);
  }
  // numbers
  float avg, jit, dn, up; int mn, mxr, lost; bool hasUp;
  stats(avg, mn, mxr, jit, dn, up, hasUp, lost);
  int notSent = 0; for (int i = 0; i < done; i++) if (dev::linkRtt(i) < 0) notSent++;
  int sent = done - notSent, got = dev::linkGot();
  float dr = sent ? 100.0f * got / sent : 0;
  char t[32];
  txt(L("SENT", "НАДІСЛ."), 4, 165, fS, DIM); snprintf(t, sizeof(t), "%d/%d", dev::linkSent(), cnt); txt(t, 52, 165, fS, FG);
  txt(L("ECHO", "ВІДП."), 112, 165, fS, DIM); snprintf(t, sizeof(t), "%d", got); txt(t, 148, 165, fS, FG);
  txt(L("DELIVERY", "ДОСТАВКА"), 196, 165, fS, DIM); snprintf(t, sizeof(t), "%d%%", (int)lroundf(dr)); txt(t, 314, 165, fS, sent && dr >= 92 ? FG : AC, 1);
  auto row = [&](int y, const char* const* k, char vv[4][16]) { for (int i = 0; i < 4; i++) { txt(k[i], 4 + i * 78, y, fS, DIM); txt(vv[i], 4 + i * 78 + 74, y, fS, FG, 1); } };
  char r1[4][16], r2[4][16];
  if (avg) { snprintf(r1[0], 16, "%d ms", (int)avg); snprintf(r1[1], 16, "%d", mn); snprintf(r1[2], 16, "%d", mxr); snprintf(r1[3], 16, "%d ms", (int)jit); }
  else for (int i = 0; i < 4; i++) snprintf(r1[i], 16, "-");
  if (avg) snprintf(r2[0], 16, "%d dBm", (int)lroundf(dn)); else snprintf(r2[0], 16, "-");
  if (hasUp) snprintf(r2[1], 16, "%+.1f dB", up); else snprintf(r2[1], 16, "n/a");
  snprintf(r2[2], 16, "%d ms", (int)airMs()); snprintf(r2[3], 16, "%d", lost);
  static const char* K1[4] = {"avg", "min", "max", "jit"};
  static const char* K2[4] = {"DN", "UP", "air", "lost"};
  row(179, K1, r1); row(192, K2, r2);
  // verdict + button
  bool fin = !run && sent > 0;
  int bx = 4, bw = 312;
  if (fin) {
    const char* q; uint32_t a2 = 2 * airMs() + 200;
    if (dr >= 98 && avg < 3 * a2) q = "EXCELLENT"; else if (dr >= 92) q = "GOOD"; else if (dr >= 75) q = "WEAK"; else q = "BAD";
    cc(4, 198, 90, 20, 4, FG14, AC); txt(q, 49, 212, fS, AC, 0);
    bx = 98; bw = 218;
  }
  char bt[32];
  if (run) snprintf(bt, sizeof(bt), "STOP (%d/%d)", dev::linkSent(), cnt);
  else snprintf(bt, sizeof(bt), "%s", fin ? L("RUN AGAIN", "ЩЕ РАЗ") : L("START TEST", "ПОЧАТИ ТЕСТ"));
  fbtn(bx, 198, bw, 20, bt, s_focus == 3, run, !(s_peerId || run));
}
void composeSweep() {
  txt(L("SF7-SF12 sweep needs a 2nd node changing SF", "Перебір SF7-SF12 потребує 2-го вузла,"), 4, 80, fS, DIM);
  txt(L("with you: later. One ping's airtime per SF:", "що міняє SF разом: пізніше. Час пінгу на SF:"), 4, 93, fS, DIM);
  canvas.fillRect(4, 98, 312, 15, PN);
  txt("SF", 8, 109, fS, DIM); txt("AIRTIME", 60, 109, fS, DIM); txt("DELIVERY", 140, 109, fS, DIM); txt("RTT", 210, 109, fS, DIM); txt("RSSI", 250, 109, fS, DIM);
  float bw = mesh::bwKHz();
  for (int i = 0; i < 6; i++) {
    int sf = 7 + i, y = 116 + i * 17; bool cur = sf == mesh::sf();
    cc(4, y, 312, 15, 3, cur ? FG12 : BG, cur ? AC : DIM);
    char t[16]; snprintf(t, sizeof(t), "SF%d", sf); txt(t, 8, y + 12, fS, cur ? AC : FG);
    // Semtech formula, 22-byte payload, CR 4/5, explicit header, CRC on, LDRO when the symbol > 16 ms
    float ts = (float)(1 << sf) / (bw * 1000.0f); bool ldro = ts > 0.016f;
    float pl = 8 + fmaxf(ceilf((8.0f * 22 - 4 * sf + 28 + 16) / (4.0f * (sf - (ldro ? 2 : 0)))) * 5, 0);
    float ms = ((16 + 4.25f) + pl) * ts * 1000.0f;
    snprintf(t, sizeof(t), "%d ms", (int)ms); txt(t, 60, y + 12, fS, DIM);
    txt("-", 140, y + 12, fS, DIM); txt("-", 210, y + 12, fS, DIM); txt("-", 250, y + 12, fS, DIM);
    if (cur) txt(L("now", "зараз"), 312, y + 12, fS, AC, 1);
  }
}
void open() { s_focus = 3; }
void compose() {
  refreshPeers();
  canvas.fillScreen(BG);
  hdr();
  char sb[40];
  if (s_sweep) snprintf(sb, sizeof(sb), "SF7-SF12");
  else { mesh::NodeInfo n; if (peer() && mesh::nodeFind(peer(), n)) snprintf(sb, sizeof(sb), "PING \xC2\xB7 %d dBm", n.rssi); else snprintf(sb, sizeof(sb), "PING"); }
  sub("LINK TEST", sb);
  seg2(4, 47, 56, 56, "TEST", "SWEEP", s_sweep, s_focus == 0);
  if (s_sweep) composeSweep(); else composeTest();
  if (s_sweep) foot(L("SF7-SF12 \xC2\xB7 own network", "SF7-SF12 \xC2\xB7 своя мережа"));
  else foot(L("\xE2\x96\xB2\xE2\x96\xBC SELECT  \xE2\x8F\x8E OK \xC2\xB7 ping = traceroute", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E OK \xC2\xB7 пінг = traceroute"));
}
bool editable(int f) { return !s_sweep && (f == 3 || ((f == 1 || f == 2) && !dev::linkRunning())); }
void step(int d) {
  int f = s_focus;
  for (int k = 0; k < 4; k++) {
    f = clampi(f + (d > 0 ? 1 : -1), 0, 3);
    if (f == 0 || editable(f)) break;
  }
  if (f == 0 || editable(f)) s_focus = f;
  if (abs(d) > 1) step(d > 0 ? d - 1 : d + 1);
}
void press() {
  switch (s_focus) {
    case 0:
      if (dev::linkRunning()) { buzzer::error(); return; }
      s_sweep = !s_sweep; s_focus = 0; return;
    case 1: {
      refreshPeers();
      if (!s_n) { buzzer::error(); return; }
      int k = peerIndex(); s_peerId = s_nv[((k < 0 ? 0 : k) + 1) % s_n].id; return;
    }
    case 2: s_cntI = (s_cntI + 1) % 5; return;
    default:
      if (s_sweep) return;
      if (dev::linkRunning()) { dev::linkStop(); return; }
      if (!s_peerId) { buzzer::error(); return; }
      dev::linkStart(s_peerId, CNT[s_cntI]); return;
  }
}
bool onTouch(const touch::Gesture&) { return false; }        // (touch build only)
}  // namespace link

// ================================================================ WI-FI SCAN
//  focus: 0 LIST / CHANNELS, 1 SCAN, 2 the list
namespace wifi {
Rows rows;
bool s_ch = false;
int  s_detail = -1;
int  s_focus = 2;
constexpr int Y0 = 88;
void open() { s_detail = -1; s_focus = 2; rows.sel = 0; rows.off = 0; rows.vis = 5; rows.step = 26; }
void compose() {
  canvas.fillScreen(BG);
  hdr();
  int st = dev::wifiScanState();
  char sb[32]; snprintf(sb, sizeof(sb), "%d AP \xC2\xB7 %s", dev::wifiCount(), L("passive", "пасивно"));
  if (st == 1 || st == 3) {
    sub("WI-FI SCAN", st == 3 ? L("starting Wi-Fi\xE2\x80\xA6", "запускаю Wi-Fi\xE2\x80\xA6") : L("scanning\xE2\x80\xA6", "сканую\xE2\x80\xA6"));
    ring(st == 3 ? 0 : dev::wifiScanMs() / 2600.0f, L("listening to 2.4 GHz beacons (no probe requests)", "слухаю маяки 2.4 ГГц (без запитів)"));
    foot("");
    return;
  }
  sub("WI-FI SCAN", sb);
  seg2(4, 47, 44, 70, "LIST", "CHANNELS", s_ch, s_focus == 0);
  txt("2.4 GHz", 132, 61, fS, DIM);
  fbtn(250, 47, 66, 20, L("SCAN", "СКАН"), s_focus == 1);
  if (st == -1) { note2(L("scan failed", "скан не вдався"), dev::wifiError(), AC); foot(""); return; }
  if (st == 0) { note2(L("press SCAN", "натисніть СКАН"), L("passive: listens to beacons, sends nothing", "пасивно: слухає маяки, нічого не надсилає")); foot(""); return; }
  int n = dev::wifiCount();
  if (!s_ch) {
    rows.n = n; rows.fix();
    canvas.fillRect(4, 70, 312, 15, PN);
    txt("SSID", 8, 81, fS, DIM); txt("CH", 206, 81, fS, DIM); txt("SEC", 226, 81, fS, DIM); txt("RSSI", 312, 81, fS, DIM, 1);
    int cw = rowsW(rows);
    bool lf = s_focus == 2;
    for (int j = 0; j < rows.vis; j++) {
      int i = rows.off + j, y = Y0 + j * rows.step; dev::Ap a;
      if (!dev::wifiGet(i, a)) { cc(4, y, cw, rows.step - 2, 4, BG, DIM35); continue; }
      rowCard(rows, y, i, lf && s_detail < 0, i == s_detail);
      char s[40]; snprintf(s, sizeof(s), "%s", a.hidden ? L("<hidden>", "<прихована>") : a.ssid); fit(s, 186, fS);
      txt(s, 8, y + 11, fS, a.hidden ? DIM : FG);
      char m[24], l[64]; macText(a.bssid, m, sizeof(m));
      const char* v = dev::ouiVendor(a.bssid);
      snprintf(l, sizeof(l), "%s \xC2\xB7 %s", m, v ? v : ((a.bssid[0] & 2) ? "local MAC" : unknownMaker())); fit(l, 186, fS);
      txt(l, 8, y + 22, fS, DIM);
      char t[8]; snprintf(t, sizeof(t), "%d", a.ch); txt(t, 206, y + 11, fS, FG);
      char sc[16]; snprintf(sc, sizeof(sc), "%s", a.sec); fit(sc, 44, fS);
      txt(sc, 226, y + 11, fS, a.open ? AC : FG);
      snprintf(t, sizeof(t), "%d", a.rssi); txt(t, cw - 3, y + 11, fS, a.rssi > -60 ? AC : (a.rssi > -80 ? FG : DIM), 1);
      bars(cw - 26, y + 23, a.rssi);
    }
    rowsBar(rows, Y0);
    if (!n) txt(L("no access points heard", "точок доступу не чути"), 160, 150, fS, DIM, 0);
    dev::Ap a;
    if (s_detail >= 0 && dev::wifiGet(s_detail, a)) {
      char t[40]; snprintf(t, sizeof(t), "%s", a.hidden ? L("<hidden>", "<прихована>") : a.ssid);
      detailPanel(70, t);
      char m[24], c2[24], s2[16]; macText(a.bssid, m, sizeof(m));
      const char* v = dev::ouiVendor(a.bssid);
      snprintf(c2, sizeof(c2), "%d \xC2\xB7 %d MHz", a.ch, a.width);
      snprintf(s2, sizeof(s2), "%d dBm", a.rssi);
      kv(6, 128, "BSSID", m, FG, 104); kv(114, 128, "VENDOR", v ? v : ((a.bssid[0] & 2) ? "local (random)" : unknownMaker()), FG, 100); kv(220, 128, "BAND", "2.4 GHz", FG, 94);
      kv(6, 160, "CHANNEL", c2, FG, 104); kv(114, 160, "SECURITY", a.sec, a.open ? AC : FG, 100); kv(220, 160, "SIGNAL", s2, FG, 94);
      kv(6, 192, "PHY", a.phy, DIM, 104);
      foot(L("\xE2\x96\xB2\xE2\x96\xBC NEXT  \xE2\x8F\x8E CLOSE", "\xE2\x96\xB2\xE2\x96\xBC ДАЛІ  \xE2\x8F\x8E ЗАКРИТИ"), L("PASSIVE", "ПАСИВНО"));
      return;
    }
    foot(L("\xE2\x96\xB2\xE2\x96\xBC ROW  \xE2\x8F\x8E DETAILS", "\xE2\x96\xB2\xE2\x96\xBC РЯДОК  \xE2\x8F\x8E ДЕТАЛІ"), L("PASSIVE", "ПАСИВНО"));
    return;
  }
  // channel load, 2.4 GHz 1..13
  int load[14] = {0}; bool strong[14] = {false};
  for (int i = 0; i < n; i++) { dev::Ap a; if (dev::wifiGet(i, a) && a.ch >= 1 && a.ch <= 13) { load[a.ch]++; if (a.rssi > -60) strong[a.ch] = true; } }
  int mx = 3; for (int c = 1; c <= 13; c++) if (load[c] > mx) mx = load[c];
  const int GX = 22, GW = 290, GY = 200, GH = 100; float bw = GW / 13.0f;
  txt(L("channels 1-13 \xC2\xB7 AP count \xC2\xB7 pick the emptiest", "канали 1-13 \xC2\xB7 к-сть AP \xC2\xB7 беріть найвільніший"), 160, 84, fS, DIM, 0);
  canvas.drawFastHLine(GX, GY, GW, DIM);
  for (int k = 1; k <= 2; k++) { int y = GY - k * GH / 2; for (int xx = GX; xx < GX + GW; xx += 6) canvas.drawPixel(xx, y, DIM50);
    char t[8]; snprintf(t, sizeof(t), "%d", mx * k / 2); txt(t, GX - 4, y + 4, fS, DIM, 1); }
  for (int c = 1; c <= 13; c++) {                                        // a 20 MHz channel covers about 4 neighbours
    if (!load[c]) continue;
    float cx = GX + (c - 1) * bw + bw / 2; int r = (int)(bw * 2.2f), h = (int)(GH * 0.35f * load[c] / mx) + 8;
    for (int xx = -r; xx <= r; xx += 2) { float f = 1 - (float)(xx * xx) / (r * r); canvas.drawPixel(cx + xx, GY - (int)(h * f), DIM); }
  }
  for (int c = 1; c <= 13; c++) {
    int x = GX + (int)((c - 1) * bw), h = load[c] * GH / mx;
    if (load[c]) {
      canvas.fillRect(x + 2, GY - h, (int)bw - 4, h, strong[c] ? mix(BG, AC, 0.5f) : mix(BG, FG, 0.3f));
      canvas.drawRect(x + 2, GY - h, (int)bw - 4, h, strong[c] ? AC : FG);
      char t[6]; snprintf(t, sizeof(t), "%d", load[c]); txt(t, x + (int)bw / 2, GY - h - 3, fS, FG, 0);
    }
    char t[6]; snprintf(t, sizeof(t), "%d", c); txt(t, x + (int)bw / 2, GY + 13, fS, load[c] ? DIM : AC, 0);
  }
  // the clearest of 1 / 6 / 11 (the non-overlapping ones), counting neighbours within 4 channels
  int best = 1, bs = 1 << 30;
  for (int c : {1, 6, 11}) { int s = 0; for (int d = -4; d <= 4; d++) if (c + d >= 1 && c + d <= 13) s += load[c + d] * (5 - abs(d)); if (s < bs) { bs = s; best = c; } }
  char f[96]; snprintf(f, sizeof(f), "%s %d (%d AP)", L("CLEAREST: CH", "НАЙВІЛЬНІШИЙ: КАН"), best, load[best]);
  char r[24]; snprintf(r, sizeof(r), "%d AP", n);
  foot(f, r);
}
void step(int d) {
  if (s_detail >= 0) { s_detail = clampi(s_detail + d, 0, dev::wifiCount() - 1); rows.sel = s_detail; rows.fix(); return; }
  bool listOk = !s_ch && dev::wifiScanState() == 2 && dev::wifiCount() > 0;
  if (s_focus < 2) { s_focus = clampi(s_focus + d, 0, listOk ? 2 : 1); if (s_focus == 2) { rows.sel = 0; rows.fix(); } return; }
  if (!listOk) { s_focus = 1; return; }
  if (d < 0 && rows.sel == 0) { s_focus = 1; return; }
  rows.sel += d; rows.fix();
}
void press() {
  int st = dev::wifiScanState();
  if (st == 1 || st == 3) return;
  if (s_detail >= 0) { s_detail = -1; return; }
  if (s_focus == 0) { s_ch = !s_ch; rows.off = 0; rows.sel = 0; return; }
  if (s_focus == 1) { if (!dev::wifiScanStart()) buzzer::error(); s_detail = -1; rows.off = 0; rows.sel = 0; s_focus = 2; return; }
  if (!s_ch && st == 2 && rows.n) s_detail = rows.sel; else buzzer::error();
}
bool onTouch(const touch::Gesture&) { return false; }        // (touch build only)
}  // namespace wifi

// ================================================================ BLE SCAN
//  focus: 0 LIST / RADAR, 1 SCAN, 2 a device (list row, or a dot on the radar)
namespace ble {
Rows rows;
bool s_radar = false;
int  s_detail = -1;                                            // row of the open device (found again by its MAC)
int  s_focus = 2;
uint8_t s_detMac[6];
constexpr int Y0 = 88;
void openDetail(int i) { dev::Ble b; if (dev::bleGet(i, b)) { s_detail = i; memcpy(s_detMac, b.mac, 6); } }
void findDetail() {
  if (s_detail < 0) return;
  for (int i = 0; i < dev::bleCount(); i++) { dev::Ble b; if (dev::bleGet(i, b) && !memcmp(b.mac, s_detMac, 6)) { s_detail = i; return; } }
  s_detail = -1;
}
const char* kindName(uint8_t k) {
  static const char* K[] = {"?", "phone", "computer", "watch", "audio", "beacon", "tag", "sensor", "HID"};
  return k < 9 ? K[k] : "?";
}
// a small pictogram of the kind (the font has none of the prototype's symbols)
void icon(uint8_t k, int x, int y, uint16_t c) {        // cell x..x+12, centre y
  switch (k) {
    case 1: canvas.drawRoundRect(x + 3, y - 6, 7, 12, 1, c); canvas.drawPixel(x + 6, y + 4, c); break;
    case 2: canvas.drawRect(x + 1, y - 5, 11, 8, c); canvas.drawFastHLine(x, y + 4, 13, c); break;
    case 3: canvas.drawRect(x + 3, y - 4, 7, 8, c); canvas.drawFastHLine(x + 4, y - 6, 5, c); canvas.drawFastHLine(x + 4, y + 5, 5, c); break;
    case 4: canvas.drawArc(x + 6, y + 1, 6, 5, 180, 360, c); canvas.fillRect(x + 1, y, 2, 4, c); canvas.fillRect(x + 10, y, 2, 4, c); break;
    case 5: canvas.drawCircle(x + 6, y, 2, c); canvas.drawArc(x + 6, y, 6, 6, 300, 60, c); canvas.drawArc(x + 6, y, 6, 6, 120, 240, c); break;
    case 6: canvas.drawRoundRect(x + 2, y - 5, 9, 10, 3, c); canvas.drawCircle(x + 6, y, 1, c); break;
    case 7: canvas.drawCircle(x + 6, y, 5, c); canvas.drawFastVLine(x + 6, y - 3, 4, c); break;
    case 8: canvas.drawRect(x, y - 4, 13, 8, c); canvas.drawFastHLine(x + 3, y + 1, 7, c); break;
    default: canvas.drawCircle(x + 6, y, 4, c); break;
  }
}
// rough distance from the signal (free space, -59 dBm at 1 m, n = 2.2): only "nearer / further"
float dist(const dev::Ble& b) { float ref = b.hasTx ? b.txp - 41.0f : -59.0f; return powf(10.0f, (ref - b.rssi) / 22.0f); }
void distText(const dev::Ble& b, char* o, int n) { float d = dist(b); if (d < 10) snprintf(o, n, "~%.1fm", d); else snprintf(o, n, "~%dm", (int)d); }
void who(const dev::Ble& b, char* o, int n) {
  const char* v = b.rnd ? nullptr : dev::ouiVendor(b.mac);
  if (!v && b.hasCompany) v = dev::btCompany(b.company);
  snprintf(o, n, "%s", v ? v : unknownMaker());
}
// where a device sits on the radar (distance from the signal; the angle is a stable spread, not a direction)
constexpr int RCX = 160, RCY = 146, RR = 68;
void dotPos(const dev::Ble& b, int& x, int& y) {
  float d = dist(b), f = d <= 1 ? d / 3 : (d <= 5 ? 1.0f / 3 + (d - 1) / 12 : (d <= 20 ? 2.0f / 3 + (d - 5) / 45 : 1));
  if (f < 0.18f) f = 0.18f;
  if (f > 1) f = 1;
  uint32_t h = (b.mac[3] << 16 | b.mac[4] << 8 | b.mac[5]) * 2654435761u;
  float a = (h >> 8) % 360 * 0.0174533f;
  x = RCX + (int)(cosf(a) * f * RR); y = RCY + (int)(sinf(a) * f * RR);
}
void drawDetail() {
  dev::Ble b;
  if (s_detail < 0 || !dev::bleGet(s_detail, b)) return;
  detailPanel(70, b.name[0] ? b.name : "<unknown>");
  char m[28], w[28], d[12], ai[16], ty[24];
  macText(b.mac, m, sizeof(m)); if (b.rnd) strcat(m, " R"); who(b, w, sizeof(w)); distText(b, d, sizeof(d));
  if (b.advN > 1) snprintf(ai, sizeof(ai), "%lu ms", (unsigned long)((b.last - b.first) / (b.advN - 1))); else snprintf(ai, sizeof(ai), "-");
  snprintf(ty, sizeof(ty), "%s", kindName(b.kind));
  char rs[12]; snprintf(rs, sizeof(rs), "%d dBm", b.rssi);
  kv(6, 128, "MAC", m, FG, 110); kv(122, 128, b.rnd ? "COMPANY" : "VENDOR", w, FG, 100); kv(228, 128, "TYPE", ty, FG, 86);
  kv(6, 158, "DIST", d, FG, 110); kv(122, 158, "ADV INT", ai, FG, 100); kv(228, 158, "RSSI", rs, FG, 86);
  kv(6, 188, "CONNECT", b.connectable ? "yes" : "no", FG, 110);
  char sv[80] = "SVC"; int o = 3;
  for (int k = 0; k < b.svcN; k++) o += b.svc[k] == 0xFFFF ? snprintf(sv + o, sizeof(sv) - o, " 128-bit") : snprintf(sv + o, sizeof(sv) - o, " %04X", b.svc[k]);
  if (!b.svcN) o += snprintf(sv + o, sizeof(sv) - o, " -");
  o += snprintf(sv + o, sizeof(sv) - o, " \xC2\xB7 ADV");
  for (int k = 0; k < b.adN && k < 8; k++) o += snprintf(sv + o, sizeof(sv) - o, " %02X", b.ad[k]);
  fit(sv, 196, fS);
  txt(sv, 122, 201, fS, DIM);
  foot(L("\xE2\x96\xB2\xE2\x96\xBC NEXT  \xE2\x8F\x8E CLOSE", "\xE2\x96\xB2\xE2\x96\xBC ДАЛІ  \xE2\x8F\x8E ЗАКРИТИ"), L("PASSIVE", "ПАСИВНО"));
}
void open() { s_detail = -1; s_focus = 2; rows.sel = 0; rows.off = 0; rows.vis = 5; rows.step = 26; }
void compose() {
  canvas.fillScreen(BG);
  hdr();
  int st = dev::bleScanState(), n = dev::bleCount();
  findDetail();
  rows.n = n; rows.fix();
  char sb[40];
  if (st == 1) snprintf(sb, sizeof(sb), "%s", L("starting Bluetooth\xE2\x80\xA6", "запускаю Bluetooth\xE2\x80\xA6"));
  else if (st == 2) { int left = dev::bleScanSeconds() - (int)(dev::bleScanMs() / 1000); snprintf(sb, sizeof(sb), "%d %s \xC2\xB7 %d s", n, L("devices", "пристроїв"), left < 0 ? 0 : left); }
  else snprintf(sb, sizeof(sb), "%d %s", n, L("devices", "пристроїв"));
  sub("BLE SCAN", sb);
  seg2(4, 47, 44, 56, "LIST", "RADAR", s_radar, s_focus == 0);
  bool busy = st == 1 || st == 2;
  fbtn(234, 47, 82, 20, busy ? L("SCANNING", "СКАНУЮ") : L("SCAN", "СКАН"), s_focus == 1, false, busy);
  if (st == -1) { note2(L("Bluetooth is not available", "Bluetooth недоступний"), dev::bleError(), AC); foot(""); return; }
  if (st == 0 && !n) { note2(L("press SCAN", "натисніть СКАН"), L("listen only: no scan requests, no connections", "лише слухає: без запитів і підключень")); foot(""); return; }
  if (st == 1) { ring(dev::bleScanMs() / 10000.0f, L("waiting for the Bluetooth controller\xE2\x80\xA6", "чекаю контролер Bluetooth\xE2\x80\xA6")); foot(""); return; }
  bool lf = s_focus == 2;
  if (!s_radar) {
    canvas.fillRect(4, 70, 312, 15, PN);
    txt("NAME", 8, 81, fS, DIM); txt("DIST", 200, 81, fS, DIM); txt("RSSI", 312, 81, fS, DIM, 1);
    int cw = rowsW(rows);
    for (int j = 0; j < rows.vis; j++) {
      int i = rows.off + j, y = Y0 + j * rows.step; dev::Ble b;
      if (!dev::bleGet(i, b)) { cc(4, y, cw, rows.step - 2, 4, BG, DIM35); continue; }
      rowCard(rows, y, i, lf && s_detail < 0, i == s_detail);
      icon(b.kind, 7, y + 8, FG);
      char nm[28]; snprintf(nm, sizeof(nm), "%s", b.name[0] ? b.name : "<unknown>"); fit(nm, 170, fS);
      txt(nm, 24, y + 11, fS, b.name[0] ? FG : DIM);
      char m[24], w[28], l[64]; macText(b.mac, m, sizeof(m)); who(b, w, sizeof(w));
      snprintf(l, sizeof(l), "%s \xC2\xB7 %s", m, w); fit(l, b.rnd ? 132 : 176, fS);
      int lw = txt(l, 24, y + 22, fS, DIM);
      if (b.rnd) { canvas.drawRect(28 + lw, y + 13, 40, 11, mix(BG, AC, 0.6f)); txt("RANDOM", 48 + lw, y + 22, fS, AC, 0); }
      char d[12]; distText(b, d, sizeof(d)); txt(d, 200, y + 11, fS, FG);
      char r[8]; snprintf(r, sizeof(r), "%d", b.rssi); txt(r, cw - 3, y + 11, fS, b.rssi > -60 ? AC : (b.rssi > -80 ? FG : DIM), 1);
      bars(cw - 26, y + 23, b.rssi);
    }
    rowsBar(rows, Y0);
    if (s_detail >= 0) { drawDetail(); return; }
    foot(L("\xE2\x96\xB2\xE2\x96\xBC ROW  \xE2\x8F\x8E DETAILS \xC2\xB7 listen only", "\xE2\x96\xB2\xE2\x96\xBC РЯДОК  \xE2\x8F\x8E ДЕТАЛІ \xC2\xB7 лише слухає"), L("PASSIVE", "ПАСИВНО"));
    return;
  }
  // radar: distance from the signal only; the angle is a stable spread, not a direction
  txt(L("distance from RSSI", "відстань за RSSI"), 4, 82, fS, DIM);            // two short lines left of the rings
  txt(L("no direction", "без напрямку"), 4, 96, fS, DIM);
  for (int k = 1; k <= 3; k++) canvas.drawCircle(RCX, RCY, RR * k / 3, k < 3 ? DIM50 : DIM);
  txt("1m", RCX + 3, RCY + RR / 3 - 2, fS, DIM); txt("5m", RCX + 3, RCY + 2 * RR / 3 - 2, fS, DIM); txt("20m", RCX + 3, RCY + RR - 2, fS, DIM);   // below the centre: the caption above stays clear
  float sw = (millis() % 3000) / 3000.0f * 6.28318f;
  canvas.drawLine(RCX, RCY, RCX + cosf(sw) * RR, RCY + sinf(sw) * RR, mix(BG, AC, 0.7f));
  int selX = -1, selY = 0;
  for (int i = 0; i < n; i++) {
    dev::Ble b; if (!dev::bleGet(i, b)) continue;
    int x, y; dotPos(b, x, y);
    if (b.rnd) canvas.drawCircle(x, y, b.rssi > -60 ? 5 : 3, AC); else canvas.fillCircle(x, y, b.rssi > -60 ? 5 : 3, b.rssi > -80 ? FG : DIM);
    if (lf && i == rows.sel) { selX = x; selY = y; }
  }
  canvas.fillCircle(RCX, RCY, 4, AC); txt(L("YOU", "ВИ"), RCX, RCY + 16, fS, AC, 0);
  if (selX >= 0) {                                              // the chosen device: ring + its name at the side
    dev::Ble b; dev::bleGet(rows.sel, b);
    canvas.drawCircle(selX, selY, 8, AC); canvas.drawCircle(selX, selY, 9, AC);
    char nm[24]; snprintf(nm, sizeof(nm), "%s", b.name[0] ? b.name : (b.hasCompany && dev::btCompany(b.company) ? dev::btCompany(b.company) : "?"));
    char d[12]; distText(b, d, sizeof(d));
    fit(nm, 76, fS);
    txt(nm, 314, 100, fS, AC, 1); txt(d, 314, 114, fS, FG, 1);
    char r[24]; snprintf(r, sizeof(r), "%d", b.rssi); txt(r, 314, 128, fS, FG, 1);
  }
  if (s_detail >= 0) { drawDetail(); return; }
  char r[24]; snprintf(r, sizeof(r), "%d %s", n, L("nearby", "поруч"));
  foot(L("\xE2\x96\xB2\xE2\x96\xBC DEVICE  \xE2\x8F\x8E DETAILS", "\xE2\x96\xB2\xE2\x96\xBC ПРИСТРІЙ  \xE2\x8F\x8E ДЕТАЛІ"), r);
}
void step(int d) {
  int n = dev::bleCount();
  if (s_detail >= 0) { if (n) { openDetail(clampi(s_detail + d, 0, n - 1)); rows.sel = s_detail; rows.fix(); } return; }
  if (s_focus < 2) { s_focus = clampi(s_focus + d, 0, n ? 2 : 1); if (s_focus == 2) { rows.sel = 0; rows.fix(); } return; }
  if (!n) { s_focus = 1; return; }
  if (d < 0 && rows.sel == 0) { s_focus = 1; return; }
  rows.sel += d; rows.fix();
}
void press() {
  if (s_detail >= 0) { s_detail = -1; return; }
  int st = dev::bleScanState();
  if (s_focus == 0) { s_radar = !s_radar; return; }
  if (s_focus == 1) {
    if (st == 1 || st == 2) { buzzer::error(); return; }
    if (!dev::bleScanStart(12)) buzzer::error();
    s_detail = -1; rows.off = 0; rows.sel = 0; return;
  }
  if (dev::bleCount()) openDetail(rows.sel); else buzzer::error();
}
int dotAt(int, int) { return -1; }          // (touch build only)
bool onTouch(const touch::Gesture&) { return false; }
}  // namespace ble

// ================================================================ SITE SURVEY
//  MAP focus: 0 MAP / STATS, 1 TARGET, 2 REC / STOP, 3 CLEAR, 4 ZOOM +, 5 ZOOM -, 6 FIT, 7 POINTS
//  STATS focus: 0 MAP / STATS, 1 EXPORT GPX
//  POINTS: turn = previous / next point of the walk, press or hold = close
namespace survey {
bool s_stats = false;
int  s_detail = -1;
int  s_focus = 2;
mapview::LL s_c = {0, 0}; int s_z = 16; bool s_user = false;   // view; s_user = moved by hand (else follows the walk)
char s_msg[96] = ""; uint32_t s_msgT = 0;
constexpr int MY = 70, MHh = 148, MWw = 320;                    // map area on the screen (its own sprite)
constexpr int ZX = 286, ZW = 28, ZH = 24, ZY0 = MY + 22, ZSTEP = 28;   // zoom + / - / FIT / PTS buttons
NV s_tg[24]; int s_tgN = 0;
LGFX_Sprite* s_spr = nullptr;

uint16_t qcol(const dev::SvPt& p) { return !p.ok ? col::RED : p.rssi > -85 ? AC : p.rssi > -100 ? FG : mix(BG, FG, 0.45f); }
const char* qname(const dev::SvPt& p) { return !p.ok ? "DEAD" : p.rssi > -85 ? "STRONG" : p.rssi > -100 ? "OK" : "WEAK"; }
void proj(double la, double lo, float& x, float& y) { mapview::llToScreen({la, lo}, MWw, MHh, s_c, s_z, x, y); y += MY; }
double meters(const dev::SvPt& a, const dev::SvPt& b) { float km, d; distBearing(a.lat, a.lon, b.lat, b.lon, km, d); return km * 1000.0; }
// follow the walk: all points (and us) in view
void autoView() {
  int n = dev::svCount();
  double la0 = 1e9, la1 = -1e9, lo0 = 1e9, lo1 = -1e9; int k = 0;
  for (int i = 0; i < n; i++) { dev::SvPt p; if (!dev::svGet(i, p)) continue; la0 = fmin(la0, p.lat); la1 = fmax(la1, p.lat); lo0 = fmin(lo0, p.lon); lo1 = fmax(lo1, p.lon); k++; }
  if (gps::hasFix()) { la0 = fmin(la0, gps::lat()); la1 = fmax(la1, gps::lat()); lo0 = fmin(lo0, gps::lon()); lo1 = fmax(lo1, gps::lon()); k++; }
  if (!k) { double a, b; if (myPos(a, b)) s_c = {a, b}; else if (mapview::isOpen()) s_c = mapview::center(); s_z = 15; return; }
  s_c = {(la0 + la1) / 2, (lo0 + lo1) / 2};
  for (s_z = 17; s_z > 8; s_z--) {
    double w = mapview::worldX(lo1, s_z) - mapview::worldX(lo0, s_z), h = mapview::worldY(la0, s_z) - mapview::worldY(la1, s_z);
    if (w < 240 && h < 110) break;
  }
}
void refreshTargets() { s_tgN = nodes(s_tg, 24); }
void targetText(char* o, int n) {
  uint32_t t = dev::svTarget();
  if (!t) { snprintf(o, n, "%s", L("AUTO \xC2\xB7 nearest", "АВТО \xC2\xB7 найближчий")); return; }
  mesh::nodeName(t, o, n);
}
bool ensureSprite() {
  if (s_spr) return true;
  s_spr = new LGFX_Sprite(&canvas);
  s_spr->setColorDepth(16);
  s_spr->setPsram(true);
  if (!s_spr->createSprite(MWw, MHh)) { delete s_spr; s_spr = nullptr; return false; }
  return true;
}
void zbtn(int i, const char* l, bool on) {
  int y = ZY0 + i * ZSTEP; bool f = s_focus == 4 + i;
  cc(ZX, y, ZW, ZH, 4, f ? FG30 : PN, f ? AC : (on ? AC : DIM), f ? 2 : 1);
  if (i == 0) { canvas.fillRect(ZX + 8, y + 11, 12, 2, AC); canvas.fillRect(ZX + 13, y + 6, 2, 12, AC); }
  else if (i == 1) canvas.fillRect(ZX + 8, y + 11, 12, 2, AC);
  else txt(l, ZX + ZW / 2, y + 16, fS, on || f ? AC : DIM, 0);
}
void drawMapArea() {
  if (!s_user) autoView();
  uint16_t* dst = (uint16_t*)canvas.getBuffer();
  bool drawn = false;
  if (mapview::isOpen() && dst && ensureSprite()) {
    if (!mapui::s_lutOk) mapui::makeLut();
    mapview::draw(*s_spr, MWw, MHh, s_c, s_z);
    mapui::tint((uint16_t*)s_spr->getBuffer(), MWw * MHh);
    mapui::invalidate();                                       // the MAP screen draws its own view next time
    memcpy(dst + MY * W, (uint16_t*)s_spr->getBuffer(), W * MHh * 2);
    drawn = true;
  }
  if (!drawn) {                                                // no map file: a grid every ~100 m
    canvas.fillRect(0, MY, W, MHh, BG);
    double mpp = 156543.03392 * cos(s_c.lat * M_PI / 180) / pow(2.0, s_z);
    int step = (int)(100 / mpp); if (step < 20) step = 20;
    for (int x = 160 % step; x < W; x += step) canvas.drawFastVLine(x, MY, MHh, DIM35);
    for (int y = MY + (MHh / 2) % step; y < MY + MHh; y += step) canvas.drawFastHLine(0, y, W, DIM35);
  }
  canvas.setClipRect(0, MY, W, MHh);
  // nodes we can ping, with their positions
  uint32_t tgt = dev::svTarget() ? dev::svTarget() : dev::svLastTarget();
  for (int i = 0; i < mesh::nodeAll(); i++) {
    mesh::NodeInfo n; if (!mesh::nodeGet(i, n) || !n.hasPos) continue;
    float x, y; proj(n.lat, n.lon, x, y);
    if (x < -20 || x > W + 20 || y < MY - 20 || y > MY + MHh + 20) continue;
    bool t = n.id == tgt;
    canvas.fillRect((int)x - 4, (int)y - 4, 8, 8, t ? AC : FG);
    char nm[16]; mesh::nodeName(n.id, nm, sizeof(nm)); mapui::olTxt(nm, (int)x + 7, (int)y + 4, FG);
  }
  // the walk: segments coloured by the link quality at their end
  int n = dev::svCount(); float px = 0, py = 0;
  for (int i = 0; i < n; i++) {
    dev::SvPt p; if (!dev::svGet(i, p)) continue;
    float x, y; proj(p.lat, p.lon, x, y);
    if (i) canvas.drawWideLine(px, py, x, y, p.ok ? 1.6f : 2.2f, qcol(p));
    px = x; py = y;
  }
  for (int i = 0; i < n; i++) {
    dev::SvPt p; if (!dev::svGet(i, p)) continue;
    float x, y; proj(p.lat, p.lon, x, y);
    if (x < -10 || x > W + 10) continue;
    canvas.fillCircle(x, y, i == s_detail ? 4 : (p.ok ? 2 : 3), qcol(p));
    if (i == s_detail) { canvas.drawCircle(x, y, 7, AC); canvas.drawCircle(x, y, 8, AC); }
    if (!p.ok) for (int a = 0; a < 360; a += 40) canvas.drawPixel(x + 6 * cosf(a * 0.01745f), y + 6 * sinf(a * 0.01745f), col::RED);
  }
  if (gps::hasFix()) {                                         // where we are now
    float x, y; proj(gps::lat(), gps::lon(), x, y);
    canvas.drawCircle(x, y, 5, AC); canvas.fillCircle(x, y, 2, AC);
  }
  canvas.clearClipRect();
  // legend
  canvas.fillRect(4, MY + 3, 252, 13, BG);
  const char* LG[4] = {"STRONG", "OK", "WEAK", "DEAD"}; const uint16_t LC[4] = {AC, FG, mix(BG, FG, 0.45f), col::RED};
  for (int i = 0; i < 4; i++) { canvas.fillRect(8 + i * 62, MY + 6, 7, 7, LC[i]); txt(LG[i], 18 + i * 62, MY + 14, fS, DIM); }
  // zoom / fit / points
  zbtn(0, "+", false); zbtn(1, "-", false); zbtn(2, "FIT", !s_user); zbtn(3, "PTS", s_detail >= 0);
}
void composeMap() {
  refreshTargets();
  char t[48]; targetText(t, sizeof(t));
  char tl[56]; snprintf(tl, sizeof(tl), "\xE2\x80\xBA %s", t);
  fbtn(102, 47, 96, 20, tl, s_focus == 1);
  bool rec = dev::svRecording();
  fbtn(202, 47, 60, 20, rec ? L("STOP", "СТОП") : L("REC", "ЗАПИС"), s_focus == 2, rec);
  fbtn(266, 47, 50, 20, L("CLEAR", "ОЧИСТ."), s_focus == 3, false, rec || !dev::svCount());
  drawMapArea();
  dev::SvPt p;
  if (s_detail >= 0 && dev::svGet(s_detail, p)) {
    const int DY = 172;
    canvas.fillRect(0, DY, ZX - 4, FOOT_Y - DY, BG); canvas.drawFastHLine(0, DY, ZX - 4, AC);
    char h[48]; snprintf(h, sizeof(h), "PT #%d/%d \xC2\xB7 %s", s_detail + 1, dev::svCount(), qname(p));
    txt(h, 6, DY + 14, fS, AC);
    if (p.hasUp) { char u[24]; snprintf(u, sizeof(u), "UP SNR %+.1f", p.up); txt(u, 278, DY + 14, fS, DIM, 1); }
    char nm[16], a[24], b[24], c[24]; mesh::nodeName(p.target, nm, sizeof(nm));
    char k1[24]; snprintf(k1, sizeof(k1), "\xE2\x80\xBA %s", nm); fit(k1, 90, fS);
    if (p.ok) { snprintf(a, sizeof(a), "%d dBm", p.rssi); snprintf(b, sizeof(b), "SNR %.1f", p.snr); snprintf(c, sizeof(c), "%u ms", (unsigned)p.rtt); }
    else { snprintf(a, sizeof(a), "%s", L("no answer", "без відп.")); snprintf(b, sizeof(b), "-"); snprintf(c, sizeof(c), "-"); }
    txt(k1, 6, DY + 28, fS, DIM); txt(a, 100, DY + 28, fS, FG); txt(b, 168, DY + 28, fS, FG); txt(c, 278, DY + 28, fS, FG, 1);
    char ll[40]; llText(p.lat, p.lon, ll, sizeof(ll)); txt(ll, 6, DY + 42, fS, DIM);
    foot(L("\xE2\x96\xB2\xE2\x96\xBC POINT  \xE2\x8F\x8E CLOSE", "\xE2\x96\xB2\xE2\x96\xBC ТОЧКА  \xE2\x8F\x8E ЗАКРИТИ"), rec ? "REC" : L("IDLE", "СТОП"));
    return;
  }
  const char* st = dev::svStatus();
  bool msg = s_msg[0] && millis() - s_msgT < 4000;
  char f[96]; snprintf(f, sizeof(f), "%s", msg ? s_msg : (st[0] ? st : L("walk \xC2\xB7 colour = link quality", "ідіть \xC2\xB7 колір = якість зв'язку")));
  fit(f, 214, fS);
  foot(f, rec ? "REC" : L("IDLE", "СТОП"));
}
void composeStats() {
  int n = dev::svCount();
  fbtn(214, 47, 102, 20, L("EXPORT GPX", "ЕКСПОРТ GPX"), s_focus == 1, false, !n);
  if (!n) {
    note2(L("no survey data yet", "даних ще немає"), L("MAP: record a walk", "MAP: запишіть прогулянку"), DIM);
    foot(""); return;
  }
  int ok = 0, dead = 0, weak = 0, best = -999, worst = 0; double sum = 0, dist = 0; int firstDead = -1;
  int bucket[5] = {0};
  dev::SvPt prev;
  for (int i = 0; i < n; i++) {
    dev::SvPt p; if (!dev::svGet(i, p)) continue;
    if (i) dist += meters(prev, p);
    prev = p;
    if (!p.ok) { dead++; if (firstDead < 0) firstDead = i; bucket[4]++; continue; }
    ok++; sum += p.rssi; if (p.rssi > best) best = p.rssi;
    if (!worst || p.rssi < worst) worst = p.rssi;
    if (p.rssi <= -100) weak++;
    bucket[p.rssi > -67 ? 0 : p.rssi > -82 ? 1 : p.rssi > -97 ? 2 : 3]++;
  }
  int cov = n ? ok * 100 / n : 0;
  char v[8][20];
  snprintf(v[0], 20, "%d", n);
  if (dist < 1000) snprintf(v[1], 20, "%d m", (int)dist); else snprintf(v[1], 20, "%.2f km", dist / 1000);
  snprintf(v[2], 20, "%d%%", cov);
  if (ok) { snprintf(v[3], 20, "%d dBm", (int)lround(sum / ok)); snprintf(v[4], 20, "%d dBm", best); snprintf(v[5], 20, "%d dBm", worst); }
  else for (int i = 3; i < 6; i++) snprintf(v[i], 20, "-");
  snprintf(v[6], 20, "%d", weak); snprintf(v[7], 20, "%d", dead);
  const char* K[8] = {"SAMPLES", "DISTANCE", "COVERAGE", "AVG RSSI", "BEST", "WORST", "WEAK PTS", "NO ANSWER"};
  for (int i = 0; i < 8; i++) {
    int x = 4 + (i % 4) * 78, y = 72 + (i / 4) * 34;
    bool hot = (i == 7 && dead) || (i == 2 && cov < 70);
    cc(x, y, 74, 31, 4, BG, hot ? AC : DIM);
    txt(K[i], x + 5, y + 12, fS, DIM);
    char b[20]; snprintf(b, sizeof(b), "%s", v[i]); fit(b, 66, fM);
    txt(b, x + 5, y + 27, fM, hot ? AC : FG);
  }
  txt(L("RSSI DISTRIBUTION", "РОЗПОДІЛ RSSI"), 4, 152, fS, DIM);
  const char* BL[5] = {">-67", "-82", "-97", "<-97", "none"};
  int bm = 1; for (int b : bucket) if (b > bm) bm = b;
  for (int i = 0; i < 5; i++) {
    int x = 120 + i * 39, h = bucket[i] * 40 / bm, by = 194;
    uint16_t c = i < 2 ? AC : (i < 4 ? FG : col::RED);
    if (h) { canvas.fillRect(x, by - h, 32, h, mix(BG, c, 0.4f)); canvas.drawRect(x, by - h, 32, h, c); }
    char t[8]; snprintf(t, sizeof(t), "%d", bucket[i]); if (bucket[i]) txt(t, x + 16, by - h - 2, fS, FG, 0);
    txt(BL[i], x + 16, by + 12, fS, DIM, 0);
  }
  char line[96];
  if (dead) {
    dev::SvPt p; dev::svGet(firstDead, p);
    char ll[40]; llText(p.lat, p.lon, ll, sizeof(ll), 4);
    snprintf(line, sizeof(line), "%d %s \xC2\xB7 %s %s", dead, L("without answer", "без відповіді"), L("first", "перша"), ll);
  } else snprintf(line, sizeof(line), "%s", L("answer at every point", "відповідь у кожній точці"));
  char l1[48], l2[48];
  snprintf(l1, sizeof(l1), "%s", dead ? L("NO ANSWER AT:", "БЕЗ ВІДПОВІДІ:") : L("ALL POINTS OK", "УСІ ТОЧКИ OK"));
  txt(l1, 4, 168, fS, AC);
  snprintf(l2, sizeof(l2), "%s", line); fit(l2, 108, fS);
  txt(l2, 4, 182, fS, dead ? AC : FG);
  char tg[48], f[80]; targetText(tg, sizeof(tg)); snprintf(f, sizeof(f), "%s %s", L("vs", "до"), tg);
  bool msg = s_msg[0] && millis() - s_msgT < 4000;
  char ft[96]; snprintf(ft, sizeof(ft), "%s", msg ? s_msg : f); fit(ft, 250, fS);
  foot(ft);
}
void open() { s_detail = -1; s_focus = 2; }
void compose() {
  canvas.fillScreen(BG);
  hdr();
  char sb[40]; snprintf(sb, sizeof(sb), "%d pts", dev::svCount());
  sub("SITE SURVEY", sb);
  seg2(4, 47, 40, 50, "MAP", "STATS", s_stats, s_focus == 0);
  if (s_stats) composeStats(); else composeMap();
}
void say(const char* m) { snprintf(s_msg, sizeof(s_msg), "%s", m); s_msgT = millis(); }
void step(int d) {
  if (s_detail >= 0) { int n = dev::svCount(); if (n) s_detail = clampi(s_detail + d, 0, n - 1); return; }
  s_focus = clampi(s_focus + d, 0, s_stats ? 1 : 7);
}
void press() {
  if (s_detail >= 0) { s_detail = -1; return; }
  if (s_focus == 0) { s_stats = !s_stats; s_focus = 0; return; }
  if (s_stats) {
    char p[64];
    if (!dev::svCount()) { buzzer::error(); return; }
    if (dev::svExport(p, sizeof(p))) { buzzer::confirm(); char m[96]; snprintf(m, sizeof(m), "%s %s", L("saved", "збережено"), p + 7); say(m); }
    else { buzzer::error(); say(sdcard::state() == sdcard::MOUNTED ? L("could not write the file", "не вдалося записати файл") : L("no SD card", "немає SD-карти")); }
    return;
  }
  switch (s_focus) {
    case 1: {                                                    // target: AUTO -> heard nodes -> AUTO
      refreshTargets();
      uint32_t t = dev::svTarget(); int k = -1;
      for (int i = 0; i < s_tgN; i++) if (s_tg[i].id == t) k = i;
      dev::svSetTarget(k + 1 < s_tgN ? s_tg[k + 1].id : 0); return;
    }
    case 2:
      if (dev::svRecording()) dev::svRec(false);
      else if (!gps::hasFix()) { buzzer::error(); say(L("no GPS fix: cannot record", "немає GPS-фіксу: запис неможливий")); }
      else { dev::svRec(true); s_user = false; }
      return;
    case 3:
      if (dev::svRecording() || !dev::svCount()) { buzzer::error(); return; }
      dev::svClear(); s_detail = -1; return;
    case 4: if (s_z < 18) { s_z++; s_user = true; } return;
    case 5: if (s_z > 8) { s_z--; s_user = true; } return;
    case 6: s_user = false; return;
    default: {
      int n = dev::svCount();
      if (!n) { buzzer::error(); say(L("no points yet", "точок ще немає")); return; }
      s_detail = n - 1; return;
    }
  }
}
bool onTouch(const touch::Gesture&) { return false; }        // (touch build only)
}  // namespace survey

// the tool was opened from the list: start with the focus where it makes sense
void opened(int i) {
  switch (i) {
    case 0: snif::open(); break;
    case 1: link::open(); break;
    case 2: wifi::open(); break;
    case 3: ble::open(); break;
    default: survey::open(); break;
  }
}

}  // namespace dv
}  // namespace os
