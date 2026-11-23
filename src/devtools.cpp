// ============================================================
//  devtools.cpp  -  see devtools.h
// ============================================================
#include "devtools.h"
#include <Arduino.h>
#include <Preferences.h>
#include <WiFi.h>
#include <BLEDevice.h>
#include <BLEScan.h>
#include <BLEAdvertisedDevice.h>
#include <esp_heap_caps.h>
#include <sys/stat.h>
#include <time.h>
#include "mbedtls/md.h"
#include "lora_mesh.h"
#include <esp_rom_crc.h>
#include <esp_partition.h>
#include "webpkg.h"
#include <esp_heap_caps.h>
#include "gps.h"
#include "sdcard.h"
#include "vault.h"
#include "wifinet.h"

// ---------------------------------------------------------------- maker names (vendors.bin in flash)
// The IEEE OUI list + Bluetooth company ids (620 KB) are not in the firmware: they sit in their own
// flash area (webpkg::VENDOR_SLOT, 0x920000), written by the web flasher with the firmware or from
// VS Code ("Upload maker names"), so app updates stay small. If that area is empty (or older) and
// the card has sich/vendors.bin, that file is used and copied into the flash once, in the background.
// Read into PSRAM the first time a scanner needs a name. Nothing at all: the scanners show addresses.
namespace vendordb {
uint8_t* s_buf = nullptr;
uint32_t OUI_N = 0, COMP_N = 0, NAME_N = 0, NAMES_N = 0;
const uint32_t* OUI_KEY = nullptr; const uint16_t* OUI_NAME = nullptr;
const uint16_t* COMP_KEY = nullptr; const uint16_t* COMP_NAME = nullptr;
const uint32_t* NAME_OFF = nullptr; const char* NAMES = nullptr;
uint32_t s_tried = 0;                 // last load attempt (nothing found: looked for again after 15 s)
const char* s_why = "not loaded yet";
const char* s_from = "";
volatile bool s_copying = false;

const esp_partition_t* part() { return esp_partition_find_first(ESP_PARTITION_TYPE_DATA, ESP_PARTITION_SUBTYPE_DATA_SPIFFS, nullptr); }
// size of a vendors.bin from its 24-byte header, 0 = not one
uint32_t sizeOf(const uint8_t* h) {
  if (memcmp(h, "SICHVND1", 8)) return 0;
  uint32_t v[4]; memcpy(v, h + 8, 16);
  uint64_t n = 8 + 16 + (uint64_t)v[0] * 6 + (uint64_t)v[1] * 4 + (uint64_t)v[2] * 4 + v[3] + 4;
  return n <= webpkg::VENDOR_MAX ? (uint32_t)n : 0;
}
bool valid(const uint8_t* b, uint32_t n) {
  uint32_t crc; memcpy(&crc, b + n - 4, 4);
  return n > 28 && sizeOf(b) == n && esp_rom_crc32_le(0, b, n - 4) == crc;
}
uint32_t flashCrc() {                                            // the CRC of the copy in flash, 0 = none
  const esp_partition_t* p = part(); uint8_t h[24];
  if (!p || esp_partition_read(p, webpkg::VENDOR_SLOT, h, 24) != ESP_OK) return 0;
  uint32_t n = sizeOf(h), c = 0;
  if (!n || esp_partition_read(p, webpkg::VENDOR_SLOT + n - 4, &c, 4) != ESP_OK) return 0;
  return c;
}
uint8_t* fromFlash(uint32_t& n) {
  const esp_partition_t* p = part(); uint8_t h[24]; n = 0;
  if (!p || esp_partition_read(p, webpkg::VENDOR_SLOT, h, 24) != ESP_OK || !(n = sizeOf(h))) return nullptr;
  uint8_t* b = (uint8_t*)heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!b) { s_why = "no memory for the maker names"; return nullptr; }
  if (esp_partition_read(p, webpkg::VENDOR_SLOT, b, n) != ESP_OK || !valid(b, n)) { heap_caps_free(b); s_why = "the maker names in flash are damaged"; return nullptr; }
  return b;
}
uint8_t* fromCard(uint32_t& n, uint32_t* crcOnly = nullptr) {
  n = 0;
  if (sdcard::state() != sdcard::MOUNTED) return nullptr;
  FILE* f = fopen("/sdcard/sich/vendors.bin", "rb");
  if (!f) return nullptr;
  fseek(f, 0, SEEK_END); long len = ftell(f);
  if (crcOnly) {                                                 // just its CRC (the last 4 bytes)
    *crcOnly = 0; if (len > 28) { fseek(f, len - 4, SEEK_SET); if (fread(crcOnly, 1, 4, f) != 4) *crcOnly = 0; }
    fclose(f); return nullptr;
  }
  fseek(f, 0, SEEK_SET);
  uint8_t* b = (len > 28 && len <= (long)webpkg::VENDOR_MAX) ? (uint8_t*)heap_caps_malloc(len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) : nullptr;
  bool ok = b && fread(b, 1, len, f) == (size_t)len && valid(b, len);
  fclose(f);
  if (!ok) { if (b) heap_caps_free(b); s_why = "sich/vendors.bin on the card is damaged"; return nullptr; }
  n = len; return b;
}
void copyTask(void*) {                                           // card -> flash, once (the buffer stays in use)
  const esp_partition_t* p = part();
  uint32_t n = sizeOf(s_buf), er = (n + 4095) & ~4095u;
  bool ok = p && esp_partition_erase_range(p, webpkg::VENDOR_SLOT, er) == ESP_OK &&
            esp_partition_write(p, webpkg::VENDOR_SLOT, s_buf, n) == ESP_OK;
  Serial.printf("Maker names: %s\n", ok ? "copied from the card into the flash" : "could not be written to the flash");
  if (ok) s_from = "flash";
  s_copying = false;
  vTaskDelete(nullptr);
}
void use(uint8_t* b) {
  uint32_t h[4]; memcpy(h, b + 8, 16);
  OUI_N = h[0]; COMP_N = h[1]; NAME_N = h[2]; NAMES_N = h[3];
  const uint8_t* p = b + 24;                                     // all arrays sit on 2/4-byte boundaries
  OUI_KEY = (const uint32_t*)p;   p += OUI_N * 4;
  OUI_NAME = (const uint16_t*)p;  p += OUI_N * 2;
  COMP_KEY = (const uint16_t*)p;  p += COMP_N * 2;
  COMP_NAME = (const uint16_t*)p; p += COMP_N * 2;
  NAME_OFF = (const uint32_t*)p;  p += NAME_N * 4;
  NAMES = (const char*)p;
  s_buf = b; s_why = "";
  Serial.printf("Maker names: %u OUIs, %u Bluetooth companies (%s)\n", (unsigned)OUI_N, (unsigned)COMP_N, s_from);
}

