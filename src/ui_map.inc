// ============================================================
//  ui_map.inc  -  MAP screen of SICH OS (look of the "SICH P4 UI prototype")
//
//  SICH-S3 (320 x 240, knob + CardKB):
//  The offline .smap map (mapview: flat 2D, map3d: perspective with relief)
//  is drawn into its own 320x198 sprite, tinted green (brightness -> the
//  phosphor palette) and copied under the header, y 23..220.
//  On top: nodes that share their position, our own GPS position, the POINT,
//  a crosshair in the middle, N arrow, scale bar, the POINT line and the footer.
//  Knob: turn = zoom (or turn / tilt in 3D), press = the action list on the
//  right (ME, POINT HERE, SEND, CLEAR, XY, 2D/3D, KNOB, RELIEF, NORTH, NODE),
//  hold = back. CardKB: arrows pan, + - zoom, letters as shortcuts.
//  The POINT is sent as a chat text "◎ POINT 50.46321N 30.55213E".
//  Included by main.cpp after ui_os.inc; input is in main.cpp (mapInput).
// ============================================================

namespace mapui {

constexpr int MY0 = 23, MW = 320, MH = 198;                  // map area on the screen (under the header, over the footer)
enum Mode : uint8_t { M_2D, M_3D, M_N };
constexpr float REL_EXAG = 1.5f;                             // relief exaggeration with REL on (sich-map default)

mapview::LL c;                 // view centre
float z = 14;                  // zoom; fractional while pinching (then drawn by map3d)
bool  lastFast = false;        // the last frame was drawn in the quick mode (finger on the screen)
uint8_t mode = M_2D;
float pitch = 0, bearing = 0;
float pitch3d = 58;            // pitch to come back to (sich-map opens 3D at 58°)
bool  rel = true;              // 3D relief on
bool  havePt = false;          // the POINT
mapview::LL pt;
uint32_t focusId = 0;          // node opened from its card: ring around it
bool  gesture = false;         // a drag / two-finger gesture that started on the map is going on (main sets it)
bool  meVisible = false;       // our position was drawn in the last frame (its pulse needs redraws)
bool  rendered3d = false;      // map3d::render ran at least once (unproject needs its camera)
char     msg[48] = "";         // short toast
uint32_t msgT = 0;
bool     loaded = false;
bool     gate = false;           // the map restarted the device last time: say why, open only on a press
uint32_t inputT = 0;           // the knob / a key moved the view: quick 3D frames for a moment, a sharp one after
enum Knob : uint8_t { K_ZOOM, K_TURN, K_TILT };
uint8_t  knob = K_ZOOM;        // what turning the knob does (TURN / TILT only in 3D)
bool     menuOn = false;       // the action list is open
int      menuSel = 0;

struct NHit { uint32_t id; int x, y, w; };
NHit s_hit[48]; int s_hitN = 0;                              // nodes drawn in the last frame

void toast(const char* m) { snprintf(msg, sizeof(msg), "%s", m); msgT = millis(); }

bool inMap(mapview::LL p) { mapview::LL k = mapview::clampToMap(p); return k.lat == p.lat && k.lon == p.lon; }

void save() {
  if (!loaded || !mapview::isOpen()) return;   // only a real map view is worth remembering
  Preferences p; p.begin("sichmap", false);
  p.putDouble("c_la", c.lat); p.putDouble("c_lo", c.lon); p.putFloat("zf", z);
  p.putUChar("mode", mode); p.putFloat("pitch", pitch); p.putFloat("brg", bearing); p.putBool("rel", rel);
  p.putBool("pt", havePt); p.putDouble("pt_la", pt.lat); p.putDouble("pt_lo", pt.lon);
  p.end();
}
void load() {
  Preferences p; p.begin("sichmap", true);
  mapview::LL d = mapview::center();
  c.lat = p.getDouble("c_la", d.lat); c.lon = p.getDouble("c_lo", d.lon);
  z = p.getFloat("zf", (float)p.getUChar("z", 0));
  mode = p.getUChar("mode", M_2D); pitch = p.getFloat("pitch", 0); bearing = p.getFloat("brg", 0);
  rel = p.getBool("rel", true);
  havePt = p.getBool("pt", false); pt.lat = p.getDouble("pt_la", d.lat); pt.lon = p.getDouble("pt_lo", d.lon);
  p.end();
  if (!(pt.lat >= -90 && pt.lat <= 90 && pt.lon >= -180 && pt.lon <= 180)) havePt = false;   // NaN / garbage
  if (mode >= M_N) mode = M_3D;                // the old wireframe mode -> 3D
  if (!(pitch >= 0 && pitch <= map3d::MAX_PITCH)) pitch = 0;
  if (mode == M_2D) pitch = 0;
  else if (pitch < 10) pitch = pitch3d;
  if (!(bearing >= 0 && bearing < 360)) bearing = 0;
  int zmax = mapview::maxZoom() + 2, zmin = mapview::minZoom();
  if (z < zmin || z > zmax) z = mapview::maxZoom() >= 14 ? 14 : mapview::maxZoom();
  // a saved view outside this map file (another area) would show an empty screen -> the middle
  if (!inMap(c)) { c = d; z = mapview::maxZoom() >= 14 ? 14 : mapview::maxZoom(); }
}

void clampZoom() {
  float zmin = mapview::minZoom(), zmax = mapview::maxZoom() + 2;   // +2 = overzoom of the last level
  if (z < zmin) z = zmin;
  if (z > zmax) z = zmax;
}

// the flat north-up 2D view at a whole zoom with real tiles is copied 1:1 (sharpest, fastest);
// tilted, rotated, between zooms or beyond the last zoom of the file -> map3d (bilinear)
bool use3d() {
  return mode != M_2D || fabsf(bearing) > 0.01f || fabsf(z - roundf(z)) > 0.001f || z > mapview::maxZoom();
}
int zInt() { return (int)lroundf(z); }

map3d::Cam cam() {
  map3d::Cam k;
  k.c = c; k.zoom = z; k.pitch = (mode == M_2D) ? 0 : pitch; k.bearing = bearing; k.exag = rel ? REL_EXAG : 0.0f;
  return k;
}

// screen <-> ground (screen = the whole 320x240 frame)
bool toScr(mapview::LL p, float& sx, float& sy) {
  bool ok = true;
  if (use3d()) ok = map3d::project(p, sx, sy);
  else mapview::llToScreen(p, MW, MH, c, zInt(), sx, sy);
  sy += MY0;
  return ok;
}
mapview::LL fromScr(int x, int y) {
  if (use3d()) return rendered3d ? map3d::unproject(x, y - MY0) : c;   // no perspective frame yet: the centre
  return mapview::screenToLL(x, y - MY0, MW, MH, c, zInt());
}
// move the view so that the ground under (x0,y0) ends up under (x1,y1)
void dragView(float x0, float y0, float x1, float y1) {
  if (use3d()) c = map3d::drag(cam(), x0, y0 - MY0, x1, y1 - MY0);
  else         c = mapview::panBy(c, zInt(), x1 - x0, y1 - y0);
  c = mapview::clampToMap(c);
}
float wrap360(float a) { while (a < 0) a += 360; while (a >= 360) a -= 360; return a; }

// ---------------------------------------------------------------- the map picture (cached, tinted)
LGFX_Sprite* s_spr = nullptr;
struct View { double la, lo; float z, pitch, bearing; uint8_t mode; bool rel, fast; uint32_t tiles; };
View s_last; bool s_valid = false;
uint16_t s_lut[256];                                           // brightness -> green, sprite byte order
bool s_lutOk = false;

void makeLut() {
  // the prototype's phosphor ramp: black-green -> fg -> accent
  static const struct { float t; uint8_t r, g, b; } S[] = {
    {0.00f, 0x08, 0x10, 0x08}, {0.10f, 0x0b, 0x18, 0x0b}, {0.30f, 0x1c, 0x48, 0x1e},
    {0.55f, 0x3f, 0x92, 0x3f}, {0.78f, 0x8f, 0xe3, 0x88}, {1.00f, 0xd2, 0xff, 0xb0}};
  const int N = sizeof(S) / sizeof(S[0]);
  for (int i = 0; i < 256; i++) {
    float v = i / 255.0f; int k = 0;
    while (k < N - 2 && v > S[k + 1].t) k++;
    float t = (v - S[k].t) / (S[k + 1].t - S[k].t); if (t < 0) t = 0; if (t > 1) t = 1;
    uint8_t r = S[k].r + (S[k + 1].r - S[k].r) * t, g = S[k].g + (S[k + 1].g - S[k].g) * t, b = S[k].b + (S[k + 1].b - S[k].b) * t;
    uint16_t c565 = lgfx::color565(r, g, b);
    s_lut[i] = (uint16_t)((c565 >> 8) | (c565 << 8));
  }
  s_lutOk = true;
}
// recolour the sprite: the brightest channel of each pixel picks the green
void tint(uint16_t* b, int n) {
  for (int i = 0; i < n; i++) {
    uint16_t p = b[i]; p = (uint16_t)((p >> 8) | (p << 8));
    int r = (p >> 8) & 0xF8, g = (p >> 3) & 0xFC, bl = (p << 3) & 0xF8;
    int v = r > g ? r : g; if (bl > v) v = bl;
    b[i] = s_lut[v];
  }
}
bool ensureSprite() {
  if (s_spr) return true;
  s_spr = new LGFX_Sprite(&canvas);
  s_spr->setColorDepth(16);
  s_spr->setPsram(true);
  if (!s_spr->createSprite(MW, MH)) { delete s_spr; s_spr = nullptr; return false; }
  return true;
}
// draw (or reuse) the map and copy it under the header
void drawMap() {
  if (!s_lutOk) makeLut();
  uint16_t* dst = (uint16_t*)canvas.getBuffer();
  if (!ensureSprite() || !dst) { canvas.fillRect(0, MY0, MW, MH, os::BG); return; }
  lastFast = use3d() && millis() - inputT < 300;    // turning the knob: quick frames, a sharp one after
  View v; memset(&v, 0, sizeof(v));                // padding bytes too: the key is compared with memcmp
  v.la = c.lat; v.lo = c.lon; v.z = z; v.pitch = mode == M_2D ? 0 : pitch; v.bearing = bearing;
  v.mode = mode; v.rel = rel; v.fast = lastFast; v.tiles = mapview::loadedCount();
  bool same = s_valid && !memcmp(&v, &s_last, sizeof(View));
  if (!same) {
    if (use3d()) { crumbUi(CR_MAP_3D); map3d::render(*s_spr, cam(), map3d::TEX, lastFast); rendered3d = true; }
    else         { crumbUi(CR_MAP_DRAW); mapview::draw(*s_spr, MW, MH, c, zInt()); }
    crumbUi(CR_MAP_DRAWN);
    tint((uint16_t*)s_spr->getBuffer(), MW * MH);
    s_last = v; s_valid = true;
  }
  memcpy(dst + MY0 * MW, s_spr->getBuffer(), MW * MH * 2);
  crumbUi(CR_MAP_SHOWN);
}
void invalidate() { s_valid = false; }

// ---------------------------------------------------------------- overlays
// text with a dark outline (readable on the map)
void olTxt(const char* t, int x, int y, uint16_t col, int align = -1) {
  for (int k = 0; k < 4; k++) os::txt(t, x + (k == 0) - (k == 1), y + (k == 2) - (k == 3), os::fS, os::BG, align);
  os::txt(t, x, y, os::fS, col, align);
}
// cut the segment to the map area (Liang-Barsky); false = it does not cross it
bool clipToMap(float& x0, float& y0, float& x1, float& y1) {
  float t0 = 0, t1 = 1, dx = x1 - x0, dy = y1 - y0;
  const float p[4] = {-dx, dx, -dy, dy}, q[4] = {x0 - 0, (float)MW - x0, y0 - MY0, (float)(MY0 + MH) - y0};
  for (int i = 0; i < 4; i++) {
    if (p[i] == 0) { if (q[i] < 0) return false; continue; }
    float r = q[i] / p[i];
    if (p[i] < 0) { if (r > t1) return false; if (r > t0) t0 = r; }
    else          { if (r < t0) return false; if (r < t1) t1 = r; }
  }
  float ax = x0 + t0 * dx, ay = y0 + t0 * dy, bx = x0 + t1 * dx, by = y0 + t1 * dy;
  x0 = ax; y0 = ay; x1 = bx; y1 = by;
  return true;
}
void dashed(float x0, float y0, float x1, float y1, uint16_t col) {
  if (!clipToMap(x0, y0, x1, y1)) return;      // a far POINT: only the visible part (never 100k dashes)
  float L = hypotf(x1 - x0, y1 - y0);
  if (L < 1) return;
  float ux = (x1 - x0) / L, uy = (y1 - y0) / L;
  for (float d = 0; d < L; d += 7) {
    float e = d + 4 > L ? L : d + 4;
    canvas.drawLine(x0 + ux * d, y0 + uy * d, x0 + ux * e, y0 + uy * e, col);
  }
}
bool onScreen(float x, float y, int m = 20) { return x > -m && x < MW + m && y > MY0 - m && y < MY0 + MH + m; }
// a marker standing on the ground in 3D: stick + square + label
void pin(float x, float y, int h, const char* label, uint16_t col, bool hollow = false) {
  canvas.drawLine(x, y, x, y - h, col); canvas.drawLine(x + 1, y, x + 1, y - h, col);
  int ty = (int)y - h;
  canvas.fillRect((int)x - 4, ty - 4, 8, 8, hollow ? os::PN : col);
  canvas.drawRect((int)x - 4, ty - 4, 8, 8, hollow ? os::FG : os::BG);
  if (label && *label) {                              // the label stays inside the map: flipped left near the right edge
    char l[28]; snprintf(l, sizeof(l), "%s", label); canvas.setFont(os::fS); os::fit(l, 96, os::fS);
    int w = os::strW(l), lx = (int)x + 8, ly = ty + 4;
    if (lx + w > MW - 2) lx = (int)x - 8 - w;
    if (ly < MY0 + 12) ly = MY0 + 12;
    if (ly > MY0 + MH - 4) ly = MY0 + MH - 4;
    olTxt(l, lx, ly, col);
  }
}
// heading of the device (compass), -1 = unknown (no compass or not calibrated)
float heading() {
  static float h = -1; static uint32_t t = 0;
  if (millis() - t > 100) { t = millis(); h = (compass::available() && compass::calibrated()) ? compass::heading() : -1; }
  return h;
}
// metres per screen pixel in the middle of the flat view
double mpp() { return 156543.03392 * cos(c.lat * M_PI / 180.0) / pow(2.0, z); }

void overlays() {
  const bool flat = mode == M_2D;
  canvas.setClipRect(0, MY0, MW, MH);
  double mla, mlo; bool hasMe = os::myPos(mla, mlo);
  mapview::LL me = {mla, mlo};
  float mx = 0, my = 0, px = 0, py = 0;
  bool vMe = hasMe && toScr(me, mx, my), vPt = havePt && toScr(pt, px, py);
  // our position -> POINT
  if (hasMe && havePt) {
    uint16_t lc = os::mix(os::BG, os::AC, 0.7f);
    if (!use3d()) dashed(mx, my, px, py, lc);
    else {
      const int N = 48; float ax = 0, ay = 0; bool av = false;
      for (int i = 0; i <= N; i++) {
        float t = (float)i / N;
        mapview::LL q = {me.lat + (pt.lat - me.lat) * t, me.lon + (pt.lon - me.lon) * t};
        float qx, qy; bool qv = toScr(q, qx, qy);
        if (av && qv && (i & 1)) { float a1 = ax, b1 = ay, a2 = qx, b2 = qy; if (clipToMap(a1, b1, a2, b2)) canvas.drawLine(a1, b1, a2, b2, lc); }
        ax = qx; ay = qy; av = qv;
      }
    }
  }
  // nodes that share their position
  s_hitN = 0;
  for (int i = 0; i < mesh::nodeAll(); i++) {
    mesh::NodeInfo n;
    if (!mesh::nodeGet(i, n) || !n.hasPos) continue;
    float x, y;
    if (!toScr({n.lat, n.lon}, x, y) || !onScreen(x, y)) continue;
    bool live = n.ageMs < 60000;
    char nm[26]; mesh::nodeName(n.id, nm, sizeof(nm));
    if (flat) {
      if (n.id == focusId) { canvas.drawCircle(x, y, 12, os::AC); canvas.drawCircle(x, y, 13, os::AC); }
      canvas.fillRect((int)x - 4, (int)y - 4, 8, 8, live ? os::AC : os::PN);
      canvas.drawRect((int)x - 4, (int)y - 4, 8, 8, live ? os::AC : os::FG);
      olTxt(nm, (int)x + 8, (int)y + 4, os::FG);
    } else {
      if (n.id == focusId) { canvas.drawCircle(x, y - 22, 12, os::AC); canvas.drawCircle(x, y - 22, 13, os::AC); }
      pin(x, y, 22, nm, live ? os::AC : os::FG, !live);
    }
    canvas.setFont(os::fS);
    if (s_hitN < 48) s_hit[s_hitN++] = {n.id, (int)x, flat ? (int)y : (int)y - 22, 16 + os::strW(nm)};
  }
  // the POINT
  if (vPt && onScreen(px, py)) {
    if (flat) {
      for (int t = 0; t < 2; t++) {
        canvas.drawCircle(px, py, 7 + t, os::AC);
        canvas.drawFastHLine(px - 14, py - t, 7, os::AC); canvas.drawFastHLine(px + 7, py - t, 7, os::AC);
        canvas.drawFastVLine(px - t, py - 14, 7, os::AC); canvas.drawFastVLine(px - t, py + 7, 7, os::AC);
      }
    } else pin(px, py, 30, os::L("\xE2\x97\x8E POINT", "\xE2\x97\x8E ТОЧКА"), os::AC);
  }
  // our position: pulse ring + heading arrow (a dot when the heading is unknown)
  meVisible = vMe && onScreen(mx, my);
  if (meVisible) {
    bool fix = gps::hasFix();
    uint16_t mc = fix ? os::AC : os::FG;
    if (flat) {
      float r = 6 + fmodf(millis() / 35.0f, 22);
      if (fix) canvas.drawCircle(mx, my, r, os::mix(os::BG, os::AC, 0.7f * (1 - (r - 6) / 22)));
      canvas.drawCircle(mx, my, 10, os::mix(os::BG, mc, 0.55f));
      float hd = heading();
      if (hd >= 0) {
        float a = (hd - bearing) * (float)M_PI / 180.0f, s = sinf(a), cs = cosf(a);
        auto P = [&](float x, float y, float& ox, float& oy) { ox = mx + x * cs - y * s; oy = my + x * s + y * cs; };
        float x1, y1, x2, y2, x3, y3, x4, y4;
        P(0, -10, x1, y1); P(6, 7, x2, y2); P(0, 3, x3, y3); P(-6, 7, x4, y4);
        canvas.fillTriangle(x1, y1, x2, y2, x3, y3, mc); canvas.fillTriangle(x1, y1, x3, y3, x4, y4, mc);
      } else { canvas.fillCircle(mx, my, 4, mc); }
    } else pin(mx, my, 40, os::L("YOU", "ВИ"), mc);
  }
  // north arrow (turns with the map)
  {
    const int X = 14, Y = MY0 + 18;
    float a = -bearing * (float)M_PI / 180.0f, s = sinf(a), cs = cosf(a);
    auto P = [&](float x, float y, float& ox, float& oy) { ox = X + x * cs - y * s; oy = Y + x * s + y * cs; };
    float x1, y1, x2, y2, x3, y3, x4, y4;
    P(0, -12, x1, y1); P(5, 2, x2, y2); P(0, -1, x3, y3); P(-5, 2, x4, y4);
    canvas.fillTriangle(x1, y1, x2, y2, x3, y3, os::AC); canvas.fillTriangle(x1, y1, x3, y3, x4, y4, os::AC);
    olTxt("N", X, Y + 20, os::AC, 0);
  }
  // scale bar (flat view only: in perspective the scale changes across the screen)
  if (flat && fabsf(bearing) < 0.01f) {
    static const int NICE[] = {10, 20, 50, 100, 200, 500, 1000, 2000, 5000, 10000, 20000, 50000, 100000};
    double m = mpp(); int best = NICE[0];
    for (int v : NICE) if (v / m <= 80) best = v;
    int w = (int)(best / m), y = havePt ? MY0 + MH - 32 : MY0 + MH - 8;
    canvas.fillRect(16, y - 1, w, 2, os::AC);
    canvas.fillRect(16, y - 4, 2, 8, os::AC); canvas.fillRect(15 + w, y - 4, 2, 8, os::AC);
    char t[16]; if (best >= 1000) snprintf(t, sizeof(t), "%d km", best / 1000); else snprintf(t, sizeof(t), "%d m", best);
    olTxt(t, 22 + w, y + 4, os::AC);
  }
  // the crosshair: where POINT HERE / NODE look
  {
    const int X = MW / 2, Y = MY0 + MH / 2; uint16_t k = menuOn ? os::AC : os::mix(os::BG, os::AC, 0.6f);
    canvas.drawFastHLine(X - 9, Y, 6, k); canvas.drawFastHLine(X + 4, Y, 6, k);
    canvas.drawFastVLine(X, Y - 9, 6, k); canvas.drawFastVLine(X, Y + 4, 6, k);
  }
  // mode + zoom, next to the north arrow
  { char t[24]; snprintf(t, sizeof(t), "%s \xC2\xB7 z%d", flat ? "2D" : "3D", zInt()); olTxt(t, 30, MY0 + 14, os::FG); }
  canvas.clearClipRect();
}

// ---------------------------------------------------------------- chrome
// the node nearest the crosshair (within 36 px), 0 = none
uint32_t nodeAtCentre() {
  int best = -1, bd = 36 * 36;
  for (int i = 0; i < s_hitN; i++) {
    int dx = s_hit[i].x - MW / 2, dy = s_hit[i].y - (MY0 + MH / 2), d = dx * dx + dy * dy;
    if (d < bd) { bd = d; best = i; }
  }
  return best >= 0 ? s_hit[best].id : 0;
}
// the action list (only what can be done now)
enum Act : uint8_t { A_ME, A_POINT, A_SEND, A_CLEAR, A_XY, A_MODE, A_KNOB, A_REL, A_NORTH, A_NODE, A_N };
int acts(uint8_t* o) {
  int n = 0;
  o[n++] = A_ME; o[n++] = A_POINT;
  if (havePt) { o[n++] = A_SEND; o[n++] = A_CLEAR; }
  o[n++] = A_XY; o[n++] = A_MODE;
  if (mode == M_3D) { o[n++] = A_KNOB; o[n++] = A_REL; }
  if (fabsf(bearing) > 0.01f) o[n++] = A_NORTH;
  if (nodeAtCentre()) o[n++] = A_NODE;
  return n;
}
const char* knobName() {
  if (mode != M_3D || knob == K_ZOOM) return os::L("ZOOM", "ЗУМ");
  return knob == K_TURN ? os::L("TURN", "ОБЕРТ") : os::L("TILT", "НАХИЛ");
}
void actLabel(uint8_t a, char* o, int n) {
  using os::L;
  switch (a) {
    case A_ME:    snprintf(o, n, "%s", L("TO ME", "ДО МЕНЕ")); break;
    case A_POINT: snprintf(o, n, "%s", L("POINT HERE", "ТОЧКА ТУТ")); break;
    case A_SEND:  snprintf(o, n, "%s", L("SEND POINT", "НАДІСЛАТИ")); break;
    case A_CLEAR: snprintf(o, n, "%s", L("CLEAR POINT", "ПРИБРАТИ")); break;
    case A_XY:    snprintf(o, n, "%s", L("GO TO XY", "ДО XY")); break;
    case A_MODE:  snprintf(o, n, "%s", mode == M_2D ? L("3D VIEW", "3D ВИГЛЯД") : L("2D VIEW", "2D ВИГЛЯД")); break;
    case A_KNOB:  snprintf(o, n, "%s: %s", L("KNOB", "РУЧКА"), knobName()); break;
    case A_REL:   snprintf(o, n, "%s %s", L("RELIEF", "РЕЛЬЄФ"), rel ? "\xE2\x9C\x93" : "\xE2\x9C\x95"); break;
    case A_NORTH: snprintf(o, n, "%s", L("NORTH UP", "ПІВНІЧ \xE2\x96\xB2")); break;
    default:      snprintf(o, n, "%s", L("NODE CARD", "КАРТКА ВУЗЛА")); break;
  }
}
void menu() {
  using namespace os;
  uint8_t a[A_N]; int n = acts(a);
  if (menuSel >= n) menuSel = n - 1;
  if (menuSel < 0) menuSel = 0;
  const int X = 228, RW = 88, RH = 18, Y = MY0 + 4, PH = n * RH + 6;
  cc(X, Y, RW, PH, 5, PN, AC, 1);
  for (int i = 0; i < n; i++) {
    int y = Y + 3 + i * RH; bool f = i == menuSel;
    if (f) cc(X + 2, y, RW - 4, RH - 1, 3, FG30, AC, 1);
    char l[32]; actLabel(a[i], l, sizeof(l)); fit(l, RW - 10, fS);
    txt(l, X + 6, y + 13, fS, f ? AC : FG);
  }
}
void pointPanel(bool hasMe, double mla, double mlo) {
  using namespace os;
  const int Y = MY0 + MH - 23;
  cc(4, Y, 312, 21, 5, PN, AC);
  char l[96];
  if (hasMe) {
    float km, deg; distBearing(mla, mlo, pt.lat, pt.lon, km, deg);
    char k[16]; kmText(km, k, sizeof(k));
    if (km * 1000 < 1.0f) snprintf(l, sizeof(l), "\xE2\x97\x8E %s \xC2\xB7 ", L("HERE", "ТУТ"));          // no direction to a point you stand on
    else snprintf(l, sizeof(l), "\xE2\x97\x8E %s %d\xC2\xB0 %s \xC2\xB7 ", k, (int)lroundf(deg), dirName(deg));
  } else snprintf(l, sizeof(l), "\xE2\x97\x8E ");
  size_t n = strlen(l); llText(pt.lat, pt.lon, l + n, sizeof(l) - n, 4);
  int e; if (mapview::elevation(pt, e)) { n = strlen(l); snprintf(l + n, sizeof(l) - n, " \xC2\xB7 %dm", e); }
  fit(l, 300, fS);
  txt(l, 10, Y + 15, fS, AC);
}
void footer(bool hasMe, double mla, double mlo) {
  using os::L;
  char l[64], r[48];
  if (menuOn) {
    os::foot(L("\xE2\x96\xB2\xE2\x96\xBC CHOOSE  \xE2\x8F\x8E OK", "\xE2\x96\xB2\xE2\x96\xBC ВИБІР  \xE2\x8F\x8E OK"), L("HOLD = CLOSE", "УТРИМ. = ЗАКРИТИ"), false);
    return;
  }
  snprintf(r, sizeof(r), "\xE2\x96\xB2\xE2\x96\xBC %s \xC2\xB7 \xE2\x8F\x8E %s", knobName(), L("MENU", "МЕНЮ"));
  if (mode == M_3D) snprintf(l, sizeof(l), "YAW %03d\xC2\xB0 TILT %d\xC2\xB0", (int)lroundf(bearing) % 360, (int)lroundf(pitch));
  else if (hasMe) {
    os::llText(mla, mlo, l, sizeof(l), 4);
    if (!gps::hasFix()) { size_t n = strlen(l); snprintf(l + n, sizeof(l) - n, " %s", L("LAST", "ОСТАН.")); }
  } else snprintf(l, sizeof(l), "%s", gps::isEnabled() ? L("NO GPS FIX", "НЕМАЄ GPS ФІКСУ") : "GPS OFF");
  canvas.setFont(os::fS);
  os::fit(l, 304 - os::strW(r), os::fS);
  os::foot(l, r, false);
}

void noMap() {
  using namespace os;
  canvas.fillScreen(BG);
  hdr();
  sub(L("MAP", "КАРТА"));
  txt(L("NO MAP ON THE SD CARD", "НА SD-КАРТІ НЕМАЄ КАРТИ"), 160, 96, fM, AC, 0);
  txt(L("make a .smap file with sich-map:", "згенеруйте файл .smap у sich-map:"), 160, 124, fS, DIM, 0);
  txt("node scripts/export-sichmap.mjs", 160, 142, fS, FG, 0);
  txt(L("and put it into /maps on the card", "і покладіть його в /maps на карті"), 160, 160, fS, DIM, 0);
  { char w[80]; snprintf(w, sizeof(w), "%s: %s \xC2\xB7 %s", L("now", "зараз"), sdcard::internal() ? L("no SD card (internal flash)", "немає SD-карти (внутрішня пам'ять)") : "SD", mapview::lastError());
    fit(w, 300, fS); txt(w, 160, 186, fS, AC, 0); }
  txt(L("a card put in is found by itself", "вставлену карту знайде сам"), 160, 202, fS, DIM, 0);
  foot("");
}

void gatePage() {
  using namespace os;
  canvas.fillScreen(BG);
  hdr();
  sub(L("MAP", "КАРТА"));
  cc(10, 52, 300, 128, 8, PN, AC, 2);
  txt(L("LAST TIME THE MAP RESTARTED", "МИНУЛОГО РАЗУ КАРТА"), 160, 76, fM, AC, 0);
  txt(L("THE DEVICE", "ПЕРЕЗАПУСТИЛА ПРИСТРІЙ"), 160, 92, fM, AC, 0);
  char w[96]; snprintf(w, sizeof(w), "%s", g_lastCrash); fit(w, 288, fS);
  txt(w, 160, 112, fS, FG, 0);
  if (g_dump1[0]) { txt(g_dump1, 160, 126, fS, AC, 0); txt(g_dump2, 160, 139, fS, AC, 0); }
  txt(L("send a photo of this screen to the developer", "надішліть фото цього екрана розробнику"), 160, 155, fS, DIM, 0);
  txt(L("\xE2\x8F\x8E open the map again   hold = back", "\xE2\x8F\x8E відкрити ще раз   утрим. = назад"), 160, 172, fS, FG, 0);
  foot(L("\xE2\x8F\x8E OPEN", "\xE2\x8F\x8E ВІДКРИТИ"));
}

void compose() {
  using namespace os;
  if (gate) { gatePage(); return; }
  if (!mapview::isOpen()) { noMap(); return; }
  canvas.fillRect(0, 0, W, MY0, BG);
  drawMap();
  overlays();
  double mla, mlo; bool hasMe = myPos(mla, mlo);
  hdr();
  if (havePt) pointPanel(hasMe, mla, mlo);
  if (menuOn) menu();
  footer(hasMe, mla, mlo);
  if (msg[0] && millis() - msgT < 1800) {
    char m[48]; snprintf(m, sizeof(m), "%s", msg); fit(m, 290, fM);
    canvas.setFont(fM); int w = strW(m) + 20;
    cc(160 - w / 2, MY0 + MH / 2 - 40, w, 26, 6, PN, AC);
    txt(m, 160, MY0 + MH / 2 - 22, fM, AC, 0);
  }
}

// ---------------------------------------------------------------- actions
void zoomBy(int d) { z = roundf(z) + d; clampZoom(); save(); }
void setMode(uint8_t m) {
  if (m == mode) return;
  if (mode == M_3D && pitch > 10) pitch3d = pitch;
  mode = m;
  pitch = (m == M_2D) ? 0 : pitch3d;
  if (m == M_2D) { bearing = 0; z = roundf(z); clampZoom(); knob = K_ZOOM; }   // the flat view is north-up, tiles 1:1
  save();
}
void northUp() { bearing = 0; save(); }
void toggleRel() { rel = !rel; save(); }
// centre on our GPS position; false = no position / outside the map
bool goMe() {
  double la, lo;
  if (!os::myPos(la, lo)) { toast(os::L("NO GPS FIX", "НЕМАЄ GPS ФІКСУ")); return false; }
  mapview::LL p = {la, lo};
  if (!inMap(p)) { toast(os::L("YOU ARE OUTSIDE THE MAP", "ВИ ПОЗА КАРТОЮ")); return false; }
  c = p; bearing = 0; focusId = 0; save();
  return true;
}
void setPoint(mapview::LL p) { pt = p; havePt = true; save(); }
void clearPoint() { havePt = false; save(); }
// centre on a place (a node / a received POINT); says so when it is not on this map
void centreOn(mapview::LL p) {
  if (!inMap(p)) toast(os::L("OUTSIDE THE MAP AREA", "ПОЗА МЕЖАМИ КАРТИ"));
  c = mapview::clampToMap(p);
}

}  // namespace mapui
