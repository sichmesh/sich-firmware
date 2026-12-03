// ============================================================
//  ui_os.inc  -  SICH OS shell (look of the "SICH P4 UI prototype")
//
//  Green phosphor style: cut-corner panels, hazard stripe under the
//  header, faint scan lines. Included by main.cpp after ui_home.inc.
//  SICH-S3: laid out for the 2" 320x240 screen (P4 had 480x320) and for
//  the encoder: turn = select, press = open / change, hold = back.
//  Text y = baseline.
//
//  Phase 1: header / sub-header / footer, boot self-test, home (clock),
//  menu with the node radar, settings, screen + sound pages, about,
//  the drop-down shade for incoming messages, EN (default) / UA.
// ============================================================

namespace radiotrial { uint32_t leftMs(); }   // web_api.inc: new radio settings on trial (0 = none)
int batteryCached();                         // main.cpp: battery %, -1 = unknown

namespace os {

// ---------------------------------------------------------------- palette
constexpr uint16_t BG  = col::BG;          // #081008
constexpr uint16_t PN  = col::BAR;         // #0f1d0f
constexpr uint16_t FG  = col::WWHITE;      // #8fe388
constexpr uint16_t DIM = col::LINE;        // #3f6e3b
constexpr uint16_t AC  = col::GOLD;        // #d2ffb0
constexpr int W = disp::W, H = disp::H;

inline uint16_t mix(uint16_t a, uint16_t b, float t) { return ui::mix(a, b, t); }   // a -> b
const uint16_t FG12 = mix(BG, FG, 0.12f), FG14 = mix(BG, FG, 0.14f), FG20 = mix(BG, FG, 0.20f),
               FG30 = mix(BG, FG, 0.30f), DIM35 = mix(BG, DIM, 0.35f), DIM50 = mix(BG, DIM, 0.5f),
               HAZ = mix(BG, AC, 0.55f), PNFG = mix(PN, FG, 0.12f), DIMTXT = mix(DIM, FG, 0.25f);

// ---------------------------------------------------------------- fonts
// fS: 6x13 (prototype 10-12 px), fM: Unifont 16 (13-16 px), fL: 10x20 (18-20 px)
const lgfx::IFont* fS = &fontSmall;
const lgfx::IFont* fM = UI_FONT;
const lgfx::IFont* fL = &fontLarge;

// ---------------------------------------------------------------- layout (320 x 240)
//   0..19  header        20..22 hazard stripe
//  23..42  sub-header    (screens with a title)
//  45..218 content       221..239 footer
constexpr int HDR_H = 20, SUB_Y = 23, SUB_H = 20, CY0 = 46, FOOT_Y = 221, FOOT_BL = 235;

// ---------------------------------------------------------------- language
bool g_ua = false;                       // English by default (as the prototype)
inline const char* L(const char* en, const char* ua) { return g_ua ? ua : en; }
// names shown on the screen in the chosen language (the modules keep English for logs / the radio text)
const char* ewName(int st) { switch (st) { case 0: return L("CLEAR", "ЧИСТО"); case 1: return L("SUSPECT", "ПІДОЗРА"); case 2: return L("JAMMING", "ГЛУШІННЯ"); default: return L("NO DATA", "БЕЗ ДАНИХ"); } }
const char* ewNameLo(int st) { switch (st) { case 0: return L("clear", "чисто"); case 1: return L("suspect", "підозра"); case 2: return L("jamming", "глушіння"); default: return L("no data", "без даних"); } }
const char* sosName(int t) { switch (t) { case 1: return L("MEDICAL", "МЕДИЧНИЙ"); case 2: return L("UNDER FIRE", "ПІД ОБСТРІЛОМ"); default: return L("GENERAL", "ЗАГАЛЬНИЙ"); } }
void loadLang() { Preferences p; p.begin("ui", true); g_ua = p.getUChar("ua", 0) != 0; p.end(); }
void saveLang() { Preferences p; p.begin("ui", false); p.putUChar("ua", g_ua ? 1 : 0); p.end(); }

// device serial = last 2 bytes of our node id ("04A7")
const char* sn() { static char b[6]; snprintf(b, sizeof(b), "%04X", (unsigned)(mesh::nodeId() & 0xFFFF)); return b; }

// ---------------------------------------------------------------- text with symbols
// The bitmap fonts lack · ° ▲ ▼ ◀ ▶ ⏎ ✓ ✕ × › … ♪ ✉ ⚠ ◤ ◎ - those are drawn as shapes
// in a cell of one character width, so strings can be written as in the prototype.
enum Sym : uint8_t { S_NONE, S_DOT, S_DEG, S_UP, S_DN, S_LT, S_RT, S_RET, S_CHK, S_X, S_GT, S_ELL, S_NOTE, S_MAIL, S_WARN, S_CORNER, S_HL, S_HD, S_BULL, S_APPROX };
Sym symAt(const char* s, int& len) {
  const uint8_t* u = (const uint8_t*)s;
  len = 2;
  if (u[0] == 0xC2 && u[1] == 0xB7) return S_DOT;
  if (u[0] == 0xC2 && u[1] == 0xB0) return S_DEG;
  if (u[0] == 0xC3 && u[1] == 0x97) return S_X;
  len = 3;
  if (u[0] == 0xE2) {
    uint16_t k = (u[1] << 8) | u[2];
    switch (k) {
      case 0x96B2: return S_UP;   case 0x96BC: return S_DN;
      case 0x9780: return S_LT;   case 0x96B6: return S_RT;
      case 0x8F8E: return S_RET;  case 0x9C93: return S_CHK;
      case 0x9C95: return S_X;    case 0x80BA: return S_GT;
      case 0x80A6: return S_ELL;  case 0x99AA: return S_NOTE;
      case 0x9C89: return S_MAIL; case 0x9AA0: return S_WARN;
      case 0x97A4: return S_CORNER;
      case 0x9481: return S_HL;   case 0x9485: return S_HD;
      case 0x978E: return S_BULL;
      case 0x8988: return S_APPROX;
    }
  }
  len = 1;
  return S_NONE;
}
void drawSym(Sym s, int x, int y, int cw, int a, uint16_t c) {    // cell x..x+cw, baseline y, ascent a
  int cx = x + cw / 2, my = y - a / 2;
  switch (s) {
    case S_DOT:  canvas.fillRect(cx - 1, my, 2, 2, c); break;
    case S_DEG:  canvas.drawCircle(cx, y - a + 2, 2, c); break;
    case S_UP:   canvas.fillTriangle(x + 1, y - 1, x + cw - 2, y - 1, cx, y - a + 2, c); break;
    case S_DN:   canvas.fillTriangle(x + 1, y - a + 2, x + cw - 2, y - a + 2, cx, y - 1, c); break;
    case S_LT:   canvas.fillTriangle(x + cw - 2, y - a + 1, x + cw - 2, y - 1, x + 1, my, c); break;
    case S_RT:   canvas.fillTriangle(x + 1, y - a + 1, x + 1, y - 1, x + cw - 2, my, c); break;
    case S_RET:  canvas.drawFastVLine(x + cw - 2, y - a + 2, a / 2, c);
                 canvas.drawFastHLine(x + 2, my + 1, cw - 3, c);
                 canvas.drawLine(x + 2, my + 1, x + 4, my - 1, c); canvas.drawLine(x + 2, my + 1, x + 4, my + 3, c); break;
    case S_CHK:  canvas.drawLine(x + 1, my, cx - 1, y - 2, c); canvas.drawLine(cx - 1, y - 2, x + cw - 1, y - a + 2, c); break;
    case S_X:    canvas.drawLine(x + 1, y - a + 2, x + cw - 2, y - 1, c); canvas.drawLine(x + 1, y - 1, x + cw - 2, y - a + 2, c); break;
    case S_GT:   canvas.drawLine(cx - 2, y - a + 2, cx + 2, my, c); canvas.drawLine(cx + 2, my, cx - 2, y - 1, c); break;
    case S_ELL:  for (int k = 0; k < 3; k++) canvas.fillRect(x + 1 + k * (cw / 3), y - 2, 1, 1, c); break;
    case S_NOTE: canvas.fillCircle(cx - 1, y - 3, 2, c); canvas.drawFastVLine(cx + 1, y - a + 1, a - 3, c);
                 canvas.drawLine(cx + 1, y - a + 1, cx + 3, y - a + 3, c); break;
    case S_MAIL: canvas.drawRect(x, y - a + 3, cw, a - 3, c); canvas.drawLine(x, y - a + 3, cx, my + 1, c);
                 canvas.drawLine(x + cw - 1, y - a + 3, cx, my + 1, c); break;
    case S_WARN: canvas.drawTriangle(cx, y - a + 1, x, y - 1, x + cw - 1, y - 1, c);
                 canvas.drawFastVLine(cx, y - a + 5, a - 9, c); canvas.drawPixel(cx, y - 3, c); break;
    case S_CORNER: canvas.fillTriangle(x, y - a + 1, x + cw - 1, y - a + 1, x, y, c); break;
    case S_HL:   canvas.fillRect(x, my, cw, 2, c); break;                                   // ━ solid line
    case S_HD:   for (int k = 0; k < cw; k += 3) canvas.fillRect(x + k, my, 2, 1, c); break; // ┅ dashed line
    case S_APPROX: for (int k = 0; k < 2; k++) for (int xx = 0; xx < cw - 1; xx++) canvas.drawPixel(x + xx, my - 2 + k * 4 + (int)lroundf(sinf(xx * 6.283f / (cw - 1)) * 1.2f), c); break;   // ≈
    case S_BULL: canvas.drawCircle(cx, my, cw / 2, c); canvas.fillCircle(cx, my, cw / 4 > 1 ? cw / 4 : 1, c); break;  // ◎
    default: break;
  }
}
// width of a string in the current font, symbols = one character cell
int strW(const char* s) {
  int cw = canvas.textWidth("0"), w = 0;
  char run[160]; int rn = 0;
  while (*s) {
    int len; Sym k = symAt(s, len);
    if (k != S_NONE) { run[rn] = 0; w += rn ? canvas.textWidth(run) : 0; rn = 0; w += cw; s += len; continue; }
    if (rn < (int)sizeof(run) - 1) run[rn++] = *s;
    s++;
  }
  run[rn] = 0; if (rn) w += canvas.textWidth(run);
  return w;
}
// draw text; x is left / centre / right by `align` (-1, 0, +1); y = baseline
int txt(const char* s, int x, int y, const lgfx::IFont* f, uint16_t c, int align = -1) {
  canvas.setFont(f);
  canvas.setTextColor(c);
  canvas.setTextDatum(textdatum_t::baseline_left);
  int w = strW(s);
  if (align == 0) x -= w / 2; else if (align > 0) x -= w;
  int cw = canvas.textWidth("0"), a = canvas.fontHeight() * 3 / 4;
  char run[160]; int rn = 0, cx = x;
  auto flush = [&]() { if (!rn) return; run[rn] = 0; canvas.drawString(run, cx, y); cx += canvas.textWidth(run); rn = 0; };
  while (*s) {
    int len; Sym k = symAt(s, len);
    if (k != S_NONE) { flush(); drawSym(k, cx, y, cw, a, c); cx += cw; s += len; continue; }
    if (rn < (int)sizeof(run) - 1) run[rn++] = *s;
    s++;
  }
  flush();
  return w;
}
// cut a UTF-8 string so it fits maxW in font f (adds an ellipsis)
void fit(char* s, int maxW, const lgfx::IFont* f) {
  canvas.setFont(f);
  if (strW(s) <= maxW) return;
  int n = strlen(s);
  while (n > 0) {
    n--; while (n > 0 && (s[n] & 0xC0) == 0x80) n--;
    s[n] = 0;
    char t[200]; snprintf(t, sizeof(t), "%s\xE2\x80\xA6", s);
    if (strW(t) <= maxW) { strcpy(s, t); return; }
  }
}

// copy into d (n bytes) without cutting a UTF-8 character in half
void copyCut(char* d, int n, const char* s) {
  int k = 0;
  while (s[k] && k < n - 1) {
    uint8_t c = (uint8_t)s[k]; int len = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : 4;
    if (k + len > n - 1) break;
    k += len;
  }
  memcpy(d, s, k); d[k] = 0;
}

// ---------------------------------------------------------------- shapes
// panel with the top-left and bottom-right corners cut (the prototype's cc())
void ccFill(int x, int y, int w, int h, int k, uint16_t c) {
  canvas.fillRect(x, y + k, w, h - 2 * k, c);
  canvas.fillRect(x + k, y, w - k, k, c);
  canvas.fillTriangle(x, y + k, x + k, y, x + k, y + k, c);
  canvas.fillRect(x, y + h - k, w - k, k, c);
  canvas.fillTriangle(x + w - k, y + h - k, x + w - 1, y + h - k, x + w - k, y + h - 1, c);
}
void ccLine(int x, int y, int w, int h, int k, uint16_t c, int thick = 1) {
  for (int t = 0; t < thick; t++) {
    int X = x + t, Y = y + t, Wd = w - 2 * t, Ht = h - 2 * t;
    canvas.drawFastHLine(X + k, Y, Wd - k, c);
    canvas.drawFastVLine(X + Wd - 1, Y, Ht - k, c);
    canvas.drawLine(X + Wd - 1, Y + Ht - k, X + Wd - k, Y + Ht - 1, c);
    canvas.drawFastHLine(X, Y + Ht - 1, Wd - k, c);
    canvas.drawFastVLine(X, Y + k, Ht - k, c);
    canvas.drawLine(X, Y + k, X + k, Y, c);
  }
}
void cc(int x, int y, int w, int h, int k, uint16_t fill, uint16_t stroke, int thick = 1) {
  if (fill != BG) ccFill(x, y, w, h, k, fill);
  ccLine(x, y, w, h, k, stroke, thick);
}
// a button as in the prototype: fg 12 % (30 % when on), accent outline, label centred
void btn(int x, int y, int w, int h, const char* l, bool on = false) {
  cc(x, y, w, h, 6, on ? FG30 : FG12, AC, 2);
  txt(l, x + w / 2, y + h / 2 + 5, fM, AC, 0);
}
// corner brackets (the [ ] marks around blocks)
void brackets(int x0, int y0, int x1, int y1, int L = 12) {
  canvas.drawFastVLine(x0, y0, L, DIM); canvas.drawFastHLine(x0, y0, L, DIM);
  canvas.drawFastHLine(x1 - L, y0, L, DIM); canvas.drawFastVLine(x1, y0, L, DIM);
  canvas.drawFastVLine(x1, y1 - L, L, DIM); canvas.drawFastHLine(x1 - L, y1, L + 1, DIM);
  canvas.drawFastHLine(x0, y1, L, DIM); canvas.drawFastVLine(x0, y1 - L, L, DIM);
}
// diagonal hazard stripes (pattern 10 px, 5 px filled, skewed 45°)
void hazard(int y, int h) {
  for (int r = 0; r < h; r++) {
    int yy = y + r;
    for (int x = 0; x < W;) {
      int u = ((x + yy) % 10 + 10) % 10;
      if (u < 5) { int run = 5 - u; if (x + run > W) run = W - x; canvas.drawFastHLine(x, yy, run, HAZ); x += run; }
      else x += 10 - u;
    }
  }
}
// faint scan lines over the whole frame (fg 6 % every 3rd row)
void scanlines(int x0 = 0, int y0 = 0, int w = W, int h = H) {
  uint16_t* b = (uint16_t*)canvas.getBuffer();
  if (!b) return;
  const uint32_t f = px_unpack((uint16_t)((FG >> 8) | (FG << 8)));
  int ys = (y0 + 2) / 3 * 3;
  for (int y = ys; y < y0 + h && y < H; y += 3) {
    uint16_t* p = b + y * W;
    for (int x = x0; x < x0 + w && x < W; x++) p[x] = px_pack(px_lerp(px_unpack(p[x]), f, 2));
  }
}
// signal bars (4 steps by RSSI)
void bars(int x, int y, int rssi) {
  int b = rssi > -80 ? 4 : rssi > -90 ? 3 : rssi > -100 ? 2 : 1;
  for (int k = 0; k < 4; k++) canvas.fillRect(x + k * 6, y - (k + 1) * 3, 4, (k + 1) * 3, k < b ? FG : DIM50);
}

// ---------------------------------------------------------------- live data helpers
struct NV { uint32_t id; int rssi, snr; uint32_t age; };
int nodes(NV* out, int maxN, uint32_t maxAgeMs = 15UL * 60 * 1000) {     // newest maxN, newest first
  NV all[48]; int n = 0, total = mesh::nodeAll();
  for (int i = 0; i < total && n < 48; i++) {
    mesh::NodeInfo ni;
    if (!mesh::nodeGet(i, ni) || ni.ageMs > maxAgeMs) continue;
    all[n++] = {ni.id, ni.rssi, ni.snr, ni.ageMs};
  }
  for (int i = 1; i < n; i++) { NV t = all[i]; int j = i - 1; while (j >= 0 && all[j].age > t.age) { all[j + 1] = all[j]; j--; } all[j + 1] = t; }
  if (n > maxN) n = maxN;
  memcpy(out, all, n * sizeof(NV));
  return n;
}
bool freshest(NV& o) { NV a[1]; NV all[32]; int n = nodes(all, 32); if (!n) return false; a[0] = all[0]; o = a[0]; return true; }
// local time from the GPS-synced clock
bool now(struct tm& t) {
  if (!gps::timeValid()) return false;
  gps::toLocal(time(nullptr), t);
  return true;
}

// ---------------------------------------------------------------- header / sub-header / footer
void hdr(bool clock = true) {
  canvas.fillRect(0, 0, W, HDR_H, PN);
  char b[24];
  snprintf(b, sizeof(b), "\xE2\x97\xA4 SICH-%s", sn());              // the node's name (its Bluetooth / Wi-Fi name too), always
  txt(b, 5, 15, fS, AC);
  if (clock) { char hm[6]; gps::localHHMM(hm); txt(hm, 140, 16, fM, AC, 0); }
  if (dev::unlocked()) {                                                // developer mode on: a tag between the name and the clock
    canvas.setFont(fS); const int lw = strW(b);
    canvas.setFont(fM); const int cl = clock ? 140 - canvas.textWidth("00:00") / 2 - 4 : 160;
    canvas.setFont(fS);
    const char* t = "DEV MODE"; int tw = strW(t);
    const int x0 = 5 + lw + 5;
    if (x0 + tw + 6 > cl) { t = "DEV"; tw = strW(t); }
    if (x0 + tw + 6 <= cl) { canvas.fillRect(x0, 3, tw + 6, 14, AC); txt(t, x0 + 3, 14, fS, BG); }
  }
  { int es = ew::overall();                                                       // EW: jamming / suspicious noise
    if (es == ew::JAM) { canvas.fillRect(166, 3, 24, 14, AC); txt("EW", 178, 14, fS, BG, 0); }
    else if (es == ew::SUSPECT) { canvas.drawRect(166, 3, 24, 14, AC); txt("EW", 178, 14, fS, AC, 0); } }
  if (sos::active() && ((millis() / 500) & 1 || !clock)) { canvas.fillRect(78, 3, 28, 14, AC); txt("SOS", 92, 14, fS, BG, 0); }   // our SOS is on
  char r[40], g[12], l[16];
  if (!gps::isEnabled()) snprintf(g, sizeof(g), "GPS OFF");
  else if (gps::hasFix()) snprintf(g, sizeof(g), "GPS %d", gps::sats());
  else snprintf(g, sizeof(g), "GPS --");
  NV fr;
  uint32_t tl = radiotrial::leftMs();
  if (tl) snprintf(l, sizeof(l), "TRY %us", (unsigned)((tl + 999) / 1000));       // web panel: keep or the old settings come back
  else if (scan::on(scan::B868)) snprintf(l, sizeof(l), "LoRa SCAN");                 // the scanner holds 868: no mesh
  else if (!mesh::radioOk()) snprintf(l, sizeof(l), "LoRa OFF");
  else if (freshest(fr) && fr.age < 10UL * 60 * 1000) snprintf(l, sizeof(l), "LoRa %d", fr.rssi);
  else snprintf(l, sizeof(l), "LoRa ON");
  snprintf(r, sizeof(r), "%s  %s", g, l);
  { int bp = ::batteryCached();                        // battery, when the divider reads one
    if (bp >= 0) { char bt[8]; snprintf(bt, sizeof(bt), "  %d%%", bp); strncat(r, bt, sizeof(r) - strlen(r) - 1); } }
  txt(r, 315, 15, fS, FG, 1);
  hazard(HDR_H, 3);
}

void sub(const char* title, const char* right = "") {
  canvas.fillRect(0, SUB_Y, W, SUB_H, PN);
  txt("\xE2\x97\x80", 5, SUB_Y + 15, fM, AC);
  txt(title, 20, SUB_Y + 15, fM, AC);
  if (right && *right) txt(right, 315, SUB_Y + 14, fS, DIM, 1);
}
// footer: "◀ BACK" = hold the knob (or Esc on the keyboard), then the hint
void foot(const char* hint, const char* right = "", bool back = true) {
  canvas.fillRect(0, FOOT_Y, W, H - FOOT_Y, BG);
  canvas.drawFastHLine(0, FOOT_Y, W, DIM);
  int x = 5;
  if (back) { txt(L("\xE2\x97\x80 HOLD", "\xE2\x97\x80 УТРИМ"), 5, FOOT_BL, fS, AC); x = 58; }
  txt(hint, x, FOOT_BL, fS, DIM);
  if (right && *right) txt(right, 315, FOOT_BL, fS, AC, 1);
}
bool hitBack(int, int) { return false; }   // (touch build only)

// ---------------------------------------------------------------- logo (recoloured bitmaps)
// the gold trident / SICH word bitmaps, drawn in one colour by their brightness
void tintImage(const uint16_t* img, int iw, int ih, int cx, int cy, float zoom, uint16_t c) {
  int dw = (int)(iw * zoom), dh = (int)(ih * zoom);
  int x0 = cx - dw / 2, y0 = cy - dh / 2;
  uint16_t* b = (uint16_t*)canvas.getBuffer();
  if (!b) return;
  const uint32_t cu = px_unpack((uint16_t)((c >> 8) | (c << 8)));
  for (int j = 0; j < dh; j++) {
    int y = y0 + j; if (y < 0 || y >= H) continue;
    int sy = (int)(j / zoom); if (sy >= ih) sy = ih - 1;
    for (int i = 0; i < dw; i++) {
      int x = x0 + i; if (x < 0 || x >= W) continue;
      int sx = (int)(i / zoom); if (sx >= iw) sx = iw - 1;
      uint16_t p = img[sy * iw + sx];
      if (!p) continue;
      int r = (p >> 11) << 3, g = ((p >> 5) & 63) << 2, bl = (p & 31) << 3;
      int lum = r > g ? r : g; if (bl > lum) lum = bl;
      int fi = (lum - 24) * 32 / 40; if (fi <= 0) continue; uint32_t f = fi > 32 ? 32 : (uint32_t)fi;
      uint16_t* d = b + y * W + x;
      *d = px_pack(px_lerp(px_unpack(*d), cu, f));
    }
  }
}

// ================================================================= BOOT
namespace boot {
struct Line { const char* name; char res[12]; bool ok, shown; };
Line s_ln[10];
int  s_n = 0, s_pct = 0;
constexpr int LY0 = 58, LSTEP = 13;

void corners(int x0, int y0, int x1, int y1) {
  canvas.drawFastVLine(x0, y0, 8, DIM); canvas.drawFastHLine(x0, y0, 9, DIM);
  canvas.drawFastHLine(x1 - 8, y0, 9, DIM); canvas.drawFastVLine(x1, y0, 8, DIM);
  canvas.drawFastVLine(x1, y1 - 7, 8, DIM); canvas.drawFastHLine(x1 - 8, y1, 9, DIM);
  canvas.drawFastHLine(x0, y1, 9, DIM); canvas.drawFastVLine(x0, y1 - 7, 8, DIM);
}
void frame() {
  canvas.fillScreen(BG);
  canvas.fillRect(0, 0, W, HDR_H, PN);
  txt("SICH MESH " FW_VERSION, 5, 15, fS, AC);
  char b[16]; snprintf(b, sizeof(b), "S/N %s", sn());
  txt(b, 315, 15, fS, FG, 1);
  hazard(HDR_H, 3);
  corners(4, 28, 148, 186);                  // logo block
  corners(154, 28, 315, 186);                // self-test block
  tintImage(LOGO_DATA, LOGO_W, LOGO_H, 76, 82, 0.78f, FG);
  tintImage(SICHWORD_DATA, SICHWORD_W, SICHWORD_H, 76, 148, 0.66f, AC);
  txt("PEOPLE'S NON-COMMERCIAL", 76, 172, fS, DIM, 0);
  txt("PROJECT", 76, 183, fS, DIM, 0);
  txt("SELF-TEST", 160, 42, fS, DIM);
  for (int i = 0; i < s_n; i++) {
    if (!s_ln[i].shown) continue;
    int y = LY0 + i * LSTEP;
    char nm[40]; snprintf(nm, sizeof(nm), "%s", s_ln[i].name);
    int k = strlen(nm); while (k < 17) nm[k++] = '.'; nm[k] = 0;
    txt(nm, 160, y, fS, FG);
    char r[16];
    if (s_ln[i].ok && strcmp(s_ln[i].res, "OK") == 0) snprintf(r, sizeof(r), "[ OK ]"); else snprintf(r, sizeof(r), "%s", s_ln[i].res);
    txt(r, 311, y, fS, s_ln[i].ok ? AC : FG, 1);
  }
  txt("LOADING", 5, 203, fS, DIM);
  char pc[8]; snprintf(pc, sizeof(pc), "%d%%", s_pct);
  txt(pc, 315, 203, fS, FG, 1);
  txt("[", 4, 222, fS, DIM); txt("]", 316, 222, fS, DIM, 1);
  int lit = s_pct * 46 / 100;
  for (int i = 0; i < 46; i++) {
    int x = 14 + (int)(i * 6.3f);
    uint16_t c = i < lit ? FG : DIM35;
    canvas.fillRect(x, 211, 2, 2, c); canvas.fillRect(x, 215, 2, 2, c); canvas.fillRect(x, 219, 2, 2, c);
  }
  scanlines();
  canvas.pushSprite(0, 0);
}
// add a self-test line (shown once its result is known)
int add(const char* name) { if (s_n >= 10) return 9; s_ln[s_n] = {name, "", false, false}; return s_n++; }
void result(int i, const char* res, bool ok) {
  snprintf(s_ln[i].res, sizeof(s_ln[i].res), "%s", res);
  s_ln[i].ok = ok; s_ln[i].shown = true;
  buzzer::click();
  frame();
}
void progress(int pct, int ms = 0) {
  int from = s_pct;
  if (ms <= 0 || pct <= from) { s_pct = pct; frame(); return; }
  uint32_t t0 = millis();
  while (true) {
    uint32_t t = millis() - t0;
    if (t >= (uint32_t)ms) break;
    s_pct = from + (pct - from) * (int)t / ms;
    frame();
    buzzer::update();
    delay(16);
  }
  s_pct = pct; frame();
}
void fadeIn() {
  frame();
  for (int b = 0; b <= 255; b += 15) { splash::backlight(b); delay(12); }
  splash::backlight(255);
}
}  // namespace boot

// ================================================================= HOME (clock)
namespace home {
void compose() {
  canvas.fillScreen(BG);
  hdr(false);
  brackets(24, 46, 296, 162, 10);
  struct tm t;
  bool tv = now(t);
  char hm[6], ss[4];
  if (tv) { snprintf(hm, sizeof(hm), "%02d:%02d", t.tm_hour, t.tm_min); snprintf(ss, sizeof(ss), ":%02d", t.tm_sec); }
  else { strcpy(hm, "--:--"); strcpy(ss, ":--"); }
  canvas.setFont(&fontClock); canvas.setTextDatum(textdatum_t::baseline_center); canvas.setTextColor(AC);
  canvas.drawString(hm, 152, 110);
  int hw = canvas.textWidth(hm);
  canvas.setFont(&fontSec); canvas.setTextDatum(textdatum_t::baseline_left); canvas.setTextColor(FG);
  canvas.drawString(ss, 152 + hw / 2 + 4, 110);
  char d[48];
  static const char* DOW_EN[7] = {"SUN", "MON", "TUE", "WED", "THU", "FRI", "SAT"};
  static const char* DOW_UA[7] = {"НД", "ПН", "ВТ", "СР", "ЧТ", "ПТ", "СБ"};
  if (tv) {                                                       // no time yet: just the --:-- clock
    snprintf(d, sizeof(d), "%s \xC2\xB7 %02d.%02d.%04d", g_ua ? DOW_UA[t.tm_wday] : DOW_EN[t.tm_wday], t.tm_mday, t.tm_mon + 1, t.tm_year + 1900);
    txt(d, 160, 134, fM, FG, 0);
  }
  char c[64] = "";                                               // no position yet: nothing
  if (gps::hasFix()) snprintf(c, sizeof(c), "%.4f\xC2\xB0N  %.4f\xC2\xB0" "E  \xC2\xB7  %.0f m", gps::lat(), gps::lon(), gps::altM());
  else if (gps::hasLastFix()) snprintf(c, sizeof(c), "%s %.4f\xC2\xB0N  %.4f\xC2\xB0" "E", L("LAST", "ОСТАННЯ"), gps::lastLat(), gps::lastLon());
  if (c[0]) txt(c, 160, 152, fS, DIM, 0);
  // MENU button (turn or press the knob)
  cc(95, 184, 130, 32, 6, FG12, AC, 2);
  for (int k = 0; k < 3; k++) canvas.fillRect(124, 192 + k * 6, 16, 3, AC);
  txt(L("MENU", "МЕНЮ"), 148, 206, fM, AC);
}
}  // namespace home

bool nodeVector(const mesh::NodeInfo& n, float& km, float& deg);   // below, with the NODES screens

// ================================================================= MENU
namespace net {
void menuInfo(char* sub, char* right);      // ui_net.inc
// the name on the screens, in one place
inline const char* title() { return L("ORLYK", "ОРЛИК"); }
}
namespace menu {
int mSel = 0, mOff = 0;
// OURS: chat, ORLYK, nodes, map, navigation, SOS. THE AIR (any network, not only ours): the LoRa
// scanner, the radar, EW. Then SETTINGS (and DEVELOPER when unlocked).
enum { M_CHAT, M_NET, M_NODES, M_MAP, M_NAV, M_SOS, M_SCAN, M_RADAR, M_EW, M_SETTINGS, M_DEV };
int N = 10;                                  // 11 with DEVELOPER (unlocked)
constexpr int VIS = 5, Y0 = 26, STEP = 39, CW = 202, RX = 266, RY = 78, RR = 44;
void syncN() { N = dev::unlocked() ? 11 : 10; }
bool isAir(int i) { return i == M_SCAN || i == M_RADAR || i == M_EW; }
const char* name(int i) {
  static const char* EN[11] = {"CHAT", "", "NODES", "MAP", "NAVIGATION", "SOS", "LORA SCANNER", "RADAR", "EW", "SETTINGS", "DEVELOPER"};
  static const char* UA[11] = {"ЧАТ", "", "ВУЗЛИ", "КАРТА", "НАВІГАЦІЯ", "SOS", "СКАНЕР LORA", "РАДАР", "РЕБ", "НАЛАШТУВАННЯ", "DEVELOPER"};
  if (i == M_NET) return net::title();
  return g_ua ? UA[i] : EN[i];
}
void info(int i, char* sub, char* right) {
  switch (i) {
    case M_NAV: {
      float h = compass::available() ? compass::heading() : -1;
      if (h >= 0 && gps::hasFix()) snprintf(sub, 96, "%s %03d\xC2\xB0 \xC2\xB7 GPS %d %s", L("compass", "компас"), (int)lroundf(h) % 360, gps::sats(), L("sats", "суп."));
      else if (h >= 0) snprintf(sub, 96, "%s %03d\xC2\xB0 \xC2\xB7 %s", L("compass", "компас"), (int)lroundf(h) % 360, L("location", "локація"));
      else snprintf(sub, 96, "%s", L("compass \xC2\xB7 location", "компас \xC2\xB7 локація"));
      snprintf(right, 8, "%s", h >= 0 ? "N" : "--"); } break;
    case M_SCAN: {
      int nn = scan::nodeCount();
      if (nn) snprintf(sub, 96, "%d %s \xC2\xB7 Meshtastic \xC2\xB7 MeshCore \xC2\xB7 LoRaWAN", nn, L("found", "знайдено"));
      else snprintf(sub, 96, "%s", L("other networks: Meshtastic, MeshCore, LoRaWAN", "інші мережі: Meshtastic, MeshCore, LoRaWAN"));
      snprintf(right, 8, "%02d", nn > 99 ? 99 : nn); } break;
    case M_RADAR: {
      int np = scan::posCount();
      snprintf(sub, 96, "%s \xC2\xB7 %d %s", L("ours and others by position", "наші й чужі за позицією"), np, L("others", "чужих"));
      snprintf(right, 8, "%s", gps::hasFix() ? "GPS" : "--"); } break;
    case M_CHAT: { int u = chat::unread();
      if (u) snprintf(sub, 96, "%d %s", u, u > 1 ? L("new messages", "нових повідомлень") : L("new message", "нове повідомлення"));
      else snprintf(sub, 96, "%s", L("no new messages", "нових немає"));
      int nc = chat::convCount(); snprintf(right, 8, "%02d", nc > 99 ? 99 : nc); } break;
    case M_NET: net::menuInfo(sub, right); break;
    case M_MAP:
      if (gps::hasFix()) snprintf(sub, 96, "%s \xC2\xB7 %d %s", L("GPS fix", "GPS фікс"), gps::sats(), L("sats", "суп."));
      else snprintf(sub, 96, "%s", gps::isEnabled() ? L("no GPS fix yet", "GPS шукає") : L("GPS off", "GPS вимкнено"));
      snprintf(right, 8, "%s", gps::hasFix() ? "GPS" : "--"); break;
    case M_NODES: snprintf(sub, 96, "%d %s", mesh::nodeCount(), L("heard \xC2\xB7 last 15 min", "чутно \xC2\xB7 за 15 хв"));
      snprintf(right, 8, "%02d", mesh::nodeCount() > 99 ? 99 : mesh::nodeCount()); break;
    case M_SOS:
      if (sos::active()) { snprintf(sub, 96, "%s \xC2\xB7 %s", L("ACTIVE \xC2\xB7 broadcasting", "АКТИВНИЙ \xC2\xB7 в ефірі"), sosName(sos::type())); snprintf(right, 8, "ON"); }
      else if (sos::inActive()) {
        sos::In e; char nm[16] = "?";
        for (int k = 0; k < sos::inCount(); k++) if (sos::inGet(k, e) && !e.cancelled && millis() - e.lastMs < 1800000UL) { mesh::nodeName(e.from, nm, sizeof(nm)); break; }
        snprintf(sub, 96, "%s: %s \xC2\xB7 %s", L("HEARD", "ЧУТИ"), nm, sosName(e.type)); snprintf(right, 8, "!!");
      } else { snprintf(sub, 96, "%s", L("emergency broadcast", "екстрений сигнал")); snprintf(right, 8, "!"); }
      break;
    case M_EW: {
      int es = ew::overall(); float nz;
      if (es == ew::CLEAR) {
        if (ew::noise(ew::B868, nz)) snprintf(sub, 96, "%s %d dBm \xC2\xB7 %s", L("noise", "шум"), (int)lroundf(nz), L("clear", "чисто"));
        else snprintf(sub, 96, "%s", L("noise monitor \xC2\xB7 clear", "монітор шуму \xC2\xB7 чисто"));
        snprintf(right, 8, "OK");
      } else {
        int b = ew::state(ew::B868) >= ew::state(ew::B433) && ew::state(ew::B868) != ew::NODATA ? ew::B868 : ew::B433;
        float bn; char nz2[24] = ""; if (ew::noise(b, bn)) snprintf(nz2, sizeof(nz2), " \xC2\xB7 %s %d dBm", L("noise", "шум"), (int)lroundf(bn));
        snprintf(sub, 96, "%s %s%s", b == ew::B868 ? "868" : "433", ewName(ew::state(b)), nz2);
        snprintf(right, 8, "%s", es == ew::JAM ? "!!" : "?");
      }
    } break;
    case M_SETTINGS: snprintf(sub, 96, "%s", L("radio \xC2\xB7 SICH network \xC2\xB7 device \xC2\xB7 link", "радіо \xC2\xB7 мережа SICH \xC2\xB7 пристрій \xC2\xB7 зв'язок")); snprintf(right, 8, "\xC2\xB7\xC2\xB7\xC2\xB7"); break;
    default: snprintf(sub, 96, "%s", L("sniffer \xC2\xB7 link \xC2\xB7 scan \xC2\xB7 survey", "сніфер \xC2\xB7 лінк \xC2\xB7 скан \xC2\xB7 покриття")); snprintf(right, 8, "DEV"); break;
  }
}
void clampOff() { syncN(); if (mSel >= N) mSel = N - 1; if (mSel < mOff) mOff = mSel; if (mSel > mOff + VIS - 1) mOff = mSel - VIS + 1; if (mOff < 0) mOff = 0; if (mOff > N - VIS) mOff = N - VIS; }

// angle of a node on the radar: hash of its id (nodes do not send coordinates yet)
float angleOf(uint32_t id) { uint32_t h = id * 2654435761u; return (h >> 8) % 360 * 0.0174533f; }
float radiusOf(int rssi) { float f = (-rssi - 40) / 90.0f; if (f < 0.12f) f = 0.12f; if (f > 1) f = 1; return f; }

void radar() {
  canvas.fillRect(214, 26, 102, 192, BG);
  boot::corners(214, 26, 315, 216);
  canvas.drawCircle(RX, RY, RR, DIM);
  for (int r : {29, 14})
    for (int a = 0; a < 360; a += 8) { float t = a * 0.0174533f; canvas.drawPixel(RX + (int)(cosf(t) * r), RY + (int)(sinf(t) * r), DIM); }
  canvas.drawFastHLine(RX - 47, RY, 95, DIM); canvas.drawFastVLine(RX, RY - 47, 95, DIM);
  float sw = (millis() % 3000) / 3000.0f * 6.28318f;
  NV nv[24]; int n = nodes(nv, 24);
  for (int i = 0; i < n; i++) {
    float a = angleOf(nv[i].id), r = radiusOf(nv[i].rssi) * (RR - 4);
    { mesh::NodeInfo ni; float km, deg; if (mesh::nodeFind(nv[i].id, ni) && nodeVector(ni, km, deg)) a = deg * 0.0174533f; }
    int x = RX + (int)(sinf(a) * r), y = RY - (int)(cosf(a) * r);
    float d = sw - (a - 1.5708f); while (d < 0) d += 6.28318f; while (d >= 6.28318f) d -= 6.28318f;
    uint16_t c = d < 0.9f ? AC : (nv[i].age < 60000 ? FG : DIM);
    canvas.fillRect(x - 2, y - 2, 5, 5, c);
  }
  canvas.drawWideLine(RX, RY, RX + cosf(sw) * RR, RY + sinf(sw) * RR, 1.2f, AC);
  canvas.fillCircle(RX, RY, 3, AC);
  char b[40];
  snprintf(b, sizeof(b), "%s: %d", L("NODES", "ВУЗЛИ"), mesh::nodeCount());
  txt(b, RX, 144, fM, AC, 0);
  NV fr; bool hf = freshest(fr);
  txt("SNR", 220, 166, fS, DIM);
  if (hf) snprintf(b, sizeof(b), "%+d dB", fr.snr); else snprintf(b, sizeof(b), "--");
  txt(b, 311, 166, fS, FG, 1);
  txt(L("QUEUE", "ЧЕРГА"), 220, 183, fS, DIM);
  int q = voice::state() == voice::SENDING ? voice::sendTotal() - voice::sendPart() : 0;
  snprintf(b, sizeof(b), "%d %s", q < 0 ? 0 : q, L("pkts", "пак."));
  txt(b, 311, 183, fS, FG, 1);
  txt(L("EW", "РЕБ"), 220, 200, fS, DIM);
  { char e[32]; snprintf(e, sizeof(e), "%s", ewNameLo(ew::overall()));
    txt(e, 311, 200, fS, ew::overall() == ew::CLEAR ? FG : AC, 1); }
}
void compose() {
  canvas.fillScreen(BG);
  hdr();
  clampOff();
  for (int j = 0; j < VIS; j++) {
    int i = mOff + j; if (i >= N) break;
    int y = Y0 + j * STEP; bool on = i == mSel, hot = (i == M_SOS && (sos::active() || sos::inActive())) || (i == M_EW && ew::overall() != ew::CLEAR);
    char sb[96], rt[8]; info(i, sb, rt);
    if (on) cc(4, y, CW, 36, 6, FG14, AC, 2); else cc(4, y, CW, 36, 6, BG, hot ? AC : DIM);
    if (on) txt("\xE2\x96\xB6", 11, y + 23, fS, AC);
    else { char k[4]; snprintf(k, sizeof(k), "%02d", i + 1); txt(k, 10, y + 23, fS, DIM); }
    txt(name(i), 30, y + 16, fM, on ? AC : FG);
    char sbf[96]; snprintf(sbf, sizeof(sbf), "%s", sb); fit(sbf, CW - 60, fS);
    txt(sbf, 30, y + 30, fS, DIM);
    txt(rt, CW - 5, y + 23, fM, on || hot ? AC : FG, 1);
    if ((i == M_SCAN || i == M_SETTINGS) && j > 0) canvas.drawFastHLine(10, y - 2, CW - 12, AC);   // a new group starts here
  }
  // scrollbar
  canvas.fillRect(208, Y0, 3, VIS * STEP - 3, DIM35);
  int th = (VIS * STEP - 3) * VIS / N;
  canvas.fillRect(208, Y0 + mOff * (VIS * STEP - 3 - th) / (N - VIS > 0 ? N - VIS : 1), 3, th, FG);
  radar();
  const char* grp = mSel < M_SCAN ? L("OURS", "НАШЕ") : (isAir(mSel) ? L("THE AIR", "ЕФІР") : "");
  foot(L("\xE2\x96\xB2\xE2\x96\xBC SELECT  \xE2\x8F\x8E OPEN", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E ВІДКРИТИ"), grp);
}
// only the radar moves: redraw it and send just that rectangle
void animate() {
  radar();
  scanlines(214, 26, 102, 192);
  lcd.setClipRect(214, 26, 102, 192);
  canvas.pushSprite(0, 0);
  lcd.clearClipRect();
}
int rowAt(int x, int y) {
  if (x > CW + 4 || y < Y0) return -1;
  int j = (y - Y0) / STEP;
  if (j >= VIS || (y - Y0) % STEP > 36) return -1;
  return mOff + j;
}
}  // namespace menu

// ================================================================= SETTINGS
namespace upd { void value(char* v); }        // SETTINGS row text of UPDATES (ui_upd.inc)
namespace settings {
void webValue(char* v);                       // SETTINGS row text of the web panel (ui_web.inc)
void btValue(char* v);                        // SETTINGS row text of BLUETOOTH (ui_bt.inc)
void secValue(char* v);                       // SETTINGS row text of SECURITY (ui_sec.inc)
void grpValue(char* v);                       // SETTINGS row text of SICH NETWORK (ui_grp.inc)
enum { S_RADIO, S_GRP, S_NAME, S_SHAREPOS, S_WIFI, S_WEB, S_BT, S_SEC, S_LANG, S_GPS, S_SOUND, S_VOICE, S_SHADE, S_SCREEN, S_TIME, S_STORAGE, S_UPDATE, S_DEVICE, S_LORAMON, S_N };   // ABOUT is inside DEVICE now
// SETTINGS is two levels: the groups, then a group's settings (a group of one opens that one at once)
enum { G_RADIO, G_NET, G_DEVICE, G_LINK, G_SEC, G_SYS, G_N };
const int8_t GROUP[G_N][10] = {
  {S_RADIO, S_LORAMON, -1},
  {S_GRP, -1},
  {S_NAME, S_SHAREPOS, S_GPS, S_TIME, S_LANG, S_SOUND, S_VOICE, S_SCREEN, S_SHADE, -1},
  {S_WIFI, S_WEB, S_BT, -1},
  {S_SEC, -1},
  {S_STORAGE, S_UPDATE, S_DEVICE, -1},
};
int s_grp = -1;                              // -1: the list of groups
int groupLen(int g) { int n = 0; while (n < 10 && GROUP[g][n] >= 0) n++; return n; }
int listLen() { return s_grp < 0 ? G_N : groupLen(s_grp); }
int itemAt(int row) { return s_grp < 0 || row < 0 || row >= groupLen(s_grp) ? -1 : GROUP[s_grp][row]; }
int groupOf(int item) { for (int g = 0; g < G_N; g++) for (int k = 0; k < groupLen(g); k++) if (GROUP[g][k] == item) return g; return 0; }
// where a setting's own page returns to: its row in its group (a group of one: the group's row)
void goTo(int item) {
  int g = groupOf(item);
  if (groupLen(g) == 1) { s_grp = -1; g_sel = g; return; }
  s_grp = g; g_sel = 0;
  for (int k = 0; k < groupLen(g); k++) if (GROUP[g][k] == item) g_sel = k;
}
const char* groupName(int g) {
  static const char* EN[G_N] = {"LORA RADIO", "SICH NETWORK", "DEVICE", "LINK", "SECURITY", "SYSTEM"};
  static const char* UA[G_N] = {"РАДІО LORA", "МЕРЕЖА SICH", "ПРИСТРІЙ", "ЗВ'ЯЗОК", "ЗАХИСТ", "СИСТЕМА"};
  return g_ua ? UA[g] : EN[g];
}
int sOff = 0;
int s_verTaps = 0; uint32_t s_verT = 0;      // taps on the firmware line (7 = DEVELOPER unlock)
uint32_t s_lockArm = 0;                      // LOCK DEV TOOLS tapped once: a second tap within 3 s locks
constexpr int VIS = 5, Y0 = 47, STEP = 34;
const char* name(int i) {
  static const char* EN[S_N] = {"RADIO", "SICH NETWORK", "NODE NAME", "SHARE POSITION", "WI-FI", "WEB PANEL", "BLUETOOTH", "SECURITY", "LANGUAGE", "GPS", "SOUND", "VOICE LIMIT", "SHADE TIMEOUT", "SCREEN", "TIME", "STORAGE", "UPDATES", "DEVICE", "OUR CHANNEL MONITOR"};
  static const char* UA[S_N] = {"РАДІО", "МЕРЕЖА SICH", "НАЗВА ВУЗЛА", "ДІЛИТИСЬ ПОЗИЦІЄЮ", "WI-FI", "ВЕБПАНЕЛЬ", "BLUETOOTH", "ЗАХИСТ", "МОВА", "GPS", "ЗВУК", "ЛІМІТ ГОЛОСУ", "ЧАС ШТОРКИ", "ЕКРАН", "ЧАС", "ПАМ'ЯТЬ", "ОНОВЛЕННЯ", "ПРИСТРІЙ", "МОНІТОР НАШОГО КАНАЛУ"};
  return g_ua ? UA[i] : EN[i];
}
// shade timeout + screen timeout (persisted in "ui")
const int SHADE_OPT[3] = {4, 6, 10};
const int SCR_OPT[6] = {15, 30, 60, 120, 300, 0};     // 0 = never
int s_shade = 1, s_scr = 2;
void load() { Preferences p; p.begin("ui", true); s_shade = p.getUChar("shade", 1); s_scr = p.getUChar("scr", 2); p.end();
  if (s_shade > 2) s_shade = 1; if (s_scr > 5) s_scr = 2; }
void save() { Preferences p; p.begin("ui", false); p.putUChar("shade", s_shade); p.putUChar("scr", s_scr); p.end(); }
int shadeMs() { return SHADE_OPT[s_shade] * 1000; }
uint32_t screenMs() { return SCR_OPT[s_scr] * 1000UL; }

void value(int i, char* v) {          // v holds 96 bytes
  switch (i) {
    case S_RADIO:
      if (!mesh::isEnabled()) snprintf(v, 96, "%s \xC2\xB7 %s", L("OFF", "ВИМК"), mesh::profileName());
      else {
        char f[16]; snprintf(f, sizeof(f), "%.3f", mesh::freqMHz());
        int k = strlen(f); while (k > 0 && f[k - 1] == '0') f[--k] = 0; if (k > 0 && f[k - 1] == '.') f[--k] = 0;
        snprintf(v, 96, "%s MHz \xC2\xB7 SF%d \xC2\xB7 %d dBm \xC2\xB7 %s", f, mesh::sf(), mesh::txPowerOut(), mesh::profileName());
      }
      break;
    case S_WIFI:
      if (wifinet::isConnected()) snprintf(v, 96, "%s \xC2\xB7 %s", L("connected", "підключено"), wifinet::ip());
      else snprintf(v, 96, "%s", wifinet::isEnabled() ? L("on \xC2\xB7 not connected", "увімк \xC2\xB7 не підключено") : L("off", "вимкнено"));
      break;
    case S_NAME:   snprintf(v, 96, "%s \xC2\xB7 !%08x", mesh::ownerName(), (unsigned)mesh::nodeId()); break;
    case S_WEB:    webValue(v); break;
    case S_SHAREPOS: snprintf(v, 96, "%s", mesh::sharePos() ? L("on \xC2\xB7 with the node info every 15 min", "увімк \xC2\xB7 разом з даними вузла раз на 15 хв")
                                                       : L("off \xC2\xB7 others see no distance to you", "вимк \xC2\xB7 інші не бачать відстані до вас")); break;
    case S_BT:     btValue(v); break;
    case S_SEC:    secValue(v); break;
    case S_GRP:    grpValue(v); break;
    case S_LANG:   snprintf(v, 96, "%s", g_ua ? "Українська" : "English"); break;
    case S_GPS:
      if (!gps::isEnabled()) snprintf(v, 96, "%s", L("off", "вимкнено"));
      else if (gps::hasFix()) snprintf(v, 96, "%s \xC2\xB7 %d %s", L("fix", "фікс"), gps::sats(), L("sats", "суп."));
      else snprintf(v, 96, "%s", L("on \xC2\xB7 searching", "увімк \xC2\xB7 пошук"));
      break;
    case S_SOUND:  snprintf(v, 96, "%s %d%% \xC2\xB7 %s %s", L("volume", "гучність"), buzzer::volume(), L("sounds", "звуки"), buzzer::isEnabled() ? L("on", "увімк") : L("off", "вимк")); break;
    case S_VOICE:  snprintf(v, 96, "%d s", voice::maxSeconds()); break;
    case S_SHADE:  snprintf(v, 96, "%d s", SHADE_OPT[s_shade]); break;
    case S_SCREEN: if (SCR_OPT[s_scr]) snprintf(v, 96, "%s %d s \xC2\xB7 %s %d%%", L("timeout", "згасання"), SCR_OPT[s_scr], L("brightness", "яскравість"), qs::s_bright);
                   else snprintf(v, 96, "%s \xC2\xB7 %s %d%%", L("always on", "завжди увімк"), L("brightness", "яскравість"), qs::s_bright); break;
    case S_TIME: { char zn[24]; gps::zoneName(gps::zone(), g_ua, zn, sizeof(zn));
                   snprintf(v, 96, "%s \xC2\xB7 %s", gps::timeValid() ? L("GPS sync", "з GPS") : L("no GPS time", "немає часу GPS"), zn); break; }
    case S_STORAGE:
      if (sdcard::state() == sdcard::MOUNTED) {
        uint64_t t = sdcard::totalBytes(), u = sdcard::usedBytes();
        snprintf(v, 96, "SD %s \xC2\xB7 %.1f GB \xC2\xB7 %d%% %s", sdcard::typeName(), t / 1e9, t ? (int)(u * 100 / t) : 0, L("used", "зайнято"));
      } else snprintf(v, 96, "%s", L("no SD card", "немає SD-карти"));
      break;
    case S_UPDATE: upd::value(v); break;
    case S_DEVICE: snprintf(v, 96, "%s", L("components \xC2\xB7 firmware \xC2\xB7 about SICH", "компоненти \xC2\xB7 прошивка \xC2\xB7 про SICH")); break;
    case S_LORAMON: snprintf(v, 96, "%lu %s", (unsigned long)mesh::sniffTotal(), L("packets heard", "пакетів почуто")); break;
    default: v[0] = 0; break;
  }
}
// the line under a group's name
void groupValue(int g, char* v) {
  switch (g) {
    case G_RADIO: value(S_RADIO, v); break;
    case G_NET:   value(S_GRP, v); break;
    case G_SEC:   value(S_SEC, v); break;
    case G_DEVICE: snprintf(v, 96, "%s \xC2\xB7 %s \xC2\xB7 GPS \xC2\xB7 %s \xC2\xB7 %s", mesh::ownerName(), g_ua ? "Українська" : "English", L("sound", "звук"), L("screen", "екран")); break;
    case G_LINK:  value(S_WIFI, v); { size_t k = strlen(v); snprintf(v + k, 96 - k, " \xC2\xB7 %s \xC2\xB7 Bluetooth", L("web panel", "вебпанель")); } break;
    default:      snprintf(v, 96, "%s", L("storage \xC2\xB7 updates \xC2\xB7 about the device", "пам'ять \xC2\xB7 оновлення \xC2\xB7 про пристрій")); break;
  }
}
void clampOff() { int n = listLen(); if (g_sel < 0) g_sel = 0; if (g_sel >= n) g_sel = n - 1;
  if (g_sel < sOff) sOff = g_sel; if (g_sel > sOff + VIS - 1) sOff = g_sel - VIS + 1; if (sOff > n - VIS) sOff = n - VIS; if (sOff < 0) sOff = 0; }
void compose() {
  canvas.fillScreen(BG);
  hdr();
  int n = listLen();
  char pos[12]; snprintf(pos, sizeof(pos), "%d / %d", g_sel + 1, n);
  sub(s_grp < 0 ? L("SETTINGS", "НАЛАШТУВАННЯ") : groupName(s_grp), pos);
  clampOff();
  for (int j = 0; j < VIS && sOff + j < n; j++) {
    int i = sOff + j, y = Y0 + j * STEP; bool on = i == g_sel;
    if (on) cc(4, y, 300, 31, 5, FG12, AC, 1); else cc(4, y, 300, 31, 5, BG, DIM);
    char v[96];
    if (s_grp < 0) { txt(groupName(i), 12, y + 14, fM, on ? AC : FG); groupValue(i, v); }
    else { txt(name(itemAt(i)), 12, y + 14, fM, on ? AC : FG); value(itemAt(i), v); }
    fit(v, 270, fS);
    txt(v, 12, y + 27, fS, DIM);
    txt("\xE2\x80\xBA", 296, y + 20, fM, on ? AC : DIM, 1);
  }
  if (n > VIS) {
    int Hs = VIS * STEP - 3, th = Hs * VIS / n, ty = Y0 + (Hs - th) * sOff / (n - VIS);
    canvas.fillRect(309, Y0, 4, Hs, DIM35);
    canvas.fillRect(309, ty, 4, th, FG);
  }
  foot(L("\xE2\x96\xB2\xE2\x96\xBC SELECT  \xE2\x8F\x8E OPEN", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E ВІДКРИТИ"));
}
// tap on the firmware line / the LOCK button: 0 nothing, 1 redraw, 2 open the unlock screen
int devTap(int x, int y) {
  if (dev::unlocked()) {
    if (x >= 300 && y >= 256 && y < 286) {
      if (s_lockArm && millis() - s_lockArm < 3000) { s_lockArm = 0; dev::lock(); menu::syncN(); }
      else s_lockArm = millis();
      return 1;
    }
    return 0;
  }
  if (y < 238 || y >= 262 || x > 340) return 0;
  if (millis() - s_verT > 3000) s_verTaps = 0;
  s_verT = millis();
  if (++s_verTaps >= 7) { s_verTaps = 0; return 2; }
  return 1;
}
int rowAt(int x, int y) {
  if (x > 304 || y < Y0 || y >= Y0 + VIS * STEP) return -1;
  int j = (y - Y0) / STEP;
  if ((y - Y0) % STEP > 31) return -1;
  return sOff + j < listLen() ? sOff + j : -1;
}
}  // namespace settings

// ================================================================= SCREEN page (brightness + timeout)
namespace screenset {
// knob: turn = choose the row, press = change it (turn), press again = done
constexpr int Y0 = 52, RH = 48, ROWS = 2;
int  s_row = 0;
bool s_edit = false;
void row(int y, const char* label, const char* val, const char* hint, bool on) {
  cc(4, y, 312, 42, 6, on ? FG12 : BG, on ? AC : DIM, on ? 2 : 1);
  txt(label, 12, y + 17, fM, on ? AC : FG);
  txt(hint, 12, y + 33, fS, DIM);
  if (on && s_edit) {
    cc(214, y + 7, 96, 28, 5, FG30, AC, 2);
    txt("\xE2\x97\x80", 220, y + 27, fM, AC);
    txt(val, 262, y + 27, fM, AC, 0);
    txt("\xE2\x96\xB6", 304, y + 27, fM, AC, 1);
  } else txt(val, 304, y + 27, fL, on ? AC : FG, 1);
}
void compose() {
  canvas.fillScreen(BG);
  hdr();
  sub(L("SCREEN", "ЕКРАН"));
  char b[24];
  snprintf(b, sizeof(b), "%d%%", qs::s_bright);
  row(Y0, L("BRIGHTNESS", "ЯСКРАВІСТЬ"), b, L("backlight level", "рівень підсвітки"), s_row == 0);
  int s = settings::SCR_OPT[settings::s_scr];
  if (s) snprintf(b, sizeof(b), "%d s", s); else snprintf(b, sizeof(b), "%s", L("never", "ніколи"));
  row(Y0 + RH, L("SCREEN TIMEOUT", "ЗГАСАННЯ ЕКРАНА"), b, L("dims when idle", "тьмяніє без дій"), s_row == 1);
  foot(s_edit ? L("\xE2\x96\xB2\xE2\x96\xBC CHANGE  \xE2\x8F\x8E DONE", "\xE2\x96\xB2\xE2\x96\xBC ЗМІНИТИ  \xE2\x8F\x8E ГОТОВО")
              : L("\xE2\x96\xB2\xE2\x96\xBC SELECT  \xE2\x8F\x8E CHANGE", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E ЗМІНИТИ"));
}
void open() { s_row = 0; s_edit = false; }
void change(int r, int d) {
  if (r == 0) { int v = qs::s_bright + d * 10; if (v < 10) v = 10; if (v > 100) v = 100; qs::s_bright = v; qs::apply(); qs::save(); }
  else { int v = settings::s_scr + d; if (v < 0) v = 0; if (v > 5) v = 5; settings::s_scr = v; settings::save(); }
}
void step(int d) { if (s_edit) change(s_row, d); else s_row = ((s_row + d) % ROWS + ROWS) % ROWS; }
void press() {
  s_edit = !s_edit;
}
bool back() { if (!s_edit) return false; s_edit = false; return true; }   // true = handled here
bool tap(int, int) { return false; }
}  // namespace screenset

// ================================================================= SOUND page
namespace soundset {
// knob: turn = choose the row; press = switch it (ON/OFF, next value);
// on VOLUME press = turn changes the level, press again = done
constexpr int Y0 = 46, RH = 25, SLX0 = 140, SLX1 = 262, NR = 7;
int  s_drag = 0;
int  s_row = 0;
bool s_edit = false;
void seg(int y, const char* const* l, int n, int sel, bool hot) {
  int w = 42, x0 = 314 - n * (w + 3) + 3;
  for (int i = 0; i < n; i++) {
    int x = x0 + i * (w + 3); bool on = i == sel;
    cc(x, y + 4, w, 18, 3, on ? FG20 : BG, on ? AC : (hot ? FG30 : DIM));
    txt(l[i], x + w / 2, y + 17, fS, on ? AC : DIM, 0);
  }
}
void toggle(int y, bool on, bool hot) {
  const char* l[2] = {L("OFF", "ВИМК"), L("ON", "УВІМК")};
  seg(y, l, 2, on ? 1 : 0, hot);
}
void compose() {
  canvas.fillScreen(BG);
  hdr();
  sub(L("SOUND", "ЗВУК"));
  const char* lb[NR] = {L("VOLUME", "ГУЧНІСТЬ"), L("UI SOUNDS", "ЗВУКИ МЕНЮ"), L("MIC LEVEL", "МІКРОФОН"),
                       L("VOICE AT ONCE", "ГОЛОС ОДРАЗУ"), L("VOICE QUALITY", "ЯКІСТЬ ГОЛОСУ"), L("END TONE", "СИГНАЛ КІНЦЯ"),
                       L("MIC + SPEAKER TEST", "ТЕСТ МІКРОФОНА І ДИНАМІКА")};
  for (int r = 0; r < NR; r++) {
    int y = Y0 + r * RH; bool on = r == s_row;
    if (on) cc(2, y + 1, 316, RH - 2, 4, FG12, AC, 1);
    else if (r) canvas.drawFastHLine(6, y, 308, DIM35);
    if (on) txt("\xE2\x96\xB6", 6, y + 17, fS, AC);
    txt(lb[r], 16, y + 17, fS, on ? AC : FG);
  }
  txt("\xE2\x80\xBA", 312, Y0 + 6 * RH + 17, fM, s_row == 6 ? AC : DIM, 1);
  int v = buzzer::volume(), cy = Y0 + 12, kx = SLX0 + (SLX1 - SLX0) * v / 100;
  bool ed = s_row == 0 && s_edit;
  canvas.fillRect(SLX0, cy - 2, SLX1 - SLX0, 4, DIM35);
  canvas.fillRect(SLX0, cy - 2, kx - SLX0, 4, FG);
  canvas.fillRect(kx - 4, cy - 8, 8, 16, ed || s_drag ? AC : FG);
  char b[8]; snprintf(b, sizeof(b), "%d%%", v);
  txt(b, 314, cy + 5, fM, AC, 1);
  toggle(Y0 + RH, buzzer::isEnabled(), s_row == 1);
  static const char* MIC_EN[3] = {"LOW", "MID", "HIGH"}; static const char* MIC_UA[3] = {"НИЗ", "СЕР", "ВИС"};
  seg(Y0 + 2 * RH, g_ua ? MIC_UA : MIC_EN, 3, voice::micSens(), s_row == 2);
  toggle(Y0 + 3 * RH, voice::autoplay(), s_row == 3);
  static const char* Q[3] = {"700", "1300", "2400"};
  seg(Y0 + 4 * RH, Q, 3, voice::quality(), s_row == 4);
  toggle(Y0 + 5 * RH, voice::roger(), s_row == 5);
  if (ed) foot(L("\xE2\x96\xB2\xE2\x96\xBC LEVEL  \xE2\x8F\x8E DONE", "\xE2\x96\xB2\xE2\x96\xBC РІВЕНЬ  \xE2\x8F\x8E ГОТОВО"));
  else foot(L("\xE2\x96\xB2\xE2\x96\xBC SELECT  \xE2\x8F\x8E CHANGE", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E ЗМІНИТИ"), L("voice: bit/s", "голос: біт/с"));
}
void open() { s_row = 0; s_edit = false; }
void step(int d) {
  if (s_row == 0 && s_edit) { int v = buzzer::volume() + d * 5; buzzer::setVolume(v < 0 ? 0 : (v > 100 ? 100 : v)); return; }
  s_row += d; if (s_row < 0) s_row = NR - 1; if (s_row > NR - 1) s_row = 0;
}
// true = open the MIC + SPEAKER TEST page
bool press() {
  if (s_row == 6) return true;
  switch (s_row) {
    case 0: s_edit = !s_edit; if (!s_edit) buzzer::saveVolume(); break;
    case 1: buzzer::setEnabled(!buzzer::isEnabled()); break;
    case 2: voice::setMicSens((voice::micSens() + 1) % 3); break;
    case 3: voice::setAutoplay(!voice::autoplay()); break;
    case 4: voice::setQuality((voice::quality() + 1) % 3); break;
    case 5: voice::setRoger(!voice::roger()); break;
  }
  return false;
}
bool back() { if (!s_edit) return false; s_edit = false; buzzer::saveVolume(); return true; }
bool onTouch(const touch::Gesture&) { return false; }
}  // namespace soundset

// ================================================================= ABOUT
namespace about {
// the DEVELOPER unlock lives here on S3: press the knob 7 times on this page
int      s_taps = 0;
uint32_t s_tapT = 0, s_lockArm = 0;
void compose() {
  canvas.fillScreen(BG);
  hdr();
  sub(L("ABOUT SICH", "ПРО SICH"));
  tintImage(LOGO_DATA, LOGO_W, LOGO_H, 52, 76, 0.48f, FG);
  tintImage(SICHWORD_DATA, SICHWORD_W, SICHWORD_H, 52, 120, 0.5f, AC);
  txt("PEOPLE'S", 52, 148, fS, DIM, 0);
  txt("NON-COMMERCIAL", 52, 160, fS, DIM, 0);
  txt("PROJECT", 52, 172, fS, DIM, 0);
  // who we are, nothing else: version, build, Mesh ID and the hardware are in DEVICE > FIRMWARE / COMPONENTS
  // (the SICH word is under the logo, who makes it is in the footer)
  txt(L("off-grid mesh network", "автономна mesh-мережа"), 112, 72, fM, FG);
  txt("Web", 112, 106, fS, DIM); txt("sichmesh.org", 314, 106, fS, AC, 1);
  canvas.drawFastHLine(108, 166, 208, DIM35);
  txt(L("KNOB: turn = select", "РУЧКА: крутити = вибір"), 112, 182, fS, DIM);
  txt(L("press = open, hold = back", "натиск = відкрити, утрим. = назад"), 112, 196, fS, DIM);
  if (dev::unlocked()) {
    bool arm = s_lockArm && millis() - s_lockArm < 3000;
    txt(arm ? L("\xE2\x8F\x8E again = lock DEV tools", "\xE2\x8F\x8E ще раз = заблокувати") : L("\xE2\x80\xBA DEVELOPER unlocked", "\xE2\x80\xBA DEVELOPER розблоковано"), 112, 212, fS, AC);
  } else if (s_taps > 0 && millis() - s_tapT < 3000) {
    char t[40]; snprintf(t, sizeof(t), "%d %s", 7 - s_taps, L("more presses\xE2\x80\xA6", "натискань ще\xE2\x80\xA6"));
    txt(t, 112, 212, fS, AC);
  }
  foot("BFU Electronics \xC2\xB7 Brain From Ukraine");
}
void open() { s_taps = 0; s_lockArm = 0; }
// a press on this page: 0 nothing, 1 redraw, 2 open the unlock screen
int press() {
  if (dev::unlocked()) {
    if (s_lockArm && millis() - s_lockArm < 3000) { s_lockArm = 0; dev::lock(); menu::syncN(); }
    else s_lockArm = millis();
    return 1;
  }
  if (millis() - s_tapT > 3000) s_taps = 0;
  s_tapT = millis();
  if (++s_taps >= 7) { s_taps = 0; return 2; }
  return 1;
}
}  // namespace about

// ================================================================= SHADE (incoming message)
void sosShadeText(uint32_t from, char* title, int tn, char* line, int ln, bool& hasPos, bool& acked);   // ui_sos.inc
namespace shade {
bool     s_on = false, s_voice = false;
bool     s_sos = false; uint32_t s_sosOut = 0;         // a sticky shade (SOS / EW): stays until a button, then slides up
bool     s_ew = false; int s_ewBand = 0;               // the sticky shade is an EW alert
uint32_t s_t0 = 0, s_peer = 0;
char     s_from[96], s_text[160], s_tm[8];
int      s_focus = 0;                                   // S3: the button the knob is on (0..2)
constexpr int SH = 80, IN_MS = 220, OUT_MS = 200;
void show(uint32_t from, uint32_t peer, const char* text, bool isVoice) {
  if (s_on && s_sos) return;                                    // an SOS on the shade is not replaced by a message
  char f[32], pn[48]; chat::peerName(from, f, sizeof(f)); chat::peerName(peer, pn, sizeof(pn));
  if (peer == chat::ALL || peer == mesh::OPEN_CH) snprintf(s_from, sizeof(s_from), "%s \xC2\xB7 %s", pn, f);
  else snprintf(s_from, sizeof(s_from), "%s", f);
  s_peer = peer;
  snprintf(s_text, sizeof(s_text), "%s", text);
  char hm[6]; gps::localHHMM(hm); snprintf(s_tm, sizeof(s_tm), "%s", hm);
  s_voice = isVoice;
  if (!s_on) { s_t0 = millis(); s_focus = 0; } else s_t0 = millis() - IN_MS;     // already down: just refresh
  s_on = true;
}
void showSos(uint32_t from) {
  if (s_on && s_sos && !s_ew && s_peer == from && !s_sosOut) return;
  s_peer = from; s_sos = true; s_ew = false; s_sosOut = 0; s_focus = 1;    // the knob starts on ACK
  if (!s_on) s_t0 = millis(); else s_t0 = millis() - IN_MS;
  s_on = true;
}
int y() {
  if (s_sos) {
    if (s_sosOut) { uint32_t o = millis() - s_sosOut; if (o >= (uint32_t)OUT_MS) return -SH; float k = (float)o / OUT_MS; return (int)(-SH * k * k); }
    uint32_t t = millis() - s_t0;
    if (t < IN_MS) { float k = (float)t / IN_MS; k = 1 - (1 - k) * (1 - k); return (int)(-SH + SH * k); }
    return 0;
  }
  uint32_t t = millis() - s_t0, show = settings::shadeMs();
  if (t < IN_MS) { float k = (float)t / IN_MS; k = 1 - (1 - k) * (1 - k); return (int)(-SH + SH * k); }
  if (t < IN_MS + show) return 0;
  if (t < IN_MS + show + OUT_MS) { float k = (float)(t - IN_MS - show) / OUT_MS; return (int)(-SH * k * k); }
  return -SH;
}
bool animating() {
  if (!s_on) return false;
  uint32_t t = millis() - s_t0;
  if (s_sos) return t < IN_MS || s_sosOut;
  return t < IN_MS || t >= IN_MS + settings::shadeMs();
}
void close() {
  if (!s_on) return;
  if (s_sos) { if (!s_sosOut) s_sosOut = millis(); return; }
  s_t0 = millis() - IN_MS - settings::shadeMs();
}
bool isSos() { return s_on && s_sos && !s_ew && !s_sosOut; }
bool isEw() { return s_on && s_sos && s_ew && !s_sosOut; }
void showEw(int band) {
  if (isSos()) return;                                         // an SOS on the shade stays
  s_ewBand = band; s_peer = 0; s_sos = true; s_ew = true; s_sosOut = 0; s_focus = 0;
  if (!s_on) s_t0 = millis(); else s_t0 = millis() - IN_MS;
  s_on = true;
}
// three buttons along the bottom of the shade; the knob's one is lit
void buttons(int oy, const char* a, const char* b, const char* c, bool aOff = false, bool bLit = false) {
  const char* l[3] = {a, b, c};
  for (int i = 0; i < 3; i++) {
    int x = 4 + i * 105; bool f = i == s_focus, off = i == 0 && aOff;
    if (f) cc(x, oy + 42, 102, 26, 5, FG30, AC, 2);
    else cc(x, oy + 42, 102, 26, 5, off ? PN : (i == 1 && bLit ? FG20 : FG12), off ? DIM : mix(DIM, AC, 0.4f), 1);
    txt(l[i], x + 51, oy + 60, fM, f ? AC : (off ? DIM : FG), 0);
  }
}
void drawEw(int oy) {
  canvas.fillRect(0, oy, W, SH, PN);
  hazard(oy, 4);
  canvas.drawFastHLine(0, oy + SH - 1, W, AC); canvas.drawFastHLine(0, oy + SH - 2, W, AC);
  char t[64]; snprintf(t, sizeof(t), "\xE2\x89\x88 EW \xC2\xB7 %s %s", s_ewBand == ew::B868 ? "868" : "433", ewName(ew::state(s_ewBand)));
  txt(t, 6, oy + 20, fM, AC);
  float nz, bs; char l[96];
  if (ew::noise(s_ewBand, nz) && ew::baseline(s_ewBand, bs))
    snprintf(l, sizeof(l), "%s %d dBm (%+d dB) \xC2\xB7 %s", L("noise", "шум"), (int)lroundf(nz), (int)lroundf(nz - bs),
             s_ewBand == ew::B868 ? L("messages may fail", "можливі збої зв'язку") : L("433 band", "діапазон 433"));
  else snprintf(l, sizeof(l), "%s", L("noise rising", "шум росте"));
  fit(l, 308, fS); txt(l, 6, oy + 36, fS, FG);
  buttons(oy, L("EW", "РЕБ"), L("REPORT", "ЗВІТ"), "\xE2\x9C\x95");
}
void drawSos() {
  if (s_sosOut && millis() - s_sosOut >= (uint32_t)OUT_MS) { s_on = false; s_sos = false; s_ew = false; s_sosOut = 0; return; }
  int oy = y();
  if (s_ew) { drawEw(oy); return; }
  canvas.fillRect(0, oy, W, SH, PN);
  hazard(oy, 4);
  canvas.drawFastHLine(0, oy + SH - 1, W, AC); canvas.drawFastHLine(0, oy + SH - 2, W, AC);
  char title[64], line[96]; bool hasPos = false, acked = false;
  sosShadeText(s_peer, title, sizeof(title), line, sizeof(line), hasPos, acked);
  fit(title, 308, fM); txt(title, 6, oy + 20, fM, AC);
  fit(line, 308, fS); txt(line, 6, oy + 36, fS, FG);
  buttons(oy, L("MAP", "КАРТА"), acked ? L("ACK SENT", "ACK Є") : "ACK", "\xE2\x9C\x95", !hasPos, acked);
}
// draw into the canvas on top of the frame (called from present())
void draw() {
  if (!s_on) return;
  if (s_sos) { drawSos(); return; }
  uint32_t t = millis() - s_t0, show = settings::shadeMs();
  if (t >= IN_MS + show + OUT_MS) { s_on = false; return; }
  int oy = y();
  canvas.fillRect(0, oy, W, SH, PN);
  canvas.drawFastHLine(0, oy + SH - 1, W, AC); canvas.drawFastHLine(0, oy + SH - 2, W, AC);
  float left = t < IN_MS ? 1.0f : (t < IN_MS + show ? 1.0f - (float)(t - IN_MS) / show : 0.0f);
  canvas.fillRect(0, oy + SH - 6, (int)(W * left), 3, mix(PN, FG, 0.55f));
  char b[112];
  snprintf(b, sizeof(b), "\xE2\x9C\x89 %s", s_from);
  fit(b, 200, fM); txt(b, 6, oy + 17, fM, AC);
  snprintf(b, sizeof(b), "%s \xC2\xB7 %d %s", s_tm, chat::unread(s_peer), L("new", "нов."));
  txt(b, 314, oy + 15, fS, DIM, 1);
  char m[170]; snprintf(m, sizeof(m), "%s", s_text); fit(m, 308, fS);
  txt(m, 6, oy + 33, fS, FG);
  buttons(oy - 2, L("OPEN", "ВІДКРИТИ"), L("REPLY", "ВІДПОВІСТИ"), "\xE2\x9C\x95");
}
// S3 knob on the shade: is it down far enough to take the knob, move the focus, which button
bool takesInput() { return s_on && !(s_sos && s_sosOut) && y() > -SH / 2; }
void focusStep(int d) {
  s_focus = ((s_focus + d) % 3 + 3) % 3;
  if (!s_sos) s_t0 = millis() - IN_MS;                     // choosing keeps a message shade down
}
// 0 = not on the shade, 1 = open, 2 = reply, 3 = close, 4 = elsewhere on the shade
int hit(int x, int yy) {
  if (!s_on || (s_sos && s_sosOut) || y() < -40 || yy > SH + y()) return 0;
  int ly = yy - y();
  if (ly >= 40 && ly < 68) { if (x < 107) return 1; if (x < 212) return 2; return 3; }
  return 4;
}
}  // namespace shade


// ================================================================= shared list helpers (5 cards of 34 px, as SETTINGS)
// age of a node in the prototype's words: now / 30 s / 2 min / 3 h
void ageText(uint32_t ms, char* o, int n) {
  uint32_t s = ms / 1000;
  if (s < 15) snprintf(o, n, "%s", L("now", "зараз"));
  else if (s < 60) snprintf(o, n, "%lu s", (unsigned long)s);
  else if (s < 3600) snprintf(o, n, "%lu %s", (unsigned long)(s / 60), L("min", "хв"));
  else snprintf(o, n, "%lu h", (unsigned long)(s / 3600));
}
// "HH:MM" of a stored unix time in the local zone, "--:--" if the clock was not set then
void hhmm(uint32_t ts, char* o) {
  if (!ts) { strcpy(o, "--:--"); return; }
  struct tm m; gps::toLocal((time_t)ts, m);
  snprintf(o, 6, "%02d:%02d", m.tm_hour, m.tm_min);
}
// hops as the prototype counts them: a direct neighbour = "1 hop"
void hopsText(int hops, char* o, int n) {
  if (hops == 0xFF) snprintf(o, n, "%s", L("? hops", "? хопів"));
  else if (g_ua) snprintf(o, n, "%d %s", hops + 1, hops + 1 == 1 ? "хоп" : (hops + 1 < 5 ? "хопи" : "хопів"));
  else snprintf(o, n, "%d hop%s", hops + 1, hops ? "s" : "");
}
struct ListNav {
  int sel = 0, off = 0, n = 0;
  static constexpr int VIS = 5, STEP = 34, CH = 31;
  void fixOff() { if (sel < 0) sel = 0; if (sel > n - 1) sel = n - 1; if (sel < 0) sel = 0; if (sel < off) off = sel; if (sel > off + VIS - 1) off = sel - VIS + 1;
                  if (off > n - VIS) off = n - VIS; if (off < 0) off = 0; }
  void fixSel() { if (off > n - VIS) off = n - VIS; if (off < 0) off = 0; if (sel < off) sel = off; if (sel > off + VIS - 1) sel = off + VIS - 1; if (sel > n - 1) sel = n - 1; }
};
constexpr int LIST_Y0 = 47;                       // first card, under the sub-header
int  listW(const ListNav& L5) { return L5.n > ListNav::VIS ? 300 : 312; }    // card width (room for the scrollbar)
int  listY(const ListNav& L5, int y0, int i) { return y0 + (i - L5.off) * ListNav::STEP; }
// card frames (the chosen one filled) + its accent outline + the scrollbar
void listFrame(ListNav& L5, int y0, int cw) {
  for (int j = 0; j < ListNav::VIS && L5.off + j < L5.n; j++)
    cc(4, y0 + j * ListNav::STEP, cw, ListNav::CH, 5, L5.off + j == L5.sel ? FG12 : BG, DIM);
}
void listSel(ListNav& L5, int y0, int cw) {
  int j = L5.sel - L5.off;
  if (j >= 0 && j < ListNav::VIS && L5.sel < L5.n) ccLine(4, y0 + j * ListNav::STEP, cw, ListNav::CH, 5, AC, 2);
}
void listBar(ListNav& L5, int y0) {
  if (L5.n <= ListNav::VIS) return;
  int Hh = ListNav::VIS * ListNav::STEP - 3, th = Hh * ListNav::VIS / L5.n, ty = y0 + (Hh - th) * L5.off / (L5.n - ListNav::VIS);
  canvas.fillRect(309, y0, 4, Hh, DIM35); canvas.fillRect(309, ty, 4, th, FG);
}
// "1-5 / 12" for the footer
void listPos(const ListNav& L5, char* o, int n) {
  int last = L5.off + ListNav::VIS; if (last > L5.n) last = L5.n;
  snprintf(o, n, "%d-%d / %d", L5.n ? L5.off + 1 : 0, last, L5.n);
}
int listRow(ListNav& L5, int y0, int x, int y) {                                   // (touch build only)
  if (y < y0 || x > 304) return -1;
  int j = (y - y0) / ListNav::STEP; if (j >= ListNav::VIS || (y - y0) % ListNav::STEP > ListNav::CH) return -1;
  int i = L5.off + j; return i < L5.n ? i : -1;
}
int listTouch(ListNav& L5, int y0, const touch::Gesture& g, int* row) {           // (touch build only)
  if (g.type != touch::TAP) return 0;
  int r = listRow(L5, y0, g.x, g.y);
  if (r >= 0) { *row = r; return 2; }
  return 0;
}
// the knob's card in a list: '▶' + name on the first line, a dim second line
// a padlock 10 x 13 (top-left x, y): closed = our network, open = the open network (unprotected)
void lockIcon(int x, int y, uint16_t c, bool open) {
  canvas.fillRect(x, y + 6, 10, 7, c);
  canvas.fillRect(x + 4, y + 8, 2, 3, BG);                         // the keyhole
  canvas.drawFastHLine(x + 3, y, 4, c); canvas.drawFastHLine(x + 3, y + 1, 4, c);
  canvas.fillRect(x + 1, y + 1, 2, 5, c);
  canvas.fillRect(x + 7, y + 1, 2, open ? 2 : 5, c);               // the shackle: off its right side when open
}
enum { LI_NONE = 0, LI_NET, LI_OPEN };
void listText(int y, const char* name, const char* line2, bool on, int cw, int rightW = 0, int icon = LI_NONE) {
  int nx = 12;
  if (icon) { lockIcon(12, y + 2, icon == LI_OPEN ? DIMTXT : (on ? AC : FG), icon == LI_OPEN); nx = 27; }
  char a[64]; snprintf(a, sizeof(a), "%s", name); fit(a, cw - 24 - rightW - (nx - 12), fM);
  txt(a, nx, y + 14, fM, on ? AC : FG);
  char b[128]; snprintf(b, sizeof(b), "%s", line2); fit(b, cw - 24 - rightW, fS);
  txt(b, 12, y + 27, fS, DIM);
}

// ================================================================= CHAT: conversation list
namespace chats {
ListNav nav;
constexpr int Y0 = LIST_Y0;
void compose() {
  canvas.fillScreen(BG);
  hdr();
  int nc = chat::convCount();
  nav.n = nc + 2; nav.fixOff();
  char b[48]; snprintf(b, sizeof(b), "MESH \xC2\xB7 %d %s", nc, L("CHATS", "ЧАТІВ"));
  sub(L("CHAT", "ЧАТ"), b);
  int cw = listW(nav), xr = 4 + cw - 8;
  listFrame(nav, Y0, cw);
  for (int j = 0; j < ListNav::VIS && nav.off + j < nav.n; j++) {
    int i = nav.off + j, y = Y0 + j * ListNav::STEP; bool on = i == nav.sel;
    if (i == nc) { char am[48]; snprintf(am, sizeof(am), "%d %s", mesh::count(), L("texts from the mesh, one feed", "текстів з мережі, однією стрічкою"));
      listText(y, L("ALL MESSAGES", "УСІ ПОВІДОМЛЕННЯ"), am, on, cw); continue; }
    if (i == nc + 1) { listText(y, L("+ NEW CHAT", "+ НОВИЙ ЧАТ"), L("pick a node to write to", "вибрати вузол, якому писати"), true, cw); continue; }
    chat::Conv c; if (!chat::conv(i, c)) continue;
    char nm[48]; chat::peerName(c.peer, nm, sizeof(nm));
    int ic = c.peer == chat::ALL ? LI_NET : c.peer == mesh::OPEN_CH ? LI_OPEN : LI_NONE;
    char pv[96];
    if (!c.count && c.peer == chat::ALL) snprintf(pv, sizeof(pv), "%s \xC2\xB7 %s", L("private network", "приватна мережа"), mid::founder() ? L("created", "створена") : L("joined", "приєднано"));
    else if (!c.count && c.peer == mesh::OPEN_CH) snprintf(pv, sizeof(pv), "%s", L("anyone can read \xC2\xB7 receive only", "читає будь-хто \xC2\xB7 лише прийом"));
    else if (!c.count) snprintf(pv, sizeof(pv), "%s", L("no messages yet", "ще немає повідомлень"));
    else if (c.lastKind == chat::VOICE) snprintf(pv, sizeof(pv), "%s\xE2\x99\xAA %s 0:%02d", c.lastMine ? L("You: ", "Ви: ") : "", L("voice", "голос"), (c.lastDurMs + 500) / 1000);
    else snprintf(pv, sizeof(pv), "%s%s", c.lastMine ? L("You: ", "Ви: ") : "", c.preview);
    listText(y, nm, pv, on, cw, c.unread ? 30 : (c.count ? 34 : 0), ic);
    if (c.count) { char t[6]; hhmm(c.lastTs, t); txt(t, xr, y + 13, fS, DIM, 1); }
    if (c.unread) {                                                   // unread badge
      char u[6]; snprintf(u, sizeof(u), "%d", c.unread > 99 ? 99 : c.unread);
      int bw = c.unread > 9 ? 20 : 14;
      canvas.fillRect(xr - bw, y + 17, bw, 12, AC);
      txt(u, xr - bw / 2, y + 27, fS, BG, 0);
    }
  }
  listSel(nav, Y0, cw);
  listBar(nav, Y0);
  char r[16]; listPos(nav, r, sizeof(r));
  foot(L("\xE2\x96\xB2\xE2\x96\xBC SELECT  \xE2\x8F\x8E OPEN", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E ВІДКРИТИ"), r);
}
}  // namespace chats

// ================================================================= CHAT: new chat = pick a node
namespace pick {
ListNav nav;
constexpr int Y0 = LIST_Y0;
NV (&s_nv)[32] = psArray<NV, 32>(); int s_n = 0;
void refresh() { s_n = nodes(s_nv, 32, 24UL * 3600 * 1000); nav.n = s_n; nav.fixOff(); }
void compose() {
  refresh();
  canvas.fillScreen(BG);
  hdr();
  char b[32]; snprintf(b, sizeof(b), "%d %s", s_n, L("HEARD", "ЧУТНО"));
  sub(L("NEW CHAT", "НОВИЙ ЧАТ"), b);
  if (!s_n) {
    txt(L("No nodes heard yet", "Ще не чути жодного вузла"), 160, 118, fM, FG, 0);
    txt(mesh::radioOk() ? L("wait for a packet from someone", "чекаю пакет від когось") : L("LoRa is off: Settings > RADIO", "LoRa вимкнено: Налаштування > РАДІО"), 160, 140, fS, DIM, 0);
    foot("");
    return;
  }
  int cw = listW(nav), xr = 4 + cw - 8;
  listFrame(nav, Y0, cw);
  for (int j = 0; j < ListNav::VIS && nav.off + j < nav.n; j++) {
    int i = nav.off + j, y = Y0 + j * ListNav::STEP; bool on = i == nav.sel;
    mesh::NodeInfo ni; ni.hops = 0xFF;
    mesh::nodeFind(s_nv[i].id, ni);
    char nm[16]; chat::peerName(s_nv[i].id, nm, sizeof(nm));
    char hp[16], d[64]; hopsText(ni.hops, hp, sizeof(hp));
    snprintf(d, sizeof(d), "%s \xC2\xB7 %d dBm \xC2\xB7 SNR %+d", hp, s_nv[i].rssi, s_nv[i].snr);
    listText(y, nm, d, on, cw, 34);
    char a[12]; ageText(s_nv[i].age, a, sizeof(a));
    txt(a, xr, y + 13, fS, s_nv[i].age < 15000 ? AC : DIM, 1);
    bars(xr - 22, y + 28, s_nv[i].rssi);
  }
  listSel(nav, Y0, cw);
  listBar(nav, Y0);
  char r[16]; listPos(nav, r, sizeof(r));
  foot(L("\xE2\x96\xB2\xE2\x96\xBC SELECT  \xE2\x8F\x8E WRITE", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E ПИСАТИ"), r);
}
uint32_t idAt(int i) { return (i >= 0 && i < s_n) ? s_nv[i].id : 0; }
}  // namespace pick

// ================================================================= on-screen keyboard (EN / UA / 123)
namespace kb {
bool s_open = false, s_shift = false, s_num = false, s_ua = false;
int  s_fx = -1, s_fy = 0, s_fw = 0; uint32_t s_ft = 0;          // flashing key
const char* const EN[3][12] = {{"q","w","e","r","t","y","u","i","o","p"}, {"a","s","d","f","g","h","j","k","l"}, {"z","x","c","v","b","n","m"}};
const char* const UA[3][12] = {{"й","ц","у","к","е","н","г","ш","щ","з","х","ї"}, {"ф","і","в","а","п","р","о","л","д","ж","є"}, {"я","ч","с","м","и","т","ь","б","ю"}};
const char* const NUM[3][12] = {{"1","2","3","4","5","6","7","8","9","0"}, {"-","/",":",";","(",")","?","!","@","\""}, {".",",","'","#","+","=","_"}};
const int NEN[3] = {10, 9, 7}, NUA[3] = {12, 11, 9}, NNUM[3] = {10, 10, 7};
constexpr int X0 = 5, TW = 470, G = 4, KH = 36, YS[4] = {162, 202, 242, 282};
const char* const (*rows())[12] { return s_num ? NUM : (s_ua ? UA : EN); }
const int* counts() { return s_num ? NNUM : (s_ua ? NUA : NEN); }
// upper case of a (Latin or Cyrillic) letter, for the shift key
void upper(const char* in, char* out) {
  const uint8_t* u = (const uint8_t*)in;
  if (u[0] >= 'a' && u[0] <= 'z' && !u[1]) { out[0] = in[0] - 32; out[1] = 0; return; }
  if (u[0] == 0xD0 && u[1] >= 0xB0 && u[1] <= 0xBF) { out[0] = 0xD0; out[1] = u[1] - 0x20; out[2] = 0; return; }     // а..п
  if (u[0] == 0xD1 && u[1] >= 0x80 && u[1] <= 0x8F) { out[0] = 0xD0; out[1] = u[1] + 0x20; out[2] = 0; return; }     // р..я
  if (u[0] == 0xD1 && u[1] == 0x96) { out[0] = 0xD0; out[1] = 0x86; out[2] = 0; return; }                              // і
  if (u[0] == 0xD1 && u[1] == 0x97) { out[0] = 0xD0; out[1] = 0x87; out[2] = 0; return; }                              // ї
  if (u[0] == 0xD1 && u[1] == 0x94) { out[0] = 0xD0; out[1] = 0x84; out[2] = 0; return; }                              // є
  strcpy(out, in);
}
void key(int x, int y, int w, const char* l, bool hot) {
  bool fl = s_fx == x && s_fy == y && millis() - s_ft < 110;
  ccFill(x, y, w, KH, 4, fl ? mix(BG, AC, 0.35f) : (hot ? FG30 : PN));
  ccLine(x, y, w, KH, 4, hot || fl ? AC : DIM);
  txt(l, x + w / 2, y + 23, strlen(l) > 2 && (uint8_t)l[0] < 0x80 ? fS : fM, AC, 0);
}
float kw() { int n1 = counts()[0]; return (TW - (n1 - 1) * G) / (float)n1; }
void compose() {
  canvas.fillRect(0, 158, W, 162, BG);
  canvas.drawFastHLine(0, 158, W, DIM);
  auto R = rows(); const int* N = counts(); float w = kw();
  char up[8];
  for (int i = 0; i < N[0]; i++) { const char* c = R[0][i]; if (s_shift && !s_num) { upper(c, up); c = up; } key(X0 + (int)(i * (w + G)), YS[0], (int)w, c, false); }
  float w2 = N[1] * w + (N[1] - 1) * G, x2 = X0 + (TW - w2) / 2;
  for (int i = 0; i < N[1]; i++) { const char* c = R[1][i]; if (s_shift && !s_num) { upper(c, up); c = up; } key((int)(x2 + i * (w + G)), YS[1], (int)w, c, false); }
  float sw = (TW - N[2] * w - (N[2] + 1) * G) / 2;
  key(X0, YS[2], (int)sw, s_num ? "*" : "\xE2\x96\xB2", s_shift && !s_num);
  for (int i = 0; i < N[2]; i++) { const char* c = R[2][i]; if (s_shift && !s_num) { upper(c, up); c = up; } key((int)(X0 + sw + G + i * (w + G)), YS[2], (int)w, c, false); }
  key((int)(X0 + TW - sw), YS[2], (int)sw, "\xE2\x97\x80", false);        // backspace
  const int fw = 56, spw = TW - 3 * fw - 3 * G;
  key(X0, YS[3], fw, s_num ? "ABC" : "123", false);
  key(X0 + fw + G, YS[3], fw, s_ua ? "UA" : "EN", false);
  key(X0 + 2 * (fw + G), YS[3], spw, s_ua ? "пробіл" : "space", false);
  key(X0 + TW - fw, YS[3], fw, "\xE2\x96\xBC", false);
}
// a tap at (x, y): appends to `draft` (max bytes `cap`); returns 0 none, 1 typed, 2 close
int tap(int x, int y, char* draft, int cap) {
  if (y < 158) return 0;
  auto R = rows(); const int* N = counts(); float w = kw();
  auto add = [&](const char* c) {
    char up[8]; if (s_shift && !s_num) { upper(c, up); c = up; }
    int l = strlen(draft), cl = strlen(c);
    if (l + cl < cap) { memcpy(draft + l, c, cl + 1); }
    if (s_shift) s_shift = false;
  };
  auto flash = [&](int fx, int fy, int fwd) { s_fx = fx; s_fy = fy; s_fw = fwd; s_ft = millis(); };
  int r = -1; for (int k = 0; k < 4; k++) if (y >= YS[k] - 2 && y < YS[k] + KH + 2) r = k;
  if (r < 0) return 0;
  if (r == 0) { int i = (int)((x - X0) / (w + G)); if (i >= 0 && i < N[0]) { add(R[0][i]); flash(X0 + (int)(i * (w + G)), YS[0], (int)w); return 1; } return 0; }
  if (r == 1) { float w2 = N[1] * w + (N[1] - 1) * G, x2 = X0 + (TW - w2) / 2; int i = (int)((x - x2) / (w + G));
                if (x >= x2 && i >= 0 && i < N[1]) { add(R[1][i]); flash((int)(x2 + i * (w + G)), YS[1], (int)w); return 1; } return 0; }
  if (r == 2) {
    float sw = (TW - N[2] * w - (N[2] + 1) * G) / 2;
    if (x < X0 + sw) { flash(X0, YS[2], (int)sw); if (s_num) add("*"); else s_shift = !s_shift; return 1; }
    if (x >= X0 + TW - sw) {                                     // backspace: one UTF-8 character
      int l = strlen(draft); while (l > 0) { l--; if (((uint8_t)draft[l] & 0xC0) != 0x80) break; } draft[l] = 0;
      flash((int)(X0 + TW - sw), YS[2], (int)sw); return 1;
    }
    int i = (int)((x - X0 - sw - G) / (w + G)); if (i >= 0 && i < N[2]) { add(R[2][i]); flash((int)(X0 + sw + G + i * (w + G)), YS[2], (int)w); return 1; }
    return 0;
  }
  const int fw = 56, spw = TW - 3 * fw - 3 * G;
  if (x < X0 + fw) { s_num = !s_num; s_shift = false; flash(X0, YS[3], fw); return 1; }
  if (x < X0 + 2 * fw + G) { s_ua = !s_ua; s_num = false; s_shift = false; flash(X0 + fw + G, YS[3], fw); return 1; }
  if (x < X0 + 2 * (fw + G) + spw) { add(" "); flash(X0 + 2 * (fw + G), YS[3], spw); return 1; }
  return 2;
}
bool flashing() { return s_fx >= 0 && millis() - s_ft < 130; }
}  // namespace kb

// ================================================================= CardKB typing: EN / UA layout
// The CardKB sends ASCII only. In UA mode every key gives the letter of the standard
// Ukrainian layout (ЙЦУКЕН) at the same place, as on a PC:
//   letters -> й ц у к е н ..., ","/"." -> б ю, "[" "]" ";" "'" (Sym) -> х ї ж є,
//   "`" -> apostrophe, "\" -> ґ, "/" -> full stop, "?" -> comma. Tab switches EN / UA.
namespace kbl {
bool s_ua = false, s_set = false;
void init() { if (!s_set) { s_ua = g_ua; s_set = true; } }       // first use: the UI language
const char* tag() { return s_ua ? "UA" : "EN"; }
const char* ua(uint8_t k) {
  static const char* const LO[26] = {"ф", "и", "с", "в", "у", "а", "п", "р", "ш", "о", "л", "д", "ь",
                                     "т", "щ", "з", "й", "к", "і", "е", "г", "м", "ц", "ч", "н", "я"};
  static const char* const UP[26] = {"Ф", "И", "С", "В", "У", "А", "П", "Р", "Ш", "О", "Л", "Д", "Ь",
                                     "Т", "Щ", "З", "Й", "К", "І", "Е", "Г", "М", "Ц", "Ч", "Н", "Я"};
  if (k >= 'a' && k <= 'z') return LO[k - 'a'];
  if (k >= 'A' && k <= 'Z') return UP[k - 'A'];
  switch (k) {
    case ',': return "б";  case '<': return "Б";  case '.': return "ю";  case '>': return "Ю";
    case '[': return "х";  case '{': return "Х";  case ']': return "ї";  case '}': return "Ї";
    case ';': return "ж";  case ':': return "Ж";  case '\'': return "є"; case '"': return "Є";
    case '`': return "'";  case '\\': return "ґ"; case '|': return "Ґ";
    case '/': return ".";  case '?': return ",";
    default: return nullptr;
  }
}
// one key into a draft of `cap` bytes: a character, Back (one UTF-8 character), Tab = EN / UA.
// true = it was a typing key (the caller redraws)
bool edit(char* d, int cap, uint8_t k) {
  int l = strlen(d);
  if (k == keyboard::K_TAB) { s_ua = !s_ua; s_set = true; return true; }
  if (k == keyboard::K_BKSP || k == keyboard::K_DEL) { while (l > 0) { l--; if (((uint8_t)d[l] & 0xC0) != 0x80) break; } d[l] = 0; return true; }
  if (k < 0x20 || k > 0x7E) return false;
  char a[2] = {(char)k, 0};
  const char* s = s_ua ? ua(k) : nullptr;
  if (!s) s = a;
  int n = strlen(s);
  if (l + n < cap) memcpy(d + l, s, n + 1);
  return true;
}
// The SICH-S3 keypad has no Enter code: its Enter key sends '.' (0x2E).
//   short = a full stop; long (the keypad repeats the code while held) = Enter.
// 0 = not this key, 1 = typed a '.', 2 = Enter (the '.' it typed first is taken back)
uint32_t s_dotT = 0, s_dotLock = 0;
int dot(char* d, int cap) {
  uint32_t now = millis();
  if (s_dotLock && now - s_dotLock < 600) { s_dotLock = now; s_dotT = 0; return 1; }   // the rest of a held key after Enter
  s_dotLock = 0;
  int l = strlen(d);
  if (s_dotT && now - s_dotT < 450 && l > 0 && d[l - 1] == '.') { d[l - 1] = 0; s_dotT = 0; s_dotLock = now; return 2; }
  s_dotT = now;
  if (l + 1 < cap) { d[l] = '.'; d[l + 1] = 0; }
  return 1;
}
// the small EN / UA box at the right end of a text field
void tagBox(int xr, int y, int h) {
  int w = 20;
  cc(xr - w, y + (h - 14) / 2, w, 14, 2, s_ua ? FG20 : BG, s_ua ? AC : DIM);
  txt(tag(), xr - w / 2, y + (h - 14) / 2 + 11, fS, s_ua ? AC : DIM, 0);
}
}  // namespace kbl

// ================================================================= geography (used by the chat POINT bubbles too)
const char* dirName(float b) { static const char* D[8] = {"N", "NE", "E", "SE", "S", "SW", "W", "NW"}; int i = (int)((b + 22.5f) / 45.0f) % 8; return D[i < 0 ? i + 8 : i]; }
// our position: GPS fix, else the last fix we saved
bool myPos(double& lat, double& lon) {
  if (gps::hasFix()) { lat = gps::lat(); lon = gps::lon(); return true; }
  if (gps::hasLastFix()) { lat = gps::lastLat(); lon = gps::lastLon(); return true; }
  return false;
}
// great-circle distance (km) and initial bearing (deg)
void distBearing(double la1, double lo1, double la2, double lo2, float& km, float& deg) {
  const double R = 6371.0, d2r = 0.017453292519943;
  double p1 = la1 * d2r, p2 = la2 * d2r, dp = (la2 - la1) * d2r, dl = (lo2 - lo1) * d2r;
  double a = sin(dp / 2) * sin(dp / 2) + cos(p1) * cos(p2) * sin(dl / 2) * sin(dl / 2);
  km = (float)(2 * R * atan2(sqrt(a), sqrt(1 - a)));
  double y = sin(dl) * cos(p2), x = cos(p1) * sin(p2) - sin(p1) * cos(p2) * cos(dl);
  deg = (float)fmod(atan2(y, x) / d2r + 360.0, 360.0);
}
void kmText(float km, char* o, int n) { if (km < 1) snprintf(o, n, "%d m", (int)(km * 1000)); else if (km < 10) snprintf(o, n, "%.1f km", km); else snprintf(o, n, "%d km", (int)km); }

// ================================================================= map POINT as a chat text
#include "pointfmt.inc"

// ================================================================= CHAT: one conversation
// S3 knob: the input row at the bottom is chosen by default.
//   turn up   = go back through the messages (the view follows), down = back to the input row
//   press     = input row: SEND the typed text, or (nothing typed) start a VOICE message;
//               while recording: press = send it, hold = cancel it;
//               on a voice message: play / stop; on a POINT: open it on the map
//   hold      = back to the chat list
// Text comes from the CardKB (Enter = the same as the press, Tab = EN / UA).
namespace thread {
uint32_t s_peer = chat::ALL;
char     s_draft[mesh::MAX_TEXT + 1] = "";
int      s_scroll = 0;                       // px up from the newest message
int      s_sel = -1;                         // the knob: -1 = the input row, else a message (0 = oldest), DEL = delete
constexpr int DEL = -2;                      // above the oldest message: delete the chat (press twice)
uint32_t s_delArm = 0;                       // the first press on DEL: when (the second one within 4 s deletes)
bool     s_gone = false;                     // a personal chat was deleted: main goes back to the list
uint32_t s_selId = 0;                        // ...and its id: the index moves when the store drops its oldest entry
uint32_t s_playNext = 0;                     // a voice message to start once the one playing has stopped
bool     s_ptt = false;                      // recording a voice message
uint8_t  s_lvl[40]; int s_lvlN = 0; uint32_t s_lvlT = 0;
bool     s_openPt = false; double s_ptLa = 0, s_ptLo = 0;   // a POINT was chosen: main opens the map
constexpr int TOP = 46, BOTTOM = 191, IY = 196, IH = 22, GAP = 6, COLS = 46;

bool cancelRec();
void open(uint32_t peer) {
  cancelRec();                                           // never carry a recording into another conversation
  s_peer = peer; s_scroll = 0; s_sel = -1; s_selId = 0; s_playNext = 0; s_draft[0] = 0; s_delArm = 0; s_gone = false;
  kbl::init();
  chat::markRead(peer);
}
// words -> lines of at most `cols` characters (fS is monospace: 6 px per character)
int wrap(const char* t, int cols, int* starts, int* lens, int maxLines) {
  int n = 0; const char* p = t;
  while (*p && n < maxLines) {
    const char* line = p; const char* lastSp = nullptr; int ch = 0; const char* q = p;
    while (*q && ch < cols) {
      if (*q == ' ') lastSp = q;
      q++;                                                   // one character: lead byte + its continuations
      while (*q && ((uint8_t)*q & 0xC0) == 0x80) q++;
      ch++;
    }
    const char* end = q;
    if (*q && lastSp && lastSp > line) end = lastSp;
    starts[n] = line - t; lens[n] = end - line; n++;
    p = end; while (*p == ' ') p++;
  }
  return n;
}
// what a message is for the knob: 0 text, 1 voice, 2 a POINT (or an SOS with a position)
int kindOf(const chat::Entry& e, double& la, double& lo) {
  if (e.kind == chat::VOICE) return 1;
  if (parsePoint(e.text, la, lo)) return 2;
  int ty; bool hp, lf, cn;
  if (e.kind == chat::TEXT && sos::parse(e.text, ty, hp, lf, la, lo, cn) && hp && !cn) return 2;
  return 0;
}
int bubbleH(const chat::Entry& e) {
  double la, lo; int k = kindOf(e, la, lo);
  if (k == 1) return 33;
  if (k == 2) return 44;
  int st[8], ln[8]; int n = wrap(e.text, COLS, st, ln, 8);
  if (n < 1) n = 1;
  return 18 + n * 13;
}
void metaMine(const chat::Entry& e, char* o, int n) {
  char t[6]; hhmm(e.ts, t);
  if (e.kind == chat::VOICE) {
    if (e.status == chat::SENDING) snprintf(o, n, "%s \xC2\xB7 %d s \xC2\xB7 TX %d/%d", t, (e.durMs + 500) / 1000, e.pktsDone, e.pkts);
    else snprintf(o, n, "%s \xC2\xB7 %d s \xC2\xB7 %s", t, (e.durMs + 500) / 1000, e.status == chat::FAILED ? L("not sent", "не надіслано") : "\xE2\x9C\x93");
    return;
  }
  switch (e.status) {
    case chat::QUEUED:    snprintf(o, n, "%s \xC2\xB7\xC2\xB7\xC2\xB7 %s", t, L("queued", "у черзі")); break;
    case chat::SENDING:   snprintf(o, n, "%s \xC2\xB7\xC2\xB7\xC2\xB7", t); break;
    case chat::SENT:      snprintf(o, n, "%s \xE2\x9C\x93", t); break;
    case chat::DELIVERED: snprintf(o, n, "%s \xE2\x9C\x93\xE2\x9C\x93", t); break;
    default:              snprintf(o, n, "%s \xE2\x9C\x95 %s", t, L("not delivered", "не доставлено")); break;
  }
}
void metaTheirs(const chat::Entry& e, char* o, int n) {
  char t[6]; hhmm(e.ts, t);
  char who[24] = "";
  if (e.peer == chat::ALL || e.peer == mesh::OPEN_CH) { char nm[12]; chat::peerName(e.from, nm, sizeof(nm)); snprintf(who, sizeof(who), "%s \xC2\xB7 ", nm); }
  if (e.kind == chat::VOICE) {
    if (e.pktsDone < e.pkts) snprintf(o, n, "%s%s \xC2\xB7 %d s \xC2\xB7 RX %d/%d", who, t, (e.durMs + 500) / 1000, e.pktsDone, e.pkts);
    else snprintf(o, n, "%s%s \xC2\xB7 %d s", who, t, (e.durMs + 500) / 1000);
  } else snprintf(o, n, "%s%s \xC2\xB7 %d dBm", who, t, e.rssi);
}
// the card of one message: mine on the right (accent), theirs on the left; the knob's one is lit
void card(const chat::Entry& e, int x, int y, int w, int h, bool sel) {
  uint16_t fill = sel ? FG20 : (e.mine ? mix(BG, FG, 0.10f) : BG);
  cc(x, y, w, h, 6, fill, sel || e.mine ? AC : DIM, sel ? 2 : 1);
}
void drawPoint(const chat::Entry& e, int y, int h, double la, double lo, bool sel, const char* what = "\xE2\x97\x8E POINT") {
  bool mine = e.mine;
  const int w = 236, x = mine ? 316 - w : 4;
  card(e, x, y, w, h, sel);
  char l1[64]; snprintf(l1, sizeof(l1), "%s", what);
  double ml, mo;
  if (myPos(ml, mo)) {
    float km, deg; distBearing(ml, mo, la, lo, km, deg);
    char k[16]; kmText(km, k, sizeof(k));
    snprintf(l1, sizeof(l1), "%s \xC2\xB7 %s %s", what, k, dirName(deg));
  }
  fit(l1, w - 60, fS);
  txt(l1, x + 8, y + 13, fS, AC);
  txt(L("MAP \xE2\x80\xBA", "КАРТА \xE2\x80\xBA"), x + w - 8, y + 13, fS, AC, 1);
  char c[40]; llText(la, lo, c, sizeof(c));
  txt(c, x + 8, y + 26, fS, mine ? AC : FG);
  char meta[64]; if (mine) metaMine(e, meta, sizeof(meta)); else metaTheirs(e, meta, sizeof(meta));
  fit(meta, w - 16, fS);
  txt(meta, mine ? x + w - 8 : x + 8, y + 39, fS, mine && e.status == chat::FAILED ? AC : DIM, mine ? 1 : -1);
}
void drawBubble(const chat::Entry& e, int y, int h, bool sel) {
  bool mine = e.mine;
  double pla, plo;
  int kind = kindOf(e, pla, plo);
  if (kind == 2) {
    if (parsePoint(e.text, pla, plo)) { drawPoint(e, y, h, pla, plo, sel); return; }
    int ty; bool hp, lf, cn; sos::parse(e.text, ty, hp, lf, pla, plo, cn);
    char w[40]; snprintf(w, sizeof(w), "\xE2\x9A\xA0 SOS %s", sosName(ty)); drawPoint(e, y, h, pla, plo, sel, w); return;
  }
  char meta[64]; if (mine) metaMine(e, meta, sizeof(meta)); else metaTheirs(e, meta, sizeof(meta));
  canvas.setFont(fS);
  int mw = strW(meta);
  if (kind == 0) {
    int st[8], ln[8]; int n = wrap(e.text, COLS, st, ln, 8);
    int maxc = 0;
    for (int k = 0; k < n; k++) { int c = 0; for (int i = 0; i < ln[k]; i++) if (((uint8_t)e.text[st[k] + i] & 0xC0) != 0x80) c++; if (c > maxc) maxc = c; }
    int w = maxc * 6 + 16; if (w < mw + 16) w = mw + 16; if (w < 80) w = 80; if (w > 312) w = 312;
    int x = mine ? 316 - w : 4;
    card(e, x, y, w, h, sel);
    for (int k = 0; k < n; k++) {
      char line[220]; int ll = ln[k] < (int)sizeof(line) - 1 ? ln[k] : (int)sizeof(line) - 1;
      memcpy(line, e.text + st[k], ll); line[ll] = 0;
      txt(line, x + 8, y + 13 + k * 13, fS, mine ? AC : FG);
    }
    bool fail = mine && e.status == chat::FAILED;
    txt(meta, mine ? x + w - 8 : x + 8, y + h - 5, fS, fail ? AC : DIM, mine ? 1 : -1);
    return;
  }
  // voice: ▶ / ■, the waveform, the length
  const int w = 200, x = mine ? 316 - w : 4;
  card(e, x, y, w, h, sel);
  bool playing = voice::playingId() == e.id && e.id;
  float pr = playing ? voice::playProgress() : -1;
  bool sending = mine && e.status == chat::SENDING;
  if (playing) canvas.fillRect(x + 9, y + 6, 8, 8, AC);           // ■ stop
  else txt(sending ? "\xE2\x96\xB2" : "\xE2\x96\xB6", x + 8, y + 16, fM, AC);
  for (int k = 0; k < chat::ENV_N; k++) {
    float f = (float)k / chat::ENV_N;
    int hh = 2 + e.env[k] * 10 / 15;
    uint16_t c;
    if (pr >= 0) c = f < pr ? AC : DIM;
    else if (sending) c = f < (float)e.pktsDone / (e.pkts ? e.pkts : 1) ? FG : DIM;
    else c = FG;
    canvas.fillRect(x + 26 + k * 6, y + 10 - hh / 2, 3, hh, c);
  }
  char d[8]; snprintf(d, sizeof(d), "0:%02d", (e.durMs + 500) / 1000);
  txt(d, x + w - 8, y + 15, fS, FG, 1);
  txt(meta, mine ? x + w - 8 : x + 8, y + 28, fS, mine && e.status == chat::FAILED ? AC : DIM, mine ? 1 : -1);
}
void info(char* o, int n) {
  if (s_peer == chat::ALL) { snprintf(o, n, "%s \xC2\xB7 %d %s", mid::founder() ? L("created", "створена") : L("joined", "приєднано"), mesh::nodeCount(), L("nodes", "вузлів")); return; }
  if (s_peer == mesh::OPEN_CH) { snprintf(o, n, "%s", L("receive only", "лише прийом")); return; }
  mesh::NodeInfo t;
  if (mesh::nodeFind(s_peer, t)) { char hp[16]; hopsText(t.hops, hp, sizeof(hp)); snprintf(o, n, "%s \xC2\xB7 %d dBm", hp, t.rssi); return; }
  snprintf(o, n, "%s", L("not heard yet", "ще не чути"));
}
// the chosen message by its id (an index shifts when the full store drops its oldest entry)
void syncSel() {
  if (s_sel < 0) return;
  chat::Entry e;
  if (chat::get(s_peer, s_sel, e) && e.id == s_selId) return;
  for (int i = chat::count(s_peer) - 1; i >= 0; i--) if (chat::get(s_peer, i, e) && e.id == s_selId) { s_sel = i; return; }
  s_sel = -1; s_selId = 0;                               // gone: back to the input row
}
void remember() { chat::Entry e; s_selId = (s_sel >= 0 && chat::get(s_peer, s_sel, e)) ? e.id : 0; }
bool readOnly() { return s_peer == mesh::OPEN_CH; }       // the open network: receive only
bool armed() { return s_delArm && millis() - s_delArm < 4000; }
bool recording() { voice::State vs = voice::state(); return s_ptt || vs == voice::REC || (vs == voice::SENDING && voice::sendTotal() == 0); }
void compose() {
  canvas.fillScreen(BG);
  hdr();
  char nm[48], inf[48]; chat::peerName(s_peer, nm, sizeof(nm)); info(inf, sizeof(inf));
  fit(nm, 180, fM);                                      // a long network name never runs into the line on the right
  sub(nm, inf);
  if (chat::unread(s_peer)) chat::markRead(s_peer);
  syncSel();
  int n = chat::count(s_peer);
  if (s_sel >= n) { s_sel = n - 1; remember(); }
  // keep the chosen message in view (the input row = the newest at the bottom)
  int selKind = -1; chat::Entry selE;
  if (s_sel == DEL && !n) s_sel = -1;
  if (s_sel == -1) s_scroll = 0;
  else {
    int f = s_sel == DEL ? 0 : s_sel, top = TOP + (s_sel == DEL ? 30 : 0);   // DEL: the oldest one, under the delete bar
    int acc = 0, h = 0;
    for (int i = n - 1; i >= f; i--) {
      chat::Entry e; if (!chat::get(s_peer, i, e)) continue;
      h = bubbleH(e); acc += h; if (i > f) acc += GAP;
      if (i == s_sel) { selE = e; double la, lo; selKind = kindOf(e, la, lo); }
    }
    int yt = BOTTOM + s_scroll - acc, yb = yt + h;
    if (yb > BOTTOM) s_scroll -= yb - BOTTOM;
    if (yt < top) s_scroll += top - yt;                   // taller than the view: its top wins
    if (s_scroll < 0) s_scroll = 0;
  }
  // messages, newest at the bottom
  canvas.setClipRect(0, TOP, W, BOTTOM - TOP);
  int y = BOTTOM + s_scroll;
  for (int i = n - 1; i >= 0 && y > TOP; i--) {
    chat::Entry e; if (!chat::get(s_peer, i, e)) continue;
    int h = bubbleH(e);
    y -= h;
    if (y < BOTTOM) drawBubble(e, y, h, i == s_sel);
    y -= GAP;
  }
  canvas.clearClipRect();
  if (s_sel == DEL) {                                     // the delete bar: the second press deletes
    bool a = armed();
    cc(4, TOP + 2, 312, 24, 5, a ? AC : PN, AC, 2);
    const char* t = a ? L("PRESS AGAIN TO DELETE", "НАТИСНІТЬ ЩЕ РАЗ, ЩОБ ВИДАЛИТИ")
                      : (s_peer == chat::ALL || s_peer == mesh::OPEN_CH) ? L("\xC3\x97 CLEAR THE HISTORY", "\xC3\x97 ОЧИСТИТИ ІСТОРІЮ")
                                                                         : L("\xC3\x97 DELETE THE CHAT", "\xC3\x97 ВИДАЛИТИ ЧАТ");
    txt(t, 160, TOP + 19, fM, a ? BG : AC, 0);
  }
  if (!n) {
    txt(L("NO MESSAGES YET", "ЩЕ НЕМАЄ ПОВІДОМЛЕНЬ"), 160, 104, fM, DIM, 0);
    if (!readOnly()) txt(L("type on the keyboard \xC2\xB7 or press for voice", "пишіть на клавіатурі \xC2\xB7 або натисніть для голосу"), 160, 124, fS, DIM, 0);
  }
  // recording / sending / an error of the last try
  voice::State vs = voice::state();
  if (recording()) {
    const int RY = 128;
    cc(4, RY, 312, 60, 8, PN, AC, 2);
    if ((millis() / 400) & 1) canvas.fillCircle(17, RY + 13, 4, AC);
    txt("REC", 27, RY + 18, fM, AC);
    char t[32]; float sec = audio::recSeconds();
    snprintf(t, sizeof(t), "00:%02d / 00:%02d", (int)sec, voice::maxSeconds());
    txt(t, 308, RY + 17, fS, AC, 1);
    for (int k = 0; k < s_lvlN; k++) { int hh = 2 + s_lvl[k] * 14 / 32; canvas.fillRect(16 + k * 7, RY + 34 - hh / 2, 4, hh, FG); }
    txt(L("HOLD \xE2\x8F\x8E = SEND \xC2\xB7 ESC = CANCEL", "ТРИМАТИ \xE2\x8F\x8E = НАДІСЛАТИ \xC2\xB7 ESC = СКАСУВАТИ"), 160, RY + 54, fS, DIM, 0);
  } else if (vs == voice::SENDING) {
    cc(4, 146, 312, 42, 8, PN, AC, 2);
    char t[48]; snprintf(t, sizeof(t), "%s %d/%d", L("SENDING VOICE", "НАДСИЛАЮ ГОЛОС"), voice::sendPart(), voice::sendTotal());
    txt(t, 14, 166, fM, AC);
    int tot = voice::sendTotal() ? voice::sendTotal() : 1;
    canvas.fillRect(14, 176, 292 * voice::sendPart() / tot, 4, FG);
  } else if (voice::lastError()[0] && millis() - s_lvlT < 4000) {
    cc(4, 162, 312, 26, 6, PN, AC);
    char er[64]; snprintf(er, sizeof(er), "%s", voice::lastError()); fit(er, 300, fS);
    txt(er, 160, 179, fS, AC, 0);
  }
  // input row: the typed text (CardKB) + EN/UA, and the knob's button SEND / VOICE (none in the open network)
  bool onIn = s_sel == -1;
  if (!readOnly()) {
  cc(4, IY, 240, IH, 5, BG, onIn ? AC : DIM);
  const char* tail = s_draft;
  int chars = 0; for (const char* q = s_draft; *q; q++) if (((uint8_t)*q & 0xC0) != 0x80) chars++;
  while (chars > 28) { tail++; while (((uint8_t)*tail & 0xC0) == 0x80) tail++; chars--; }
  char shown[160]; snprintf(shown, sizeof(shown), "> %s%s", tail != s_draft ? "\xE2\x80\xA6" : "", tail);
  int tw = txt(shown, 10, IY + 15, fS, s_draft[0] ? FG : DIM);
  if ((millis() / 500) & 1) canvas.fillRect(12 + tw, IY + 5, 5, 12, AC);
  kbl::tagBox(240, IY, IH);
  const char* bl = recording() ? L("SEND", "НАДІСЛ.") : (s_draft[0] ? L("SEND", "НАДІСЛ.") : L("VOICE", "ГОЛОС"));
  if (onIn) cc(248, IY, 68, IH, 5, FG30, AC, 2); else cc(248, IY, 68, IH, 5, FG12, mix(DIM, AC, 0.4f), 1);
  txt(bl, 282, IY + 16, fM, onIn ? AC : FG, 0);
  }
  // footer: what the knob does now
  char pos[16] = "";
  if (s_sel >= 0) snprintf(pos, sizeof(pos), "%d / %d", s_sel + 1, n);
  if (recording()) foot(L("HOLD \xE2\x8F\x8E SEND  ESC CANCEL", "ТРИМАТИ \xE2\x8F\x8E НАДІСЛАТИ  ESC СКАСУВАТИ"), "", false);
  else if (s_sel == DEL) foot(L("\xE2\x8F\x8E DELETE  \xE2\x96\xBC MSGS", "\xE2\x8F\x8E ВИДАЛИТИ  \xE2\x96\xBC ПОВІД."));
  else if (s_sel >= 0 && selKind == 1) foot(voice::playingId() == selE.id ? L("\xE2\x8F\x8E STOP  \xE2\x96\xB2\xE2\x96\xBC MSGS", "\xE2\x8F\x8E СТОП  \xE2\x96\xB2\xE2\x96\xBC ПОВІД.")
                                                                    : L("\xE2\x8F\x8E PLAY  \xE2\x96\xB2\xE2\x96\xBC MSGS", "\xE2\x8F\x8E СЛУХАТИ  \xE2\x96\xB2\xE2\x96\xBC ПОВІД."), pos);
  else if (s_sel >= 0 && selKind == 2) foot(L("\xE2\x8F\x8E MAP  \xE2\x96\xB2\xE2\x96\xBC MSGS", "\xE2\x8F\x8E КАРТА  \xE2\x96\xB2\xE2\x96\xBC ПОВІД."), pos);
  else if (s_sel >= 0) foot(L("\xE2\x96\xB2\xE2\x96\xBC MESSAGES", "\xE2\x96\xB2\xE2\x96\xBC ПОВІДОМЛЕННЯ"), pos);
  else if (readOnly()) foot(n ? L("\xE2\x96\xB2 MESSAGES", "\xE2\x96\xB2 ПОВІДОМЛЕННЯ") : "");
  else if (s_draft[0]) foot(L("HOLD \xE2\x8F\x8E SEND  TAB EN/UA", "ТРИМАТИ \xE2\x8F\x8E НАДІСЛАТИ"));
  else foot(L("HOLD \xE2\x8F\x8E VOICE  \xE2\x96\xB2 MSGS", "ТРИМАТИ \xE2\x8F\x8E ГОЛОС"),
            keyboard::present() ? "TAB EN/UA" : L("no keyboard", "без клавіатури"));
}
void send() {
  if (!s_draft[0]) return;
  if (chat::sendText(s_peer, s_draft)) { s_draft[0] = 0; s_scroll = 0; s_sel = -1; }
  else buzzer::error();
}
// the knob turned: through the messages and back to the input row
void step(int d) {
  if (s_ptt) return;
  int n = chat::count(s_peer);
  s_delArm = 0;
  if (!n) { s_sel = -1; return; }
  if (s_sel == DEL) { if (d > 0) { s_sel = d - 1 < n ? d - 1 : n - 1; remember(); } return; }
  if (s_sel == -1) { if (d < 0) { s_sel = n + d; if (s_sel < 0) s_sel = 0; remember(); } return; }
  if (s_sel == 0 && d < 0) { s_sel = DEL; return; }           // past the oldest: the delete bar
  s_sel += d;
  if (s_sel >= n) s_sel = -1;
  else if (s_sel < 0) s_sel = 0;
  remember();
}
// the knob pressed (or Enter on the CardKB)
void press() {
  if (s_ptt) { s_ptt = false; s_lvlT = millis(); voice::pttUp(false); return; }   // recording: send it
  if (s_sel == DEL) {                                     // first press arms, the second (within 4 s) deletes
    if (!armed()) { s_delArm = millis(); return; }
    s_delArm = 0;
    if (voice::playingId()) voice::stop();
    chat::clearConv(s_peer);
    buzzer::confirm();
    s_sel = -1; s_selId = 0; s_scroll = 0;
    if (s_peer != chat::ALL && s_peer != mesh::OPEN_CH) s_gone = true;   // a personal chat is gone: back to the list
    return;
  }
  syncSel();
  if (s_sel >= 0) {
    chat::Entry e; if (!chat::get(s_peer, s_sel, e)) return;
    double la, lo; int k = kindOf(e, la, lo);
    if (k == 1 && !(e.mine && e.status == chat::SENDING)) {
      uint32_t p = voice::playingId();
      if (p && p != e.id) { voice::stop(); s_playNext = e.id; }      // another one plays: stop it, then this one
      else { s_playNext = 0; voice::play(e.id); }
    }
    else if (k == 2) { s_openPt = true; s_ptLa = la; s_ptLo = lo; }
    return;
  }
  if (readOnly()) { if (voice::state() == voice::PLAYING) voice::stop(); return; }   // the open network: nothing to send
  if (s_draft[0]) { send(); return; }
  if (voice::state() == voice::PLAYING) { voice::stop(); return; }              // first press only stops the playback
  if (voice::state() != voice::IDLE) { buzzer::error(); return; }               // a clip is still going out
  voice::setTo(s_peer);
  s_lvlT = millis();
  if (voice::pttDown()) { s_ptt = true; s_lvlN = 0; }
  else buzzer::error();                                                           // the reason is shown for 4 s
}
// hold while recording: drop it (true = handled, stay here)
bool cancelRec() {
  if (!s_ptt) return false;
  s_ptt = false; s_lvlT = millis(); voice::pttUp(true);
  return true;
}
// polled every loop while recording: the level meter, and the time limit (then it goes by itself)
bool poll() {
  if (s_playNext && voice::state() == voice::IDLE) { voice::play(s_playNext); s_playNext = 0; return true; }
  if (!s_ptt) return false;
  if (voice::state() != voice::REC) { s_ptt = false; s_lvlT = millis(); return true; }
  if (!audio::recording()) { s_ptt = false; s_lvlT = millis(); voice::pttUp(false); return true; }   // the time is up: send it
  if (millis() - s_lvlT < 70) return false;
  s_lvlT = millis();
  int v = audio::recPeak() / 1024; if (v > 32) v = 32;
  if (s_lvlN < 40) s_lvl[s_lvlN++] = v; else { memmove(s_lvl, s_lvl + 1, 39); s_lvl[39] = v; }
  return true;
}
bool busy() { return s_ptt || voice::state() != voice::IDLE; }
// CardKB: typing goes to the input row; Enter = the knob's press
bool onKey(uint8_t k) {
  if (k == keyboard::K_ENTER) { press(); return true; }
  if (readOnly()) return false;                           // the open network: no typing
  if (k == '.') {                                         // the keypad's Enter: short = '.', long = Enter
    s_sel = -1;
    if (kbl::dot(s_draft, sizeof(s_draft)) == 2) press();
    return true;
  }
  if (kbl::edit(s_draft, sizeof(s_draft), k)) { if (k != keyboard::K_TAB) s_sel = -1; return true; }
  return false;
}
bool onTouch(const touch::Gesture&) { return false; }      // (touch build only)
bool ptt() { return poll(); }
}  // namespace thread


// ================================================================= geography + node helpers
bool nodeVector(const mesh::NodeInfo& n, float& km, float& deg) {
  double la, lo;
  if (!n.hasPos || !myPos(la, lo)) return false;
  distBearing(la, lo, n.lat, n.lon, km, deg);
  return true;
}
// hops as the prototype counts them: a direct neighbour = 1 hop
int hopsShown(uint8_t h) { return h == 0xFF ? -1 : h + 1; }
void hopsLabel(uint8_t h, char* o, int n) {
  int v = hopsShown(h);
  if (v < 0) snprintf(o, n, "%s", L("? hops", "? хопів"));
  else if (g_ua) snprintf(o, n, "%d %s", v, v == 1 ? "хоп" : (v < 5 ? "хопи" : "хопів"));
  else snprintf(o, n, "%d hop%s", v, v > 1 ? "s" : "");
}

// last PING (traceroute) answer per node: shown as the route on the node card / topology
struct RouteMemo { uint32_t id; uint8_t n; uint32_t relay[8]; uint32_t rtt; };
RouteMemo s_routes[16]; int s_routeN = 0;
const RouteMemo* routeOf(uint32_t id) { for (int i = 0; i < s_routeN; i++) if (s_routes[i].id == id) return &s_routes[i]; return nullptr; }
void rememberRoute(uint32_t id, const uint32_t* r, int n, uint32_t rtt) {
  RouteMemo* m = nullptr;
  for (int i = 0; i < s_routeN; i++) if (s_routes[i].id == id) m = &s_routes[i];
  if (!m) { if (s_routeN < 16) m = &s_routes[s_routeN++]; else { memmove(s_routes, s_routes + 1, sizeof(RouteMemo) * 15); m = &s_routes[15]; } }
  m->id = id; m->n = n > 8 ? 8 : n; memcpy(m->relay, r, m->n * 4); m->rtt = rtt;
}

// ================================================================= NODES: list + topology
// list: card 0 = TOPOLOGY, then the nodes (newest first). Knob: turn = choose, press = open.
// topology: turn = choose a node, press = its card, hold = back to the list.
namespace nodesui {
ListNav nav;
bool s_topo = false;
int  s_tsel = 1;                                        // topology: the knob's node (index in s_tn, 0 = YOU)
constexpr int Y0 = LIST_Y0;
mesh::NodeInfo (&s_nv)[48] = psArray<mesh::NodeInfo, 48>(); int s_n = 0;
uint32_t s_selId = 0;                                   // the chosen node (rows move as packets arrive)
void refresh() {
  uint32_t keep = (nav.sel >= 1 && nav.sel <= s_n) ? s_nv[nav.sel - 1].id : 0;
  if (nav.sel >= 1 && !keep) keep = s_selId;
  s_n = 0;
  for (int i = 0; i < mesh::nodeAll() && s_n < 48; i++) mesh::nodeGet(i, s_nv[s_n]) ? s_n++ : 0;
  for (int a = 1; a < s_n; a++) for (int b = a; b > 0 && s_nv[b].ageMs < s_nv[b - 1].ageMs; b--) { mesh::NodeInfo t = s_nv[b]; s_nv[b] = s_nv[b - 1]; s_nv[b - 1] = t; }
  nav.n = s_n + 1;                                   // row 0 = TOPOLOGY, also with no nodes yet
  if (keep) for (int i = 0; i < s_n; i++) if (s_nv[i].id == keep) { nav.sel = i + 1; break; }
  nav.fixOff();
  s_selId = (nav.sel >= 1 && nav.sel <= s_n) ? s_nv[nav.sel - 1].id : 0;
}
void open() { s_topo = false; nav.sel = 1; nav.off = 0; s_selId = 0; s_n = 0; }
void label(const mesh::NodeInfo& n, char* o, int len) { mesh::nodeName(n.id, o, len); }
void composeList() {
  refresh();
  canvas.fillScreen(BG);
  hdr();
  char hb[24]; snprintf(hb, sizeof(hb), "%d %s", s_n, L("HEARD", "ЧУТНО"));
  sub(L("NODES", "ВУЗЛИ"), hb);
  int cw = listW(nav), xr = 4 + cw - 8;
  if (!s_n) {                                          // only the TOPOLOGY card, then why the list is empty
    listFrame(nav, Y0, cw);
    listText(Y0, L("\xE2\x97\x8E TOPOLOGY", "\xE2\x97\x8E ТОПОЛОГІЯ"), L("no nodes yet", "вузлів ще немає"), true, cw, 12);
    txt("\xE2\x80\xBA", xr, Y0 + 20, fM, AC, 1);
    txt(L("No nodes heard yet", "Ще не чути жодного вузла"), 160, 130, fM, FG, 0);
    txt(mesh::radioOk() ? L("they appear as their packets arrive", "з'являться, щойно прийдуть їхні пакети") : L("LoRa is off: Settings > RADIO", "LoRa вимкнено: Налаштування > РАДІО"), 160, 152, fS, DIM, 0);
    foot(L("\xE2\x8F\x8E TOPOLOGY", "\xE2\x8F\x8E ТОПОЛОГІЯ"));
    return;
  }
  listFrame(nav, Y0, cw);
  for (int j = 0; j < ListNav::VIS && nav.off + j < nav.n; j++) {
    int i = nav.off + j, y = Y0 + j * ListNav::STEP; bool on = i == nav.sel;
    if (i == 0) {
      int mh = 0; for (int k = 0; k < s_n; k++) { int h = s_nv[k].hops == 0xFF ? -1 : s_nv[k].hops + 1; if (h > mh) mh = h; }
      char d[80]; snprintf(d, sizeof(d), "%s \xC2\xB7 %s %d", L("who hears whom", "хто кого чує"), L("max hops", "макс. хопів"), mh);
      listText(y, L("\xE2\x97\x8E TOPOLOGY", "\xE2\x97\x8E ТОПОЛОГІЯ"), d, on, cw, 12);
      txt("\xE2\x80\xBA", xr, y + 20, fM, on ? AC : DIM, 1);
      continue;
    }
    const mesh::NodeInfo& n = s_nv[i - 1];
    char nm[26]; label(n, nm, sizeof(nm));
    char hp[16], where[48], d[96]; hopsText(n.hops, hp, sizeof(hp));
    float km, deg;
    { double la, lo;
      if (n.hasPos && myPos(la, lo)) { distBearing(la, lo, n.lat, n.lon, km, deg); char k[16]; kmText(km, k, sizeof(k)); snprintf(where, sizeof(where), "%s %s", k, dirName(deg)); }
      else snprintf(where, sizeof(where), "%s", n.hasPos ? L("no own position", "немає своєї позиції") : L("no position", "без позиції")); }
    snprintf(d, sizeof(d), "%s \xC2\xB7 %d dBm \xC2\xB7 %s", hp, n.rssi, where);
    listText(y, nm, d, on, cw, 34);
    char a[12]; ageText(n.ageMs, a, sizeof(a));
    txt(a, xr, y + 13, fS, n.ageMs < 15000 ? AC : DIM, 1);
    bars(xr - 22, y + 28, n.rssi);
  }
  listSel(nav, Y0, cw);
  listBar(nav, Y0);
  char r[16]; listPos(nav, r, sizeof(r));
  foot(L("\xE2\x96\xB2\xE2\x96\xBC SELECT  \xE2\x8F\x8E OPEN", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E ВІДКРИТИ"), r);
}

// ---- topology: columns by hops, YOU on the left ----
int hopsOf(const mesh::NodeInfo& n) { return n.hops == 0xFF ? -1 : n.hops + 1; }
struct TN { uint32_t id; float ax, ay, x, y; bool live; float glow; int col; uint32_t age; };
// a link is shown as it really is: the radio cannot see a node switch off, only that it went quiet
constexpr uint32_t T_LIVE_MS = 2UL * 60000;              // heard within 2 min: connected (solid line, packets)
constexpr uint32_t T_LOST_MS = 15UL * 60000;             // quiet longer than 15 min: off the topology
mesh::NodeInfo (&s_tv)[48] = psArray<mesh::NodeInfo, 48>(); int s_tvN = 0, s_lost = 0;      // the nodes on the topology now
TN (&s_tn)[49] = psArray<TN, 49>(); int s_tnN = 0;
struct TE { int a, b; bool known; float ph; uint32_t per; float pf; };
TE (&s_te)[96] = psArray<TE, 96>(); int s_teN = 0;
struct BP { float x, y, vx, vy; };
BP  s_bp[22]; bool s_bpInit = false;
int s_maxCol = 1;
uint32_t s_layoutT = 0;
constexpr int TX0 = 26, TCY = 136, TY0 = 48, TY1 = 216;     // YOU x, centre line, the drawing band
int idxOf(uint32_t id) { for (int i = 0; i < s_tnN; i++) if (s_tn[i].id == id) return i; return -1; }
void layout() {
  uint32_t keep = (s_tsel > 0 && s_tsel < s_tnN) ? s_tn[s_tsel].id : 0;
  refresh();
  s_tvN = 0; s_lost = 0;
  for (int i = 0; i < s_n; i++) { if (s_nv[i].ageMs < T_LOST_MS) s_tv[s_tvN++] = s_nv[i]; else s_lost++; }
  s_tnN = 0; s_teN = 0;
  s_tn[s_tnN++] = {mesh::nodeId(), (float)TX0, (float)TCY, (float)TX0, (float)TCY, true, 0, 0, 0};
  int maxH = 1; bool unknown = false;
  for (int i = 0; i < s_tvN; i++) { int h = hopsOf(s_tv[i]); if (h < 0) unknown = true; else if (h > maxH) maxH = h; }
  s_maxCol = maxH + (unknown ? 1 : 0);
  float dx = 264.0f / s_maxCol;
  for (int c = 1; c <= s_maxCol; c++) {
    int cnt = 0;
    for (int i = 0; i < s_tvN; i++) { int h = hopsOf(s_tv[i]); if ((h < 0 ? s_maxCol : h) == c) cnt++; }
    int k = 0;
    for (int i = 0; i < s_tvN && s_tnN < 49; i++) {
      int h = hopsOf(s_tv[i]); if ((h < 0 ? s_maxCol : h) != c) continue;
      float y = TCY + (k - (cnt - 1) / 2.0f) * (cnt > 3 ? 132.0f / (cnt - 1) : 46.0f);
      s_tn[s_tnN++] = {s_tv[i].id, TX0 + c * dx, y, TX0 + c * dx, y, s_tv[i].ageMs < T_LIVE_MS, 0, c, s_tv[i].ageMs};
      k++;
    }
  }
  // edges: a known route (last PING) or a direct neighbour is solid with packets - only while the node is
  // heard (2 min); a quiet node or an unknown path is a dashed line, without packets
  for (int i = 1; i < s_tnN && s_teN < 95; i++) {
    bool live = s_tn[i].live;
    const RouteMemo* r = routeOf(s_tn[i].id);
    if (r) {
      int prev = 0;
      for (int k = 0; k < r->n && s_teN < 94; k++) { int j = idxOf(r->relay[k]); if (j < 0) continue; s_te[s_teN++] = {prev, j, live && s_tn[j].live, (float)(esp_random() % 100) / 100, 1100 + esp_random() % 700, 0}; prev = j; }
      s_te[s_teN++] = {prev, i, live, (float)(esp_random() % 100) / 100, 1100 + esp_random() % 700, 0};
    } else {
      int h = -1; for (int k = 0; k < s_tvN; k++) if (s_tv[k].id == s_tn[i].id) h = hopsOf(s_tv[k]);
      bool direct = h == 1 && live;                       // heard straight from it just now: that link is certain
      s_te[s_teN++] = {0, i, direct, (float)(esp_random() % 100) / 100, direct ? 1100 + esp_random() % 700 : 1900 + esp_random() % 900, 0};
    }
  }
  if (!s_bpInit) { for (auto& b : s_bp) b = {(float)(esp_random() % W), (float)(TY0 + esp_random() % (TY1 - TY0)), ((int)(esp_random() % 100) - 50) / 100.0f, ((int)(esp_random() % 80) - 40) / 100.0f}; s_bpInit = true; }
  int j = keep ? idxOf(keep) : -1;
  s_tsel = j > 0 ? j : (s_tnN > 1 ? 1 : 0);
  s_layoutT = millis();
}
void dashed(float x0, float y0, float x1, float y1, uint16_t c) {
  float L = sqrtf((x1 - x0) * (x1 - x0) + (y1 - y0) * (y1 - y0)); int n = (int)(L / 6);
  for (int k = 0; k < n; k += 2) { float a = (float)k / n, b = (float)(k + 1) / n; canvas.drawLine(x0 + (x1 - x0) * a, y0 + (y1 - y0) * a, x0 + (x1 - x0) * b, y0 + (y1 - y0) * b, c); }
}
void composeTopo() {
  if (!s_tnN || millis() - s_layoutT > 2000) layout();
  uint32_t t = millis();
  canvas.fillScreen(BG);
  // drifting background net (decoration, as in the prototype)
  canvas.setClipRect(0, TY0, W, TY1 - TY0);
  for (auto& b : s_bp) { b.x += b.vx; b.y += b.vy; if (b.x < 0 || b.x > W) b.vx = -b.vx; if (b.y < TY0 || b.y > TY1) b.vy = -b.vy; }
  for (int i = 0; i < 22; i++) {
    for (int j = i + 1; j < 22; j++) {
      float dx = s_bp[i].x - s_bp[j].x, dy = s_bp[i].y - s_bp[j].y, d = sqrtf(dx * dx + dy * dy);
      if (d < 52) canvas.drawLine(s_bp[i].x, s_bp[i].y, s_bp[j].x, s_bp[j].y, mix(BG, FG, (1 - d / 52) * 0.22f));
    }
    canvas.fillRect((int)s_bp[i].x - 1, (int)s_bp[i].y - 1, 2, 2, mix(BG, FG, 0.55f));
  }
  // node positions drift a little
  for (int k = 0; k < s_tnN; k++) {
    TN& n = s_tn[k];
    if (k == 0) { n.x = n.ax; n.y = n.ay; continue; }
    n.x = n.ax + sinf(t * 0.0007f + k * 1.7f) * 4; n.y = n.ay + cosf(t * 0.0009f + k * 1.3f) * 4;
    n.glow *= 0.93f;
  }
  canvas.clearClipRect();
  hdr();
  int mh = 0; for (int i = 0; i < s_tvN; i++) if (hopsOf(s_tv[i]) > mh) mh = hopsOf(s_tv[i]);
  char hb[48];
  if (s_lost) snprintf(hb, sizeof(hb), "%d \xC2\xB7 +%d %s \xC2\xB7 %s %d", s_tvN, s_lost, L("lost", "зникли"), L("HOPS", "ХОПІВ"), mh);
  else snprintf(hb, sizeof(hb), "%d \xC2\xB7 %s %d", s_tvN, L("MAX HOPS", "МАКС. ХОПІВ"), mh);
  sub(L("TOPOLOGY", "ТОПОЛОГІЯ"), hb);
  float dx = 264.0f / s_maxCol;
  txt(L("YOU", "ВИ"), TX0, 58, fS, AC, 0);
  bool unk = false; for (int i = 0; i < s_tvN; i++) if (hopsOf(s_tv[i]) < 0) unk = true;
  for (int c = 1; c <= s_maxCol; c++) {
    char b[12];
    if (unk && c == s_maxCol) snprintf(b, sizeof(b), "?"); else snprintf(b, sizeof(b), "%s %d", L("HOP", "ХОП"), c);
    txt(b, (int)(TX0 + c * dx), 58, fS, DIM, 0);
  }
  canvas.setClipRect(0, TY0, W, TY1 - TY0 + 3);
  for (int e = 0; e < s_teN; e++) {
    TE& E = s_te[e]; TN& A = s_tn[E.a]; TN& B = s_tn[E.b];
    if (E.known) {
      canvas.drawWideLine(A.x, A.y, B.x, B.y, 1.4f, mix(BG, FG, 0.75f));
      float f = fmodf((float)t / E.per + E.ph, 1.0f);
      if (f < E.pf) B.glow = 1;
      E.pf = f;
      canvas.fillCircle((int)(A.x + (B.x - A.x) * f), (int)(A.y + (B.y - A.y) * f), 2, AC);
    } else dashed(A.x, A.y, B.x, B.y, DIM);
  }
  for (int k = 0; k < s_tnN; k++) {
    TN& n = s_tn[k]; bool me = k == 0, chosen = k == s_tsel && k > 0;
    float r = (me ? 9 : 7) + sinf(t * 0.003f + k) * 0.8f;
    if (n.glow > 0.05f) canvas.fillCircle((int)n.x, (int)n.y, me ? 17 : 13, mix(BG, AC, n.glow * 0.35f));
    if (me) { float rr = 12 + fmodf(t / 40.0f, 10); canvas.drawCircle((int)n.x, (int)n.y, (int)rr, mix(BG, AC, 0.6f - (rr - 12) / 10 * 0.6f)); }
    bool lit = me || n.live;
    canvas.fillCircle((int)n.x, (int)n.y, (int)r, lit ? AC : PN);
    canvas.drawCircle((int)n.x, (int)n.y, (int)r, lit ? AC : FG);
    if (!lit) canvas.fillCircle((int)n.x, (int)n.y, 2, FG);
    if (chosen) { canvas.drawCircle((int)n.x, (int)n.y, (int)r + 4, AC); canvas.drawCircle((int)n.x, (int)n.y, (int)r + 5, AC); }
    char nm[28];
    if (me) snprintf(nm, sizeof(nm), "%s", sn()); else mesh::nodeName(n.id, nm, 12);
    if (!me && !n.live) { char a[12]; ageText(n.age, a, sizeof(a)); size_t l = strlen(nm); snprintf(nm + l, sizeof(nm) - l, " \xC2\xB7 %s", a); }   // quiet: since when
    int ly = (int)n.y + (me ? 21 : 18);
    if (chosen) { canvas.setFont(fS); int w = strW(nm) + 6; canvas.fillRect((int)n.x - w / 2, ly - 10, w, 13, AC); txt(nm, (int)n.x, ly, fS, BG, 0); }
    else { int cwid = (int)(264.0f / (s_maxCol ? s_maxCol : 1)) - 6; if (cwid < 40) cwid = 40; if (!me) fit(nm, cwid, fS);   // one column wide: no overlaps
      txt(nm, (int)n.x, ly, fS, me ? AC : (n.live ? FG : DIM), 0); }
  }
  canvas.clearClipRect();
  if (!s_tvN) {                                        // an empty radar: only YOU, and why
    txt(s_lost ? L("No node heard in 15 min", "За 15 хв не чути жодного вузла") : L("No nodes heard yet", "Ще не чути жодного вузла"), 190, 112, fM, FG, 0);
    txt(mesh::radioOk() ? L("they appear as their packets arrive", "з'являться, щойно прийдуть пакети") : L("LoRa is off: Settings > RADIO", "LoRa вимкнено: Налаштування > РАДІО"), 190, 132, fS, DIM, 0);
  }
  foot(L("\xE2\x96\xB2\xE2\x96\xBC NODE  \xE2\x8F\x8E CARD", "\xE2\x96\xB2\xE2\x96\xBC ВУЗОЛ  \xE2\x8F\x8E КАРТКА"),
       L("\xE2\x94\x81 ROUTE \xE2\x94\x85 UNKNOWN", "\xE2\x94\x81 МАРШРУТ \xE2\x94\x85 НЕВІДОМО"));
}
void compose() { if (s_topo) composeTopo(); else composeList(); }
void openTopo() { s_topo = true; s_tnN = 0; s_tsel = 1; }
void topoStep(int d) { if (s_tnN < 2) return; int m = s_tnN - 1; s_tsel = ((s_tsel - 1 + d) % m + m) % m + 1; }
uint32_t topoSelId() { return (s_tsel > 0 && s_tsel < s_tnN) ? s_tn[s_tsel].id : 0; }
uint32_t topoHit(int x, int y) {                                             // (touch build only)
  for (int k = 1; k < s_tnN; k++) if (fabsf(x - s_tn[k].x) < 24 && y > s_tn[k].y - 12 && y < s_tn[k].y + 24) return s_tn[k].id;
  return 0;
}
// list row -> node id (row 0 = TOPOLOGY)
uint32_t idAt(int i) { return (i >= 1 && i <= s_n) ? s_nv[i - 1].id : 0; }
}  // namespace nodesui

// ================================================================= NODE card
// knob: turn = CHAT / PING / MAP, press = do it, hold = back
namespace node {
uint32_t s_id = 0;
bool     s_pinged = false;
uint32_t s_pingNo = 0;                                   // our ping (LINK TEST / SURVEY ping too)
int      s_focus = 0;                                    // 0 CHAT, 1 PING, 2 MAP
void open(uint32_t id) { s_id = id; s_pinged = false; s_focus = 0; }
constexpr int CY = 131, CH = 19;                         // the route chips
void chip(int& x, const char* l, bool hot) {
  canvas.setFont(fS); int w = strW(l) + 10;
  if (x + w > 316) return;
  cc(x, CY, w, CH, 3, BG, hot ? AC : DIM);
  txt(l, x + 5, CY + 14, fS, FG);
  x += w;
}
void arrow(int& x) { if (x + 12 > 316) return; int y = CY + CH / 2; canvas.drawLine(x + 2, y, x + 8, y, DIM); canvas.fillTriangle(x + 8, y - 3, x + 8, y + 3, x + 11, y, DIM); x += 12; }
void button(int i, const char* l, bool off, bool lit) {
  int x = 4 + i * 105, y = 192; bool f = i == s_focus;
  if (f) cc(x, y, 102, 24, 5, FG30, off ? DIM : AC, 2);
  else cc(x, y, 102, 24, 5, off ? PN : (lit ? FG20 : FG12), off ? DIM : mix(DIM, AC, 0.4f), 1);
  txt(l, x + 51, y + 17, fM, off ? DIM : (f ? AC : FG), 0);
}
void compose() {
  mesh::NodeInfo n; bool have = mesh::nodeFind(s_id, n);
  canvas.fillScreen(BG);
  hdr();
  char nm[26]; mesh::nodeName(s_id, nm, sizeof(nm));
  char last[40] = "";
  if (have) { char a[12]; ageText(n.ageMs, a, sizeof(a)); snprintf(last, sizeof(last), "%s: %s", L("last", "востаннє"), a); }
  sub(nm, last);
  if (!have) { txt(L("node not in the table any more", "вузла вже немає в таблиці"), 160, 120, fM, FG, 0); foot(""); return; }
  // where: compass arrow, distance, bearing, coordinates
  const int X = 32, Y = 84;
  canvas.drawCircle(X, Y, 24, DIM);
  txt("N", X, 59, fS, DIM, 0);
  float km, deg;
  if (nodeVector(n, km, deg)) {
    float a = deg * 0.0174533f, s = sinf(a), c = cosf(a);
    auto P = [&](float px, float py, float& ox, float& oy) { ox = X + px * c - py * s; oy = Y + px * s + py * c; };
    float x1, y1, x2, y2, x3, y3, x4, y4;
    P(0, -18, x1, y1); P(-5, 6, x2, y2); P(0, 1, x3, y3); P(5, 6, x4, y4);
    canvas.fillTriangle(x1, y1, x2, y2, x3, y3, AC); canvas.fillTriangle(x1, y1, x3, y3, x4, y4, AC);
    char k[16]; kmText(km, k, sizeof(k)); txt(k, 64, 78, fL, AC);
    char b[24]; snprintf(b, sizeof(b), "%d\xC2\xB0 %s", (int)lroundf(deg), dirName(deg)); txt(b, 64, 96, fM, FG);
  } else {
    txt("?", X, Y + 7, fL, DIM, 0);
    char l1[48]; snprintf(l1, sizeof(l1), "%s", n.hasPos ? L("no own position", "немає своєї позиції") : L("no position", "без позиції"));
    fit(l1, 136, fM); txt(l1, 64, 78, fM, DIM);
    char l2[48]; snprintf(l2, sizeof(l2), "%s", n.hasPos ? L("GPS on = distance", "з GPS буде відстань") : L("it does not share it", "вузол її не надсилає"));
    fit(l2, 136, fS); txt(l2, 64, 96, fS, DIM);
  }
  if (n.hasPos) { char c[48]; snprintf(c, sizeof(c), "%.4f\xC2\xB0N %.4f\xC2\xB0" "E", n.lat, n.lon); fit(c, 136, fS); txt(c, 64, 112, fS, DIM); }
  // signal block
  char v[3][24];
  snprintf(v[0], 24, "%d dBm", n.rssi);
  snprintf(v[1], 24, "%+d dB", n.snr);
  if (n.battery < 0) snprintf(v[2], 24, "n/a"); else if (n.battery > 100) snprintf(v[2], 24, "%s", L("powered", "живлення")); else snprintf(v[2], 24, "%d%%", n.battery);
  const char* k[3] = {L("SIGNAL", "СИГНАЛ"), "SNR", L("BATTERY", "БАТАРЕЯ")};
  for (int i = 0; i < 3; i++) { txt(k[i], 206, 60 + i * 14, fS, DIM); txt(v[i], 314, 60 + i * 14, fS, FG, 1); }
  canvas.fillRect(206, 93, 108, 4, DIM35);
  if (n.battery >= 0) { int b = n.battery > 100 ? 100 : n.battery; canvas.fillRect(206, 93, 108 * b / 100, 4, b < 25 ? AC : FG); }
  txt(L("HOPS", "ХОПИ"), 206, 112, fS, DIM);
  char hp[8]; int hs = hopsShown(n.hops); if (hs < 0) snprintf(hp, sizeof(hp), "?"); else snprintf(hp, sizeof(hp), "%d", hs);
  txt(hp, 314, 112, fS, FG, 1);
  uint32_t to, rtt, route[8]; int rn; int ps = mesh::pingState(to, rtt, route, rn);
  bool mine = to == s_id && s_pinged && mesh::pingSeq() == s_pingNo;
  if (mine && ps == 3) rememberRoute(s_id, route, rn, rtt);
  // route: the last PING answer, else what we know (direct / unknown relays)
  txt(L("ROUTE", "МАРШРУТ"), 6, 127, fS, DIM);
  int x = 4;
  chip(x, sn(), true);
  const RouteMemo* r = routeOf(s_id);
  if (r) for (int i = 0; i < r->n; i++) {
    char rnm[14];
    if (r->relay[i] == 0 || r->relay[i] == 0xFFFFFFFFUL) snprintf(rnm, sizeof(rnm), "?");    // a relay that did not add itself
    else mesh::nodeName(r->relay[i], rnm, 12);
    arrow(x); chip(x, rnm, false);
  }
  else if (hs > 1) { arrow(x); char q[16]; snprintf(q, sizeof(q), "? \xC3\x97%d", hs - 1); chip(x, q, false); }
  else if (hs < 0) { arrow(x); chip(x, "?", false); }
  arrow(x); { char nn[14]; mesh::nodeName(s_id, nn, 12); chip(x, nn, true); }
  // RSSI over the last 10 min (one dot per packet)
  txt("RSSI", 6, 168, fS, DIM); txt(L("10 min", "10 хв"), 6, 181, fS, DIM);
  const int GX0 = 52, GX1 = 314, GT = 156, GB = 184;
  for (int xx = GX0; xx < GX1; xx += 5) { canvas.drawPixel(xx, GB, DIM50); canvas.drawPixel(xx, GT, DIM50); }
  int8_t hv[24]; uint32_t ha[24]; int hn = mesh::rssiHistory(s_id, hv, ha, 24);
  int px = -1, py = 0, shown = 0;
  for (int i = 0; i < hn; i++) {
    if (ha[i] > 600000) continue;
    int xx = GX0 + (int)((600000 - ha[i]) / 600000.0f * (GX1 - GX0)), yy = GB - (int)((hv[i] + 120) / 60.0f * (GB - GT));
    if (yy < GT - 2) yy = GT - 2; if (yy > GB + 2) yy = GB + 2;
    if (px >= 0) canvas.drawLine(px, py, xx, yy, FG);
    canvas.fillRect(xx - 1, yy - 1, 3, 3, FG);
    px = xx; py = yy; shown++;
  }
  if (!shown) txt(L("no packets in 10 min", "за 10 хв пакетів немає"), (GX0 + GX1) / 2, 174, fS, DIM, 0);
  button(0, L("CHAT", "ЧАТ"), false, false);
  button(1, mine && ps == 2 ? "PING\xE2\x80\xA6" : "PING", false, mine && ps == 2);
  button(2, L("MAP", "КАРТА"), !n.hasPos, false);
  char f[48] = "";
  if (mine && ps == 3) snprintf(f, sizeof(f), "RTT %.1f s \xC2\xB7 %d %s", rtt / 1000.0f, rn, rn == 1 ? L("relay", "ретр.") : L("relays", "ретр."));
  else if (mine && ps == 4) snprintf(f, sizeof(f), "%s %d s", L("no answer in", "немає відповіді за"), (int)(mesh::pingTimeoutMs() / 1000));
  else if (mine && ps == 5) snprintf(f, sizeof(f), "%s", L("not sent: airtime / radio", "не надіслано: ефір / радіо"));
  else if (mine && ps == 2) snprintf(f, sizeof(f), "%s %d s", L("waiting", "чекаю"), (int)(rtt / 1000));
  if (f[0]) foot(f); else foot(L("\xE2\x96\xB2\xE2\x96\xBC SELECT  \xE2\x8F\x8E OK", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E OK"));
}
void step(int d) { s_focus = ((s_focus + d) % 3 + 3) % 3; }
// the knob's press: 0 none, 1 chat, 2 ping (sent here), 3 map
int press() {
  if (s_focus == 0) return 1;
  if (s_focus == 1) { uint32_t q = mesh::ping(s_id); if (q) { s_pinged = true; s_pingNo = q; } else buzzer::error(); return 2; }
  return 3;
}
int tap(int, int) { return 0; }                          // (touch build only)
}  // namespace node

// ================================================================= NAME editor (CardKB)
namespace nameedit {
char s_draft[25] = "";
void open() { snprintf(s_draft, sizeof(s_draft), "%s", mesh::ownerName()); kbl::init(); }
void compose() {
  canvas.fillScreen(BG);
  hdr();
  sub(L("NODE NAME", "НАЗВА ВУЗЛА"));
  txt(L("others see it in their lists", "інші бачать її у своїх списках"), 6, 62, fS, DIM);
  cc(4, 70, 312, 30, 6, BG, AC, 2);
  int w = txt(s_draft, 12, 91, fM, FG);
  if ((millis() / 500) & 1) canvas.fillRect(14 + w, 78, 7, 15, AC);
  kbl::tagBox(310, 70, 30);
  txt(L("up to 24 Latin or 12 Cyrillic letters", "до 24 латинських або 12 кириличних літер"), 6, 120, fS, DIM);
  char e[48]; snprintf(e, sizeof(e), "%s SICH-%s", L("empty =", "порожньо ="), sn());
  txt(e, 6, 136, fS, DIM);
  if (!keyboard::present()) txt(L("connect the CardKB keyboard to type", "підключіть клавіатуру CardKB, щоб писати"), 6, 164, fS, AC);
  foot(L("\xE2\x8F\x8E SAVE  TAB EN/UA", "\xE2\x8F\x8E ЗБЕРЕГТИ  TAB EN/UA"));
}
bool onKey(uint8_t k) { return kbl::edit(s_draft, sizeof(s_draft), k); }
int tap(int, int) { return 0; }                          // (touch build only)
}  // namespace nameedit

// ================================================================= MAP: go to coordinates (XY)
// S3: typed on the CardKB (no on-screen keyboard); knob press / Enter = GO, hold = back
namespace mapxy {
char s_draft[48] = "";
const char* s_err = nullptr;                 // shown under the field (English / Ukrainian literal)
void open() { s_draft[0] = 0; s_err = nullptr; kb::s_open = false; kb::s_num = false; kb::s_shift = false; }
void compose() {
  canvas.fillScreen(BG);
  hdr();
  sub(L("GO TO COORDINATES", "ПЕРЕЙТИ ДО КООРДИНАТ"));
  txt(L("latitude, longitude", "широта, довгота"), 6, 62, fS, DIM);
  cc(4, 70, 312, 30, 6, BG, AC, 2);
  char shown[48]; snprintf(shown, sizeof(shown), "%s", s_draft); fit(shown, 286, fM);
  int w = txt(shown, 12, 91, fM, FG);
  if ((millis() / 500) & 1) canvas.fillRect(14 + w, 78, 7, 15, AC);
  txt(L("e.g. 50.4632, 30.5521", "напр. 50.4632, 30.5521"), 6, 120, fS, DIM);
  txt(L("a POINT is set there, the map opens on it", "там стане ТОЧКА, карта відкриється на ній"), 6, 136, fS, DIM);
  if (s_err) { char e[64]; snprintf(e, sizeof(e), "%s", s_err); fit(e, 308, fS); txt(e, 6, 158, fS, AC); }
  if (!keyboard::present()) txt(L("connect the CardKB keyboard to type", "підключіть клавіатуру CardKB, щоб писати"), 6, 180, fS, AC);
  foot(L("\xE2\x8F\x8E GO", "\xE2\x8F\x8E ПЕРЕЙТИ"));
}
int tap(int, int) { return 0; }              // (touch build only)
}  // namespace mapxy

// ================================================================= MAP: send the POINT (our channel or a node)
namespace mapsend {
ListNav nav;
constexpr int Y0 = LIST_Y0;
NV s_nv[31]; int s_n = 0;
double s_la = 0, s_lo = 0;
void open(double la, double lo) { s_la = la; s_lo = lo; nav.sel = 0; nav.off = 0; }
void refresh() { s_n = nodes(s_nv, 31, 24UL * 3600 * 1000); nav.n = s_n + 1; nav.fixOff(); }
uint32_t idAt(int i) { return i == 0 ? chat::ALL : (i - 1 < s_n ? s_nv[i - 1].id : 0); }
void compose() {
  refresh();
  canvas.fillScreen(BG);
  hdr();
  char c[40]; snprintf(c, sizeof(c), "%.4f %.4f", s_la, s_lo);
  sub(L("SEND POINT", "НАДІСЛАТИ ТОЧКУ"), c);
  int cw = listW(nav), xr = 4 + cw - 8;
  listFrame(nav, Y0, cw);
  for (int j = 0; j < ListNav::VIS && nav.off + j < nav.n; j++) {
    int i = nav.off + j, y = Y0 + j * ListNav::STEP; bool on = i == nav.sel;
    if (i == 0) { char nn[32]; chat::peerName(chat::ALL, nn, sizeof(nn)); listText(y, nn, L("our network's channel", "канал нашої мережі"), on, cw, 0, LI_NET); continue; }
    const NV& v = s_nv[i - 1];
    char nm[26]; mesh::nodeName(v.id, nm, sizeof(nm));
    mesh::NodeInfo ni; char hp[16] = "? hops", where[40] = "", d[96];
    if (mesh::nodeFind(v.id, ni)) {
      hopsLabel(ni.hops, hp, sizeof(hp));
      float km, deg; if (nodeVector(ni, km, deg)) { char k[16]; kmText(km, k, sizeof(k)); snprintf(where, sizeof(where), " \xC2\xB7 %s %s", k, dirName(deg)); }
    }
    snprintf(d, sizeof(d), "%s \xC2\xB7 %d dBm%s", hp, v.rssi, where);
    listText(y, nm, d, on, cw, 34);
    char a[12]; ageText(v.age, a, sizeof(a));
    txt(a, xr, y + 13, fS, v.age < 15000 ? AC : DIM, 1);
  }
  listSel(nav, Y0, cw);
  listBar(nav, Y0);
  char r[16]; listPos(nav, r, sizeof(r));
  foot(L("\xE2\x96\xB2\xE2\x96\xBC SELECT  \xE2\x8F\x8E SEND", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E НАДІСЛАТИ"), r);
}
}  // namespace mapsend

}  // namespace os

