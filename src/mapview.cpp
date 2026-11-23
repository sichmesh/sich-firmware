// ============================================================
//  mapview.cpp  -  see mapview.h
// ============================================================
#include <Arduino.h>
#include "psstack.h"
#include <dirent.h>
#include <errno.h>
#include <sys/stat.h>
#include <Preferences.h>
#include <math.h>
#include <esp_heap_caps.h>
#include "config.h"
#include "mapview.h"
#include <esp_rom_crc.h>
#include <miniz.h>                 // tinfl in the chip ROM (zlib inflate)
#include <freertos/FreeRTOS.h>
#include <freertos/semphr.h>
#include "px565.h"
#include "crumb.h"
#include <freertos/idf_additions.h>

namespace {

struct Entry { uint8_t kind, z; uint16_t pad; uint32_t x, y, len; uint64_t off; } __attribute__((packed));
static_assert(sizeof(Entry) == 24, "index entry must be 24 bytes");

FILE*    s_f = nullptr;
Entry*   s_idx = nullptr;
uint32_t s_n = 0;
int      s_zmin = 0, s_zmax = 0, s_zdem = 12;
double   s_bbox[4] = {0, 0, 0, 0};
char     s_name[48] = "";
char     s_built[33] = "";

constexpr int TS = 256;
constexpr uint16_t BG = 0x0000;    // TAC background (#060302 is black in RGB565)

// ---- decoded tile cache (PSRAM), filled by a loader task on core 0 ----
// The UI never waits for the SD card: a tile that is not decoded yet is
// requested and a coarser cached tile is drawn in its place meanwhile.
enum : uint8_t { S_EMPTY, S_LOADING, S_READY };
struct Slot { int8_t z; int32_t x, y; uint8_t st; uint32_t used; uint16_t* px; };
constexpr int NSLOT = 128;         // 128 × 128 KB = 16 MB of the 32 MB PSRAM (P4)
#if defined(SICH_S3)
// SICH-S3 has 8 MB of PSRAM for everything (screen, web panel, Wi-Fi, chat): the map keeps at most
// 16 decoded tiles (2 MB) and the oldest one is reused; a screen needs 6, the 3D view a few more.
constexpr int NPX = 16;
constexpr size_t PS_RESERVE = 1536u * 1024;   // never take the last 1.5 MB of PSRAM
#else
constexpr int NPX = NSLOT;
constexpr size_t PS_RESERVE = 2u << 20;
#endif
int s_npx = 0;                     // slots that hold a pixel buffer
Slot (&s_slot)[NSLOT] = psArray<Slot, NSLOT>();
struct Key { int8_t z; int32_t x, y; uint32_t frame; };
constexpr int NREQ = 64;
Key      s_req[NREQ];              // requests, newest on top (the nearest tiles are asked last)
int      s_nreq = 0;
uint32_t s_frame  = 4;          // (changed under s_mx)    // tiles used in this or the previous frame are never evicted
volatile uint32_t s_loaded = 0;
volatile bool     s_busy   = false;
volatile uint32_t s_gen    = 0;    // grows when the file is closed: the loader drops work of the old file
SemaphoreHandle_t s_mx  = nullptr; // cache + request list
SemaphoreHandle_t s_fmx = nullptr; // the FILE* (loader and DEM reads share it)
TaskHandle_t      s_loader = nullptr;
uint32_t          s_tick = 0;      // DEM LRU

// ---- DEM cache ----
struct Dem { int16_t z; int32_t x, y; bool missing; uint32_t used; int16_t* d; };
#if defined(SICH_S3)
constexpr int NDEM = 6;            // 6 × 128 KB of elevation (S3: 8 MB PSRAM in all)
#else
constexpr int NDEM = 16;           // 3D view needs the DEM around the whole visible area
#endif
Dem      s_dem[NDEM];
int32_t s_demX0 = 1, s_demX1 = 0, s_demY0 = 1, s_demY1 = 0;   // DEM tiles present in the file
bool    s_demAll = false;          // the whole DEM fits in memory (city maps): loaded once, never evicted
volatile bool s_demReady = false;  // ...and the loader task has finished reading it

// ---------------------------------------------------------------- math
inline double lon2x(double lon, int z) { return (lon + 180.0) / 360.0 * TS * (double)(1u << z); }
inline double lat2y(double lat, int z) {
  double r = lat * M_PI / 180.0;
  return (1.0 - log(tan(r) + 1.0 / cos(r)) / M_PI) / 2.0 * TS * (double)(1u << z);
}
inline double x2lon(double x, int z) { return x / (TS * (double)(1u << z)) * 360.0 - 180.0; }
inline double y2lat(double y, int z) {
  double n = M_PI - 2.0 * M_PI * y / (TS * (double)(1u << z));
  return 180.0 / M_PI * atan(0.5 * (exp(n) - exp(-n)));
}

// ---------------------------------------------------------------- index
const Entry* find(uint8_t kind, int z, uint32_t x, uint32_t y) {
  int lo = 0, hi = (int)s_n - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2;
    const Entry& e = s_idx[mid];
    int c = (e.kind != kind) ? (e.kind < kind ? -1 : 1)
          : (e.z != z)       ? (e.z < z ? -1 : 1)
          : (e.x != x)       ? (e.x < x ? -1 : 1)
          : (e.y != y)       ? (e.y < y ? -1 : 1) : 0;
    if (c == 0) return &e;
    if (c < 0) lo = mid + 1; else hi = mid - 1;
  }
  return nullptr;
}

