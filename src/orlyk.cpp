// ============================================================
//  orlyk.cpp  -  ORLYK on the device (see orlyk.h)
// ============================================================
#include "orlyk.h"
#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <Preferences.h>
#include <esp_heap_caps.h>
#include "psstack.h"
#include <time.h>
#include <new>
#include <atomic>
#include "wifinet.h"
#include "vault.h"
#include "phonelink.h"

extern const uint8_t SN_BUNDLE_START[] asm("_binary_data_x509_crt_bundle_bin_start");   // board_build.embed_files
extern const uint8_t SN_BUNDLE_END[]   asm("_binary_data_x509_crt_bundle_bin_end");

namespace orlyk {
namespace {

const char* PATH = "/sdcard/sich/orlyk.sx";             // sealed to this device (vault)
constexpr uint32_t SAVE_IDLE_MS = 30000;                  // received-only changes: saved at most this often

sn::Engine* s_e = nullptr;
SemaphoreHandle_t s_mx = nullptr;
volatile bool s_on = false;
char s_relay[96] = "";
int  s_pace = 5;
volatile Link s_link = L_OFF;
char s_err[64] = "";
std::atomic<uint32_t> s_seq{1};
bool s_storeOk = false;
uint32_t s_saveT = 0;
uint8_t* s_blob = nullptr; size_t s_blobN = 0;
// Without an SD card the files live on the internal flash, and this module's task has its stack in PSRAM:
// such a task must never write the flash (the cache is off meanwhile, the stack unreachable -> crash).
// So the task never seals itself: it asks the main loop (internal stack, orlyk::tick) and waits.
volatile bool s_saveReq = false, s_saveRes = false;
SemaphoreHandle_t s_saveDone = nullptr;

void loadPrefs() {
  Preferences p; p.begin("orlyk", true);
  s_on = p.getBool("on", false);
  String r = p.getString("relay", DEFAULT_RELAY); snprintf(s_relay, sizeof(s_relay), "%s", r.c_str());
  s_pace = p.getUChar("pace", 5); if (s_pace != 5 && s_pace != 15 && s_pace != 30) s_pace = 5;
  p.end();
}
void savePrefs() {
  Preferences p; p.begin("orlyk", false);
  p.putBool("on", s_on); p.putString("relay", s_relay); p.putUChar("pace", (uint8_t)s_pace);
  p.end();
}

// seal the engine state to the card; called with the mutex held
bool saveLocked() {
  if (!s_blob) return false;
  size_t n = s_e->save(s_blob, s_blobN);
  bool ok = n && vault::seal(PATH, s_blob, n);
  memset(s_blob, 0, s_blobN);
  s_storeOk = ok; s_saveT = millis();
  return ok;
}

void setErr(const char* e) { snprintf(s_err, sizeof(s_err), "%s", e); }

// from the task: the main loop seals the state now; true = it is on the card / flash
bool saveByLoop(uint32_t waitMs) {
  xSemaphoreTake(s_saveDone, 0);                            // a stale answer (an earlier request that was not waited for)
  s_saveReq = true;
  if (xSemaphoreTake(s_saveDone, pdMS_TO_TICKS(waitMs)) != pdTRUE) return false;
  return s_saveRes;
}

void task(void*) {
  static uint8_t req[sn::REQ_SIZE], resp[sn::RESP_SIZE];
  NetworkClientSecure cli;
  cli.setCACertBundle(SN_BUNDLE_START, SN_BUNDLE_END - SN_BUNDLE_START);   // the relay's certificate is checked
  HTTPClient http;
  bool open = false;
  char url[112] = "";
  for (;;) {
    uint32_t t0 = millis();
    if (!s_on) { s_link = L_OFF; if (open) { http.end(); open = false; } vTaskDelay(pdMS_TO_TICKS(500)); continue; }
    bool wifi = wifinet::isConnected(), phone = !wifi && phonelink::netReady();   // Wi-Fi first; else the paired phone (Bluetooth)
    if (!wifi && !phone) { s_link = L_NO_WIFI; if (open) { http.end(); open = false; } vTaskDelay(pdMS_TO_TICKS(1000)); continue; }
    // build the request; a new frame never leaves before the state that made it is sealed
    bool stored;
    xSemaphoreTake(s_mx, portMAX_DELAY);
    s_e->nowMs = millis(); time_t now = time(nullptr); s_e->unixNow = now > 1600000000 ? (uint32_t)now : 0;
    s_e->buildRequest(req);
    bool dirty = s_e->dirty();
    xSemaphoreGive(s_mx);
    stored = !dirty || saveByLoop(5000);                        // sealed by the main loop (see s_saveReq)
    if (!stored) { s_link = L_NO_STORE; setErr("no card / flash to keep the keys"); }
    if (phone) {                                                    // the same exchange, carried by the phone app
      if (open) { http.end(); open = false; }
      if (s_link != L_PHONE && s_link != L_NO_STORE) s_link = L_CONNECTING;
      int code = phonelink::netExchange(s_relay, req, sizeof(req), resp, sizeof(resp), 12000);
      bool ok = false;
      if (code == 200) {
        xSemaphoreTake(s_mx, portMAX_DELAY);
        s_e->nowMs = millis();
        ok = s_e->takeResponse(resp, sizeof(resp));
        if (s_e->dirty() && millis() - s_saveT >= SAVE_IDLE_MS) s_saveReq = true;   // the main loop seals it
        xSemaphoreGive(s_mx);
      }
      if (ok) { if (stored) s_link = L_PHONE; s_err[0] = 0; }
      else {
        s_link = L_ERROR;
        if (code == 429) setErr("relay: too many requests");
        else if (code > 0) { char e[40]; snprintf(e, sizeof(e), "relay answered %d (via phone)", code); setErr(e); }
        else setErr("the phone did not answer (no internet on it?)");
      }
      s_seq++;
      uint32_t spent = millis() - t0, every = (uint32_t)s_pace * 1000;
      vTaskDelay(pdMS_TO_TICKS(spent < every ? every - spent : 100));
      continue;
    }
    // one exchange
    char want[112]; snprintf(want, sizeof(want), "%s/v1/x", s_relay);
    if (!open || strcmp(want, url)) {
      if (open) http.end();
      snprintf(url, sizeof(url), "%s", want);
      http.setReuse(true); http.useHTTP10(true); http.setTimeout(8000); http.setConnectTimeout(8000);
      http.setUserAgent("SICH");                                    // the same for every device
      open = http.begin(cli, url);
      if (!open) { s_link = L_ERROR; setErr("bad relay address"); vTaskDelay(pdMS_TO_TICKS(5000)); continue; }
    }
    if (s_link != L_ONLINE && s_link != L_NO_STORE) s_link = L_CONNECTING;
    http.addHeader("Content-Type", "application/octet-stream");
    int code = http.POST(req, sizeof(req));
    bool ok = false;
    if (code == 200 && http.getSize() == (int)sizeof(resp)) {
      NetworkClient* st = http.getStreamPtr();
      size_t got = 0; uint32_t tr = millis();
      while (got < sizeof(resp) && millis() - tr < 8000) { int a = st->available(); if (a > 0) got += st->readBytes(resp + got, sizeof(resp) - got); else vTaskDelay(2); }
      if (got == sizeof(resp)) {
        xSemaphoreTake(s_mx, portMAX_DELAY);
        s_e->nowMs = millis();
        ok = s_e->takeResponse(resp, sizeof(resp));
        if (s_e->dirty() && millis() - s_saveT >= SAVE_IDLE_MS) s_saveReq = true;   // the main loop seals it
        xSemaphoreGive(s_mx);
      }
    }
    if (ok) { if (stored) s_link = L_ONLINE; s_err[0] = 0; }
    else {
      s_link = L_ERROR;
      if (code == 429) setErr("relay: too many requests");
      else if (code > 0) { char e[40]; snprintf(e, sizeof(e), "relay answered %d", code); setErr(e); }
      else setErr(code == HTTPC_ERROR_CONNECTION_REFUSED ? "relay not reachable" : "network / TLS error");
      http.end(); open = false;
    }
    s_seq++;
    uint32_t spent = millis() - t0, every = (uint32_t)s_pace * 1000;
    vTaskDelay(pdMS_TO_TICKS(spent < every ? every - spent : 100));
  }
}

}  // namespace

void begin() {
  if (s_e) return;
  loadPrefs();
  s_mx = xSemaphoreCreateMutex();
  s_saveDone = xSemaphoreCreateBinary();
  void* m = heap_caps_malloc(sizeof(sn::Engine), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!m) { setErr("no memory"); return; }
  s_e = new (m) sn::Engine();
  s_blobN = s_e->stateSize();
  s_blob = (uint8_t*)heap_caps_malloc(s_blobN, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  uint8_t* st = nullptr; size_t n = 0;
  bool loaded = vault::open(PATH, st, n) && s_e->load(st, n);
  if (st) { memset(st, 0, n); free(st); }
  if (!loaded) { s_e->fresh(); s_e->nowMs = millis(); }
  xSemaphoreTake(s_mx, portMAX_DELAY); s_storeOk = saveLocked(); xSemaphoreGive(s_mx);
  Serial.printf("ORLYK: %s, %d contacts, %s, relay %s\n", loaded ? "state loaded" : "new identity", s_e->contactCount(),
                s_storeOk ? "sealed on the card" : "NOT STORED (no card / key)", s_relay);
  taskInPsram(task, "orlyk", 16384, nullptr, 1, nullptr, 0);   // TLS + the ratchet want stack; in PSRAM (saves go through tick())
}

bool ready() { return s_e != nullptr; }
bool isOn() { return s_on; }
void setOn(bool on) { s_on = on; savePrefs(); s_seq++; }
const char* relay() { return s_relay; }
bool setRelay(const char* url) {
  if (!url || strncmp(url, "https://", 8) || strlen(url) < 12 || strlen(url) >= sizeof(s_relay)) return false;
  snprintf(s_relay, sizeof(s_relay), "%s", url);
  size_t l = strlen(s_relay); while (l && s_relay[l - 1] == '/') s_relay[--l] = 0;
  savePrefs(); s_seq++; return true;
}
int  pace() { return s_pace; }
void setPace(int s) { if (s == 5 || s == 15 || s == 30) { s_pace = s; savePrefs(); s_seq++; } }
// main loop: the task asked for the state to be sealed (it may not write the flash itself)
void tick() {
  if (!s_saveReq || !s_e) return;
  xSemaphoreTake(s_mx, portMAX_DELAY);
  bool ok = s_e->dirty() ? saveLocked() : s_storeOk;
  xSemaphoreGive(s_mx);
  s_saveRes = ok; s_saveReq = false;
  xSemaphoreGive(s_saveDone);
}

Link link() { return s_link; }
const char* linkError() { return s_err; }
uint32_t seq() { uint32_t e = 0; if (s_e && s_mx) { xSemaphoreTake(s_mx, portMAX_DELAY); e = s_e->seq(); xSemaphoreGive(s_mx); } return s_seq + e; }

Lock::Lock() : e(*s_e) {
  xSemaphoreTake(s_mx, portMAX_DELAY);
  e.nowMs = millis(); time_t now = time(nullptr); e.unixNow = now > 1600000000 ? (uint32_t)now : 0;
}
Lock::~Lock() {
  if (e.dirty()) saveLocked();          // a contact / a message changed here: on the card at once
  xSemaphoreGive(s_mx);
}

}  // namespace orlyk
