// ============================================================
//  webpkg.cpp  -  install / load / serve the web panel package (see webpkg.h)
// ============================================================
#include "webpkg.h"
#include "seccore.h"
#include "web_keys.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#ifndef SEC_HOST
#include <Arduino.h>
#include "esp_heap_caps.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "esp_partition.h"
#include "sdcard.h"
#define LOGF(...) Serial.printf(__VA_ARGS__)
#else
#define LOGF(...) printf(__VA_ARGS__)
#endif

namespace webpkg {
namespace {

#ifndef SEC_HOST
const char* DIR_ = "/sdcard/sich";
const char* SX   = "/sdcard/sich/web.sx";
const char* TMP  = "/sdcard/sich/web.tmp";
const char* PKG_CANDIDATES[] = {"/sdcard/sich-web.pkg", "/sdcard/sich/sich-web.pkg"};
uint8_t* bigAlloc(size_t n) { return (uint8_t*)heap_caps_malloc(n ? n : 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT); }
SemaphoreHandle_t s_mtx = nullptr, s_inst = nullptr;
void lock()   { xSemaphoreTake(s_mtx, portMAX_DELAY); }
void unlock() { xSemaphoreGive(s_mtx); }
void instLock()   { xSemaphoreTake(s_inst, portMAX_DELAY); }
void instUnlock() { xSemaphoreGive(s_inst); }
void delayMs(int ms) { vTaskDelay(pdMS_TO_TICKS(ms)); }
const esp_partition_t* slotPart() { return esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, nullptr); }
bool sdMounted() { return sdcard::state() == sdcard::MOUNTED; }
bool flashRead(size_t off, void* d, size_t n) { const esp_partition_t* p = slotPart(); return p && off + n <= p->size && esp_partition_read(p, off, d, n) == ESP_OK; }
bool flashWrite(size_t off, const void* d, size_t n) {
  const esp_partition_t* p = slotPart();
  if (!p || off + n > p->size) return false;
  size_t er = (n + 4095) & ~(size_t)4095;
  return esp_partition_erase_range(p, off, er) == ESP_OK && esp_partition_write(p, off, d, n) == ESP_OK;
}
#else
const char* DIR_ = "/tmp/sichtest/sich";
const char* SX   = "/tmp/sichtest/sich/web.sx";
const char* TMP  = "/tmp/sichtest/sich/web.tmp";
const char* PKG_CANDIDATES[] = {"/tmp/sichtest/sich-web.pkg", "/tmp/sichtest/sich/sich-web.pkg"};
uint8_t* bigAlloc(size_t n) { return (uint8_t*)malloc(n ? n : 1); }
void lock() {}
void unlock() {}
void instLock() {}
void instUnlock() {}
void delayMs(int) {}
// host: the flash slot is a file
const char* FLASHF = "/tmp/sichtest/flash.bin";
bool sdMounted() { return true; }
bool flashRead(size_t off, void* d, size_t n) { FILE* f = fopen(FLASHF, "rb"); if (!f) return false; fseek(f, off, SEEK_SET); bool ok = fread(d, 1, n, f) == n; fclose(f); return ok; }
bool flashWrite(size_t off, const void* d, size_t n) {
  FILE* f = fopen(FLASHF, "r+b"); if (!f) f = fopen(FLASHF, "w+b"); if (!f) return false;
  fseek(f, off, SEEK_SET); bool ok = fwrite(d, 1, n, f) == n; fclose(f); return ok;
}
#endif

constexpr char PKG_MAGIC[8] = {'S','I','C','H','P','K','G','1'};
constexpr char WEB_MAGIC[8] = {'S','I','C','H','W','E','B','1'};
constexpr char SX_MAGIC[8]  = {'S','I','C','H','W','S','X','1'};
constexpr int  MAX_FILES = 96;
constexpr char FPK_MAGIC[8] = {'S','I','C','H','F','P','K','1'};

struct Ent { char path[64]; char mime[40]; bool gz; uint32_t off, len; };

uint8_t* s_data = nullptr; size_t s_dataN = 0;     // the loaded payload (PSRAM)
int      s_readers = 0;                             // find() .. release() in progress
uint32_t s_lbuilt = 0;                              // build time of the loaded payload (ETag)
Ent*     s_ent = nullptr;  int s_n = 0;
uint32_t s_ver = 0, s_built = 0;                    // installed on the SD card
bool     s_installed = false, s_checked = false;
uint32_t s_fver = 0, s_fbuilt = 0; bool s_fchecked = false;   // the copy in the flash slot
uint32_t s_lver = 0; uint8_t s_from = 0;            // what is loaded (served) and from where (1 SD, 2 flash)
char     s_msg[96] = "";

uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
uint16_t rd16(const uint8_t* p) { return p[0] | (p[1] << 8); }
void wr32(uint8_t* p, uint32_t v) { p[0] = v; p[1] = v >> 8; p[2] = v >> 16; p[3] = v >> 24; }

// walk the entries; out = nullptr only checks
bool walk(const uint8_t* p, size_t n, uint32_t& ver, uint32_t& built, int& files, Ent* out) {
  if (n < 20 || memcmp(p, WEB_MAGIC, 8) != 0) return false;
  ver = rd32(p + 8); built = rd32(p + 12); files = rd16(p + 16);
  if (files <= 0 || files > MAX_FILES) return false;
  size_t o = 20;
  struct Tmp { uint32_t off, len; } t[MAX_FILES];
  for (int i = 0; i < files; i++) {
    if (o + 1 > n) return false;
    int pl = p[o++]; if (pl == 0 || pl >= 64 || o + pl + 1 > n) return false;
    const uint8_t* path = p + o; o += pl;
    int ml = p[o++]; if (ml == 0 || ml >= 40 || o + ml + 9 > n) return false;
    const uint8_t* mime = p + o; o += ml;
    uint8_t fl = p[o++]; uint32_t off = rd32(p + o), len = rd32(p + o + 4); o += 8;
    for (int k = 0; k < pl; k++) if (path[k] < 0x21 || path[k] > 0x7e) return false;   // printable ASCII paths only
    t[i] = {off, len};
    if (out) {
      memcpy(out[i].path, path, pl); out[i].path[pl] = 0;
      memcpy(out[i].mime, mime, ml); out[i].mime[ml] = 0;
      out[i].gz = fl & 1;
    }
  }
  size_t data = o;
  for (int i = 0; i < files; i++) {
    if ((uint64_t)t[i].off + t[i].len > n - data) return false;
    if (out) { out[i].off = data + t[i].off; out[i].len = t[i].len; }
  }
  return true;
}

void setMsg(const char* m) { snprintf(s_msg, sizeof(s_msg), "%s", m); LOGF("WEB: %s\n", m); }

bool readFile(const char* path, uint8_t*& buf, size_t& n, size_t maxN) {
  buf = nullptr; n = 0;
  FILE* f = fopen(path, "rb"); if (!f) return false;
  fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
  if (sz <= 0 || (size_t)sz > maxN) { fclose(f); return false; }
  buf = bigAlloc(sz);
  if (!buf) { fclose(f); return false; }
  size_t got = fread(buf, 1, sz, f); fclose(f);
  if (got != (size_t)sz) { free(buf); buf = nullptr; return false; }
  n = sz; return true;
}

// open web.sx -> payload (caller frees)
int openSx(uint8_t*& pay, size_t& pn, uint32_t& ver) {
  pay = nullptr; pn = 0; ver = 0;
  if (!sec::ready()) return E_NOKEY;
  uint8_t* raw; size_t rn;
  if (!readFile(SX, raw, rn, MAX_PKG + 64)) return NONE;
  int r = OK;
  if (rn < 12 + sec::OVERHEAD + 20 || memcmp(raw, SX_MAGIC, 8) != 0) r = E_FORMAT;
  else {
    pn = rn - 12 - sec::OVERHEAD; pay = bigAlloc(pn);
    if (!pay) r = E_MEM;
    else if (!sec::open(sec::K_WEB, raw, 12, raw + 12, rn - 12, pay)) r = E_TRANSPORT;   // other device / damaged
    else ver = rd32(raw + 8);
  }
  free(raw);
  if (r != OK) { free(pay); pay = nullptr; pn = 0; }
  return r;
}

void checkInstalled() {
  if (s_checked) return;
  uint8_t* pay; size_t pn; uint32_t ver;
  int r = openSx(pay, pn, ver);
  if (r == E_NOKEY) return;                 // try again once the key is there
  s_checked = true;
  uint32_t v, b; int f;
  s_installed = r == OK && walk(pay, pn, v, b, f, nullptr) && v == ver;
  if (s_installed) { s_ver = v; s_built = b; }
  else if (r != NONE) setMsg("installed panel cannot be opened (other device / damaged)");
  free(pay);
}

// replace the loaded payload (takes ownership of pay)
bool adopt(uint8_t* pay, size_t pn) {
  uint32_t v, b; int f;
  if (!walk(pay, pn, v, b, f, nullptr)) { free(pay); return false; }
  Ent* e = (Ent*)bigAlloc(sizeof(Ent) * f);
  if (!e) { free(pay); return false; }
  walk(pay, pn, v, b, f, e);
  for (;;) {                                         // a file being sent keeps the old payload alive
    lock();
    if (!s_readers) break;
    unlock(); delayMs(20);
  }
  free(s_data); free(s_ent);
  s_data = pay; s_dataN = pn; s_ent = e; s_n = f; s_lbuilt = b;
  unlock();
  return true;
}

// transport-open + signature + format check. plain = "SIG1"|sig|payload (caller frees, payload at +68)
int openPkg(const uint8_t* pkg, size_t n, uint8_t*& plain, size_t& plainN, uint32_t& ver, uint32_t& built, int& files) {
  plain = nullptr; plainN = 0; ver = built = 0; files = 0;
  if (n < 8 + sec::OVERHEAD + 68 + 20 || n > MAX_PKG) return E_SIZE;
  if (memcmp(pkg, PKG_MAGIC, 8) != 0) return E_TRANSPORT;
  plainN = n - 8 - sec::OVERHEAD;
  plain = bigAlloc(plainN);
  if (!plain) return E_MEM;
  int r = OK;
  if (!sec::openKey(WEB_TRANSPORT_KEY, PKG_MAGIC, 8, pkg + 8, n - 8, plain)) r = E_TRANSPORT;
  else if (memcmp(plain, "SIG1", 4) != 0) r = E_FORMAT;
  else {
    uint8_t h[32]; sec::sha256(plain + 68, plainN - 68, h);
    if (!sec::ecdsaVerify(WEB_SIGN_PUB, h, plain + 4, 64)) r = E_SIG;
    else if (!walk(plain + 68, plainN - 68, ver, built, files, nullptr)) r = E_FORMAT;
  }
  if (r != OK) { memset(plain, 0, plainN); free(plain); plain = nullptr; plainN = 0; }
  return r;
}

// ---- the copy in the flash slot ("spiffs" partition after the key sectors; the web flasher writes it too)
//   "SICHFPK1" | len u32 | ~len u32 | the .pkg as it was published
bool flashPkg(uint8_t*& pkg, size_t& n) {
  pkg = nullptr; n = 0;
  uint8_t h[16];
  if (!flashRead(FLASH_SLOT, h, 16) || memcmp(h, FPK_MAGIC, 8) != 0) return false;
  uint32_t len = rd32(h + 8), inv = rd32(h + 12);
  if ((len ^ inv) != 0xFFFFFFFFu || len < 100 || len > FLASH_MAX - 16) return false;
  pkg = bigAlloc(len);
  if (!pkg) return false;
  if (!flashRead(FLASH_SLOT + 16, pkg, len)) { free(pkg); pkg = nullptr; return false; }
  n = len; return true;
}
void checkFlash() {                                  // under the install lock
  if (s_fchecked) return;
  uint32_t v = 0, b = 0;
  uint8_t* pkg; size_t n;
  if (flashPkg(pkg, n)) {
    uint8_t* plain; size_t pn; int files;
    if (openPkg(pkg, n, plain, pn, v, b, files) == OK) { memset(plain, 0, pn); free(plain); }
    else { v = b = 0; LOGF("WEB: the panel copy in flash is not valid\n"); }
    free(pkg);
  }
  s_fver = v; s_fbuilt = b; s_fchecked = true;
}
bool writeFlash(const uint8_t* pkg, size_t n) {
  if (n + 16 > FLASH_MAX) return false;
  uint8_t* b = bigAlloc(n + 16);
  if (!b) return false;
  memcpy(b, FPK_MAGIC, 8); wr32(b + 8, n); wr32(b + 12, ~(uint32_t)n); memcpy(b + 16, pkg, n);
  bool ok = flashWrite(FLASH_SLOT, b, n + 16);
  free(b);
  s_fchecked = false;                                // read back + check on the next look
  return ok;
}

}  // namespace