// All SD reads go through a small buffer in internal DMA-capable RAM.
// Reading straight into PSRAM is not safe here: the SDMMC driver DMAs whole
// sectors into the destination, and PSRAM buffers at arbitrary offsets are
// not cache-line aligned -> silently corrupted data (garbled, green JPEGs).
constexpr size_t BOUNCE = 65536;  // a whole compressed tile in one read
uint8_t* s_bounce = nullptr;
size_t   s_bounceN = 0;           // its real size: S3 with Wi-Fi up may not have 64 KB of internal RAM in one piece
const char* s_err = "";           // why the last open failed (shown on the map page)
// the read buffer: internal DMA RAM if there is a piece big enough, else smaller, else PSRAM (the SD driver copies)
bool bounceAlloc() {
  if (s_bounce) return true;
#if defined(SICH_S3)
  // S3: the internal RAM is what Wi-Fi, the radio and the tasks live on - take a small piece only while
  // plenty stays free (the SPI SD driver copies from PSRAM by itself)
  const size_t SZ[2] = {16384, 4096};
  for (size_t z : SZ)
    if (heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA) >= z + 32768) {
      s_bounce = (uint8_t*)heap_caps_malloc(z, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
      if (s_bounce) { s_bounceN = z; break; }
    }
#else
  const size_t SZ[3] = {BOUNCE, 16384, 4096};
  for (size_t z : SZ) { s_bounce = (uint8_t*)heap_caps_malloc(z, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT); if (s_bounce) { s_bounceN = z; break; } }
#endif
  if (!s_bounce) { s_bounce = (uint8_t*)heap_caps_malloc(BOUNCE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); if (s_bounce) s_bounceN = BOUNCE; }
  if (s_bounce) Serial.printf("Map: read buffer %u bytes\n", (unsigned)s_bounceN);
  return s_bounce != nullptr;
}

bool readAtLocked(uint64_t off, uint8_t* dst, size_t len) {
  if (!bounceAlloc()) return false;
  if (!s_f || fseek(s_f, (long)off, SEEK_SET) != 0) return false;
  while (len) {
    size_t n = len < s_bounceN ? len : s_bounceN;
    if (fread(s_bounce, 1, n, s_f) != n) return false;
    memcpy(dst, s_bounce, n);
    dst += n; len -= n;
  }
  return true;
}
bool readAt(uint64_t off, uint8_t* dst, size_t len) {
  if (!s_fmx) s_fmx = xSemaphoreCreateMutex();
  xSemaphoreTake(s_fmx, portMAX_DELAY);
  bool ok = readAtLocked(off, dst, len);
  xSemaphoreGive(s_fmx);
  return ok;
}

bool readBlob(const Entry* e, uint8_t* buf) { return readAt(e->off, buf, e->len); }

// zlib inflate with the ROM tinfl. tinfl_decompress_mem_to_mem() would put its
// ~11 KB state on the stack (the Arduino loop task has 8 KB), so keep it on the heap.
// The state is made once and kept (loader task only): no 11 KB malloc / free of internal RAM per tile.
tinfl_decompressor* s_inf = nullptr;
bool inflateTo(uint8_t* dst, size_t dstLen, const uint8_t* src, size_t srcLen) {
  if (!s_inf) {
    if (heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) >= sizeof(tinfl_decompressor) + 32768)
      s_inf = (tinfl_decompressor*)heap_caps_malloc(sizeof(tinfl_decompressor), MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!s_inf) s_inf = (tinfl_decompressor*)heap_caps_malloc(sizeof(tinfl_decompressor), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (!s_inf) return false;
  }
  tinfl_decompressor* inf = s_inf;
  tinfl_init(inf);
  size_t inLen = srcLen, outLen = dstLen;
  tinfl_status st = tinfl_decompress(inf, src, &inLen, dst, dst, &outLen,
                                     TINFL_FLAG_PARSE_ZLIB_HEADER | TINFL_FLAG_USING_NON_WRAPPING_OUTPUT_BUF);
  return st == TINFL_STATUS_DONE && outLen == dstLen;
}

inline void lock()   { xSemaphoreTake(s_mx, portMAX_DELAY); }
inline void unlock() { xSemaphoreGive(s_mx); }

const Entry* findTile(int z, int32_t x, int32_t y) {
  if (x < 0 || y < 0 || z < s_zmin || z > s_zmax) return nullptr;
  const Entry* e = find(2, z, (uint32_t)x, (uint32_t)y);        // lossless RGB565 first
  return e ? e : find(0, z, (uint32_t)x, (uint32_t)y);          // JPEG
}

