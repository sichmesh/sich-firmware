// ============================================================
//  wifi.cpp  -  Wi-Fi STATION mode (scan + connect to a network)
// ============================================================
#include "wifinet.h"
#include <WiFi.h>
#include <ESPmDNS.h>
#include "seccore.h"
#include "captlog.h"
#include "lora_mesh.h"
#include <Preferences.h>
#include <esp_netif.h>
#include <esp_heap_caps.h>

namespace {

constexpr int MAXSCAN = 24;


bool    s_enabled = false;
String  s_ssid;                 // saved SSID
String  s_pass;                 // saved password

int     s_scanN = 0;
String  s_scanSsid[MAXSCAN];
int     s_scanRssi[MAXSCAN];
bool    s_scanLock[MAXSCAN];

// hotspot
volatile bool s_ap = false, s_dnsOn = false, s_mdns = false;
String     s_apSsid;
String     s_apIp = "192.168.4.1";
char       s_apPass[16] = "";
char       s_mdnsName[20] = "";
// joined clients, counted from Wi-Fi events. Asking the C6 coprocessor
// (softAPgetStationNum) crashes esp_hosted when the RPC times out under load.
volatile int s_apSta = 0;
uint32_t   s_staTry = 0;                   // last station try while the hotspot is up

void macText(const uint8_t* m, char* o, int n) { snprintf(o, n, "%02X:%02X:%02X:%02X:%02X:%02X", m[0], m[1], m[2], m[3], m[4], m[5]); }

// wifi_err_reason_t (esp_wifi_types_generic.h), the ones a phone leaving a hotspot gives
const char* leaveWhy(unsigned r) {
  switch (r) {
    case 2: return "auth expired"; case 3: case 8: return "phone left"; case 4: return "inactive";
    case 14: return "MIC failure"; case 15: case 204: return "handshake timeout (wrong password?)";
    default: return "";
  }
}

void onWifiEvt(arduino_event_id_t e, arduino_event_info_t info) {
  char mac[18];
  switch (e) {
    case ARDUINO_EVENT_WIFI_AP_STACONNECTED:
      if (s_apSta < 8) s_apSta = s_apSta + 1;
      macText(info.wifi_ap_staconnected.mac, mac, sizeof(mac));
      captlog::add(captlog::JOIN, mac, 0, "joined the hotspot");
      break;
    case ARDUINO_EVENT_WIFI_AP_STADISCONNECTED:
      if (s_apSta > 0) s_apSta = s_apSta - 1;
      macText(info.wifi_ap_stadisconnected.mac, mac, sizeof(mac));
      captlog::add(captlog::LEAVE, mac, info.wifi_ap_stadisconnected.reason, "left, reason %u %s",
                   (unsigned)info.wifi_ap_stadisconnected.reason, leaveWhy(info.wifi_ap_stadisconnected.reason));
      break;
    case ARDUINO_EVENT_WIFI_AP_STAIPASSIGNED: {
      char ip[18]; esp_ip4_addr_t a = info.wifi_ap_staipassigned.ip;
      snprintf(ip, sizeof(ip), IPSTR, IP2STR(&a));
      macText(info.wifi_ap_staipassigned.mac, mac, sizeof(mac));
      captlog::add(captlog::IP, ip, 0, "DHCP gave %s to %s", ip, mac);
      break; }
    case ARDUINO_EVENT_WIFI_AP_STOP:            s_apSta = 0; break;
    default: break;
  }
}

void loadApPass() {
  if (s_apPass[0]) return;
  Preferences p; p.begin("web", true); String v = p.getString("appw", ""); p.end();
  if (v.length() >= 8) { snprintf(s_apPass, sizeof(s_apPass), "%s", v.c_str()); return; }
  static const char* A = "abcdefghjkmnpqrstuvwxyz23456789";
  uint8_t r[10]; sec::random(r, sizeof(r));
  for (int i = 0; i < 10; i++) s_apPass[i] = A[r[i] % 31];
  s_apPass[10] = 0;
  Preferences w; w.begin("web", false); w.putString("appw", s_apPass); w.end();
}

void load() {
  Preferences p; p.begin("sich", true);
  s_enabled = p.getBool("wifi_en", false);
  s_ssid    = p.getString("wifi_ssid", "");
  s_pass    = p.getString("wifi_pass", "");
  p.end();
}
void saveEnabled() {
  Preferences p; p.begin("sich", false);
  p.putBool("wifi_en", s_enabled);
  p.end();
}
void saveCreds() {
  Preferences p; p.begin("sich", false);
  p.putString("wifi_ssid", s_ssid);
  p.putString("wifi_pass", s_pass);
  p.end();
}

// the device's one name everywhere - screen, LoRa, Wi-Fi point, Bluetooth: SICH-XXXX, the last 4 hex digits of the
// Mesh ID (the node id is the bottom 4 bytes of the MAC, so this is the same as os::sn() and mesh::ownName())
// the 4 hex digits in the device's names (Wi-Fi hotspot, Bluetooth, mDNS): those of the node name on the screen
// ("SICH-6BF3": the low half of the node id). Before the identity is open (a LOCKED boot): the chip's own last
// two MAC bytes. (Not the first two: those are Espressif's vendor code, the same on many boards.)
String devSuffix() {
  char b[5];
  uint32_t id = mesh::nodeId();
  if (id) snprintf(b, sizeof(b), "%04X", (unsigned)(id & 0xFFFF));
  else {
    uint64_t mac = ESP.getEfuseMac();                 // byte 0 of the MAC is the lowest byte here
    snprintf(b, sizeof(b), "%02X%02X", (unsigned)((mac >> 32) & 0xFF), (unsigned)((mac >> 40) & 0xFF));
  }
  return String(b);
}

}  // namespace