bool load() {
  if (s_buf) return true;
  if (s_tried && millis() - s_tried < 15000) return false;
  s_tried = millis(); if (!s_tried) s_tried = 1;
  uint32_t n, fc = flashCrc(), cc = 0;
  fromCard(n, &cc);                                              // a file on the card that differs from the flash copy wins
  if (cc && cc != fc) {
    uint8_t* b = fromCard(n);
    if (b) {
      s_from = "card"; use(b);
      s_copying = true;
      if (xTaskCreatePinnedToCore(copyTask, "vendcopy", 4096, nullptr, 1, nullptr, 0) != pdPASS) s_copying = false;
      return true;
    }
  }
  if (uint8_t* b = fromFlash(n)) { s_from = "flash"; use(b); return true; }
  if (cc) if (uint8_t* b = fromCard(n)) {                       // the flash copy is damaged, the card has one
    s_from = "card"; use(b);
    s_copying = true;
    if (xTaskCreatePinnedToCore(copyTask, "vendcopy", 4096, nullptr, 1, nullptr, 0) != pdPASS) s_copying = false;
    return true;
  }
  if (!fc && !cc) s_why = "no maker list in flash";
  return false;
}
const char* name(uint32_t i) { return i < NAME_N && NAME_OFF[i] < NAMES_N ? NAMES + NAME_OFF[i] : nullptr; }
}  // namespace vendordb