// decode one blob into a 256x256 swapped-RGB565 buffer (loader task only)
uint32_t    s_usRead = 0, s_usInfl = 0;   // loader timing (log)
uint8_t*    s_blob = nullptr;
uint32_t    s_blobCap = 0;
LGFX_Sprite s_jpgSpr;
bool decode(const Entry* e, uint16_t* px) {
  if (e->len > s_blobCap) {
    free(s_blob);
    s_blobCap = e->len + 4096;
    s_blob = (uint8_t*)heap_caps_malloc(s_blobCap, MALLOC_CAP_SPIRAM);
    if (!s_blob) { s_blobCap = 0; return false; }
  }
  uint32_t t0 = micros();
  crumbLd(CR_LD_READ);
  if (!readAt(e->off, s_blob, e->len)) { crumbLd(CR_LD_IDLE); return false; }
  s_usRead += micros() - t0;
  if (e->kind == 2) { t0 = micros(); crumbLd(CR_LD_INFLATE); bool ok = inflateTo((uint8_t*)px, TS * TS * 2, s_blob, e->len); s_usInfl += micros() - t0; crumbLd(CR_LD_IDLE); return ok; }
  crumbLd(CR_LD_JPEG);
  s_jpgSpr.setColorDepth(16);
  s_jpgSpr.setBuffer(px, TS, TS, 16);
  bool ok = s_jpgSpr.drawJpg(s_blob, e->len, 0, 0);
  crumbLd(CR_LD_IDLE);
  return ok;
}

void loadAllDem() {                               // loader task: the whole (small) DEM of the file
  uint32_t t0 = millis(), gen = s_gen;
  int k = 0;
  for (uint32_t i = 0; i < s_n && k < NDEM; i++) {
    if (gen != s_gen) return;                      // closed meanwhile
    const Entry& e = s_idx[i];
    if (e.kind != 1 || e.z != s_zdem || e.len != TS * TS * 2) continue;
    Dem& d = s_dem[k++];
    if (!d.d && heap_caps_get_free_size(MALLOC_CAP_SPIRAM) > PS_RESERVE + TS * TS * 2) d.d = (int16_t*)heap_caps_malloc(TS * TS * 2, MALLOC_CAP_SPIRAM);
    d.z = s_zdem; d.x = e.x; d.y = e.y; d.used = 1;
    d.missing = !(d.d && readAt(e.off, (uint8_t*)d.d, e.len));
  }
  if (gen != s_gen) return;
  s_demReady = true;
  s_loaded = s_loaded + 1;                         // -> the UI redraws with relief
  Serial.printf("Map: DEM %d tiles loaded in %lu ms (background)\n", k, (unsigned long)(millis() - t0));
}

void loaderTask(void*) {
  for (;;) {
    ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(500));
    if (s_f && s_demAll && !s_demReady) { s_busy = true; loadAllDem(); s_busy = false; }
    for (;;) {
      lock();
      if (!s_f || s_nreq == 0) { unlock(); break; }
      Key k = s_req[--s_nreq];
      if (k.frame + 3 < s_frame) { unlock(); continue; }   // asked by a view that is long gone (fast pan)
      bool have = false;
      for (auto& sl : s_slot) if (sl.st != S_EMPTY && sl.z == k.z && sl.x == k.x && sl.y == k.y) { have = true; break; }
      const Entry* e = have ? nullptr : findTile(k.z, k.x, k.y);
      Slot* v = nullptr;
      if (e) {
        // a free slot that already has its buffer, else a new buffer while under the cap (and PSRAM is left),
        // else the least recently used ready tile is reused
        for (auto& sl : s_slot) if (sl.st == S_EMPTY && sl.px) { v = &sl; break; }
        bool room = s_npx < NPX && heap_caps_get_free_size(MALLOC_CAP_SPIRAM) > PS_RESERVE + TS * TS * 2;
        if (!v && room) for (auto& sl : s_slot) if (sl.st == S_EMPTY && !sl.px) { v = &sl; break; }
        if (!v) for (auto& sl : s_slot)
          if (sl.st == S_READY && sl.px && sl.used + 1 < s_frame && (!v || sl.used < v->used)) v = &sl;
      }
      if (!v) { unlock(); continue; }
      v->st = S_LOADING; v->z = k.z; v->x = k.x; v->y = k.y;
      s_busy = true;
      uint32_t gen = s_gen;
      unlock();

      uint32_t t0 = micros();
      if (!v->px) { v->px = (uint16_t*)heap_caps_malloc(TS * TS * 2, MALLOC_CAP_SPIRAM); if (v->px) s_npx++; }
      bool ok = v->px && decode(e, v->px);
      if (!ok) Serial.printf("Map: tile z%d %ld/%ld failed\n", k.z, (long)k.x, (long)k.y);
      static uint32_t nT = 0, sumUs = 0, lastLog = 0;
      nT++; sumUs += micros() - t0;
      if (millis() - lastLog > 5000) {
        Serial.printf("Map tiles: %lu loaded, %lu ms each (SD %lu + unzip %lu), %d waiting\n",
                      (unsigned long)nT, (unsigned long)(sumUs / nT / 1000), (unsigned long)(s_usRead / nT / 1000),
                      (unsigned long)(s_usInfl / nT / 1000), s_nreq);
        lastLog = millis(); nT = 0; sumUs = 0; s_usRead = 0; s_usInfl = 0;
      }

      lock();
      if (gen == s_gen) {                          // the file was not closed meanwhile (else the slot is not ours)
        v->st = ok ? S_READY : S_EMPTY;
        v->used = s_frame;
        if (ok) s_loaded = s_loaded + 1;
      }
      s_busy = false;
      unlock();
      vTaskDelay(1);                               // let the idle task run (task watchdog) and the radio task in
    }
  }
}

