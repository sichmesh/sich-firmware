// ============================================================
//  vault.cpp  -  sealed files on the SD card (see vault.h)
// ============================================================
#include "vault.h"
#include "seccore.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <stdlib.h>
#include <dirent.h>
#include <sys/stat.h>
#ifndef SEC_HOST
#include <Arduino.h>
#include "esp_heap_caps.h"
#define LOGF(...) Serial.printf(__VA_ARGS__)
static uint8_t* bigAlloc(size_t n) { return (uint8_t*)heap_caps_malloc(n ? n : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
static uint8_t* bigRealloc(void* p, size_t n) { return (uint8_t*)heap_caps_realloc(p, n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
#else
#define LOGF(...) printf(__VA_ARGS__)
static uint8_t* bigAlloc(size_t n) { return (uint8_t*)malloc(n ? n : 1); }
static uint8_t* bigRealloc(void* p, size_t n) { return (uint8_t*)realloc(p, n); }
#endif

namespace vault {

static const char MAGIC[8] = {'S','I','C','H','V','L','T','1'};
constexpr size_t MAX_FILE = 16u << 20;

void Buf::add(const void* d, size_t k) {
  if (bad || !k) return;
  if (n + k > cap) {
    size_t c = cap ? cap * 2 : 4096; while (c < n + k) c *= 2;
    uint8_t* q = bigRealloc(p, c);
    if (!q) { bad = true; return; }
    p = q; cap = c;
  }
  memcpy(p + n, d, k); n += k;
}
void Buf::printf(const char* fmt, ...) {
  char tmp[256];
  va_list a; va_start(a, fmt); int k = vsnprintf(tmp, sizeof(tmp), fmt, a); va_end(a);
  if (k < 0) { bad = true; return; }
  if ((size_t)k < sizeof(tmp)) { add(tmp, k); return; }
  char* big = (char*)malloc(k + 1);
  if (!big) { bad = true; return; }
  va_start(a, fmt); vsnprintf(big, k + 1, fmt, a); va_end(a);
  add(big, k); free(big);
}
void Buf::clear() { free(p); p = nullptr; n = cap = 0; bad = false; }

bool seal(const char* path, const void* data, size_t n) {
  if (!sec::ready() || n > MAX_FILE) return false;
  size_t outN = 8 + n + sec::OVERHEAD;
  uint8_t* o = bigAlloc(outN);
  if (!o) return false;
  memcpy(o, MAGIC, 8);
  bool ok = sec::seal(sec::K_FILES, MAGIC, 8, data, n, o + 8);
  if (ok) {
    char tmp[160]; snprintf(tmp, sizeof(tmp), "%s.tmp", path);
    mkdir(FOLDER, 0775);
    FILE* f = fopen(tmp, "wb");
    ok = f && fwrite(o, 1, outN, f) == outN;
    if (f) { if (fflush(f) != 0) ok = false; fclose(f); }
    if (ok) { remove(path); ok = rename(tmp, path) == 0; }
    if (!ok) remove(tmp);
  }
  free(o);
  return ok;
}

bool open(const char* path, uint8_t*& out, size_t& n) {
  out = nullptr; n = 0;
  if (!sec::ready()) return false;
  FILE* f = fopen(path, "rb"); if (!f) return false;
  fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
  if (sz < (long)(8 + sec::OVERHEAD) || (size_t)sz > MAX_FILE + 64) { fclose(f); return false; }
  uint8_t* raw = bigAlloc(sz);
  if (!raw) { fclose(f); return false; }
  bool ok = fread(raw, 1, sz, f) == (size_t)sz;
  fclose(f);
  ok = ok && memcmp(raw, MAGIC, 8) == 0;
  if (ok) {
    n = sz - 8 - sec::OVERHEAD;
    out = bigAlloc(n + 1);                         // +1: callers may treat text as a C string
    ok = out && sec::open(sec::K_FILES, MAGIC, 8, raw + 8, sz - 8, out);
    if (ok) out[n] = 0;
  }
  free(raw);
  if (!ok) { free(out); out = nullptr; n = 0; }
  return ok;
}

bool isSealed(const char* path) {
  FILE* f = fopen(path, "rb"); if (!f) return false;
  char m[8]; bool ok = fread(m, 1, 8, f) == 8 && !memcmp(m, MAGIC, 8);
  fclose(f);
  return ok;
}

bool scrub(const char* path) {
  FILE* f = fopen(path, "r+b");
  if (f) {
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    static uint8_t z[1024];                         // zero-filled
    while (sz > 0) { size_t k = sz > (long)sizeof(z) ? sizeof(z) : (size_t)sz; if (fwrite(z, 1, k, f) != k) break; sz -= k; }
    fflush(f); fclose(f);
  }
  return remove(path) == 0;
}

int migrate() {
  if (!sec::ready()) return 0;
  DIR* d = opendir(FOLDER);
  if (!d) return 0;
  char names[16][64]; int k = 0;
  struct dirent* e;
  while ((e = readdir(d)) && k < 16) {             // a few per call: a card full of tracks is done over several calls
    size_t L = strlen(e->d_name);
    if (L < 12 || L >= 60 || strncmp(e->d_name, "survey-", 7) != 0 || strcasecmp(e->d_name + L - 4, ".gpx") != 0) continue;
    snprintf(names[k++], 64, "%s", e->d_name);
  }
  closedir(d);
  int done = 0;
  for (int i = 0; i < k; i++) {
    char src[96], dst[100];
    snprintf(src, sizeof(src), "%s/%s", FOLDER, names[i]);
    snprintf(dst, sizeof(dst), "%s.sx", src);
    FILE* f = fopen(src, "rb"); if (!f) continue;
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    uint8_t* b = (sz > 0 && (size_t)sz <= MAX_FILE) ? bigAlloc(sz) : nullptr;
    bool ok = b && fread(b, 1, sz, f) == (size_t)sz;
    fclose(f);
    struct stat st;
    if (ok && stat(dst, &st) == 0) {                // sealed before, the plain one was left (power cut)
      if (isSealed(dst)) { scrub(src); done++; }
      ok = false;
    }
    if (ok && seal(dst, b, sz)) { scrub(src); done++; }
    free(b);
  }
  if (done) LOGF("VAULT: %d plain track(s) sealed\n", done);
  return done;
}

}  // namespace vault
