// ============================================================
//  map3d.cpp  -  see map3d.h
//
//  Coordinates:
//    world20      - Web Mercator pixels at zoom 20 (double, absolute)
//    X,Y          - offset from the view centre in screen pixels (north-up)
//    Xr,Yr        - the same rotated by the bearing (Yr < 0 = away from the viewer)
//    Z            - height above the centre's ground, screen pixels (relief × exag)
//  Projection (MapLibre-like, focal length D = (H/2)/tan(fov/2)):
//    depth = D - Yr·sin(p) - Z·cos(p)
//    sx = W/2 + Xr·D/depth,  sy = H/2 + (Yr·cos(p) - Z·sin(p))·D/depth
//
//  Frame = prepare (vertices + DEM, tile choice per cell, painter's order;
//  core 1) + raster (both cores: core 1 draws the top half of the screen,
//  a worker on core 0 the bottom half, from the same cell list).
// ============================================================
#include <Arduino.h>
#include <math.h>
#include <esp_heap_caps.h>
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include <freertos/idf_additions.h>
#include "map3d.h"
#include "px565.h"

namespace {

constexpr float FOV_TAN = 1.0f / 3.0f;     // tan(36.87°/2) - MapLibre's default vertical fov
constexpr float NEAR    = 24.0f;           // closer than this to the camera = not drawn
constexpr int   MAXN    = 110;             // max cells per side of the grid
constexpr uint16_t BG   = 0x0000;
constexpr uint16_t NODATA = 0x0841;        // outside the exported area

struct P {
  int    W, H;
  float  D, sp, cp, sb, cb;
  double cx20, cy20;    // centre, world px at z20
  double scale;         // screen px per z20 px = 2^(zoom-20)
  float  zk;            // screen px of height per metre = exag / (metres per px)
  float  hc;            // ground height at the centre, m
  bool   relief;        // false = flat (pitch ~0): skip the DEM
};
P    s_p;
bool s_have = false;

void setup(P& p, const map3d::Cam& c, int w, int h, bool needH) {
  p.W = w; p.H = h;
  p.D = (h * 0.5f) / FOV_TAN;
  float pr = fminf(fmaxf(c.pitch, 0.0f), map3d::MAX_PITCH) * (float)M_PI / 180.0f;
  float br = c.bearing * (float)M_PI / 180.0f;
  p.sp = sinf(pr); p.cp = cosf(pr); p.sb = sinf(br); p.cb = cosf(br);
  p.scale = pow(2.0, (double)c.zoom - 20.0);
  p.cx20  = mapview::worldX(c.c.lon, 20);
  p.cy20  = mapview::worldY(c.c.lat, 20);
  float mpp = 156543.03392f * cosf((float)(c.c.lat * M_PI / 180.0)) / powf(2.0f, c.zoom);
  p.zk     = c.exag / mpp;
  p.relief = c.pitch > 0.5f;
  p.hc     = (needH && p.relief) ? mapview::elevationW20(p.cx20, p.cy20, 0) : 0;
}

inline void rot(const P& p, double x20, double y20, float& Xr, float& Yr) {
  float X = (float)((x20 - p.cx20) * p.scale), Y = (float)((y20 - p.cy20) * p.scale);
  Xr = X * p.cb + Y * p.sb;
  Yr = -X * p.sb + Y * p.cb;
}
inline void toWorld(const P& p, float Xr, float Yr, double& x20, double& y20) {
  float X = Xr * p.cb - Yr * p.sb, Y = Xr * p.sb + Yr * p.cb;
  x20 = p.cx20 + X / p.scale;
  y20 = p.cy20 + Y / p.scale;
}
inline bool toScreen(const P& p, float Xr, float Yr, float Z, float& sx, float& sy, float& depth) {
  depth = p.D - Yr * p.sp - Z * p.cp;
  if (depth < NEAR) return false;
  float k = p.D / depth;
  sx = p.W * 0.5f + Xr * k;
  sy = p.H * 0.5f + (Yr * p.cp - Z * p.sp) * k;
  return true;
}
// screen point -> rotated ground coordinates at height Z
inline void unrot(const P& p, float sx, float sy, float Z, float& Xr, float& Yr) {
  float x = sx - p.W * 0.5f, y = sy - p.H * 0.5f;
  float den = p.D * p.cp + y * p.sp;
  if (den < 0.12f * p.D) den = 0.12f * p.D;       // at / above the horizon: clamp far away
  Yr = (y * (p.D - Z * p.cp) + p.D * Z * p.sp) / den;
  float depth = p.D - Yr * p.sp - Z * p.cp;
  Xr = x * depth / p.D;
}
inline float zOf(const P& p, float hMetres) { return (hMetres - p.hc) * p.zk; }
inline uint16_t raw565(uint16_t c) { return (uint16_t)((c >> 8) | (c << 8)); }   // LGFX sprite byte order

// ---------------------------------------------------------------- raster
struct TV { float x, y, u, v; };

// Affine-textured (tex 256x256) or solid (tex == nullptr) triangle, only rows [yb0, yb1).
// Pixel centres at +0.5, top-left rule -> neighbouring triangles neither overlap nor leave gaps.
void tri(uint16_t* fb, int W, int yb0, int yb1, TV a, TV b, TV c, const uint16_t* tex, uint16_t solidRaw, bool bilinear) {
  if (b.y < a.y) { TV t = a; a = b; b = t; }
  if (c.y < a.y) { TV t = a; a = c; c = t; }
  if (c.y < b.y) { TV t = b; b = c; c = t; }
  int y0 = (int)ceilf(a.y - 0.5f), y2 = (int)ceilf(c.y - 0.5f);
  if (y0 < yb0) y0 = yb0;
  if (y2 > yb1) y2 = yb1;
  if (y0 >= y2) return;
  float area = (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
  if (fabsf(area) < 1e-4f) return;
  float dudx = 0, dvdx = 0, dudy = 0, dvdy = 0;
  if (tex) {
    float inv = 1.0f / area;
    dudx = ((b.u - a.u) * (c.y - a.y) - (c.u - a.u) * (b.y - a.y)) * inv;
    dvdx = ((b.v - a.v) * (c.y - a.y) - (c.v - a.v) * (b.y - a.y)) * inv;
    dudy = ((c.u - a.u) * (b.x - a.x) - (b.u - a.u) * (c.x - a.x)) * inv;
    dvdy = ((c.v - a.v) * (b.x - a.x) - (b.v - a.v) * (c.x - a.x)) * inv;
  }
  const float kac = (c.x - a.x) / (c.y - a.y);
  const float kab = (b.y > a.y) ? (b.x - a.x) / (b.y - a.y) : 0;
  const float kbc = (c.y > b.y) ? (c.x - b.x) / (c.y - b.y) : 0;
  const int32_t dU = (int32_t)(dudx * 65536.0f), dV = (int32_t)(dvdx * 65536.0f);
  const float off = bilinear ? 0.5f : 0.0f;          // bilinear: texel centres
  for (int y = y0; y < y2; y++) {
    float yc = y + 0.5f;
    float xl = a.x + (yc - a.y) * kac;
    float xs = (yc < b.y) ? a.x + (yc - a.y) * kab : b.x + (yc - b.y) * kbc;
    float x0 = xl < xs ? xl : xs, x1 = xl < xs ? xs : xl;
    int ix0 = (int)ceilf(x0 - 0.5f), ix1 = (int)ceilf(x1 - 0.5f);
    if (ix0 < 0) ix0 = 0;
    if (ix1 > W) ix1 = W;
    int n = ix1 - ix0;
    if (n <= 0) continue;
    uint16_t* d = fb + y * W + ix0;
    if (!tex) { while (n--) *d++ = solidRaw; continue; }
    float px = ix0 + 0.5f;
    int32_t U = (int32_t)((a.u + (px - a.x) * dudx + (yc - a.y) * dudy - off) * 65536.0f);
    int32_t V = (int32_t)((a.v + (px - a.x) * dvdx + (yc - a.y) * dvdy - off) * 65536.0f);
    if (bilinear) while (n--) { *d++ = px_bilinear(tex, U, V); U += dU; V += dV; }
    else          while (n--) { *d++ = px_nearest(tex, U, V);  U += dU; V += dV; }
  }
}

// 1-px line, only rows [yb0, yb1)
void line(uint16_t* fb, int W, int H, int yb0, int yb1, float x0, float y0, float x1, float y1, uint16_t raw) {
  float dx = x1 - x0, dy = y1 - y0;
  float n = fmaxf(fabsf(dx), fabsf(dy));
  if (n > 2000) return;                               // degenerate (vertex at the near plane)
  int steps = (int)n + 1;
  float sx = dx / steps, sy = dy / steps, x = x0, y = y0;
  for (int i = 0; i <= steps; i++, x += sx, y += sy) {
    int ix = (int)x, iy = (int)y;
    if (ix >= 0 && ix < W && iy >= yb0 && iy < yb1 && iy < H) fb[iy * W + ix] = raw;
  }
}

// ---------------------------------------------------------------- grid + cells
struct Vx { float x, y, h, depth; uint16_t colRaw; uint8_t ok, oc; };
struct Cell { const uint16_t* tex; float u0, v0, cs; int16_t i, j; };
Vx*   s_v = nullptr;
Cell* s_cell = nullptr;
int   s_ncell = 0, s_NV = 0;

inline uint8_t outcode(float x, float y, int W, int H) {
  return (x < 0 ? 1 : 0) | (x >= W ? 2 : 0) | (y < 0 ? 4 : 0) | (y >= H ? 8 : 0);
}

void order(int n, double camPos, int16_t* out) {
  int split = (int)floor(camPos);
  if (split < 0) split = 0;
  if (split > n) split = n;
  int k = 0;
  for (int i = 0; i < split; i++) out[k++] = i;          // before the camera: towards it
  for (int i = n - 1; i >= split; i--) out[k++] = i;     // after the camera: towards it
}

uint16_t wireColor(float t, float fade) {
  if (t < 0) t = 0; if (t > 1) t = 1;
  // dark amber -> #ffc27a (the TAC "hot" colour), dimmer with distance
  float r = (70 + 185 * t) * fade, g = (28 + 166 * t) * fade, b = (4 + 118 * t) * fade;
  return lgfx::color565((uint8_t)r, (uint8_t)g, (uint8_t)b);
}

// ---------------------------------------------------------------- 2-core raster
struct Job { uint16_t* fb; int W, H, y0, y1; bool wire, bilinear; };
Job               s_job;
SemaphoreHandle_t s_go = nullptr, s_done = nullptr;
bool s_noWorker = false;            // the helper task could not be created (no memory): draw on one core

void rasterBand(const Job& j) {
  const int NV = s_NV;
  for (int k = 0; k < s_ncell; k++) {
    const Cell& c = s_cell[k];
    const Vx &a = s_v[c.j * NV + c.i], &b = s_v[c.j * NV + c.i + 1];
    const Vx &cc = s_v[(c.j + 1) * NV + c.i], &d = s_v[(c.j + 1) * NV + c.i + 1];
    // cell entirely above / below this band?
    float ymin = fminf(fminf(a.y, b.y), fminf(cc.y, d.y)), ymax = fmaxf(fmaxf(a.y, b.y), fmaxf(cc.y, d.y));
    if (ymax < j.y0 - 1 || ymin > j.y1 + 1) continue;
    if (j.wire) {
      TV A{a.x, a.y, 0, 0}, B{b.x, b.y, 0, 0}, C{cc.x, cc.y, 0, 0}, Dd{d.x, d.y, 0, 0};
      tri(j.fb, j.W, j.y0, j.y1, A, B, Dd, nullptr, raw565(BG), false);
      tri(j.fb, j.W, j.y0, j.y1, A, Dd, C, nullptr, raw565(BG), false);
      line(j.fb, j.W, j.H, j.y0, j.y1, a.x, a.y, b.x, b.y, a.colRaw);
      line(j.fb, j.W, j.H, j.y0, j.y1, a.x, a.y, cc.x, cc.y, a.colRaw);
      line(j.fb, j.W, j.H, j.y0, j.y1, b.x, b.y, d.x, d.y, b.colRaw);
      line(j.fb, j.W, j.H, j.y0, j.y1, cc.x, cc.y, d.x, d.y, cc.colRaw);
      continue;
    }
    TV A{a.x, a.y, c.u0, c.v0}, B{b.x, b.y, c.u0 + c.cs, c.v0};
    TV C{cc.x, cc.y, c.u0, c.v0 + c.cs}, Dd{d.x, d.y, c.u0 + c.cs, c.v0 + c.cs};
    tri(j.fb, j.W, j.y0, j.y1, A, B, Dd, c.tex, raw565(NODATA), j.bilinear);
    tri(j.fb, j.W, j.y0, j.y1, A, Dd, C, c.tex, raw565(NODATA), j.bilinear);
  }
}

void workerTask(void*) {
  for (;;) {
    xSemaphoreTake(s_go, portMAX_DELAY);
    rasterBand(s_job);
    xSemaphoreGive(s_done);
  }
}

void rasterAll(uint16_t* fb, int W, int H, bool wire, bool bilinear) {
  if (!s_go && !s_noWorker) {
    s_go = xSemaphoreCreateBinary();
    s_done = xSemaphoreCreateBinary();
    bool ok = s_go && s_done &&
              (xTaskCreatePinnedToCore(workerTask, "map3d", 4096, nullptr, 2, nullptr, 0) == pdPASS ||
               xTaskCreatePinnedToCoreWithCaps(workerTask, "map3d", 4096, nullptr, 2, nullptr, 0,
                                               MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) == pdPASS);
    if (!ok) {                   // no helper on core 0: this core draws the whole frame (never wait for a task that is not there)
      if (s_go) vSemaphoreDelete(s_go);
      if (s_done) vSemaphoreDelete(s_done);
      s_go = s_done = nullptr; s_noWorker = true;
    }
  }
  if (s_noWorker) { Job all{fb, W, H, 0, H, wire, bilinear}; rasterBand(all); return; }
  const int split = H / 2;
  Job top{fb, W, H, 0, split, wire, bilinear};
  if (!s_go || !s_done) { top.y1 = H; rasterBand(top); return; }
  s_job = {fb, W, H, split, H, wire, bilinear};
  xSemaphoreGive(s_go);          // core 0: bottom half
  rasterBand(top);               // this core: top half
  xSemaphoreTake(s_done, portMAX_DELAY);
}

}  // namespace

namespace map3d {

bool render(LGFX_Sprite& dst, const Cam& cam, Mode m, bool fast) {
  P& p = s_p;
  const int W = dst.width(), H = dst.height();
  const uint32_t t0 = micros();
  setup(p, cam, W, H, true);
  s_have = true;
  uint16_t* fb = (uint16_t*)dst.getBuffer();
  dst.fillScreen(BG);
  if (!mapview::isOpen() || !fb) return true;
  if (!s_v)    s_v    = (Vx*)heap_caps_malloc(sizeof(Vx) * (MAXN + 1) * (MAXN + 1), MALLOC_CAP_SPIRAM);
  if (!s_cell) s_cell = (Cell*)heap_caps_malloc(sizeof(Cell) * MAXN * MAXN, MALLOC_CAP_SPIRAM);
  if (!s_v || !s_cell) return true;
  mapview::beginFrame();

  // faint haze where the ground ends (only visible at high pitch over low ground)
  if (p.relief && cam.pitch > 25)
    for (int y = 0; y < H / 3; y++) {
      float t = 1.0f - (float)y / (H / 3);
      dst.drawFastHLine(0, y, W, lgfx::color565((uint8_t)(22 * t), (uint8_t)(10 * t), (uint8_t)(3 * t)));
    }

  // ---- visible ground -> world bbox
  double minx = 1e300, maxx = -1e300, miny = 1e300, maxy = -1e300;
  const float xs[] = {-60.0f, 0, W * 0.25f, W * 0.5f, W * 0.75f, (float)W, W + 60.0f};
  const float ys[] = {-30.0f, 0, H * 0.25f, H * 0.5f, H * 0.75f, (float)H, H + 60.0f, H + 130.0f};
  for (float sy : ys) for (float sx : xs) {
    float Xr, Yr; unrot(p, sx, sy, 0, Xr, Yr);
    if (Yr < -4.0f * p.D) Yr = -4.0f * p.D;
    double wx, wy; toWorld(p, Xr, Yr, wx, wy);
    minx = fmin(minx, wx); maxx = fmax(maxx, wx); miny = fmin(miny, wy); maxy = fmax(maxy, wy);
  }
  // nothing exists outside the exported area: keep the grid inside it (a zoomed-out
  // or tilted view otherwise spends most of its time on empty ground)
  {
    double bx0, by0, bx1, by1;
    mapview::boundsW20(bx0, by0, bx1, by1);
    double m = 32.0 / p.scale;                                   // small margin, 32 screen px
    minx = fmax(minx, bx0 - m); maxx = fmin(maxx, bx1 + m);
    miny = fmax(miny, by0 - m); maxy = fmin(maxy, by1 + m);
    if (minx >= maxx || miny >= maxy) return true;               // looking past the map
  }
  // cells: CELL screen px at the centre, aligned to a power-of-two world grid
  const int CELL = (m == WIRE) ? 24 : 16;
  const int zi = (int)lroundf(cam.zoom);
  double S20 = CELL * ldexp(1.0, 20 - zi);
  int cap = 1;
  int64_t i0, i1, j0, j1;
  for (;;) {
    i0 = (int64_t)floor(minx / S20) - 1; i1 = (int64_t)ceil(maxx / S20) + 1;
    j0 = (int64_t)floor(miny / S20) - 1; j1 = (int64_t)ceil(maxy / S20) + 1;
    if (i1 - i0 <= MAXN && j1 - j0 <= MAXN) break;
    S20 *= 2; cap *= 2;
  }
  const int NI = (int)(i1 - i0), NJ = (int)(j1 - j0), NV = NI + 1;
  s_NV = NV;

  // ---- vertices (relief only where it can matter: hills rise into view from below)
  const float stepS = (float)(S20 * p.scale);
  const float bx = (float)(((double)i0 * S20 - p.cx20) * p.scale), by = (float)(((double)j0 * S20 - p.cy20) * p.scale);
  float hmin = 1e9f, hmax = -1e9f;
  for (int j = 0; j <= NJ; j++) for (int i = 0; i <= NI; i++) {
    Vx& v = s_v[j * NV + i];
    float X = bx + i * stepS, Y = by + j * stepS;
    float Xr = X * p.cb + Y * p.sb, Yr = -X * p.sb + Y * p.cb;
    float sx, sy, dp;
    v.ok = toScreen(p, Xr, Yr, 0, sx, sy, dp);
    float h = p.hc;
    if (p.relief && v.ok && sx > -200 && sx < W + 200 && sy > -250 && sy < H + 400) {
      h = mapview::elevationW20((double)(i0 + i) * S20, (double)(j0 + j) * S20, p.hc);
      v.ok = toScreen(p, Xr, Yr, zOf(p, h), sx, sy, dp);
      if (v.ok && sx > -40 && sx < W + 40 && sy > -40 && sy < H + 40) { hmin = fminf(hmin, h); hmax = fmaxf(hmax, h); }
    }
    v.x = sx; v.y = sy; v.h = h; v.depth = dp;
    v.oc = outcode(sx, sy, W, H);
  }
  if (m == WIRE) {
    float range = hmax - hmin;
    if (!(range > 15)) { hmin = (hmin < 1e8f ? hmin : p.hc) - 7.5f; range = 15; }
    for (int k = 0; k < NV * (NJ + 1); k++) {
      Vx& v = s_v[k];
      float fade = 1.55f - 0.55f * v.depth / p.D;
      if (fade < 0.28f) fade = 0.28f; if (fade > 1) fade = 1;
      v.colRaw = raw565(wireColor((v.h - hmin) / range, fade));
    }
  }

  // ---- painter's order: from the far ends of the grid towards the camera
  double cwx, cwy; toWorld(p, 0, p.D * p.sp, cwx, cwy);          // camera over the ground
  static int16_t oi[MAXN + 1], oj[MAXN + 1];
  order(NI, cwx / S20 - (double)i0, oi);
  order(NJ, cwy / S20 - (double)j0, oj);

  // ---- visible cells in that order, each with its texture (level of detail per cell)
  const int zmin = mapview::minZoom(), zmax = mapview::maxZoom();
  int ncell = 0, nSharp = 0, nCoarse = 0;
  struct Memo { int z; int32_t x, y; const uint16_t* p; mapview::TileState st; } memo[4];
  for (auto& q : memo) q = {-99, 0, 0, nullptr, mapview::T_MISSING};
  int memoNext = 0;
  auto get = [&](int z, int32_t x, int32_t y, bool req, mapview::TileState& st) -> const uint16_t* {
    for (auto& q : memo) if (q.z == z && q.x == x && q.y == y) { st = q.st; return q.p; }
    const uint16_t* t = mapview::tileGet(z, x, y, &st, req);
    if (req) { memo[memoNext] = {z, x, y, t, st}; memoNext = (memoNext + 1) & 3; }
    return t;
  };
  for (int jj = 0; jj < NJ; jj++) {
    const int j = oj[jj];
    for (int ii = 0; ii < NI; ii++) {
      const int i = oi[ii];
      const Vx &a = s_v[j * NV + i], &b = s_v[j * NV + i + 1], &c = s_v[(j + 1) * NV + i], &d = s_v[(j + 1) * NV + i + 1];
      if (!(a.ok && b.ok && c.ok && d.ok)) continue;
      if (a.oc & b.oc & c.oc & d.oc) continue;            // completely off-screen
      Cell& cl = s_cell[ncell++];
      cl.i = i; cl.j = j; cl.tex = nullptr; cl.u0 = cl.v0 = 0; cl.cs = 1;
      if (m == WIRE) continue;

      // level of detail: the zoom whose texels are ~1 per screen pixel (0.7..1.4)
      float L = fmaxf(fmaxf(hypotf(b.x - a.x, b.y - a.y), hypotf(c.x - a.x, c.y - a.y)),
                      fmaxf(hypotf(d.x - b.x, d.y - b.y), hypotf(d.x - c.x, d.y - c.y)));
      float ideal = zi + log2f(fmaxf(L, 0.5f) / (float)(CELL * cap));
      int dz = (int)ceilf(ideal - 0.5f);
      if (dz > zi + 4) dz = zi + 4;
      if (dz > zmax) dz = zmax;
      if (dz < zmin) dz = zmin;
      double f  = ldexp(1.0, dz - 20);
      double ux = (double)(i0 + i) * S20 * f, uy = (double)(j0 + j) * S20 * f;
      float  cs = (float)(S20 * f);
      if (cs > 256.0f) continue;
      int32_t tx = (int32_t)floor(ux / 256.0), ty = (int32_t)floor(uy / 256.0);
      mapview::TileState st;
      const uint16_t* t = get(dz, tx, ty, true, st);
      if (t) { cl.tex = t; cl.u0 = (float)(ux - tx * 256.0); cl.v0 = (float)(uy - ty * 256.0); cl.cs = cs; nSharp++; continue; }
      if (st == mapview::T_MISSING) continue;
      // still loading: a coarser tile already in memory (MapLibre does the same)
      for (int k = 1; k <= 5 && dz - k >= zmin; k++) {
        double fk = ldexp(1.0, dz - k - 20);
        double uk = (double)(i0 + i) * S20 * fk, vk = (double)(j0 + j) * S20 * fk;
        int32_t px = (int32_t)floor(uk / 256.0), py = (int32_t)floor(vk / 256.0);
        mapview::TileState s2;
        const uint16_t* q = get(dz - k, px, py, false, s2);
        if (!q) continue;
        cl.tex = q; cl.u0 = (float)(uk - px * 256.0); cl.v0 = (float)(vk - py * 256.0); cl.cs = (float)(S20 * fk);
        nCoarse++;
        break;
      }
    }
  }
  s_ncell = ncell;
  const uint32_t t1 = micros();

  rasterAll(fb, W, H, m == WIRE, !fast);

  static uint32_t lastLog = 0;
  if (millis() - lastLog > 3000) {
    lastLog = millis();
    Serial.printf("Map3D: %s%s z%.2f pitch %.0f brg %.0f, grid %dx%d (x%d), cells %d (sharp %d, coarse %d), prep %lu ms, raster %lu ms\n",
                  m == WIRE ? "wire" : "tex", fast ? " fast" : "", cam.zoom, cam.pitch, cam.bearing, NI, NJ, cap, ncell,
                  nSharp, nCoarse, (unsigned long)((t1 - t0) / 1000), (unsigned long)((micros() - t1) / 1000));
  }
  return m == WIRE || nCoarse == 0;
}

bool project(mapview::LL ll, float& sx, float& sy) {
  if (!s_have) return false;
  const P& p = s_p;
  double x20 = mapview::worldX(ll.lon, 20), y20 = mapview::worldY(ll.lat, 20);
  float Xr, Yr, dp;
  rot(p, x20, y20, Xr, Yr);
  float Z = p.relief ? zOf(p, mapview::elevationW20(x20, y20, p.hc)) : 0;
  return toScreen(p, Xr, Yr, Z, sx, sy, dp);
}

mapview::LL unproject(float sx, float sy) {
  if (!s_have) return mapview::center();             // no frame drawn yet: no camera to invert
  const P& p = s_p;
  float Xr, Yr, Z = 0;
  double x20, y20;
  for (int it = 0; it < (p.relief ? 4 : 1); it++) {   // ray vs terrain: a few fixed-point steps
    unrot(p, sx, sy, Z, Xr, Yr);
    toWorld(p, Xr, Yr, x20, y20);
    Z = zOf(p, mapview::elevationW20(x20, y20, p.hc));
  }
  unrot(p, sx, sy, p.relief ? Z : 0, Xr, Yr);
  toWorld(p, Xr, Yr, x20, y20);
  return mapview::fromWorld(x20, y20, 20);
}

mapview::LL drag(const Cam& cam, float x0, float y0, float x1, float y1) {
  P p;
  setup(p, cam, s_have ? s_p.W : 480, s_have ? s_p.H : 320, false);
  float ax, ay, bx, by;
  unrot(p, x0, y0, 0, ax, ay);
  unrot(p, x1, y1, 0, bx, by);
  float dx = ax - bx, dy = ay - by;                    // the ground under the finger stays under it
  float L = hypotf(dx, dy), lim = 3.0f * p.W;         // near the horizon a pixel is a long way
  if (L > lim) { dx *= lim / L; dy *= lim / L; }
  double wx, wy;
  toWorld(p, dx, dy, wx, wy);
  return mapview::fromWorld(wx, wy, 20);
}

}  // namespace map3d