// The loader's stack goes to internal RAM when there is room, else to PSRAM (it only reads the SD card,
// never writes the flash, so a PSRAM stack is allowed). Without a loader the map must not open:
// a tile request would notify a task that does not exist (a FreeRTOS assert = restart).
bool startLoader() {
  if (!s_mx)  s_mx  = xSemaphoreCreateMutex();
  if (!s_fmx) s_fmx = xSemaphoreCreateMutex();
  if (!s_mx || !s_fmx) return false;
  if (s_loader) return true;
  if (xTaskCreatePinnedToCore(loaderTask, "maptiles", 8192, nullptr, 1, &s_loader, 0) != pdPASS) {
    s_loader = nullptr;
    if (xTaskCreatePinnedToCoreWithCaps(loaderTask, "maptiles", 8192, nullptr, 1, &s_loader, 0,
                                        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) s_loader = nullptr;
    Serial.printf("Map: no internal RAM for the tile loader stack (%u free, largest %u) -> PSRAM stack: %s\n",
                  (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
                  (unsigned)heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL), s_loader ? "started" : "NOT started");
  }
  return s_loader != nullptr;
}
inline void wakeLoader() { if (s_loader) xTaskNotifyGive(s_loader); }

void request(int z, int32_t x, int32_t y) {           // caller holds the lock
  for (int i = 0; i < s_nreq; i++)
    if (s_req[i].z == z && s_req[i].x == x && s_req[i].y == y) {
      for (int j = i; j < s_nreq - 1; j++) s_req[j] = s_req[j + 1];   // move to the top
      s_nreq--;
      break;
    }
  if (s_nreq == NREQ) { memmove(s_req, s_req + 1, sizeof(Key) * (NREQ - 1)); s_nreq--; }   // drop the oldest
  s_req[s_nreq++] = {(int8_t)z, x, y, s_frame};
}


int16_t* demTile(int32_t x, int32_t y) {
  if (x < s_demX0 || x > s_demX1 || y < s_demY0 || y > s_demY1) return nullptr;   // outside the data: no lookup
  if (s_demAll) {                                  // read-only table filled by the loader task
    if (!s_demReady) return nullptr;               // still loading: the view is flat for a moment
    for (auto& d : s_dem) if (d.used && d.x == x && d.y == y) return d.missing ? nullptr : d.d;
    return nullptr;
  }
  s_tick++;
  for (auto& d : s_dem)
    if (d.used && d.x == x && d.y == y) { d.used = s_tick; return d.missing ? nullptr : d.d; }
  // a hole inside the bounds must not push a real tile out of the cache
  const Entry* e0 = find(1, s_zdem, (uint32_t)x, (uint32_t)y);
  if (!e0 || e0->len != TS * TS * 2) return nullptr;
  Dem* v = &s_dem[0];
  for (auto& d : s_dem) if (d.used < v->used) v = &d;
  v->z = s_zdem; v->x = x; v->y = y; v->used = s_tick; v->missing = true;
  const Entry* e = find(1, s_zdem, (uint32_t)x, (uint32_t)y);
  if (!e || e->len != TS * TS * 2) return nullptr;
  if (!v->d && heap_caps_get_free_size(MALLOC_CAP_SPIRAM) > PS_RESERVE + TS * TS * 2) v->d = (int16_t*)heap_caps_malloc(TS * TS * 2, MALLOC_CAP_SPIRAM);
  if (!v->d || !readBlob(e, (uint8_t*)v->d)) return nullptr;
  v->missing = false;
  return v->d;
}

void closeFile() {
  if (s_mx) {                                     // let the loader finish the tile it is on
    lock(); s_nreq = 0; s_gen = s_gen + 1; unlock();
    for (int i = 0; i < 2000 && s_busy; i++) delay(5);   // the web server may hold the SD a while: up to 10 s
    lock();
  }
  if (s_fmx) xSemaphoreTake(s_fmx, portMAX_DELAY);
  if (s_f) { fclose(s_f); s_f = nullptr; }
  free(s_idx); s_idx = nullptr; s_n = 0;           // under the file lock: the web server may be reading the index
  if (s_fmx) xSemaphoreGive(s_fmx);
  for (auto& sl : s_slot) { sl.st = S_EMPTY; sl.used = 0; }
  for (auto& d : s_dem) d.used = 0;
  s_demAll = false; s_demReady = false; s_demX0 = s_demY0 = 1; s_demX1 = s_demY1 = 0;
  if (s_mx) unlock();
}

bool openPath(const char* path) {
  closeFile();
  if (!startLoader()) { s_err = "no memory for the tile loader"; Serial.println("Map: no memory for the tile loader task"); return false; }
  s_f = fopen(path, "rb");
  if (!s_f) { s_err = "the file does not open"; Serial.printf("Map: %s does not open (errno %d)\n", path, errno); return false; }
  uint8_t h[128];
  if (!bounceAlloc()) { s_err = "no memory for the read buffer"; Serial.println("Map: no memory for the read buffer"); closeFile(); return false; }
  if (!readAt(0, h, 128)) { s_err = "the card does not read"; Serial.printf("Map: %s: read error\n", path); closeFile(); return false; }
  if (memcmp(h, "SICHMAP1", 8) != 0) { s_err = "not a SICH map file"; Serial.printf("Map: %s is not a SICHMAP1 file\n", path); closeFile(); return false; }
  s_zmin = h[12]; s_zmax = h[13]; s_zdem = h[14];
  memcpy(s_bbox, h + 16, 32);
  uint32_t n; uint64_t off;
  memcpy(&n, h + 48, 4); memcpy(&off, h + 56, 8);
  memcpy(s_built, h + 96, 32); s_built[32] = 0;
  fseek(s_f, 0, SEEK_END); long fsz = ftell(s_f);
  if (fsz <= 0 || off < 128 || n == 0 || off > (uint64_t)fsz || (uint64_t)n * sizeof(Entry) > (uint64_t)fsz - off || (uint64_t)n * sizeof(Entry) > (64u << 20)) {
    s_err = "the file is damaged (header)"; Serial.println("Map: bad header (index outside the file)"); closeFile(); return false;
  }
  s_idx = (Entry*)heap_caps_malloc((size_t)n * sizeof(Entry), MALLOC_CAP_SPIRAM);
  if (!s_idx) { s_err = "no memory for the map index"; Serial.println("Map: no PSRAM for the index"); closeFile(); return false; }
  if (!readAt(off, (uint8_t*)s_idx, (size_t)n * sizeof(Entry))) { s_err = "the card does not read (index)"; Serial.println("Map: index read error"); closeFile(); return false; }
  s_n = n;
  // sanity check: the index must be sorted and point inside the file
  for (uint32_t i = 1; i < n; i++) {
    const Entry &a = s_idx[i - 1], &b = s_idx[i];
    bool ok = a.kind < b.kind || (a.kind == b.kind && (a.z < b.z || (a.z == b.z && (a.x < b.x || (a.x == b.x && a.y < b.y)))));
    if (!ok || b.off + b.len > off) { s_err = "the file is damaged (index)"; Serial.printf("Map: index damaged at %u\n", (unsigned)i); closeFile(); return false; }
  }
  return true;
}

}  // namespace