namespace dev {
namespace {

// ================================================================ Wi-Fi scan
constexpr int AP_MAX = 48;
Ap*      s_ap = nullptr; int s_apN = 0;
int      s_wState = 0;
uint32_t s_wT0 = 0;
bool     s_wTurnedOn = false;
const char* s_wErr = "";

const char* authName(int a) {
  switch (a) {
    case WIFI_AUTH_OPEN:            return "OPEN";
    case WIFI_AUTH_WEP:             return "WEP";
    case WIFI_AUTH_WPA_PSK:         return "WPA";
    case WIFI_AUTH_WPA2_PSK:        return "WPA2";
    case WIFI_AUTH_WPA_WPA2_PSK:    return "WPA/2";
    case WIFI_AUTH_WPA2_ENTERPRISE: return "WPA2-E";
    case WIFI_AUTH_WPA3_PSK:        return "WPA3";
    case WIFI_AUTH_WPA2_WPA3_PSK:   return "WPA2/3";
    case WIFI_AUTH_WAPI_PSK:        return "WAPI";
    case WIFI_AUTH_OWE:             return "OWE";
    default:                        return "?";
  }
}
void wifiFinish() {
  bool wanted = wifinet::isEnabled() || wifinet::portalActive();     // what the rest of the firmware wants now
  if (s_wTurnedOn && !wanted) WiFi.mode(WIFI_OFF);
  else if (wifinet::isEnabled() && !wifinet::portalActive() && !wifinet::isConnected()) wifinet::setEnabled(true);   // back to connecting
  s_wTurnedOn = false;
}
extern volatile int s_bState;
// bringing the C6 Wi-Fi up can take seconds: never in the UI loop
void wifiStartTask(void*) {
  bool ok = true;
  if (WiFi.getMode() == WIFI_OFF) {
    if (!WiFi.mode(WIFI_STA)) { s_wErr = "Wi-Fi did not start"; ok = false; }
    else s_wTurnedOn = true;
  } else if (!wifinet::isConnected()) WiFi.disconnect(false, false);   // stop the connect attempts so the scan can run
  if (ok) {
    int r = WiFi.scanNetworks(true, true, true, 150);                 // async, hidden too, passive (no probe requests)
    if (r == WIFI_SCAN_FAILED) { s_wErr = "scan failed (Wi-Fi busy?)"; ok = false; }
  }
  s_wT0 = millis();
  s_wState = ok ? 1 : -2;                                             // -2: failed, the loop restores the state
  vTaskDelete(nullptr);
}
void wifiTick() {
  if (s_wState == -2) { s_wState = -1; wifiFinish(); return; }
  if (s_wState != 1) return;
  int n = WiFi.scanComplete();
  if (n == WIFI_SCAN_RUNNING) {
    if (millis() - s_wT0 > 20000) { s_wState = -1; s_wErr = "scan timed out"; WiFi.scanDelete(); wifiFinish(); }
    return;
  }
  if (n < 0) { s_wState = -1; s_wErr = "scan failed (Wi-Fi busy?)"; wifiFinish(); return; }
  if (!s_ap) s_ap = (Ap*)heap_caps_malloc(sizeof(Ap) * AP_MAX, MALLOC_CAP_SPIRAM);
  s_apN = 0;
  for (int i = 0; s_ap && i < n && s_apN < AP_MAX; i++) {
    const wifi_ap_record_t* r = (const wifi_ap_record_t*)WiFi.getScanInfoByIndex(i);
    if (!r) continue;
    Ap& a = s_ap[s_apN++];
    memset(&a, 0, sizeof(a));
    memcpy(a.ssid, r->ssid, 32); a.ssid[32] = 0;
    memcpy(a.bssid, r->bssid, 6);
    a.rssi = r->rssi; a.ch = r->primary;
    a.width = r->second == WIFI_SECOND_CHAN_NONE ? 20 : 40;
    a.sec = authName(r->authmode); a.open = r->authmode == WIFI_AUTH_OPEN;
    a.hidden = a.ssid[0] == 0;
    snprintf(a.phy, sizeof(a.phy), "%s%s%s%s", r->phy_11b ? "b/" : "", r->phy_11g ? "g/" : "", r->phy_11n ? "n/" : "", r->phy_11ax ? "ax/" : "");
    size_t pl = strlen(a.phy); if (pl) a.phy[pl - 1] = 0;
  }
  WiFi.scanDelete();
  for (int i = 1; i < s_apN; i++) { Ap t = s_ap[i]; int j = i - 1; while (j >= 0 && s_ap[j].rssi < t.rssi) { s_ap[j + 1] = s_ap[j]; j--; } s_ap[j + 1] = t; }
  s_wState = 2;
  wifiFinish();
}

// ================================================================ BLE scan
constexpr int BLE_MAX = 64;
Ble*     s_ble = nullptr; int s_bleN = 0;
int16_t  s_bleOrder[BLE_MAX]; int s_bleOrdN = 0; uint32_t s_bleSortT = 0;
SemaphoreHandle_t s_bleMtx = nullptr;
volatile int s_bState = 0;
volatile bool s_bIgnoreDone = false;          // a scan stopped by the watchdog: its late "done" is not the next scan's
volatile bool s_bleInitDone = false, s_bleInitStarted = false;
uint32_t s_bT0 = 0; int s_bSec = 12;
const char* s_bErr = "";

bool parseMac(const String& s, uint8_t* m) {
  unsigned v[6];
  if (sscanf(s.c_str(), "%x:%x:%x:%x:%x:%x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6) return false;
  for (int i = 0; i < 6; i++) m[i] = (uint8_t)v[i];
  return true;
}
uint8_t kindOf(const Ble& b, const uint8_t* mfg, int mfgN) {
  if (b.hasCompany && b.company == 0x004C && mfgN >= 4 && mfg[2] == 0x02 && mfg[3] == 0x15) return 5;   // iBeacon
  for (int i = 0; i < b.svcN; i++) {
    if (b.svc[i] == 0xFEAA) return 5;                                   // Eddystone
    if (b.svc[i] == 0xFEED || b.svc[i] == 0xFD84) return 6;            // Tile
  }
  if (b.hasAppearance) {
    int c = b.appearance >> 6;
    if (c == 1) return 1;
    if (c == 2) return 2;
    if (c == 3) return 3;
    if (c == 33 || c == 34 || c == 37) return 4;
    if (c == 8 || c == 9) return 6;
    if (c == 15) return 8;
    if (c == 12 || c == 13 || c == 14 || c == 16 || c == 21 || c == 49) return 7;
  }
  return 0;
}
class BleCb : public BLEAdvertisedDeviceCallbacks {
  void onResult(BLEAdvertisedDevice d) override {
    uint8_t mac[6];
    if (!s_ble || !parseMac(d.getAddress().toString(), mac)) return;
    String mfg = d.haveManufacturerData() ? d.getManufacturerData() : String();
    xSemaphoreTake(s_bleMtx, portMAX_DELAY);
    Ble* b = nullptr;
    for (int i = 0; i < s_bleN; i++) if (!memcmp(s_ble[i].mac, mac, 6)) { b = &s_ble[i]; break; }
    if (!b && s_bleN < BLE_MAX) { b = &s_ble[s_bleN++]; memset(b, 0, sizeof(*b)); memcpy(b->mac, mac, 6); b->first = millis(); }
    if (b) {
      b->rnd = d.getAddressType() == 1;                                // BLE_ADDR_RANDOM
      b->rssi = (int8_t)d.getRSSI(); b->last = millis(); if (b->advN < 65535) b->advN++;
      if (d.haveName() && d.getName().length()) snprintf(b->name, sizeof(b->name), "%s", d.getName().c_str());
      if (d.haveTXPower()) { b->txp = d.getTXPower(); b->hasTx = true; }
      if (mfg.length() >= 2) { b->company = (uint8_t)mfg[0] | ((uint8_t)mfg[1] << 8); b->hasCompany = true; }
      if (d.haveAppearance()) { b->appearance = d.getAppearance(); b->hasAppearance = true; }
      b->connectable = d.isConnectable();
      if (d.haveServiceUUID()) {
        b->svcN = 0;
        for (int i = 0; i < d.getServiceUUIDCount() && b->svcN < 4; i++) {
          String u = d.getServiceUUID(i).toString();
          unsigned v = 0;
          if (u.length() == 36 && u.endsWith("-0000-1000-8000-00805f9b34fb") && sscanf(u.c_str() + 4, "%4x", &v) == 1) b->svc[b->svcN++] = (uint16_t)v;
          else if (u.length() <= 6 && sscanf(u.c_str(), "%x", &v) == 1) b->svc[b->svcN++] = (uint16_t)v;
          else b->svc[b->svcN++] = 0xFFFF;                             // a 128-bit custom service
        }
      }
      size_t pn = d.getPayloadLength(); uint8_t* pp = d.getPayload();
      if (pp && pn) { b->adN = pn < sizeof(b->ad) ? pn : sizeof(b->ad); memcpy(b->ad, pp, b->adN); }
      b->kind = kindOf(*b, (const uint8_t*)mfg.c_str(), mfg.length());
    }
    xSemaphoreGive(s_bleMtx);
  }
};
BleCb s_bleCb;
void bleInitTask(void*) {
  BLEDevice::init("");
  s_bleInitDone = true;
  vTaskDelete(nullptr);
}
void bleScanDone(BLEScanResults) { if (s_bIgnoreDone) { s_bIgnoreDone = false; return; } if (s_bState == 2) s_bState = 3; }
void bleStartScan() {
  BLEScan* sc = BLEDevice::getScan();
  if (!sc) { s_bState = -1; s_bErr = "no BLE scanner"; return; }
  sc->setAdvertisedDeviceCallbacks(&s_bleCb, true, true);   // duplicates: count adverts / interval
  sc->setActiveScan(false);                                 // listen only, no scan requests
  sc->setInterval(100); sc->setWindow(99);
  sc->clearResults();
  if (!sc->start(s_bSec, bleScanDone, false)) { s_bState = -1; s_bErr = "scan did not start"; return; }
  s_bState = 2; s_bT0 = millis();
}
void bleTick() {
  if (s_bState == 1) {
    if (s_bleInitDone) bleStartScan();
    else if (millis() - s_bT0 > 10000) { s_bState = -1; s_bErr = "Bluetooth did not start"; }
    return;
  }
  if (s_bState == 2 && millis() - s_bT0 > (uint32_t)s_bSec * 1000 + 4000) {   // the done callback never came
    BLEScan* sc = BLEDevice::getScan(); s_bIgnoreDone = true; if (sc) sc->stop();
    s_bState = 3;
  }
  if (s_bState == 3) { BLEScan* sc = BLEDevice::getScan(); if (sc) sc->clearResults(); s_bState = 4; }  // 4 = done, results freed
  if (s_ble && millis() - s_bleSortT > 400) {
    s_bleSortT = millis();
    xSemaphoreTake(s_bleMtx, portMAX_DELAY);
    s_bleOrdN = s_bleN;
    for (int i = 0; i < s_bleN; i++) s_bleOrder[i] = i;
    for (int i = 1; i < s_bleOrdN; i++) { int t = s_bleOrder[i], j = i - 1; while (j >= 0 && s_ble[s_bleOrder[j]].rssi < s_ble[t].rssi) { s_bleOrder[j + 1] = s_bleOrder[j]; j--; } s_bleOrder[j + 1] = t; }
    xSemaphoreGive(s_bleMtx);
  }
}

// ================================================================ LINK TEST
struct LinkSample { int32_t rtt; float rssi, snr, up; bool hasUp; };
LinkSample* s_lk = nullptr;
uint32_t s_lkPeer = 0; int s_lkCount = 0, s_lkSent = 0, s_lkGot = 0;
bool     s_lkRun = false, s_lkPend = false;
uint32_t s_lkNo = 0;                    // number of our outstanding ping
int      s_lkFail = 0;                  // not sent in a row
uint32_t s_lkNext = 0;
const char* s_lkErr = "";

uint32_t pingTimeout(uint32_t peer) {
  mesh::NodeInfo n; int hops = 1;
  if (mesh::nodeFind(peer, n) && n.hops != 0xFF) hops = n.hops + 1;
  uint32_t t = 3000 + 4 * mesh::airtimeMs(40) * hops;          // there and back through every relay
  return t < 5000 ? 5000 : (t > 30000 ? 30000 : t);
}
// the result of our ping (only ours: someone else may have pinged in between)
void linkResult() {
  if (!s_lkPend) return;
  uint32_t to, rtt, route[8]; int n;
  if (mesh::pingSeq() != s_lkNo) { s_lk[s_lkSent - 1].rtt = 0; s_lkPend = false; return; }   // overwritten: count as lost
  int st = mesh::pingState(to, rtt, route, n);
  if (st == 2 || st == 1) return;
  LinkSample& k = s_lk[s_lkSent - 1];
  s_lkPend = false;
  if (st == 3) { k.rtt = (int32_t)(rtt ? rtt : 1); mesh::pingSignal(k.rssi, k.snr, k.up, k.hasUp); s_lkGot++; s_lkFail = 0; s_lkNext = millis() + 1000; }
  else if (st == 5) {                                            // not sent: wait and try again, give up after 3
    k.rtt = -1; s_lkNext = millis() + 10000;
    if (++s_lkFail >= 3) { s_lkRun = false; s_lkErr = mesh::airUsedMs() >= mesh::airLimitMs() ? "airtime budget used up (duty cycle)" : "the radio did not send"; }
  } else { k.rtt = 0; s_lkFail = 0; s_lkNext = millis() + 500; }
}
void linkSend() {
  if (!s_lkRun || s_lkPend) return;
  if (s_lkSent >= s_lkCount) { s_lkRun = false; return; }
  if ((int32_t)(millis() - s_lkNext) < 0 || mesh::pingBusy()) return;
  if (!mesh::radioOk()) { s_lkRun = false; s_lkErr = "LoRa is off"; return; }
  uint32_t q = mesh::ping(s_lkPeer, pingTimeout(s_lkPeer));
  if (q) { memset(&s_lk[s_lkSent], 0, sizeof(LinkSample)); s_lkSent++; s_lkPend = true; s_lkNo = q; }
}

// ================================================================ SITE SURVEY
constexpr int SV_MAX = 1500;
constexpr uint32_t SV_EVERY = 20000;
SvPt*    s_sv = nullptr; int s_svN = 0;
bool     s_svRec = false, s_svPend = false;
uint32_t s_svNo = 0;
uint32_t s_svTarget = 0, s_svLast = 0, s_svNext = 0;
double   s_svLa = 0, s_svLo = 0; uint32_t s_svUtc = 0;
const char* s_svStatus = "";

uint32_t autoTarget() {
  double la = gps::lat(), lo = gps::lon();
  uint32_t best = 0; double bd = 1e30; int br = -999; uint32_t strong = 0;
  for (int i = 0; i < mesh::nodeAll(); i++) {
    mesh::NodeInfo n;
    if (!mesh::nodeGet(i, n) || n.ageMs > 15UL * 60 * 1000) continue;
    if (n.hasPos) {
      double dx = (n.lon - lo) * cos(la * M_PI / 180), dy = n.lat - la, d = dx * dx + dy * dy;
      if (d < bd) { bd = d; best = n.id; }
    }
    if (n.rssi > br) { br = n.rssi; strong = n.id; }
  }
  return best ? best : strong;
}
void svResult() {
  if (s_svPend) {
    uint32_t to, rtt, route[8]; int n;
    if (mesh::pingSeq() != s_svNo) { s_svPend = false; s_svNext = millis() + 2000; return; }   // overwritten: ping again soon
    int st = mesh::pingState(to, rtt, route, n);
    if (st == 1 || st == 2) return;
    s_svPend = false;
    if (st == 5) { s_svStatus = "not sent (airtime budget / radio): waiting"; return; }
    if (s_svN < SV_MAX && s_sv) {
      SvPt& p = s_sv[s_svN++];
      memset(&p, 0, sizeof(p));
      p.lat = s_svLa; p.lon = s_svLo; p.utc = s_svUtc; p.target = s_svLast; p.ok = st == 3;
      if (p.ok) { float r, s, u; bool hu; mesh::pingSignal(r, s, u, hu); p.rssi = (int16_t)lroundf(r); p.snr = s; p.up = u; p.hasUp = hu; p.rtt = rtt; }
    }
    if (s_svN >= SV_MAX) { s_svRec = false; s_svStatus = "memory full: recording stopped"; }
  }
}
void svSend() {
  if (!s_svRec || s_svPend || (int32_t)(millis() - s_svNext) < 0) return;
  if (s_lkRun) { s_svStatus = "paused while LINK TEST runs"; return; }
  if (!gps::hasFix()) { s_svStatus = "waiting for a GPS fix"; return; }
  if (!mesh::radioOk()) { s_svStatus = "LoRa is off"; return; }
  if (mesh::pingBusy()) return;
  uint32_t t = s_svTarget ? s_svTarget : autoTarget();
  if (!t) { s_svStatus = "no node to ping"; s_svNext = millis() + 5000; return; }
  s_svLa = gps::lat(); s_svLo = gps::lon(); time_t now = time(nullptr); s_svUtc = now > 1600000000 ? (uint32_t)now : 0;
  uint32_t q = mesh::ping(t, pingTimeout(t) < 10000 ? pingTimeout(t) : 10000);
  if (q) { s_svLast = t; s_svPend = true; s_svNo = q; s_svStatus = ""; s_svNext = millis() + SV_EVERY; }
}

}  // namespace

// ================================================================ public
// the developer tools: a switch kept in NVS, turned on only on the device itself (7 presses on ABOUT + confirm)
static bool s_devOn = false;
void begin() {
  s_bleMtx = xSemaphoreCreateMutex();
  Preferences p; p.begin("dev", true); s_devOn = p.getBool("on", false); p.end();
}
void tick() {
  wifiTick(); bleTick();
  linkResult(); svResult();             // every finished ping goes to its owner first,
  linkSend(); svSend();                 // then the next one (one ping on the air at a time)
}

static void saveDev() { Preferences p; p.begin("dev", false); p.putBool("on", s_devOn); p.end(); }
bool unlocked() { return s_devOn; }
void unlock() { s_devOn = true; saveDev(); }
void lock() {
  linkStop(); svRec(false);
  s_devOn = false; saveDev();
}

const char* ouiVendor(const uint8_t m[6]) {
  if (m[0] & 0x02) return nullptr;                               // locally administered (random) address
  if (!vendordb::load()) return nullptr;
  uint32_t k = ((uint32_t)m[0] << 16) | ((uint32_t)m[1] << 8) | m[2];
  int lo = 0, hi = vendordb::OUI_N - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2; uint32_t v = vendordb::OUI_KEY[mid];
    if (v == k) return vendordb::name(vendordb::OUI_NAME[mid]);
    if (v < k) lo = mid + 1; else hi = mid - 1;
  }
  return nullptr;
}
const char* btCompany(uint16_t id) {
  if (!vendordb::load()) return nullptr;
  int lo = 0, hi = vendordb::COMP_N - 1;
  while (lo <= hi) {
    int mid = (lo + hi) / 2; uint16_t v = vendordb::COMP_KEY[mid];
    if (v == id) return vendordb::name(vendordb::COMP_NAME[mid]);
    if (v < id) lo = mid + 1; else hi = mid - 1;
  }
  return nullptr;
}
const char* vendorsWhy() { vendordb::load(); return vendordb::s_why; }

bool wifiScanStart() {
  if (s_wState == 1 || s_wState == 3) return true;
  s_wErr = ""; s_wTurnedOn = false;
  if (wifinet::portalActive()) { s_wState = -1; s_wErr = "the Wi-Fi portal is running"; return false; }
  if (s_bState == 1) { s_wState = -1; s_wErr = "Bluetooth is starting: try again"; return false; }
  s_wState = 3; s_wT0 = millis();
  if (xTaskCreatePinnedToCore(wifiStartTask, "wifiscan", 6144, nullptr, 2, nullptr, 1) != pdPASS) { s_wState = -1; s_wErr = "no memory"; return false; }
  return true;
}
int wifiScanState() { return s_wState == -2 ? 3 : s_wState; }
const char* wifiError() { return s_wErr; }
uint32_t wifiScanMs() { return millis() - s_wT0; }
int wifiCount() { return s_wState == 2 ? s_apN : 0; }
bool wifiGet(int i, Ap& out) { if (s_wState != 2 || i < 0 || i >= s_apN) return false; out = s_ap[i]; return true; }

bool bleScanStart(int seconds) {
  if (s_bState == 1 || s_bState == 2) return true;
  s_bErr = ""; s_bSec = seconds < 3 ? 3 : seconds;
  if (s_wState == 3 || s_wState == -2) { s_bState = -1; s_bErr = "Wi-Fi is starting: try again"; return false; }
  if (!s_ble) s_ble = (Ble*)heap_caps_malloc(sizeof(Ble) * BLE_MAX, MALLOC_CAP_SPIRAM);
  if (!s_ble || !s_bleMtx) { s_bState = -1; s_bErr = "no memory"; return false; }
  xSemaphoreTake(s_bleMtx, portMAX_DELAY); s_bleN = 0; s_bleOrdN = 0; xSemaphoreGive(s_bleMtx);
  s_bT0 = millis();
  if (!s_bleInitStarted) {
    s_bleInitStarted = true;
    if (xTaskCreatePinnedToCore(bleInitTask, "bleinit", 8192, nullptr, 3, nullptr, 1) != pdPASS) { s_bState = -1; s_bErr = "no memory for BLE"; return false; }
    s_bState = 1;
    return true;
  }
  if (!s_bleInitDone) { s_bState = -1; s_bErr = "Bluetooth did not start"; return false; }
  bleStartScan();
  return s_bState == 2;
}
int bleScanState() { return s_bState == 4 ? 3 : s_bState; }
const char* bleError() { return s_bErr; }
uint32_t bleScanMs() { return millis() - s_bT0; }
int bleScanSeconds() { return s_bSec; }
int bleCount() { return s_bleOrdN; }
bool bleGet(int i, Ble& out) {
  if (!s_ble || i < 0 || i >= s_bleOrdN) return false;
  xSemaphoreTake(s_bleMtx, portMAX_DELAY); out = s_ble[s_bleOrder[i]]; xSemaphoreGive(s_bleMtx);
  return true;
}

void linkStart(uint32_t peer, int count) {
  if (!s_lk) s_lk = (LinkSample*)heap_caps_calloc(LINK_N, sizeof(LinkSample), MALLOC_CAP_SPIRAM);
  if (!s_lk || !peer) return;
  s_lkPeer = peer; s_lkCount = count < 1 ? 1 : (count > LINK_N ? LINK_N : count);
  s_lkSent = s_lkGot = 0; s_lkPend = false; s_lkFail = 0; s_lkErr = ""; s_lkNext = millis(); s_lkRun = true;
}
void linkStop() { s_lkRun = false; s_lkPend = false; }
bool linkRunning() { return s_lkRun; }
uint32_t linkPeer() { return s_lkPeer; }
int linkCount() { return s_lkCount; }
int linkSent() { return s_lkSent; }
int linkGot() { return s_lkGot; }
bool linkWaiting() { return s_lkPend; }
int linkRtt(int i) { return (s_lk && i >= 0 && i < s_lkSent && !(s_lkPend && i == s_lkSent - 1)) ? s_lk[i].rtt : 0; }
float linkRssi(int i) { return s_lk && i >= 0 && i < s_lkSent ? s_lk[i].rssi : 0; }
float linkSnr(int i)  { return s_lk && i >= 0 && i < s_lkSent ? s_lk[i].snr : 0; }
float linkUp(int i)   { return s_lk && i >= 0 && i < s_lkSent ? s_lk[i].up : 0; }
bool linkHasUp(int i) { return s_lk && i >= 0 && i < s_lkSent && s_lk[i].hasUp; }
const char* linkError() { return s_lkErr; }

void svRec(bool on) {
  if (on) {
    if (!s_sv) s_sv = (SvPt*)heap_caps_malloc(sizeof(SvPt) * SV_MAX, MALLOC_CAP_SPIRAM);
    if (!s_sv) { s_svStatus = "no memory"; return; }
    s_svNext = millis(); s_svStatus = "";
  } else {
    s_svPend = false;
  }
  s_svRec = on;
}
bool svRecording() { return s_svRec; }
void svSetTarget(uint32_t id) { s_svTarget = id; }
uint32_t svTarget() { return s_svTarget; }
uint32_t svLastTarget() { return s_svLast; }
int svCount() { return s_svN; }
bool svGet(int i, SvPt& out) { if (!s_sv || i < 0 || i >= s_svN) return false; out = s_sv[i]; return true; }
void svClear() { s_svN = 0; }
const char* svStatus() { return s_svStatus; }
bool svExport(char* path, int n) {
  if (!s_svN || sdcard::state() != sdcard::MOUNTED) return false;
  mkdir("/sdcard/sich", 0775);
  time_t now = time(nullptr); struct tm t; gmtime_r(&now, &t);
  if (now > 1600000000) snprintf(path, n, "/sdcard/sich/survey-%04d%02d%02d-%02d%02d%02d.gpx", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec);
  else snprintf(path, n, "/sdcard/sich/survey-%lu.gpx", (unsigned long)(millis() / 1000));
  vault::Buf f;                       // built in memory, then sealed to this device: <name>.gpx.sx
  f.printf("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<gpx version=\"1.1\" creator=\"SICH-P4 SITE SURVEY\" xmlns=\"http://www.topografix.com/GPX/1/1\">\n<trk><name>SICH survey</name><trkseg>\n");
  for (int i = 0; i < s_svN; i++) {
    const SvPt& p = s_sv[i];
    f.printf("<trkpt lat=\"%.7f\" lon=\"%.7f\">", p.lat, p.lon);
    if (p.utc) { time_t u = p.utc; struct tm m; gmtime_r(&u, &m); f.printf("<time>%04d-%02d-%02dT%02d:%02d:%02dZ</time>", m.tm_year + 1900, m.tm_mon + 1, m.tm_mday, m.tm_hour, m.tm_min, m.tm_sec); }
    f.printf("<desc>to !%08x %s", (unsigned)p.target, p.ok ? "OK" : "NO ANSWER");
    if (p.ok) { f.printf(" rssi %d snr %.1f rtt %u", p.rssi, p.snr, (unsigned)p.rtt); if (p.hasUp) f.printf(" up_snr %.1f", p.up); }
    f.printf("</desc></trkpt>\n");
  }
  f.printf("</trkseg></trk>\n</gpx>\n");
  char sx[80]; snprintf(sx, sizeof(sx), "%s.sx", path);
  bool ok = !f.bad && vault::seal(sx, f.p, f.n);
  f.clear();
  return ok;
}

}  // namespace dev