const char* errText(int e) {
  switch (e) {
    case OK: return "ok";
    case NONE: return "no package";
    case E_NOKEY: return "device key not ready";
    case E_SIZE: return "wrong size";
    case E_TRANSPORT: return "not a SICH package or damaged";
    case E_SIG: return "signature is not valid";
    case E_FORMAT: return "broken package";
    case E_OLD: return "older than the installed panel";
    case E_SD: return "SD card write failed";
    case E_MEM: return "out of memory";
    case E_FLASH: return "device memory write failed";
  }
  return "?";
}

bool parse(const uint8_t* p, size_t n, uint32_t& ver, uint32_t& built, int& files) { return walk(p, n, ver, built, files, nullptr); }

int installLocked(const uint8_t* pkg, size_t n, bool toFlash);
int installBuffer(const uint8_t* pkg, size_t n) {   // the upload (server task) and the card (loop) never overlap
  instLock(); int r = installLocked(pkg, n, true); instUnlock(); return r;
}
int syncSd() {
  if (!sdMounted() || !sec::ready()) return NONE;
  instLock();
  struct stat st;
  if (stat(SX, &st) != 0) { s_installed = false; s_ver = 0; s_checked = true; }   // a new / other card
  else if (!s_installed) s_checked = false;          // a card with a panel was put in: look at it
  checkInstalled(); checkFlash();
  int r = NONE;
  if (s_fver && (!s_installed || s_fver > s_ver)) {
    uint8_t* pkg; size_t n;
    if (flashPkg(pkg, n)) { r = installLocked(pkg, n, false); free(pkg); }
  }
  instUnlock();
  return r;
}
int installLocked(const uint8_t* pkg, size_t n, bool toFlash) {
  if (!sec::ready()) { setMsg("install: device key not ready"); return E_NOKEY; }
  uint8_t* plain; size_t plainN; uint32_t ver, built; int files;
  int r = openPkg(pkg, n, plain, plainN, ver, built, files);
  if (r != OK) { char m[96]; snprintf(m, sizeof(m), "install failed: %s", errText(r)); setMsg(m); return r; }
  bool sd = sdMounted();
  if (sd) checkInstalled();
  checkFlash();
  uint32_t have = s_fver; if (sd && s_installed && s_ver > have) have = s_ver;
  if (ver < have) r = E_OLD;                          // never back to an older panel (the same one may be put again)
  size_t pn = plainN - 68;
  bool wroteSd = false, wroteFlash = false;
  if (r == OK && sd) {
    uint8_t* sealed = bigAlloc(12 + pn + sec::OVERHEAD);
    if (!sealed) r = E_MEM;
    else {
      memcpy(sealed, SX_MAGIC, 8); wr32(sealed + 8, ver);
      if (!sec::seal(sec::K_WEB, sealed, 12, plain + 68, pn, sealed + 12)) r = E_NOKEY;
      else {
        mkdir(DIR_, 0775);
        FILE* f = fopen(TMP, "wb");
        size_t want = 12 + pn + sec::OVERHEAD;
        bool w = f && fwrite(sealed, 1, want, f) == want;
        if (f) { if (fflush(f) != 0) w = false; fclose(f); }
        if (w) { remove(SX); w = rename(TMP, SX) == 0; }
        if (!w) { remove(TMP); if (!toFlash) r = E_SD; }   // with a flash copy the panel still works
        wroteSd = w;
      }
      free(sealed);
    }
  }
  if (r == OK && toFlash && ver > s_fver) {
    wroteFlash = writeFlash(pkg, n);
    if (!wroteFlash && !wroteSd) r = sd ? E_SD : E_FLASH;
  }
  if (r == OK && !sd && !wroteFlash && ver > s_fver) r = E_FLASH;
  if (r == OK) {
    if (wroteSd) { s_installed = true; s_checked = true; s_ver = ver; s_built = built; }
    if (wroteFlash) { s_fver = ver; s_fbuilt = built; s_fchecked = true; }
    if (loaded() && ver >= s_lver) {                 // serve the new one at once
      uint8_t* pay = bigAlloc(pn);
      if (pay) { memcpy(pay, plain + 68, pn); if (adopt(pay, pn)) { s_lver = ver; s_from = wroteSd ? 1 : 2; } }
      else unload();                                 // never serve the old panel as the new version: load() again later
    }
    char m[96];
    snprintf(m, sizeof(m), "panel v%u.%02u installed (%d files%s%s)", (unsigned)(ver / 100), (unsigned)(ver % 100), files,
             wroteSd ? ", SD card" : "", wroteFlash ? ", device memory" : "");
    setMsg(m);
  } else {
    char m[96]; snprintf(m, sizeof(m), "install failed: %s", errText(r)); setMsg(m);
  }
  memset(plain, 0, plainN); free(plain);
  return r;
}