namespace mapview {

static char s_path[160] = "";
static void afterOpen() {
  Serial.printf("Map: %s, z%d-%d, %u entries, DEM z%d, bbox %.4f,%.4f,%.4f,%.4f\n", s_path, s_zmin, s_zmax,
                (unsigned)s_n, s_zdem, s_bbox[0], s_bbox[1], s_bbox[2], s_bbox[3]);
  int nd = 0;
  s_demAll = false; s_demX0 = s_demY0 = INT32_MAX; s_demX1 = s_demY1 = INT32_MIN;
  for (uint32_t i = 0; i < s_n; i++) if (s_idx[i].kind == 1 && s_idx[i].z == s_zdem) {
    nd++;
    int32_t x = s_idx[i].x, y = s_idx[i].y;
    if (x < s_demX0) s_demX0 = x; if (x > s_demX1) s_demX1 = x;
    if (y < s_demY0) s_demY0 = y; if (y > s_demY1) s_demY1 = y;
  }
  // a city's DEM fits in memory: the loader task reads it all in the background
  s_demReady = false;
  s_demAll = nd > 0 && nd <= NDEM;
  if (s_demAll) { for (auto& d : s_dem) d.used = 0; wakeLoader(); }
}
static bool tryOpen(const char* dname, const char* name) {
  char path[160]; snprintf(path, sizeof(path), "%s/%s", dname, name);
  if (!openPath(path)) return false;
  snprintf(s_name, sizeof(s_name), "%s", name);
  snprintf(s_path, sizeof(s_path), "%s", path);
  s_err = "";
  afterOpen();
  return true;
}
bool open() {
  if (s_f) return true;
  s_err = "no .smap file in /maps";
  const char* dirs[] = {"/sdcard/maps", "/sdcard"};
  Preferences pr; pr.begin("map", true); String pref = pr.getString("pref", ""); pr.end();
  if (pref.length() && pref.length() < sizeof(s_name)) {          // the map chosen in the web panel (FILES) first
    for (const char* dname : dirs) {
      char path[160]; snprintf(path, sizeof(path), "%s/%s", dname, pref.c_str());
      struct stat st;
      if (stat(path, &st) == 0 && tryOpen(dname, pref.c_str())) return true;
    }
  }
  for (const char* dname : dirs) {
    DIR* d = opendir(dname);
    if (!d) continue;
    struct dirent* de;
    while ((de = readdir(d))) {
      size_t L = strlen(de->d_name);
      if (L > 5 && L < sizeof(s_name) && strcasecmp(de->d_name + L - 5, ".smap") == 0 && tryOpen(dname, de->d_name)) { closedir(d); return true; }
    }
    closedir(d);
  }
  Serial.println("Map: no .smap file on the SD card");
  return false;
}
void setPreferred(const char* name) { Preferences pr; pr.begin("map", false); pr.putString("pref", name ? name : ""); pr.end(); }
const char* filePath() { return s_f ? s_path : ""; }

bool isOpen()            { return s_f != nullptr; }
void bbox(double out[4]) { memcpy(out, s_bbox, sizeof(s_bbox)); }
int  demZoom()           { return s_zdem; }
uint32_t entries()       { return s_n; }
bool demLoading()        { return s_f && s_demAll && !s_demReady; }
bool rawTile(int z, int32_t x, int32_t y, uint8_t*& buf, uint32_t& len, uint8_t& kind) {
  buf = nullptr; len = 0; kind = 0;
  if (!s_fmx) return false;                       // never opened
  xSemaphoreTake(s_fmx, portMAX_DELAY);           // the file + the index stay put meanwhile (closeFile takes it too)
  bool ok = false;
  const Entry* e = (s_f && s_idx) ? findTile(z, x, y) : nullptr;
  if (e && e->len && e->len <= 256 * 1024) {
    buf = (uint8_t*)heap_caps_malloc(e->len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (buf && readAtLocked(e->off, buf, e->len)) { ok = true; len = e->len; kind = e->kind; }
    else { free(buf); buf = nullptr; }
  }
  xSemaphoreGive(s_fmx);
  return ok;
}
// any stored blob of a kind (1 = DEM int16, 3 = buildings: gzipped Mapbox vector tile), as it is in the file
bool rawKind(uint8_t kind, int z, int32_t x, int32_t y, uint8_t*& buf, uint32_t& len) {
  buf = nullptr; len = 0;
  if (!s_fmx || x < 0 || y < 0 || z < 0 || z > 22) return false;
  xSemaphoreTake(s_fmx, portMAX_DELAY);
  bool ok = false;
  const Entry* e = (s_f && s_idx) ? find(kind, z, (uint32_t)x, (uint32_t)y) : nullptr;
  if (e && e->len && e->len <= 2u * 1024 * 1024) {
    buf = (uint8_t*)heap_caps_malloc(e->len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (buf && readAtLocked(e->off, buf, e->len)) { ok = true; len = e->len; }
    else { free(buf); buf = nullptr; }
  }
  xSemaphoreGive(s_fmx);
  return ok;
}
// zoom range + tile count of a kind in the open file (the index is sorted by kind, z)
bool kindInfo(uint8_t kind, int& zmin, int& zmax, uint32_t& count) {
  zmin = 99; zmax = -1; count = 0;
  if (!s_fmx) return false;
  xSemaphoreTake(s_fmx, portMAX_DELAY);
  for (uint32_t i = 0; s_idx && i < s_n; i++) {
    if (s_idx[i].kind != kind) continue;
    count++;
    if (s_idx[i].z < zmin) zmin = s_idx[i].z;
    if (s_idx[i].z > zmax) zmax = s_idx[i].z;
  }
  xSemaphoreGive(s_fmx);
  return count > 0;
}
void close()             { closeFile(); s_name[0] = 0; s_path[0] = 0; }
const char* lastError()  { return s_err; }
const char* fileName()   { return s_name; }
const char* builtDate()  { return s_built; }
int  minZoom()           { return s_zmin; }
int  maxZoom()           { return s_zmax; }
LL   center()            { return { (s_bbox[1] + s_bbox[3]) / 2, (s_bbox[0] + s_bbox[2]) / 2 }; }
LL   clampToMap(LL p) {
  if (!s_f) return p;
  if (p.lat < s_bbox[1]) p.lat = s_bbox[1];
  if (p.lat > s_bbox[3]) p.lat = s_bbox[3];
  if (p.lon < s_bbox[0]) p.lon = s_bbox[0];
  if (p.lon > s_bbox[2]) p.lon = s_bbox[2];
  return p;
}

void selfTest(LL c, int z) {
  if (!s_f) return;
  int dz = z > s_zmax ? s_zmax : z;
  double x = lon2x(c.lon, dz) / TS, y = lat2y(c.lat, dz) / TS;
  int32_t tx = (int32_t)x, ty = (int32_t)y;
  const Entry* e = find(2, dz, tx, ty);
  if (!e) e = find(0, dz, tx, ty);
  Serial.printf("MapTest: view z%d (data z%d) tile %ld/%ld -> %s\n", z, dz, (long)tx, (long)ty, e ? "found" : "NOT IN FILE");
  if (!e) return;
  uint8_t* b = (uint8_t*)heap_caps_malloc(e->len, MALLOC_CAP_SPIRAM);
  if (!b || !readBlob(e, b)) { Serial.println("MapTest: read failed"); free(b); return; }
  Serial.printf("MapTest: off %llu len %u crc32 %08lx head %02x%02x%02x%02x\n", (unsigned long long)e->off,
                (unsigned)e->len, (unsigned long)esp_rom_crc32_le(0, b, e->len), b[0], b[1], b[2], b[3]);
  LGFX_Sprite sp; sp.setPsram(true); sp.setColorDepth(16);
  if (sp.createSprite(TS, TS)) {
    bool ok = e->kind == 2
      ? inflateTo((uint8_t*)sp.getBuffer(), TS * TS * 2, b, e->len)
      : sp.drawJpg(b, e->len, 0, 0);
    Serial.printf("MapTest: decode %s, px(0,0)=%06lx px(128,128)=%06lx px(200,40)=%06lx\n", ok ? "OK" : "FAIL",
                  (unsigned long)sp.readPixelRGB(0, 0).RGB888(), (unsigned long)sp.readPixelRGB(128, 128).RGB888(),
                  (unsigned long)sp.readPixelRGB(200, 40).RGB888());
    sp.deleteSprite();
  }
  free(b);
}

void draw(LGFX_Sprite& dst, int w, int h, LL c, int z) {
  drawRegion(dst, w, h, lon2x(c.lon, z) - w / 2.0, lat2y(c.lat, z) - h / 2.0, z);
}

// texture square (u0,v0,size s) of a tile -> screen square (sx,sy,size D), bilinear when scaled
void blitScaled(uint16_t* fb, int W, int H, float sx, float sy, float D, const uint16_t* t, float u0, float v0, float s) {
  int x0 = (int)ceilf(sx - 0.5f), x1 = (int)ceilf(sx + D - 0.5f);
  int y0 = (int)ceilf(sy - 0.5f), y1 = (int)ceilf(sy + D - 0.5f);
  if (x0 < 0) x0 = 0; if (x1 > W) x1 = W; if (y0 < 0) y0 = 0; if (y1 > H) y1 = H;
  if (x0 >= x1 || y0 >= y1) return;
  float k = s / D;
  if (fabsf(k - 1) < 1e-5f && fabsf(sx - roundf(sx)) < 1e-3f && fabsf(sy - roundf(sy)) < 1e-3f) {   // 1:1
    int ox = (int)roundf(sx) - (int)u0, oy = (int)roundf(sy) - (int)v0;
    for (int y = y0; y < y1; y++) memcpy(fb + y * W + x0, t + ((y - oy) << 8) + (x0 - ox), (x1 - x0) * 2);
    return;
  }
  int32_t dU = (int32_t)(k * 65536.0f);
  for (int y = y0; y < y1; y++) {
    int32_t V = (int32_t)(((y + 0.5f - sy) * k + v0 - 0.5f) * 65536.0f);
    int32_t U = (int32_t)(((x0 + 0.5f - sx) * k + u0 - 0.5f) * 65536.0f);
    uint16_t* d = fb + y * W + x0;
    for (int x = x0; x < x1; x++, U += dU) *d++ = px_bilinear(t, U, V);
  }
}

void drawRegion(LGFX_Sprite& dst, int w, int h, double left, double top, int z) {
  dst.fillRect(0, 0, w, h, BG);
  if (!s_f || z < 0) return;
  beginFrame();
  uint16_t* fb = (uint16_t*)dst.getBuffer();
  left = floor(left + 0.5); top = floor(top + 0.5);   // whole pixels -> tiles are copied 1:1, never resampled
  int dz = z > s_zmax ? s_zmax : z;                 // data zoom (overzoom above the last level)
  float sc = (float)(1u << (z - dz));
  double tsz = TS * sc;                             // tile size on screen
  int32_t tx0 = (int32_t)floor(left / tsz), tx1 = (int32_t)floor((left + w - 1) / tsz);
  int32_t ty0 = (int32_t)floor(top / tsz),  ty1 = (int32_t)floor((top + h - 1) / tsz);
  static uint32_t lastLog = 0;
  int drawn = 0, coarse = 0, missing = 0;
  for (int32_t ty = ty0; ty <= ty1; ty++) for (int32_t tx = tx0; tx <= tx1; tx++) {
    float sx = (float)(tx * tsz - left), sy = (float)(ty * tsz - top);
    TileState st;
    const uint16_t* t = tileGet(dz, tx, ty, &st, true);
    if (t) { blitScaled(fb, w, h, sx, sy, (float)tsz, t, 0, 0, TS); drawn++; continue; }
    if (st == T_MISSING) { missing++; continue; }
    // still loading: a coarser tile that is already in memory, scaled up
    for (int k = 1; k <= 4 && dz - k >= s_zmin; k++) {
      int32_t px = tx >> k, py = ty >> k;
      const uint16_t* p = tileGet(dz - k, px, py, nullptr, false);
      if (!p) continue;
      float part = (float)(TS >> k);
      blitScaled(fb, w, h, sx, sy, (float)tsz, p, (tx - (px << k)) * part, (ty - (py << k)) * part, part);
      coarse++;
      break;
    }
  }
  if (millis() - lastLog > 3000) {
    lastLog = millis();
    Serial.printf("Map draw: z%d data z%d, tiles x%ld..%ld y%ld..%ld, sharp %d, coarse %d, missing %d\n",
                  z, dz, (long)tx0, (long)tx1, (long)ty0, (long)ty1, drawn, coarse, missing);
  }
}

LL screenToLL(int sx, int sy, int w, int h, LL c, int z) {
  double x = lon2x(c.lon, z) + (sx - w / 2.0), y = lat2y(c.lat, z) + (sy - h / 2.0);
  return { y2lat(y, z), x2lon(x, z) };
}

void llToScreen(LL p, int w, int h, LL c, int z, float& sx, float& sy) {
  sx = (float)(lon2x(p.lon, z) - lon2x(c.lon, z) + w / 2.0);
  sy = (float)(lat2y(p.lat, z) - lat2y(c.lat, z) + h / 2.0);
}

LL panBy(LL c, int z, float dx, float dy) {
  double x = lon2x(c.lon, z) - dx, y = lat2y(c.lat, z) - dy;
  LL r = { y2lat(y, z), x2lon(x, z) };
  if (r.lat > 85) r.lat = 85; if (r.lat < -85) r.lat = -85;
  return r;
}

double worldX(double lon, int z) { return lon2x(lon, z); }
double worldY(double lat, int z) { return lat2y(lat, z); }
LL     fromWorld(double x, double y, int z) { return { y2lat(y, z), x2lon(x, z) }; }

void boundsW20(double& x0, double& y0, double& x1, double& y1) {
  x0 = lon2x(s_bbox[0], 20); x1 = lon2x(s_bbox[2], 20);
  y0 = lat2y(s_bbox[3], 20); y1 = lat2y(s_bbox[1], 20);      // north = smaller y
}

float elevationW20(double x20, double y20, float fallback) {
  if (!s_f) return fallback;
  const double k = 1.0 / (double)(1u << (20 - s_zdem));
  double x = x20 * k - 0.5, y = y20 * k - 0.5;
  int32_t ix = (int32_t)floor(x), iy = (int32_t)floor(y);
  float fx = (float)(x - ix), fy = (float)(y - iy);
  // the 2x2 neighbourhood is usually inside one DEM tile
  int32_t tx = ix >> 8, ty = iy >> 8;
  float v[4]; int got = 0; float sum = 0;
  int16_t* d0 = demTile(tx, ty);
  for (int q = 0; q < 4; q++) {
    int32_t gx = ix + (q & 1), gy = iy + (q >> 1);
    int32_t gtx = gx >> 8, gty = gy >> 8;
    int16_t* d = (gtx == tx && gty == ty) ? d0 : demTile(gtx, gty);
    int16_t e = d ? d[(gy & 255) * TS + (gx & 255)] : (int16_t)-32768;
    if (e == -32768) v[q] = NAN; else { v[q] = e; sum += e; got++; }
  }
  if (!got) return fallback;
  float avg = sum / got;
  for (int q = 0; q < 4; q++) if (isnan(v[q])) v[q] = avg;
  return (v[0] * (1 - fx) + v[1] * fx) * (1 - fy) + (v[2] * (1 - fx) + v[3] * fx) * fy;
}

float elevationAt(LL p, float fallback) {
  return elevationW20(lon2x(p.lon, 20), lat2y(p.lat, 20), fallback);
}

void beginFrame() { if (s_mx) { lock(); s_frame++; unlock(); } }
uint32_t loadedCount() { return s_loaded; }
bool loading() { return s_nreq > 0 || s_busy; }

const uint16_t* tileGet(int z, int32_t x, int32_t y, TileState* st, bool req) {
  if (st) *st = T_MISSING;
  if (!s_f || !s_mx) return nullptr;
  lock();
  for (auto& sl : s_slot)
    if (sl.st != S_EMPTY && sl.z == z && sl.x == x && sl.y == y) {
      if (sl.st == S_READY) { sl.used = s_frame; unlock(); if (st) *st = T_READY; return sl.px; }
      unlock(); if (st) *st = T_PENDING; return nullptr;          // being decoded right now
    }
  bool exists = findTile(z, x, y) != nullptr;
  if (exists && req) { request(z, x, y); wakeLoader(); }
  unlock();
  if (st) *st = exists ? T_PENDING : T_MISSING;
  return nullptr;
}

bool elevation(LL p, int& metres) {
  if (!s_f) return false;
  double x = lon2x(p.lon, s_zdem), y = lat2y(p.lat, s_zdem);
  int32_t tx = (int32_t)floor(x / TS), ty = (int32_t)floor(y / TS);
  int16_t* d = demTile(tx, ty);
  if (!d) return false;
  int px = (int)(x - tx * TS), py = (int)(y - ty * TS);
  if (px < 0 || py < 0 || px >= TS || py >= TS) return false;
  int16_t v = d[py * TS + px];
  if (v == -32768) return false;
  metres = v;
  return true;
}

double distanceM(LL a, LL b) {
  const double R = 6371000.0, d2r = M_PI / 180.0;
  double dla = (b.lat - a.lat) * d2r, dlo = (b.lon - a.lon) * d2r;
  double s = sin(dla / 2) * sin(dla / 2) + cos(a.lat * d2r) * cos(b.lat * d2r) * sin(dlo / 2) * sin(dlo / 2);
  return 2 * R * atan2(sqrt(s), sqrt(1 - s));
}

double bearingDeg(LL a, LL b) {
  const double d2r = M_PI / 180.0;
  double y = sin((b.lon - a.lon) * d2r) * cos(b.lat * d2r);
  double x = cos(a.lat * d2r) * sin(b.lat * d2r) - sin(a.lat * d2r) * cos(b.lat * d2r) * cos((b.lon - a.lon) * d2r);
  double br = atan2(y, x) / d2r;
  return br < 0 ? br + 360 : br;
}

}  // namespace mapview