namespace wifinet {

void begin() {
  load();
  WiFi.onEvent(onWifiEvt);
  if (s_enabled) {
    WiFi.mode(WIFI_STA);
    WiFi.setSleep(true);
    if (s_ssid.length()) WiFi.begin(s_ssid.c_str(), s_pass.c_str());
  }
}

bool isEnabled() { return s_enabled; }

void setEnabled(bool on) {
  s_enabled = on;
  if (on) {
    WiFi.mode(s_ap ? WIFI_AP_STA : WIFI_STA);      // the web hotspot stays up
    WiFi.setSleep(!s_ap);
    if (s_ssid.length()) WiFi.begin(s_ssid.c_str(), s_pass.c_str());
  } else {
    WiFi.disconnect(!s_ap, true);
    WiFi.mode(s_ap ? WIFI_AP : WIFI_OFF);
  }
  saveEnabled();
}

int scan() {
  if (!s_enabled) { s_scanN = 0; return 0; }   // master switch is off -> no scan
  int n = WiFi.scanNetworks();               // blocking
  if (n < 0) n = 0;
  if (n > MAXSCAN) n = MAXSCAN;
  s_scanN = n;
  for (int i = 0; i < n; i++) {
    s_scanSsid[i] = WiFi.SSID(i);
    if (s_scanSsid[i].length() == 0) s_scanSsid[i] = "<прихована>";
    s_scanRssi[i] = WiFi.RSSI(i);
    s_scanLock[i] = (WiFi.encryptionType(i) != WIFI_AUTH_OPEN);
  }
  WiFi.scanDelete();
  return s_scanN;
}

int  scanCount()          { return s_scanN; }
const char* scanSsid(int i){ return (i >= 0 && i < s_scanN) ? s_scanSsid[i].c_str() : ""; }
int  scanRssi(int i)      { return (i >= 0 && i < s_scanN) ? s_scanRssi[i] : -127; }
bool scanLocked(int i)    { return (i >= 0 && i < s_scanN) ? s_scanLock[i] : false; }

void connect(const char* ssid, const char* pass) {
  s_ssid = ssid;
  s_pass = pass;
  saveCreds();
  s_enabled = true; saveEnabled();
  WiFi.mode(s_ap ? WIFI_AP_STA : WIFI_STA);
  WiFi.setSleep(!s_ap);
  WiFi.begin(s_ssid.c_str(), s_pass.c_str());
}

bool isConnected() { return WiFi.status() == WL_CONNECTED; }
const char* savedSsid() { return s_ssid.c_str(); }

const char* ip() {
  static String s;
  if (WiFi.status() == WL_CONNECTED) { s = WiFi.localIP().toString(); return s.c_str(); }
  return "";
}

const char* statusText() {
  if (!s_enabled) return "ВИМК";
  switch (WiFi.status()) {
    case WL_CONNECTED:      return "OK";
    case WL_NO_SSID_AVAIL:  return "НЕМА SSID";
    case WL_CONNECT_FAILED: return "ПОМИЛКА";
    case WL_CONNECTION_LOST:return "ВТРАЧЕНО";
    case WL_DISCONNECTED:   return "З'ЄДНАННЯ";
    default:                return "...";
  }
}

void forget() {
  s_ssid = ""; s_pass = "";
  saveCreds();
  WiFi.disconnect(!s_ap, true);
}

// ---- hotspot of the web panel ----
// Phones find the panel through their "is there internet?" probe: every name resolves to us (DNS below),
// the probe page answers 302 -> http://<ip>/ and the phone opens its sign-in window with the panel.
// (The DHCP captive-portal option is not used: Android and iOS accept it only with an https address.)
char s_apErr[64] = "";
// the failed step with the internal RAM then: shown on the device screen (no serial cable while it runs on its battery)
static bool apFail(const char* step) {
  snprintf(s_apErr, sizeof(s_apErr), "%s \xC2\xB7 RAM %uK/%uK", step, (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
           (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
  Serial.printf("WIFI: hotspot did not start: %s\n", s_apErr);
  return false;
}
const char* apError() { return s_apErr; }

bool apStart() {
  if (s_ap) return true;
  s_apErr[0] = 0;
  loadApPass();
  s_apSsid = "SICH-" + devSuffix();
  if (!WiFi.mode(s_enabled ? WIFI_AP_STA : WIFI_AP)) return apFail("Wi-Fi mode");
  WiFi.setSleep(false);
  // WPA2 only. The WPA2/WPA3 mix made phones (Samsung first) try WPA3-SAE: on the S3 that handshake is slow
  // math in the Wi-Fi task and times out while the device is busy -> "wrong password" with the right one.
  // The panel itself still asks for its own login password.
  if (!WiFi.softAP(s_apSsid.c_str(), s_apPass, 6, 0, 4, false, WIFI_AUTH_WPA2_PSK)) { WiFi.mode(s_enabled ? WIFI_STA : WIFI_OFF); return apFail("softAP"); }
  delay(100);
  // the DHCP answer must name US as the DNS server: without it the phone has no DNS on this network, its
  // "is there internet?" probe cannot even resolve, it shows "no internet" and never opens the panel
  { IPAddress ip(192, 168, 4, 1);
    WiFi.softAPConfig(ip, ip, IPAddress(255, 255, 255, 0), IPAddress(192, 168, 4, 2), ip); }
  s_apSta = 0;
  s_apIp = WiFi.softAPIP().toString();
  s_dnsOn = captlog::dnsStart((uint32_t)WiFi.softAPIP());   // captive: every name -> us (the phone opens the panel); logged
  captlog::tlsStart();                                        // log a phone's HTTPS probe (port 443)
  s_ap = true;
  // One radio: while the home network is out of reach the station keeps scanning every channel and the
  // hotspot is off its channel each time, so a phone joining it loses the handshake. Under the hotspot the
  // station retries by itself (handle()), only while no phone is on the hotspot.
  WiFi.setAutoReconnect(false);
  s_staTry = millis();
  if (s_enabled && s_ssid.length() && WiFi.status() != WL_CONNECTED) WiFi.begin(s_ssid.c_str(), s_pass.c_str());
  return true;
}

void apStop() {
  if (!s_ap) return;
  s_ap = false;
  s_apSta = 0;
  if (s_dnsOn) { s_dnsOn = false; captlog::dnsStop(); }
  captlog::tlsStop();
  WiFi.softAPdisconnect(true);
  WiFi.mode(s_enabled ? WIFI_STA : WIFI_OFF);
  WiFi.setAutoReconnect(true);
  if (s_enabled) {
    WiFi.setSleep(true);
    if (s_ssid.length() && WiFi.status() != WL_CONNECTED) WiFi.begin(s_ssid.c_str(), s_pass.c_str());
  }
}

bool apActive() { return s_ap; }
bool portalActive() { return s_ap; }
int  apClients() { return s_ap ? s_apSta : 0; }

// signal of the joined network; asked from the coprocessor at most every 5 s
int rssi() {
  static uint32_t t = 0; static int v = 0;
  if (!isConnected()) { t = 0; return 0; }
  uint32_t now = millis();
  if (!t || now - t >= 5000) { v = WiFi.RSSI(); t = now ? now : 1; }
  return v;
}

void handle() {
  if (s_ap) captlog::tlsPoll();                     // (the DNS answers in its own UDP task)
  // the station under the hotspot: one try every 30 s, never while a phone is joined to the hotspot
  if (s_ap && s_enabled && s_ssid.length() && s_apSta == 0 && WiFi.status() != WL_CONNECTED && millis() - s_staTry > 30000) {
    s_staTry = millis();
    WiFi.begin(s_ssid.c_str(), s_pass.c_str());
  }
}

const char* apSsid() { if (!s_apSsid.length()) s_apSsid = "SICH-" + devSuffix(); return s_apSsid.c_str(); }
const char* apPass() { loadApPass(); return s_apPass; }
const char* apIp()   { return s_apIp.c_str(); }
void apNewPassword() { s_apPass[0] = 0; Preferences p; p.begin("web", false); p.remove("appw"); p.end(); loadApPass(); }

const char* mdnsName() {
  if (!s_mdnsName[0]) { String d = devSuffix(); d.toLowerCase(); snprintf(s_mdnsName, sizeof(s_mdnsName), "sich-%s", d.c_str()); }
  return s_mdnsName;
}
void mdnsStart() {
  if (s_mdns) return;
  if (MDNS.begin(mdnsName())) { MDNS.addService("http", "tcp", 80); s_mdns = true; }
}
void mdnsStop() { if (s_mdns) { MDNS.end(); s_mdns = false; } }

}  // namespace wifinet