bool pendingOnSd() {
  struct stat st;
  for (const char* p : PKG_CANDIDATES) if (stat(p, &st) == 0 && st.st_size > 0) return true;
  return false;
}

int installFromSd() {
  for (const char* path : PKG_CANDIDATES) {
    uint8_t* buf; size_t n;
    struct stat st;
    if (stat(path, &st) != 0) continue;
    if (!readFile(path, buf, n, MAX_PKG)) {
      setMsg("install: cannot read the package on the card (renamed to .bad)");
      char bad[64]; snprintf(bad, sizeof(bad), "%s.bad", path); remove(bad); if (rename(path, bad) != 0) remove(path);
      return E_SIZE;
    }
    int r = installBuffer(buf, n);
    free(buf);
    if (r == OK) remove(path);
    else if (r != E_NOKEY) {                          // never retried by itself: rename so the card is checked once
      char bad[64]; snprintf(bad, sizeof(bad), "%s.bad", path); remove(bad);
      if (rename(path, bad) != 0) remove(path);
    }
    return r;
  }
  return NONE;
}

bool loadLocked();
bool load() { instLock(); bool r = loadLocked(); instUnlock(); return r; }   // the server task and loop() both call it
bool loadLocked() {
  if (loaded()) return true;
  uint8_t* pay = nullptr; size_t pn = 0; uint32_t ver = 0;
  int r = sdMounted() ? openSx(pay, pn, ver) : NONE;
  if (r != OK && r != NONE && r != E_NOKEY) setMsg("panel on the card cannot be opened");
  checkFlash();
  if (r == OK && ver >= s_fver) {
    uint32_t v = ver;
    if (!adopt(pay, pn)) { setMsg("panel on the card is broken"); return false; }
    s_installed = true; s_checked = true; s_ver = v; s_built = s_lbuilt; s_lver = v; s_from = 1;
    return true;
  }
  free(pay);
  if (!s_fver) return false;
  uint8_t* pkg; size_t n;
  if (!flashPkg(pkg, n)) return false;
  uint8_t* plain; size_t plainN; uint32_t fv, fb; int files;
  int e = openPkg(pkg, n, plain, plainN, fv, fb, files);
  free(pkg);
  if (e != OK) return false;
  size_t q = plainN - 68;
  uint8_t* p2 = bigAlloc(q);
  if (p2) memcpy(p2, plain + 68, q);
  memset(plain, 0, plainN); free(plain);
  if (!p2 || !adopt(p2, q)) return false;
  s_lver = fv; s_from = 2;
  return true;
}

void unload() {
  for (;;) { lock(); if (!s_readers) break; unlock(); delayMs(20); }
  free(s_data); free(s_ent); s_data = nullptr; s_ent = nullptr; s_n = 0; s_dataN = 0; s_lver = 0; s_from = 0;
  unlock();
}
void init() {
#ifndef SEC_HOST
  if (!s_mtx) s_mtx = xSemaphoreCreateMutex();
  if (!s_inst) s_inst = xSemaphoreCreateMutex();
#endif
}

bool loaded() { return s_data != nullptr; }
bool installed() { instLock(); checkInstalled(); checkFlash(); bool r = s_installed || s_fver; instUnlock(); return r; }
bool onSd() { instLock(); checkInstalled(); bool r = s_installed; instUnlock(); return r; }
uint32_t flashVersion() { instLock(); checkFlash(); uint32_t r = s_fver; instUnlock(); return r; }
uint32_t version() {
  if (s_lver) return s_lver;
  instLock(); checkInstalled(); checkFlash();
  uint32_t r = s_installed && s_ver > s_fver ? s_ver : s_fver;
  instUnlock();
  return r;
}
uint32_t built() { if (s_lver) return s_lbuilt; return s_installed ? s_built : s_fbuilt; }
int source() { return s_from; }
const char* lastMsg() { return s_msg; }

bool find(const char* path, File& f) {
  lock();
  if (!s_data) { unlock(); return false; }
  while (*path == '/') path++;
  if (!*path) path = "index.html";
  for (int i = 0; i < s_n; i++) {
    if (strcmp(s_ent[i].path, path) == 0) {
      f.path = s_ent[i].path; f.mime = s_ent[i].mime; f.gz = s_ent[i].gz;
      f.data = s_data + s_ent[i].off; f.len = s_ent[i].len; f.idx = i; f.built = s_lbuilt;
      s_readers++;
      unlock();
      return true;                                   // pinned until release()
    }
  }
  unlock();
  return false;
}
void release() { lock(); if (s_readers > 0) s_readers--; unlock(); }

}  // namespace webpkg
