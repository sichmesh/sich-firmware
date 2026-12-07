// ============================================================
//  web_api.inc  -  SICH WEB: what the panel can read and change
//
//  webctl: turning the panel on / off. The hotspot (C6 radio) comes up in a task
//  (it can take seconds), the HTTP server is started / stopped in loop().
//  api(): runs in loop() for every API call of the web panel (websrv queues them),
//  so it uses the same functions as the touch UI and never races with it.
//  Included by main.cpp after the UI files (it uses their settings).
// ============================================================

#include "mbedtls/base64.h"

// ---------------------------------------------------------------- radio trial
// New link settings from the browser run for 60 s; KEEP makes them stay, otherwise the old ones
// come back by themselves (also after a restart: the old ones wait in NVS until KEEP).
namespace radiotrial {
constexpr uint32_t TRIAL_MS = 60000;
bool     s_on = false;
uint32_t s_t0 = 0, s_rx0 = 0;
mesh::Params s_old;
char     s_last[96] = "";              // what happened last (for the page)

void saveOld(bool on) {
  Preferences p; p.begin("web", false);
  if (on) p.putBytes("rtry", &s_old, sizeof(s_old)); else p.remove("rtry");
  p.end();
}
void revert(const char* why) {
  if (!s_on) return;
  s_on = false;
  mesh::setParams(s_old);
  saveOld(false);
  snprintf(s_last, sizeof(s_last), "%s", why);
  Serial.printf("RADIO: trial reverted (%s)\n", why);
}
void keep() { if (!s_on) return; s_on = false; saveOld(false); snprintf(s_last, sizeof(s_last), "kept"); }
void drop() { if (!s_on) return; s_on = false; saveOld(false); }      // replaced by other settings (restore)
bool sane(const mesh::Params& p) {
  return mesh::freqAllowed(p.freq, p.bw) && p.txp <= mesh::txChipMax(p.freq, p.bw) && p.freq >= 850.0f && p.freq <= 930.0f && p.sf >= 7 && p.sf <= 12 && p.cr >= 5 && p.cr <= 8 &&
         (p.bw == 62.5f || p.bw == 125.0f || p.bw == 250.0f || p.bw == 500.0f) && p.txp >= -9 && p.txp <= 22;
}
// returns false (and the old settings back) when the radio does not come up with the new ones
bool start(const mesh::Params& np) {
  if (!s_on) { s_old = mesh::params(); saveOld(true); }
  bool ok = mesh::setParams(np);
  if (!ok) { s_on = true; revert("the radio did not start with them"); return false; }
  s_on = true; s_t0 = millis(); s_rx0 = mesh::sniffTotal(); s_last[0] = 0;
  return true;
}
uint32_t leftMs() { uint32_t e = millis() - s_t0; return s_on && e < TRIAL_MS ? TRIAL_MS - e : 0; }
int heardSince() {                       // nodes heard since the change
  if (!s_on) return 0;
  uint32_t e = millis() - s_t0; int n = 0, all = mesh::nodeAll();
  for (int i = 0; i < all; i++) { mesh::NodeInfo ni; if (mesh::nodeGet(i, ni) && ni.ageMs < e) n++; }
  return n;
}
void boot() {                            // a trial that was never confirmed: back to the old settings
  Preferences p; p.begin("web", true);
  size_t n = p.getBytesLength("rtry");
  bool have = n == sizeof(s_old);
  if (have) p.getBytes("rtry", &s_old, sizeof(s_old));
  p.end();
  if (have && sane(s_old)) { s_on = true; revert("restart before KEEP"); }
  else if (n) saveOld(false);                     // a damaged / old-format record: forget it
}
void tick() { if (s_on && millis() - s_t0 >= TRIAL_MS) { revert("not confirmed in 60 s"); buzzer::error(); } }
}  // namespace radiotrial

// ---------------------------------------------------------------- firmware from the phone (docs/phone-link.md §5.1)
// The app reads the signed feed (status "feed"); on the user's OK it sends the .sfw in blocks:
// fw.begin {hdr, size} -> fw.data {off, d} ... -> fw.end. The same fwupd checks as the browser upload
// (the signature before a single byte is written, variant, chip, image hash, probation + rollback),
// and like the online update only a version newer than the running one. Left for 30 s: dropped.
namespace phonefw {
constexpr size_t   BLOCK   = 4096;                 // bytes of the file in one fw.data (base64 in the JSON)
constexpr uint32_t IDLE_MS = 30000;
bool     s_on = false;
size_t   s_off = 0, s_total = 0, s_lastOff = (size_t)-1, s_lastLen = 0;   // offsets in the whole .sfw
uint32_t s_t = 0;
uint8_t* s_buf = nullptr;                         // internal RAM: the flash writes come from here
char     s_ver[25] = "";
char     s_tok[17] = "";                          // fw.begin's answer: fw.data / fw.end / fw.abort must carry it
uint32_t s_restartAt = 0;                         // fw.end done: restart then (later while an SOS is on)
bool     s_viaPhone = false;                      // the call came over Bluetooth (webapi::phoneApi), not the web panel

bool active() { return s_on; }
void drop(const char* why) {
  if (!s_on) return;
  s_on = false;
  if (fwupd::active()) fwupd::abort();
  free(s_buf); s_buf = nullptr;
  Serial.printf("FW (phone): %s stopped: %s\n", s_ver, why);
}
void tick() {
  if (s_on && millis() - s_t > IDLE_MS) drop("no data from the phone for 30 s");
  // the same rule as fwnet: no restart while an SOS is on or one was heard; after it, the countdown starts again
  if (s_restartAt && (sos::active() || sos::inActive() > 0)) s_restartAt = millis() + 1500;
}
bool restartDue() { return s_restartAt && (int32_t)(millis() - s_restartAt) >= 0; }

// why no update can start now (nullptr = it can); the same rules for the browser and the phone
const char* blocker(char* m, size_t n) {
  if (sos::active()) return "an SOS is on: update after it is cancelled";
  if (s_on || fwupd::active() || fwupd::ready()) return "a firmware is already being written or waits for its restart";
  if (fwnet::busy()) return "the device is updating itself over the internet right now";
  if (fwupd::probation()) {
    snprintf(m, n, "the new firmware is still being checked: try again in %u s", (unsigned)(fwupd::probationLeftMs() / 1000 + 1));
    return m;
  }
  return nullptr;
}
}  // namespace phonefw

namespace webctl {

enum State : uint8_t { OFF = 0, STARTING, ON, STOPPING, FAILED };
volatile uint8_t s_state = OFF;
volatile bool    s_apReady = false, s_apDone = false;
bool     s_want = false, s_hot = true;
const char* s_why = "";
char     s_msg[96] = "";                // last package install message (for the device screen)
uint32_t s_msgT = 0;
uint32_t s_rebootAt = 0, s_nextSd = 0;
bool     s_restart = false;             // hotspot setting changed: restart the panel in tick() (never inside an API call)
int      s_scan = 0;                    // web Wi-Fi scan: 0 idle, 1 running, 2 done
bool     s_scanStaOn = false;           // we turned the STA on only for the scan
struct Net { char s[33]; int8_t r; bool l; };
Net      s_nets[24]; int s_netN = 0;

void save() { Preferences p; p.begin("web", false); p.putBool("on", s_want); p.putBool("hot", s_hot); p.end(); }
void load() { Preferences p; p.begin("web", true); s_want = p.getBool("on", false); s_hot = p.getBool("hot", true); p.end(); }

void upTask(void*) {
  bool ok = true;
  if (s_hot) ok = wifinet::apStart();
  if (ok) wifinet::mdnsStart();
  s_apReady = ok; s_apDone = true;
  vTaskDelete(nullptr);
}
void downTask(void*) {
  wifinet::mdnsStop();
  wifinet::apStop();
  s_apDone = true;
  vTaskDelete(nullptr);
}

void begin() {
  radiotrial::boot();
  load();
  if (s_want) {
    s_state = STARTING; s_apDone = false;
    if (xTaskCreatePinnedToCore(upTask, "webup", 6144, nullptr, 2, nullptr, 1) != pdPASS) { s_state = FAILED; s_why = "no memory"; }
  }
}

void setOn(bool on) {
  s_want = on; save();
  if (on && (s_state == OFF || s_state == FAILED)) {
    if (!s_hot && !wifinet::isEnabled()) { s_state = FAILED; s_why = "hotspot off and home Wi-Fi off"; return; }
    s_state = STARTING; s_why = ""; s_apDone = false;
    if (xTaskCreatePinnedToCore(upTask, "webup", 6144, nullptr, 2, nullptr, 1) != pdPASS) { s_state = FAILED; s_why = "no memory"; }
  } else if (!on && (s_state == ON || s_state == FAILED)) {
    websrv::stop();
    s_state = STOPPING; s_apDone = false;
    if (xTaskCreatePinnedToCore(downTask, "webdown", 4096, nullptr, 2, nullptr, 1) != pdPASS) { wifinet::apStop(); s_state = OFF; }
  }
}
// hotspot on / off while running: restart the panel with the new choice
void setHot(bool on) {
  if (on == s_hot) return;
  s_hot = on; save();
  s_restart = true;                     // tick(): down, then up again with the new choice
}
void restart() { s_restart = true; }

const char* stateText() {
  switch (s_state) {
    case OFF: return os::L("off", "вимкнено");
    case STARTING: return os::L("starting\xE2\x80\xA6", "запуск\xE2\x80\xA6");
    case ON: return os::L("running", "працює");
    case STOPPING: return os::L("stopping\xE2\x80\xA6", "зупинка\xE2\x80\xA6");
  }
  return os::L("failed", "помилка");
}

void note(const char* m) { snprintf(s_msg, sizeof(s_msg), "%s", m); s_msgT = millis(); }

void tick() {
  if (s_state == STARTING && s_apDone) {
    if (!s_apReady) { s_state = FAILED; s_why = wifinet::apError()[0] ? wifinet::apError() : "Wi-Fi hotspot did not start"; }
    else if (!websrv::start()) {
      static char w[64];                                            // with the internal RAM then: read off the screen
      snprintf(w, sizeof(w), "web server: %s \xC2\xB7 RAM %uK/%uK", websrv::startError(), (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
               (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
      s_state = FAILED; s_why = w;
    }
    else s_state = ON;
    if (!s_want) setOn(false);          // turned off while it was starting: take it down again
  }
  if (s_restart && (s_state == ON || s_state == FAILED)) {
    s_restart = false;
    bool want = s_want;
    setOn(false); s_want = want; save();                 // STOPPING -> OFF -> tick() starts it again (s_want)
  } else if (s_restart && s_state == OFF) s_restart = false;
  if (s_state == STOPPING && s_apDone) {
    s_state = OFF;
    if (s_want) setOn(true);                       // hotspot setting changed: start again
  }
  websrv::service();
  radiotrial::tick();
  phonefw::tick();
  if (phonefw::restartDue() && !s_rebootAt) s_rebootAt = millis();
  {                                                // the open panels learn about new / changed messages at once
    static uint32_t seen = 0, tEv = 0;
    uint32_t rev = chat::changed();
    if (rev != seen && millis() - tEv > 250 && websrv::clients() && !ks::locked()) {
      seen = rev; tEv = millis();
      char ev[64]; snprintf(ev, sizeof(ev), "{\"t\":\"chat\",\"rev\":%u,\"unread\":%d}", (unsigned)rev, chat::unread());
      websrv::event(ev);
    }
  }
  // a sich-web.pkg copied to the card is installed by itself (Heltec V4: no web panel, nothing to keep in step)
#ifndef SICH_HELTEC_V4
  if ((int32_t)(millis() - s_nextSd) >= 0) {
    s_nextSd = millis() + 10000;
    if (sdcard::state() == sdcard::MOUNTED && sec::ready() && !websrv::transferring()) {
      vault::migrate();                            // old plain tracks -> sealed
      static uint32_t s_syncAt = 0;
      if ((int32_t)(millis() - s_syncAt) >= 0) {
        int r = webpkg::syncSd();                  // a card without the panel gets the copy from flash
        if (r == webpkg::OK) note(webpkg::lastMsg());
        s_syncAt = millis() + (r == webpkg::OK || r == webpkg::NONE ? 0 : 600000UL);   // a failed write: not again for 10 min
      }
    }
    if (sdcard::state() == sdcard::MOUNTED && sec::ready() && webpkg::pendingOnSd()) {
      int r = webpkg::installFromSd();
      if (r == webpkg::OK) note(webpkg::lastMsg());
      else { char m[96]; snprintf(m, sizeof(m), "%s \xC2\xB7 file renamed to .bad", webpkg::lastMsg()); note(m); }
      if (r == webpkg::OK) buzzer::confirm(); else buzzer::error();
    }
  }
#endif
  // web Wi-Fi scan
  if (s_scan == 1) {
    int n = WiFi.scanComplete();
    if (n != WIFI_SCAN_RUNNING) {
      s_scan = 2; s_netN = 0;
      for (int i = 0; i < n && s_netN < 24; i++) {                // strongest first, one row per name
        String id = WiFi.SSID(i); if (!id.length() || id.length() > 32) continue;
        bool dup = false; for (int k = 0; k < s_netN; k++) if (id == s_nets[k].s) dup = true;
        if (dup) continue;
        Net& x = s_nets[s_netN++]; snprintf(x.s, sizeof(x.s), "%s", id.c_str()); x.r = WiFi.RSSI(i); x.l = WiFi.encryptionType(i) != WIFI_AUTH_OPEN;
      }
      WiFi.scanDelete();
      // the STA was switched on only for the scan: back to hotspot only (the list stays in memory)
      if (s_scanStaOn && !wifinet::isEnabled() && wifinet::apActive()) WiFi.mode(WIFI_AP);
      s_scanStaOn = false;
    }
  }
  if (s_rebootAt && (int32_t)(millis() - s_rebootAt) >= 0) {
    if (!fwupd::ready()) fwupd::confirmIfHealthy();     // a restart the user asked for: a new firmware that ran fine stays
    mid::flush(); websrv::stop(); delay(100); ESP.restart();   // peers / floor kept first
  }
}

}  // namespace webctl

namespace webapi {

// ---------------------------------------------------------------- JSON building
void putOrlykShort(JsonObject o);                          // ORLYK, below
void putStatus(JsonDocument& d) {
  JsonObject n = d["node"].to<JsonObject>();
  n["name"] = mesh::ownerName();
  char id[12]; snprintf(id, sizeof(id), "!%08x", (unsigned)mesh::nodeId()); n["id"] = id;
  n["sn"] = os::sn();
  n["fw"] = FW_VERSION;
  n["panel"] = webpkg::version();
  n["up"] = millis() / 1000;
  time_t now = time(nullptr); if (now > 1600000000) n["utc"] = (uint32_t)now;
  n["heap"] = ESP.getFreeHeap(); n["psram"] = ESP.getFreePsram(); n["psramTotal"] = ESP.getPsramSize();
  n["key"] = sec::ready(); n["ks"] = (int)ks::state(); n["chip"] = ks::chipBound(); n["pin"] = ks::pinSet();
  n["lang"] = os::g_ua ? "uk" : "en";
  n["board"] = fwupd::variant();                // "s3" / "heltec-v4"
  {                                             // what this board has: the app hides the rest
    JsonObject hw = d["hw"].to<JsonObject>();
#ifdef SICH_HELTEC_V4
    const bool full = false;
#else
    const bool full = true;
#endif
    hw["screen"] = full ? "lcd" : "oled"; hw["map"] = full; hw["air"] = full; hw["ew"] = full; hw["voice"] = full;
    hw["wifi"] = full; hw["gps"] = full; hw["web"] = full; hw["sound"] = full;
    hw["sd"] = sdcard::state() == sdcard::MOUNTED && !sdcard::internal();   // a card in (else the internal flash)
  }
  if (fwupd::probation()) n["fwCheck"] = fwupd::probationLeftMs() / 1000;
  if (websrv::transferring()) { JsonObject x = d["xfer"].to<JsonObject>(); x["what"] = websrv::transferWhat(); x["pct"] = websrv::transferPct(); }
  else if (phonefw::active()) {                 // a firmware coming from the phone
    JsonObject x = d["xfer"].to<JsonObject>(); char w[48]; snprintf(w, sizeof(w), "firmware %s", phonefw::s_ver); x["what"] = w; x["pct"] = fwupd::percent();
  }
  n["feed"] = FW_FEED_URL;                      // the signed release feed of this board (the app checks it for updates)

  JsonObject l = d["lora"].to<JsonObject>();
  l["on"] = mesh::isEnabled(); l["ok"] = mesh::radioOk(); l["paused"] = mesh::paused();
  l["has868"] = mesh::has868(); l["has433"] = mesh::has433();
  l["freq"] = mesh::freqMHz(); l["sf"] = mesh::sf(); l["bw"] = mesh::bwKHz(); l["tx"] = mesh::txPowerOut();
  l["profile"] = mesh::profileName(); l["relay"] = mesh::relayOn();
  l["region"] = mesh::region(); if (dev::unlocked()) l["dev"] = true;
  l["airUsed"] = mesh::airUsedMs(); l["airLimit"] = mesh::airLimitMs();
  l["nodes"] = mesh::nodeCount(); l["nodesAll"] = mesh::nodeAll();
  l["unread"] = chat::unread();
  putOrlykShort(d["orlyk"].to<JsonObject>());

  JsonObject g = d["gps"].to<JsonObject>();
  g["on"] = gps::isEnabled(); g["fix"] = gps::hasFix(); g["sats"] = gps::sats();
  if (gps::hasFix()) { g["lat"] = gps::lat(); g["lon"] = gps::lon(); g["alt"] = gps::altM(); g["kmh"] = gps::speedKmh(); }
  else if (gps::hasLastFix()) { g["lastLat"] = gps::lastLat(); g["lastLon"] = gps::lastLon(); }
  g["timeOk"] = gps::timeValid(); g["tz"] = gps::tzOffset();

  JsonObject e = d["ew"].to<JsonObject>();
  e["overall"] = ew::stateName(ew::overall()); e["alerts"] = ew::alerts();
  for (int b = 0; b < ew::BAND_N; b++) {
    JsonObject x = e[b == ew::B868 ? "b868" : "b433"].to<JsonObject>();
    x["state"] = ew::stateName(ew::state(b)); x["avail"] = ew::available(b);
    float v; if (ew::noise(b, v)) x["noise"] = roundf(v * 10) / 10; if (ew::baseline(b, v)) x["base"] = roundf(v * 10) / 10;
    float h[ew::HIST_N]; int k = ew::history(b, h, ew::HIST_N);
    JsonArray ha = x["hist"].to<JsonArray>(); for (int i = 0; i < k; i++) ha.add((int)lroundf(h[i]));
  }
  { float f; float pk = ew::peak433(f); if (pk > -127) { e["b433"]["peak"] = (int)pk; e["b433"]["peakMHz"] = f; } e["b433"]["busy"] = ew::busy433(); }

  JsonObject s = d["sos"].to<JsonObject>();
  s["active"] = sos::active();
  if (sos::active()) { s["type"] = sos::typeName(sos::type()); s["sent"] = sos::sent(); s["acks"] = sos::ackCount(); s["for"] = sos::elapsedMs() / 1000; }
  s["heard"] = sos::inActive();

  JsonObject w = d["wifi"].to<JsonObject>();
  w["sta"] = wifinet::isEnabled(); w["connected"] = wifinet::isConnected();
  w["ssid"] = wifinet::savedSsid(); w["ip"] = wifinet::ip();
  if (wifinet::isConnected()) w["rssi"] = wifinet::rssi();
  w["ap"] = wifinet::apActive(); w["apSsid"] = wifinet::apSsid(); w["apIp"] = wifinet::apIp(); w["apClients"] = wifinet::apClients();
  w["mdns"] = wifinet::mdnsName();

  JsonObject c = d["sd"].to<JsonObject>();
  c["ok"] = sdcard::state() == sdcard::MOUNTED;
  if (sdcard::state() == sdcard::MOUNTED) { c["type"] = sdcard::typeName(); c["total"] = sdcard::totalBytes(); c["used"] = sdcard::usedBytes(); }
  d["live"] = websrv::clients();
}

void putDevice(JsonDocument& d) {
  d["name"] = mesh::ownerName();
  d["defaultName"] = String("SICH-") + os::sn();
  d["sharePos"] = mesh::sharePos();
  d["lang"] = os::g_ua ? "uk" : "en";
  d["bright"] = qs::s_bright;
  d["screen"] = os::settings::s_scr;            // index into SCR_OPT
  JsonArray so = d["screenOpts"].to<JsonArray>(); for (int v : os::settings::SCR_OPT) so.add(v);
  d["shade"] = os::settings::s_shade;
  JsonArray sh = d["shadeOpts"].to<JsonArray>(); for (int v : os::settings::SHADE_OPT) sh.add(v);
  d["sound"] = buzzer::isEnabled(); d["volume"] = buzzer::volume();
  d["voiceLen"] = voice::lengthIdx(); d["voiceQ"] = voice::quality(); d["autoplay"] = voice::autoplay(); d["roger"] = voice::roger(); d["mic"] = voice::micSens();
  d["tz"] = gps::tzOffset(); d["gps"] = gps::isEnabled();
  d["zone"] = gps::zone(); d["summer"] = gps::summerAt(time(nullptr));
  { JsonArray zs = d["zones"].to<JsonArray>(); char nm[32];      // the choices, in the knob's order
    auto addZ = [&](int z) { JsonObject o = zs.add<JsonObject>(); gps::zoneName(z, os::g_ua, nm, sizeof(nm)); o["id"] = z; o["name"] = nm; o["summer"] = gps::zoneHasSummer(z); };
    for (int z = 0; z <= 3; z++) addZ(z);
    for (int h = -12; h <= 14; h++) if (h) addZ(100 + h); }
  d["ewAlerts"] = ew::alerts();
  d["hotspot"] = webctl::s_hot;
  d["apSsid"] = wifinet::apSsid();
  d["mdns"] = wifinet::mdnsName();
  char pw[16]; d["ownPassword"] = !websrv::shownPassword(pw, sizeof(pw));
}

void putWifi(JsonDocument& d) {
  d["sta"] = wifinet::isEnabled(); d["connected"] = wifinet::isConnected();
  d["ssid"] = wifinet::savedSsid(); d["ip"] = wifinet::ip();
  if (wifinet::isConnected()) d["rssi"] = wifinet::rssi();
  d["scan"] = webctl::s_scan;
  if (webctl::s_scan == 2) {
    JsonArray a = d["nets"].to<JsonArray>();
    for (int i = 0; i < webctl::s_netN; i++) { JsonObject o = a.add<JsonObject>(); o["s"] = webctl::s_nets[i].s; o["r"] = webctl::s_nets[i].r; o["l"] = webctl::s_nets[i].l; }
  }
}

int bad(String& out, const char* field, const char* why) {
  JsonDocument d; d["error"] = why; d["field"] = field; serializeJson(d, out); return 400;
}

// ---------------------------------------------------------------- device.set
int setDevice(const char* body, String& out) {
  JsonDocument in;
  if (deserializeJson(in, body) || !in.is<JsonObject>()) return bad(out, "", "bad json");
  // check everything first, then apply (a bad field changes nothing)
  if (in["name"].is<const char*>()) { const char* s = in["name"]; if (strlen(s) > 24) return bad(out, "name", "max 24 bytes"); }
  else if (!in["name"].isNull()) return bad(out, "name", "text expected");
  auto intIn = [&](const char* k, int lo, int hi, int& v) -> int {
    if (in[k].isNull()) return 0;
    if (!in[k].is<int>()) return -1;
    v = in[k].as<int>(); return (v < lo || v > hi) ? -1 : 1;
  };
  auto boolIn = [&](const char* k, bool& v) -> int {
    if (in[k].isNull()) return 0;
    if (!in[k].is<bool>()) return -1;
    v = in[k].as<bool>(); return 1;
  };
  int bright, scr, shade, vol, vlen, vq, mic, tz, zn; bool share, sound, autop, roger, gpsOn, ewA, hot;
  struct { const char* k; int lo, hi; int* v; int r; } ints[] = {
    {"bright", 5, 100, &bright, 0}, {"screen", 0, 5, &scr, 0}, {"shade", 0, 2, &shade, 0}, {"volume", 0, 100, &vol, 0},
    {"voiceLen", 0, 2, &vlen, 0}, {"voiceQ", 0, 2, &vq, 0}, {"mic", 0, 2, &mic, 0}, {"tz", -12, 14, &tz, 0}, {"zone", 0, 114, &zn, 0}};
  for (auto& f : ints) { f.r = intIn(f.k, f.lo, f.hi, *f.v); if (f.r < 0) return bad(out, f.k, "out of range"); }
  struct { const char* k; bool* v; int r; } bools[] = {
    {"sharePos", &share, 0}, {"sound", &sound, 0}, {"autoplay", &autop, 0}, {"roger", &roger, 0},
    {"gps", &gpsOn, 0}, {"ewAlerts", &ewA, 0}, {"hotspot", &hot, 0}};
  for (auto& f : bools) { f.r = boolIn(f.k, *f.v); if (f.r < 0) return bad(out, f.k, "true / false expected"); }
  const char* lang = in["lang"] | "";
  if (!in["lang"].isNull() && strcmp(lang, "en") && strcmp(lang, "uk")) return bad(out, "lang", "en / uk");
  if (bools[6].r && !hot && !wifinet::isConnected()) return bad(out, "hotspot", "connect the device to a Wi-Fi network first, or the panel becomes unreachable");

  if (in["name"].is<const char*>()) mesh::setOwnerName(in["name"]);
  if (bools[0].r) mesh::setSharePos(share);
  if (lang[0]) { os::g_ua = !strcmp(lang, "uk"); os::saveLang(); }
  if (ints[0].r) { qs::s_bright = bright; qs::apply(); qs::save(); }
  if (ints[1].r || ints[2].r) { if (ints[1].r) os::settings::s_scr = scr; if (ints[2].r) os::settings::s_shade = shade; os::settings::save(); }
  if (bools[1].r) buzzer::setEnabled(sound);
  if (ints[3].r) { buzzer::setVolume(vol); buzzer::saveVolume(); }
  if (ints[4].r) voice::setLengthIdx(vlen);
  if (ints[5].r) voice::setQuality(vq);
  if (ints[6].r) voice::setMicSens(mic);
  if (bools[2].r) voice::setAutoplay(autop);
  if (bools[3].r) voice::setRoger(roger);
  if (ints[7].r) gps::setTzOffset(tz);
  if (ints[8].r && !gps::setZone(zn)) return bad(out, "zone", "no such zone");   // after "tz": a zone wins (a backup carries both)
  if (bools[4].r) gps::setEnabled(gpsOn);
  if (bools[5].r) ew::setAlerts(ewA);
  if (bools[6].r) webctl::setHot(hot);
  standby::poke();
  drawFrame();
  JsonDocument d; putDevice(d); serializeJson(d, out);
  return 200;
}

// ---------------------------------------------------------------- RADIO
void putParams(JsonObject o, const mesh::Params& p) {
  o["freq"] = p.freq; o["bw"] = p.bw; o["sf"] = p.sf; o["cr"] = p.cr;
  o["sync"] = p.sync; o["txOut"] = mesh::outOf(p.txp); o["relay"] = p.relay;
}
void putRadio(JsonDocument& d) {
  d["on"] = mesh::isEnabled(); d["ok"] = mesh::radioOk(); d["paused"] = mesh::paused(); d["has868"] = mesh::has868();
  putParams(d["cur"].to<JsonObject>(), mesh::params());
  putParams(d["net"].to<JsonObject>(), mesh::defaults());   // the SICH network's own settings
  d["paGain"] = mesh::paGain(mesh::txPower()); d["txMin"] = mesh::outOf(mesh::CHIP_MIN);
  { int mx = mesh::txOutMax(); d["txMax"] = mx == -128 ? mesh::outOf(mesh::CHIP_MIN) : mx; }       // the legal cap on this channel
  d["pa"] = mesh::femName();
  d["region"] = mesh::region(); d["antGain"] = mesh::antGain10() / 10.0f;
  JsonArray rg = d["regions"].to<JsonArray>(); for (int i = 0; i < mesh::regionCount(); i++) rg.add(mesh::regionName(i));
  d["noDuty"] = mesh::region() == mesh::REG_FREE;
  d["free"] = mesh::region() == mesh::REG_FREE;
  d["preamble"] = radio::PREAMBLE;
  d["airUsed"] = mesh::airUsedMs(); d["airLimit"] = mesh::airLimitMs();
  d["nodes"] = mesh::nodeCount(); d["rx"] = mesh::sniffTotal();
  JsonObject t = d["trial"].to<JsonObject>();
  t["on"] = radiotrial::s_on; t["left"] = radiotrial::leftMs();
  t["rx"] = radiotrial::s_on ? mesh::sniffTotal() - radiotrial::s_rx0 : 0; t["heard"] = radiotrial::heardSince();
  t["last"] = radiotrial::s_last;
  if (radiotrial::s_on) putParams(t["old"].to<JsonObject>(), radiotrial::s_old);
}
// read + check link parameters (missing ones = current); false: out holds the error
bool readParams(JsonVariantConst in, mesh::Params& p, String& out) {
  p = mesh::params();
  if (!in["freq"].isNull()) {
    float f = in["freq"].as<float>();
    if (!(f >= 850.0f && f <= 930.0f)) { bad(out, "freq", "850-930 MHz (the E22-900M30S range)"); return false; }
    p.freq = roundf(f * 1000) / 1000;
  }
  if (!in["bw"].isNull()) {
    float b = in["bw"].as<float>();
    if (b != 62.5f && b != 125.0f && b != 250.0f && b != 500.0f) { bad(out, "bw", "62.5 / 125 / 250 / 500 kHz"); return false; }
    p.bw = b;
  }
  if (!in["sf"].isNull()) { int v = in["sf"].as<int>(); if (!in["sf"].is<int>() || v < 7 || v > 12) { bad(out, "sf", "7-12"); return false; } p.sf = v; }
  if (!in["cr"].isNull()) { int v = in["cr"].as<int>(); if (!in["cr"].is<int>() || v < 5 || v > 8) { bad(out, "cr", "5-8 (4/5 .. 4/8)"); return false; } p.cr = v; }
  if (!in["txOut"].isNull()) {
    int v = in["txOut"].as<int>();
    if (!in["txOut"].is<int>() || v < mesh::outOf(mesh::CHIP_MIN) || v > mesh::outOf(mesh::CHIP_MAX)) { bad(out, "txOut", "out of the module range"); return false; }
    int cap = mesh::txChipMax(p.freq, p.bw), chip = mesh::chipOf(v);
    if (cap != -128 && chip > cap) { bad(out, "txOut", (String("above the legal limit here: ") + mesh::outOf(cap) + " dBm").c_str()); return false; }
    p.txp = chip;
  }
  if (!in["relay"].isNull()) {
    if (!in["relay"].is<bool>()) { bad(out, "relay", "true / false expected"); return false; }
    p.relay = in["relay"];
  }
  if (!mesh::freqAllowed(p.freq, p.bw)) { bad(out, "freq", "outside the bands of the region (the whole channel must fit in one)"); return false; }
  { int cap = mesh::txChipMax(p.freq, p.bw); if (p.txp > cap) p.txp = cap; }   // a new band with a lower cap: cut to it
  return true;
}
int radioTry(const char* body, String& out) {
  JsonDocument in;
  if (deserializeJson(in, body) || !in.is<JsonObject>()) return bad(out, "", "bad json");
  mesh::Params p;
  if (!readParams(in.as<JsonVariantConst>(), p, out)) return 400;
  if (sos::active()) { bad(out, "", "an SOS is on: the channel stays as it is until the SOS is cancelled"); return 409; }
  if (mesh::paused()) { bad(out, "", "the EW 868 sweep has the radio now: close the EW waterfall and try again"); return 409; }
  bool live = mesh::isEnabled() && mesh::radioOk();
  if (!live) radiotrial::keep();                  // nothing on the air to protect
  if (live) {
    if (!radiotrial::start(p)) return bad(out, "", "the radio did not start with these settings: the old ones are back");
  } else {
    mesh::setParams(p);                        // LoRa is off: nothing to lose, saved as they are
  }
  drawFrame();
  JsonDocument d; putRadio(d); serializeJson(d, out);
  return 200;
}

// ---------------------------------------------------------------- BACKUP / RESTORE (no passwords in it)
static const char* DEV_KEYS[] = {"name", "sharePos", "lang", "bright", "screen", "shade", "sound", "volume",
                                 "voiceLen", "voiceQ", "autoplay", "roger", "mic", "tz", "zone", "gps", "ewAlerts"};
void putBackup(JsonDocument& d) {
  d["format"] = "sich-p4-settings"; d["version"] = 1; d["fw"] = FW_VERSION;
  char id[12]; snprintf(id, sizeof(id), "!%08x", (unsigned)mesh::nodeId()); d["node"] = id;
  time_t now = time(nullptr); if (now > 1600000000) d["saved"] = (uint32_t)now;
  JsonDocument dv; putDevice(dv);
  JsonObject o = d["device"].to<JsonObject>();
  for (const char* k : DEV_KEYS) o[k] = dv[k];
  JsonObject r = d["radio"].to<JsonObject>();
  mesh::Params p = mesh::params();
  r["on"] = mesh::isEnabled(); r["profileName"] = mesh::profileName();
  putParams(r, p); r.remove("sync");
}
int restore(const char* body, String& out) {
  JsonDocument in;
  if (deserializeJson(in, body) || !in.is<JsonObject>()) return bad(out, "", "not a settings file");
  if (strcmp(in["format"] | "", "sich-p4-settings") != 0) return bad(out, "format", "not a SICH-P4 settings file");
  if ((in["version"] | 0) != 1) return bad(out, "version", "this settings file is from a newer firmware");
  // radio first (checked, applied last)
  JsonObject r = in["radio"];
  mesh::Params p = mesh::params();
  // a file from the time of the Meshtastic / MeshCore profiles: its radio part is another network, left out
  bool radio = !r.isNull() && !strcmp(r["profileName"] | mesh::profileName(), mesh::profileName());
  if (radio) {
    JsonDocument rr; rr.set(r);
    rr.remove("profileName"); rr.remove("profile"); rr.remove("on");
    if (!readParams(rr.as<JsonVariantConst>(), p, out)) return 400;
    if (!r["on"].isNull() && !r["on"].is<bool>()) return bad(out, "radio.on", "true / false expected");
  }
  // device part: the same checks as the DEVICE page (all or nothing)
  JsonObject dv = in["device"];
  bool skippedName = false;
  if (!dv.isNull()) {
    JsonDocument dd; dd.to<JsonObject>();
    for (const char* k : DEV_KEYS) if (!dv[k].isNull()) dd[k] = dv[k];
    char id[12]; snprintf(id, sizeof(id), "!%08x", (unsigned)mesh::nodeId());
    if (strcmp(in["node"] | "", id) != 0 && !dd["name"].isNull()) { dd.remove("name"); skippedName = true; }   // another device's name: not cloned
    String b; serializeJson(dd, b);
    String o2; int c = setDevice(b.c_str(), o2);
    if (c != 200) { out = o2; return c; }
  }
  bool radioOk = true;
  if (radio) {
    mesh::Params before = mesh::params();
    if (r["on"].is<bool>() && r["on"].as<bool>() != mesh::isEnabled()) mesh::setEnabled(r["on"]);
    radioOk = mesh::setParams(p);
    if (radioOk) radiotrial::drop();               // the file's settings replace a running trial
    else mesh::setParams(before);                  // the radio did not start with them: back to what worked
  }
  drawFrame();
  JsonDocument d; d["ok"] = true; d["radio"] = radio; d["radioOk"] = radioOk; d["nameSkipped"] = skippedName; serializeJson(d, out);
  return 200;
}

// ---------------------------------------------------------------- CHAT / NODES helpers
// query string value (URL-decoded) of key in "a=1&b=2"
bool qval(const char* q, const char* key, char* out, int n) {
  int kl = strlen(key);
  for (const char* p = q; p && *p; ) {
    const char* amp = strchr(p, '&'); int len = amp ? amp - p : strlen(p);
    if (len > kl && p[kl] == '=' && !strncmp(p, key, kl)) {
      int o = 0;
      for (int i = kl + 1; i < len && o < n - 1; i++) {
        char c = p[i];
        if (c == '+') c = ' ';
        else if (c == '%' && i + 2 < len && isxdigit((uint8_t)p[i + 1]) && isxdigit((uint8_t)p[i + 2])) { char h[3] = {p[i + 1], p[i + 2], 0}; c = (char)strtol(h, nullptr, 16); i += 2; }
        out[o++] = c;
      }
      out[o] = 0; return true;
    }
    p = amp ? amp + 1 : nullptr;
  }
  out[0] = 0; return false;
}
// "all" / "!a1b2c3d4" <-> id (0 = not valid)
uint32_t peerOf(const char* s) {
  if (!s || !*s) return 0;
  if (!strcmp(s, "all")) return chat::ALL;
  if (!strcmp(s, "open")) return mesh::OPEN_CH;
  if (s[0] != '!' || strlen(s) != 9) return 0;
  for (int i = 1; i < 9; i++) if (!isxdigit((uint8_t)s[i])) return 0;
  uint32_t v = strtoul(s + 1, nullptr, 16);
  return v && v != chat::ALL && v != mesh::nodeId() ? v : 0;     // not ourselves
}
void peerStr(uint32_t p, char* o) {
  if (p == chat::ALL) strcpy(o, "all");
  else if (p == mesh::OPEN_CH) strcpy(o, "open");
  else snprintf(o, 12, "!%08x", (unsigned)p);
}

bool ourPos(double& la, double& lo) {
  if (gps::hasFix()) { la = gps::lat(); lo = gps::lon(); return true; }
  if (gps::hasLastFix()) { la = gps::lastLat(); lo = gps::lastLon(); return true; }
  return false;
}
void distBrg(double la1, double lo1, double la2, double lo2, double& m, double& brg) {
  const double R = 6371000.0, k = M_PI / 180.0;
  double p1 = la1 * k, p2 = la2 * k, dp = (la2 - la1) * k, dl = (lo2 - lo1) * k;
  double a = sin(dp / 2) * sin(dp / 2) + cos(p1) * cos(p2) * sin(dl / 2) * sin(dl / 2);
  m = 2 * R * atan2(sqrt(a), sqrt(1 - a));
  brg = fmod(atan2(sin(dl) * cos(p2), cos(p1) * sin(p2) - sin(p1) * cos(p2) * cos(dl)) / k + 360.0, 360.0);
}

void putChats(JsonDocument& d) {
  JsonArray a = d["chats"].to<JsonArray>();
  for (int i = 0; i < chat::convCount(); i++) {
    chat::Conv c; if (!chat::conv(i, c)) continue;
    JsonObject o = a.add<JsonObject>();
    char ps[12]; peerStr(c.peer, ps); o["peer"] = ps;
    o["type"] = c.peer == chat::ALL ? "net" : c.peer == mesh::OPEN_CH ? "open" : "dm";
    char nm[48]; chat::peerName(c.peer, nm, sizeof(nm)); o["name"] = nm;
    o["ts"] = c.lastTs; o["unread"] = c.unread; o["count"] = c.count; o["mine"] = c.lastMine;
    o["kind"] = c.lastKind; o["dur"] = c.lastDurMs; o["preview"] = c.preview;
  }
  d["unread"] = chat::unread();
  d["rev"] = chat::changed();
  d["founder"] = mid::founder();                                  // our network: created here or joined
  time_t now = time(nullptr); if (now > 1600000000) d["now"] = (uint32_t)now;
}
void putEntry(JsonObject o, const chat::Entry& e, int idx) {
  o["i"] = idx; o["id"] = e.id;
  char f[12]; snprintf(f, sizeof(f), "!%08x", (unsigned)e.from); o["from"] = f;
  o["mine"] = e.mine; o["ts"] = e.ts; o["kind"] = e.kind; o["st"] = e.status;
  if (!e.mine) { o["rssi"] = e.rssi; o["snr"] = e.snr; if (e.hops != 0xFF) o["hops"] = e.hops; }
  if (e.kind == chat::TEXT) o["text"] = (const char*)e.text;   // a const char[] would be kept as a pointer (ArduinoJson 7): copy it
  else {
    o["dur"] = e.durMs; o["pkts"] = e.pkts; o["done"] = e.pktsDone;
    JsonArray w = o["env"].to<JsonArray>(); for (int k = 0; k < chat::ENV_N; k++) w.add(e.env[k]);
  }
}
int putThread(const char* q, String& out) {
  char ps[16], bs[12]; qval(q, "peer", ps, sizeof(ps)); qval(q, "before", bs, sizeof(bs));
  uint32_t peer = peerOf(ps);
  if (!peer) return bad(out, "peer", "all, open or !xxxxxxxx");
  int n = chat::count(peer), end = bs[0] ? atoi(bs) : n;
  if (end < 0) end = 0; if (end > n) end = n;
  int start = end > 40 ? end - 40 : 0;
  JsonDocument d;
  peerStr(peer, ps); d["peer"] = ps;                             // normalised (lower case)
  char nm[48]; chat::peerName(peer, nm, sizeof(nm)); d["name"] = nm;
  d["count"] = n; d["start"] = start; d["rev"] = chat::changed(); d["maxBytes"] = mesh::MAX_TEXT;
  if (peer != chat::ALL) { mesh::NodeInfo ni; if (mesh::nodeFind(peer, ni)) { d["heardAgo"] = ni.ageMs / 1000; d["rssi"] = ni.rssi; } }
  JsonArray a = d["msgs"].to<JsonArray>();
  for (int i = start; i < end; i++) { chat::Entry e; if (chat::get(peer, i, e)) putEntry(a.add<JsonObject>(), e, i); }
  serializeJson(d, out);
  return 200;
}
void putNode(JsonObject o, const mesh::NodeInfo& ni, bool havePos, double la, double lo) {
  char id[12]; snprintf(id, sizeof(id), "!%08x", (unsigned)ni.id); o["id"] = id;
  char nm[40]; mesh::nodeName(ni.id, nm, sizeof(nm)); o["name"] = nm;
  if (ni.shortName[0]) o["short"] = (const char*)ni.shortName;
  o["age"] = ni.ageMs / 1000; o["rssi"] = ni.rssi; o["snr"] = ni.snr;
  if (ni.hops != 0xFF) o["hops"] = ni.hops;
  if (ni.hasPos) {
    o["lat"] = ni.lat; o["lon"] = ni.lon; o["alt"] = ni.alt; o["posAge"] = ni.posAgeMs / 1000;
    if (havePos) { double m, b; distBrg(la, lo, ni.lat, ni.lon, m, b); o["dist"] = (int)lround(m); o["brg"] = (int)lround(b); }
  }
  if (ni.battery >= 0) { o["batt"] = ni.battery; if (ni.mv) o["mv"] = ni.mv; o["teleAge"] = ni.teleAgeMs / 1000; }
  o["unread"] = chat::unread(ni.id);
}
void putNodes(JsonDocument& d) {
  double la = 0, lo = 0; bool hp = ourPos(la, lo);
  d["havePos"] = hp; d["live"] = gps::hasFix();
  JsonArray a = d["nodes"].to<JsonArray>();
  int n = mesh::nodeAll();
  for (int i = 0; i < n; i++) { mesh::NodeInfo ni; if (mesh::nodeGet(i, ni) && ni.id != mesh::nodeId()) putNode(a.add<JsonObject>(), ni, hp, la, lo); }
  d["heard15"] = mesh::nodeCount();
}
uint32_t s_webPing = 0;                    // the ping started from the panel
void putPing(JsonDocument& d) {
  uint32_t to = 0, rtt = 0, route[8]; int n = 0;
  int st = mesh::pingState(to, rtt, route, n);
  bool mine = s_webPing && mesh::pingSeq() == s_webPing;
  d["mine"] = mine; d["busy"] = mesh::pingBusy();
  if (!mine) { d["state"] = s_webPing ? "other" : "none"; return; }
  static const char* ST[] = {"none", "sending", "waiting", "answered", "timeout", "notsent"};
  d["state"] = st >= 0 && st <= 5 ? ST[st] : "none";
  char id[12]; snprintf(id, sizeof(id), "!%08x", (unsigned)to); d["to"] = id;
  if (st == 3) {
    d["rtt"] = rtt;
    JsonArray r = d["route"].to<JsonArray>();
    for (int i = 0; i < n && i < 8; i++) { char x[40]; mesh::nodeName(route[i], x, sizeof(x)); r.add(x); }
    float rs, sn, up; bool hu; mesh::pingSignal(rs, sn, up, hu);
    d["rssi"] = rs; d["snr"] = sn; if (hu) d["upSnr"] = up;
  }
  d["timeout"] = mesh::pingTimeoutMs();
}

// ---------------------------------------------------------------- MAP
void putMap(JsonDocument& d) {
  if (!mapview::isOpen() && sdcard::state() == sdcard::MOUNTED) mapview::open();
  d["open"] = mapview::isOpen();
  if (!mapview::isOpen()) return;
  d["name"] = mapview::fileName(); d["built"] = mapview::builtDate();
  char v[96]; snprintf(v, sizeof(v), "%s-%s-%u", mapview::fileName(), mapview::builtDate(), (unsigned)mapview::entries()); d["v"] = v;   // tile cache key
  d["minZoom"] = mapview::minZoom(); d["maxZoom"] = mapview::maxZoom(); d["demZoom"] = mapview::demZoom();
  double b[4]; mapview::bbox(b);
  JsonArray a = d["bbox"].to<JsonArray>(); for (double v : b) a.add(v);
  int z0, z1; uint32_t n;                       // what the 3D views can use
  if (mapview::kindInfo(1, z0, z1, n)) { JsonObject o = d["dem"].to<JsonObject>(); o["zmin"] = z0; o["zmax"] = z1; o["tiles"] = n; }
  if (mapview::kindInfo(3, z0, z1, n)) { JsonObject o = d["bld"].to<JsonObject>(); o["zmin"] = z0; o["zmax"] = z1; o["tiles"] = n; }
}
void putMarks(JsonDocument& d) {
  double la, lo;
  if (ourPos(la, lo)) { JsonObject me = d["me"].to<JsonObject>(); me["lat"] = la; me["lon"] = lo; me["live"] = gps::hasFix(); if (gps::hasFix()) me["alt"] = gps::altM(); }
  d["name"] = mesh::ownerName();
  JsonArray ns = d["nodes"].to<JsonArray>();
  int n = mesh::nodeAll();
  for (int i = 0; i < n; i++) {
    mesh::NodeInfo ni; if (!mesh::nodeGet(i, ni) || !ni.hasPos || ni.id == mesh::nodeId()) continue;
    JsonObject o = ns.add<JsonObject>();
    char id[12]; snprintf(id, sizeof(id), "!%08x", (unsigned)ni.id); o["id"] = id;
    char nm[40]; mesh::nodeName(ni.id, nm, sizeof(nm)); o["name"] = nm;
    o["lat"] = ni.lat; o["lon"] = ni.lon; o["alt"] = ni.alt; o["age"] = ni.ageMs / 1000; o["posAge"] = ni.posAgeMs / 1000;
    o["rssi"] = ni.rssi; o["snr"] = ni.snr; if (ni.hops != 0xFF) o["hops"] = ni.hops;
  }
  // POINTs in the conversations (the newest 30 per conversation)
  JsonArray pts = d["points"].to<JsonArray>();
  for (int c = 0; c < chat::convCount() && pts.size() < 60; c++) {
    chat::Conv cv; if (!chat::conv(c, cv)) continue;
    int k = chat::count(cv.peer);
    for (int i = k > 30 ? k - 30 : 0; i < k; i++) {
      chat::Entry e; double pla, plo;
      if (!chat::get(cv.peer, i, e) || e.kind != chat::TEXT || !os::parsePoint(e.text, pla, plo)) continue;
      JsonObject o = pts.add<JsonObject>();
      o["lat"] = pla; o["lon"] = plo; o["ts"] = e.ts; o["mine"] = e.mine;
      char f[40]; if (e.mine) snprintf(f, sizeof(f), "%s", mesh::ownerName()); else mesh::nodeName(e.from, f, sizeof(f)); o["from"] = f;
      char ps[12]; peerStr(cv.peer, ps); o["peer"] = ps;
    }
  }
  // SOS heard from others
  JsonArray so = d["sos"].to<JsonArray>();
  for (int i = 0; i < sos::inCount(); i++) {
    sos::In in; if (!sos::inGet(i, in) || !in.hasPos || in.dismissed) continue;
    JsonObject o = so.add<JsonObject>();
    char nm[40]; mesh::nodeName(in.from, nm, sizeof(nm)); o["name"] = nm;
    char id[12]; snprintf(id, sizeof(id), "!%08x", (unsigned)in.from); o["id"] = id;
    o["lat"] = in.lat; o["lon"] = in.lon; o["type"] = sos::typeName(in.type); o["cancelled"] = in.cancelled;
    o["ago"] = (millis() - in.lastMs) / 1000; o["lastFix"] = in.lastFix;
  }
  if (sos::active()) d["mySos"] = sos::typeName(sos::type());
}
// terrain between two points from the DEM of the map file (radio path profile)
int profile(const char* body, String& out) {
  JsonDocument in;
  if (deserializeJson(in, body)) return bad(out, "", "bad json");
  double la1 = in["a"][0] | NAN, lo1 = in["a"][1] | NAN, la2 = in["b"][0] | NAN, lo2 = in["b"][1] | NAN;
  if (isnan(la1) || isnan(lo1) || isnan(la2) || isnan(lo2) || fabs(la1) > 85 || fabs(la2) > 85 || fabs(lo1) > 180 || fabs(lo2) > 180) return bad(out, "", "a / b: [lat, lon]");
  if (!mapview::isOpen()) return bad(out, "", "no map (.smap) on the SD card: no elevation data");
  if (mapview::demLoading()) { bad(out, "", "the elevation data is still loading: try again in a few seconds"); return 503; }
  int n = in["n"] | 200; if (n < 16) n = 16; if (n > 400) n = 400;
  double m, brg; distBrg(la1, lo1, la2, lo2, m, brg);
  if (m > 100000) return bad(out, "", "longer than 100 km");
  if (m < 1) return bad(out, "", "A and B are the same point");
  JsonDocument d;
  d["dist"] = m; d["brg"] = brg; d["freq"] = mesh::freqMHz();
  JsonArray e = d["elev"].to<JsonArray>();
  int have = 0;
  for (int i = 0; i < n; i++) {
    double t = (double)i / (n - 1);
    float h = mapview::elevationAt({la1 + (la2 - la1) * t, lo1 + (lo2 - lo1) * t}, NAN);
    if (isnan(h)) e.add(nullptr); else { e.add(roundf(h * 10) / 10); have++; }
  }
  d["have"] = have;
  serializeJson(d, out);
  return 200;
}


// ---------------------------------------------------------------- FILES (the SD card) / UPDATE (firmware)
bool mapName(const char* n) {                    // a plain file name of a map: letters, digits, . _ -, ends .smap
  size_t L = strlen(n);
  if (L < 6 || L > 47 || n[0] == '.' || strcasecmp(n + L - 5, ".smap") != 0) return false;
  for (const char* c = n; *c; c++) if (!isalnum((unsigned char)*c) && *c != '.' && *c != '_' && *c != '-') return false;
  return true;
}
bool trackName(const char* n) {
  size_t L = strlen(n);
  if (L < 12 || L > 59 || strncmp(n, "survey-", 7) != 0 || strcasecmp(n + L - 4, ".gpx") != 0) return false;
  for (const char* c = n; *c; c++) if (!isalnum((unsigned char)*c) && *c != '.' && *c != '-') return false;
  return true;
}
// where a map with this name is ("" = nowhere)
bool mapPath(const char* name, char* out, int n) {
  const char* dirs[] = {"/sdcard/maps", "/sdcard"};
  for (const char* d : dirs) { snprintf(out, n, "%s/%s", d, name); struct stat st; if (stat(out, &st) == 0) return true; }
  out[0] = 0; return false;
}
void putFiles(JsonDocument& d) {
  bool sd = sdcard::state() == sdcard::MOUNTED;
  JsonObject c = d["sd"].to<JsonObject>();
  c["ok"] = sd;
  if (sd) { c["type"] = sdcard::typeName(); c["total"] = sdcard::totalBytes(); c["used"] = sdcard::usedBytes(); }
  d["key"] = sec::ready();
  d["busy"] = websrv::transferring();
  JsonArray maps = d["maps"].to<JsonArray>();
  JsonArray tracks = d["tracks"].to<JsonArray>();
  if (sd) {
    const char* dirs[] = {"/sdcard/maps", "/sdcard"};
    for (const char* dn : dirs) {
      DIR* dd = opendir(dn); if (!dd) continue;
      struct dirent* e;
      char stale[4][64]; int ns = 0;
      while ((e = readdir(dd)) && maps.size() < 40) {
        size_t L = strlen(e->d_name);
        if (L > 10 && L < 60 && !strcmp(dn, "/sdcard/maps") && !strcasecmp(e->d_name + L - 10, ".smap.part") && !websrv::transferring() && ns < 4) { snprintf(stale[ns++], 64, "%s", e->d_name); continue; }
        if (L <= 5 || strcasecmp(e->d_name + L - 5, ".smap") != 0) continue;
        char path[160]; snprintf(path, sizeof(path), "%s/%s", dn, e->d_name);
        struct stat st; if (stat(path, &st) != 0) continue;
        JsonObject o = maps.add<JsonObject>();
        o["name"] = e->d_name; o["dir"] = dn + 7 /* "/sdcard" */; o["size"] = (double)st.st_size;
        o["active"] = !strcmp(mapview::filePath(), path);
        FILE* f = fopen(path, "rb"); uint8_t h[128];
        if (f && fread(h, 1, 128, f) == 128 && !memcmp(h, "SICHMAP1", 8)) {
          char b[33]; memcpy(b, h + 96, 32); b[32] = 0; for (char* q = b; *q; q++) if ((unsigned char)*q < 0x20 || (unsigned char)*q > 0x7e) *q = 0;
          o["built"] = b; o["zmin"] = h[12]; o["zmax"] = h[13]; o["dem"] = h[14] != 0;
          double bb[4]; memcpy(bb, h + 16, 32);
          JsonArray a = o["bbox"].to<JsonArray>(); for (double v : bb) a.add(v);
        } else o["bad"] = true;
        if (f) fclose(f);
      }
      closedir(dd);
      for (int i = 0; i < ns; i++) { char p2[160]; snprintf(p2, sizeof(p2), "%s/%s", dn, stale[i]); remove(p2); }   // a broken upload (power cut)
    }
    DIR* dd = opendir(vault::FOLDER);
    if (dd) {
      struct dirent* e;
      while ((e = readdir(dd)) && tracks.size() < 100) {
        char nm[64]; snprintf(nm, sizeof(nm), "%s", e->d_name);
        size_t L = strlen(nm);
        bool sealed = L > 3 && !strcmp(nm + L - 3, ".sx");
        if (sealed) nm[L - 3] = 0;
        if (!trackName(nm)) continue;
        bool dup = false; for (JsonObject t : tracks) if (!strcmp(t["name"] | "", nm)) { dup = true; if (sealed) t["sealed"] = true; }
        if (dup) continue;
        char path[128]; snprintf(path, sizeof(path), "%s/%s", vault::FOLDER, e->d_name);
        struct stat st; if (stat(path, &st) != 0) continue;
        JsonObject o = tracks.add<JsonObject>();
        o["name"] = nm; o["sealed"] = sealed; o["size"] = (double)(sealed && st.st_size > 36 ? st.st_size - 36 : st.st_size);
      }
      closedir(dd);
    }
    struct stat st;
    JsonObject ch = d["chat"].to<JsonObject>();
    int n = 0; for (int i = 0; i < chat::convCount(); i++) { chat::Conv cv; if (chat::conv(i, cv)) n += cv.count; }
    ch["messages"] = n; ch["convs"] = chat::convCount();
    ch["sealed"] = stat("/sdcard/sich/chat.sx", &st) == 0; if (ch["sealed"]) ch["size"] = (double)st.st_size;
    ch["foreign"] = stat("/sdcard/sich/chat.sx.bad", &st) == 0;
  }
  JsonObject pn = d["panel"].to<JsonObject>();
  pn["version"] = webpkg::version(); pn["source"] = webpkg::source(); pn["sd"] = webpkg::onSd(); pn["flash"] = webpkg::flashVersion();
}
int filesDel(const char* body, String& out) {
  JsonDocument in; if (deserializeJson(in, body)) return bad(out, "", "bad json");
  const char* kind = in["kind"] | ""; const char* name = in["name"] | "";
  if (sdcard::state() != sdcard::MOUNTED) return bad(out, "", "no SD card");
  if (!strcmp(kind, "map")) {
    if (!mapName(name)) return bad(out, "name", "not a map file name");
    char path[160]; if (!mapPath(name, path, sizeof(path))) return bad(out, "name", "no such map");
    bool active = !strcmp(mapview::filePath(), path);
    if (active) { mapview::close(); mapview::setPreferred(""); }
    bool ok = remove(path) == 0;
    if (active) { mapview::open(); drawFrame(); }
    if (!ok) return bad(out, "", "could not delete it");
  } else if (!strcmp(kind, "track")) {
    if (!trackName(name)) return bad(out, "name", "not a track file name");
    char p1[128], p2[128]; snprintf(p1, sizeof(p1), "%s/%s.sx", vault::FOLDER, name); snprintf(p2, sizeof(p2), "%s/%s", vault::FOLDER, name);
    struct stat st; bool any = false;
    if (stat(p1, &st) == 0) { vault::scrub(p1); any = true; }
    if (stat(p2, &st) == 0) { vault::scrub(p2); any = true; }
    if (!any) return bad(out, "name", "no such track");
  } else if (!strcmp(kind, "foreign")) {
    vault::scrub("/sdcard/sich/chat.sx.bad");
  } else return bad(out, "kind", "map / track / foreign");
  JsonDocument d; putFiles(d); serializeJson(d, out); return 200;
}
int filesUse(const char* body, String& out) {
  JsonDocument in; if (deserializeJson(in, body)) return bad(out, "", "bad json");
  const char* name = in["name"] | "";
  if (!mapName(name)) return bad(out, "name", "not a map file name");
  char path[160]; if (!mapPath(name, path, sizeof(path))) return bad(out, "name", "no such map");
  mapview::setPreferred(name); mapview::close();
  bool ok = mapview::open();
  if (!ok || strcmp(mapview::fileName(), name) != 0) { mapview::setPreferred(""); if (!ok) mapview::open(); drawFrame(); return bad(out, "name", "this map file does not open (damaged?)"); }
  drawFrame();
  JsonDocument d; putFiles(d); serializeJson(d, out); return 200;
}
int upCan(const char* body, String& out) {
  JsonDocument in; if (deserializeJson(in, body)) return bad(out, "", "bad json");
  const char* name = in["name"] | ""; double size = in["size"] | 0.0;
  if (!mapName(name)) return bad(out, "name", "use a .smap file name with letters, digits, . _ - (up to 47)");
  if (sdcard::state() != sdcard::MOUNTED) return bad(out, "", "no SD card");
  double fr = (double)sdcard::totalBytes() - (double)sdcard::usedBytes();
  if (size < 1024) return bad(out, "", "the file is too small to be a map");
  if (size >= 2147483648.0) return bad(out, "", "maps of 2 GB and more are not supported: export a smaller area");
  if (size + (1 << 20) > fr) { JsonDocument d; d["error"] = "not enough free space on the SD card"; d["free"] = fr; serializeJson(d, out); return 507; }
  out = "{\"ok\":true}"; return 200;
}
int upDone(const char* body, String& out) {
  JsonDocument in; if (deserializeJson(in, body)) return bad(out, "", "bad json");
  const char* name = in["name"] | "";
  if (!mapName(name)) return bad(out, "name", "bad name");
  char part[96], dst[96]; snprintf(part, sizeof(part), "/sdcard/maps/%s.part", name); snprintf(dst, sizeof(dst), "/sdcard/maps/%s", name);
  bool wasOpen = mapview::isOpen();
  mapview::close();                              // the old one may be this very file
  remove(dst);
  if (rename(part, dst) != 0) { remove(part); if (wasOpen) mapview::open(); return bad(out, "", "could not rename the uploaded file"); }
  mapview::setPreferred(name);
  bool ok = mapview::open() && !strcmp(mapview::fileName(), name);
  if (!ok) { mapview::close(); mapview::setPreferred(""); mapview::open(); }
  drawFrame();
  JsonDocument d; d["ok"] = true; d["name"] = name; d["active"] = ok;
  if (!ok) d["warn"] = "uploaded, but the map does not open (damaged?)";
  serializeJson(d, out); return 200;
}

void putFw(JsonDocument& d) {
  d["fw"] = FW_VERSION; d["variant"] = fwupd::variant(); d["chipRev"] = ESP.getChipRevision();
  fwupd::Slot a, b; fwupd::slots(a, b);
  JsonObject r = d["running"].to<JsonObject>();
  r["slot"] = a.label; r["version"] = FW_VERSION; r["built"] = a.built; r["build"] = a.elf;
  JsonObject o = d["other"].to<JsonObject>();
  o["slot"] = b.label; o["present"] = b.present; o["valid"] = b.valid; o["known"] = b.known;
  if (b.known) { o["version"] = b.version; o["built"] = b.built; }
  if (b.present) o["build"] = b.elf;
  d["probation"] = fwupd::probationLeftMs() / 1000;
  d["note"] = fwupd::note();
  d["canRollback"] = fwupd::canRollback();
  d["ready"] = fwupd::ready();
  if (fwupd::active() || fwupd::ready()) { d["upVersion"] = fwupd::upVersion(); d["pct"] = fwupd::percent(); }
  d["sos"] = sos::active();
}

// chat history as plain text (the web panel saves it as a file)
void chatText(String& o) {
  char nm[48], t[64], line[64];
  time_t now = time(nullptr);
  int tz = gps::tzOffset();
  o.reserve(32768);
  snprintf(t, sizeof(t), "!%08x", (unsigned)mesh::nodeId());
  o += "SICH-P4 chat history \xC2\xB7 "; o += mesh::ownerName(); o += " ("; o += t; o += ")\n";
  if (now > 1600000000) { struct tm m; gmtime_r(&now, &m); snprintf(line, sizeof(line), "exported %04d-%02d-%02d %02d:%02d UTC", m.tm_year + 1900, m.tm_mon + 1, m.tm_mday, m.tm_hour, m.tm_min); o += line; o += "\n"; }
  { char zn[32]; gps::zoneName(gps::zone(), false, zn, sizeof(zn)); snprintf(line, sizeof(line), "times: %s (now UTC%+d)\n", zn, tz); o += line; }
  for (int i = 0; i < chat::convCount(); i++) {
    chat::Conv cv; if (!chat::conv(i, cv)) continue;
    o += "\n== ";
    chat::peerName(cv.peer, nm, sizeof(nm)); o += nm;
    if (cv.peer == chat::ALL) o += " (channel)";
    else if (cv.peer != mesh::OPEN_CH) { snprintf(t, sizeof(t), " (!%08x)", (unsigned)cv.peer); o += t; }
    o += " ==\n";
    int k = chat::count(cv.peer);
    for (int j = 0; j < k; j++) {
      chat::Entry e; if (!chat::get(cv.peer, j, e)) continue;
      if (e.ts > 1600000000) { struct tm m; gps::toLocal((time_t)e.ts, m); snprintf(t, sizeof(t), "%04d-%02d-%02d %02d:%02d  ", m.tm_year + 1900, m.tm_mon + 1, m.tm_mday, m.tm_hour, m.tm_min); }
      else snprintf(t, sizeof(t), "(no clock)        ");
      o += t;
      if (e.mine) o += mesh::ownerName(); else { mesh::nodeName(e.from, nm, sizeof(nm)); o += nm; }
      o += ": ";
      if (e.kind == chat::VOICE) { snprintf(line, sizeof(line), "[voice %u:%02u]", (unsigned)((e.durMs + 500) / 60000), (unsigned)((e.durMs + 500) / 1000 % 60)); o += line; }
      else o += e.text;
      if (e.mine) {
        static const char* ST[] = {"queued", "sending", "sent", "delivered", "not delivered", ""};
        if (e.status < 5 && cv.peer != chat::ALL) { o += "  ["; o += ST[e.status]; o += "]"; }
      }
      o += "\n";
    }
  }
}
// a diagnostic report: no passwords, no position, no home network name
void diagJson(String& out) {
  JsonDocument d;
  d["format"] = "sich-p4-diag"; d["version"] = 1;
  time_t now = time(nullptr); if (now > 1600000000) d["utc"] = (uint32_t)now;
  d["uptime"] = millis() / 1000;
  d["reset"] = (int)esp_reset_reason();
  { JsonDocument f; putFw(f); d["firmware"] = f; }
  { JsonDocument st; putStatus(st);
    JsonObject g = st["gps"]; g.remove("lat"); g.remove("lon"); g.remove("lastLat"); g.remove("lastLon"); g.remove("alt");
    st["wifi"].as<JsonObject>().remove("ssid");
    d["status"] = st; }
  { JsonDocument r; putRadio(r); d["radio"] = r; }
  { JsonDocument f; putFiles(f); f.remove("tracks"); d["files"] = f; }
  d["panelMsg"] = webpkg::lastMsg();
  serializeJsonPretty(d, out);
}

// ---------------------------------------------------------------- the dispatcher (loop)
// ---------------------------------------------------------------- NAVIGATION (the device's NAV screen)
void putNav(JsonDocument& d) {
  JsonObject c = d["compass"].to<JsonObject>();
  c["ok"] = compass::available();
  if (compass::available()) {
    c["chip"] = compass::chipName(); c["cal"] = compass::calibrated();
    float h = compass::calibrated() ? compass::heading() : -1;
    if (h >= 0) c["hdg"] = (int)lroundf(h) % 360;
  }
  JsonObject g = d["gps"].to<JsonObject>();
  g["on"] = gps::isEnabled(); g["fix"] = gps::hasFix(); g["sats"] = gps::sats();
  if (gps::hasFix()) { g["lat"] = gps::lat(); g["lon"] = gps::lon(); g["alt"] = (int)lround(gps::altM()); g["spd"] = gps::speedKmh(); }
  if (gps::hasLastFix()) { JsonObject l = g["last"].to<JsonObject>(); l["lat"] = gps::lastLat(); l["lon"] = gps::lastLon(); }
  if (gps::timeValid()) { char hm[6]; gps::localHHMM(hm); g["time"] = hm; g["tz"] = gps::tzOffset(); }
  { nmeasky::Sky k; gps::sky(k);                                 // the satellites in view (GSV/GSA)
    g["fixType"] = k.fix; if (k.hdop > 0) g["hdop"] = k.hdop;
    JsonArray a = g["sky"].to<JsonArray>();
    for (int i = 0; i < k.n; i++) {
      JsonObject o = a.add<JsonObject>(); char sy[2] = {k.s[i].sys, 0};
      o["s"] = sy; o["p"] = k.s[i].prn; o["e"] = k.s[i].elev; o["a"] = k.s[i].az; o["n"] = k.s[i].snr; o["u"] = k.s[i].used;
    } }
  d["share"] = mesh::sharePos(); d["radio"] = mesh::isEnabled() && mesh::radioOk();
}

// ---------------------------------------------------------------- LORA MONITOR (the device's LORA screen)
void putMonitor(JsonDocument& d) {
  JsonObject r = d["radio"].to<JsonObject>();
  r["on"] = mesh::isEnabled(); r["ok"] = mesh::radioOk();
  if (mesh::isEnabled() && !mesh::radioOk()) r["why"] = mesh::failReason();
  r["freq"] = mesh::freqMHz(); r["sf"] = mesh::sf(); r["bw"] = mesh::bwKHz(); r["cr"] = mesh::cr(); r["tx"] = mesh::txPowerOut();
  d["rx"] = mesh::sniffTotal(); d["crc"] = mesh::sniffCrcErrors(); d["heard15"] = mesh::nodeCount();
  d["airUsed"] = mesh::airUsedMs(); d["airLimit"] = mesh::airLimitMs();
  JsonArray a = d["pkts"].to<JsonArray>();
  int n = mesh::sniffCount(); uint32_t now = millis();
  for (int i = 0; i < n && i < 40; i++) {                        // newest first
    mesh::SniffPkt k; if (!mesh::sniffGet(i, k)) continue;
    JsonObject o = a.add<JsonObject>();
    o["seq"] = k.seq; o["age"] = (now - k.ms) / 1000; if (k.utc) o["utc"] = k.utc;
    o["rssi"] = k.rssi; o["snr"] = roundf(k.snr * 10) / 10; o["len"] = k.len; o["crc"] = k.crcOk;
    o["type"] = os::dv::snif::typeOf(k);
    if (k.hdr) {
      char id[12]; snprintf(id, sizeof(id), "!%08x", (unsigned)k.from); o["from"] = id;
      char nm[40]; mesh::nodeName(k.from, nm, sizeof(nm)); o["name"] = nm;
      if (k.to == 0xFFFFFFFF) o["to"] = "all"; else { snprintf(id, sizeof(id), "!%08x", (unsigned)k.to); o["to"] = id; }
      if (k.hops != 0xFF) o["hops"] = k.hops;
      o["hopLimit"] = k.hopLimit;
    }
  }
}

// ---------------------------------------------------------------- ALL MESSAGES (one feed of every text heard)
void putFeed(JsonDocument& d) {
  int n = mesh::count();
  d["count"] = n; d["unread"] = mesh::unread();
  JsonArray a = d["msgs"].to<JsonArray>();
  for (int j = 0; j < n && j < 60; j++) {                        // newest first
    mesh::Message m; if (!mesh::get(n - 1 - j, m)) continue;
    JsonObject o = a.add<JsonObject>();
    char id[12]; snprintf(id, sizeof(id), "!%08x", (unsigned)m.from); o["from"] = id;
    char nm[40]; mesh::nodeName(m.from, nm, sizeof(nm)); o["name"] = nm;
    o["text"] = (const char*)m.text; o["rssi"] = m.rssi; o["snr"] = m.snr;
  }
}

// ---------------------------------------------------------------- DIAGNOSTICS (SETTINGS > DEVICE: components, last restart)
void putDiag(JsonDocument& d) {
  JsonArray a = d["parts"].to<JsonArray>();
  auto part = [&](const char* k, const char* model, const char* state, bool ok) {
    JsonObject o = a.add<JsonObject>(); o["k"] = k; o["model"] = model; o["state"] = state; o["ok"] = ok;
  };
  char s[32];
#ifdef SICH_HELTEC_V4
  part("mcu", "ESP32-S3R2", "ok", true);
  part("display", "SSD1315 0.96\" 128x64", "ok", true);
  snprintf(s, sizeof(s), "SX1262 + %s", mesh::femName());
  part("lora868", s, !mesh::has868() ? "missing" : (mesh::radioOk() ? "onair" : "off"), mesh::has868());
  {
    const bool sd = sdcard::state() == sdcard::MOUNTED && !sdcard::internal();
    if (sd) snprintf(s, sizeof(s), "%.1f GB", sdcard::totalBytes() / 1e9); else snprintf(s, sizeof(s), "missing");
    part("sd", "SPI, CS 48 / MOSI 47 / SCK 33 / MISO 34", s, sd);
  }
#else
  part("mcu", "ESP32-S3 N16R8", "ok", true);
  part("display", "ST7789V 2\" 320x240", "ok", true);
  part("lora868", "E22-900M30S SX1262", !mesh::has868() ? "missing" : (mesh::radioOk() ? "onair" : "off"), mesh::has868());
  part("lora433", "E22-400M30S SX1268", mesh::has433() ? "found" : "missing", mesh::has433());
  if (gps::isEnabled()) snprintf(s, sizeof(s), "%d", gps::sats()); else snprintf(s, sizeof(s), "off");
  part("gps", "HGLRC M100-5883", s, gps::isEnabled());
  part("compass", compass::available() ? compass::chipName() : "QMC5883L/P, HMC5883L, IST8310",
       compass::available() ? (compass::calibrated() ? "calibrated" : "found") : "missing", compass::available());
  part("knob", "KY-040 + MCP23017", mcpx::present() ? "ok" : "missing", mcpx::present());
  part("keyboard", "M5Stack CardKB", keyboard::present() ? "ok" : "missing", keyboard::present());
  part("audio", "INMP441 + MAX98357A", buzzer::audioReady() ? "ok" : "fail", buzzer::audioReady());
  bool sd = sdcard::state() == sdcard::MOUNTED;
  if (sd) snprintf(s, sizeof(s), "%.1f GB%s", sdcard::totalBytes() / 1e9, sdcard::internal() ? " flash" : ""); else snprintf(s, sizeof(s), "missing");
  part("sd", "SPI, CS = GPIO0", s, sd);
  d["i2c"] = compass::i2cScan();
#endif
  d["lastRestart"] = g_lastCrash;                               // "" = a normal start
  d["reset"] = (int)esp_reset_reason();
  if (g_dump1[0]) { JsonObject o = d["dump"].to<JsonObject>(); o["where"] = g_dump1; o["trace"] = g_dump2; }
  d["heap"] = ESP.getFreeHeap(); d["heapMin"] = ESP.getMinFreeHeap();
  d["psram"] = ESP.getFreePsram(); d["psramTotal"] = ESP.getPsramSize();
  d["internalBlock"] = heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL);
  d["uptime"] = millis() / 1000;
  d["chip"] = ESP.getChipModel(); d["chipRev"] = ESP.getChipRevision(); d["mhz"] = ESP.getCpuFreqMHz();
  d["fw"] = FW_VERSION; d["built"] = __DATE__ " " __TIME__;
  // the hotspot log: what each phone asked while joining (why the sign-in window did or did not open)
  JsonArray cl = d["captive"].to<JsonArray>();
  for (int i = 0, n = captlog::count(); i < n; i++) {
    captlog::Entry e; if (!captlog::get(i, e)) continue;
    JsonObject o = cl.add<JsonObject>();
    o["t"] = e.ms / 100 / 10.0; o["w"] = e.who; o["k"] = captlog::kindName(e.kind); o["c"] = e.code; o["x"] = e.what;
  }
}


// ---------------------------------------------------------------- ORLYK (the anonymous chat over the internet)
// The engine is the same one the device screens use (orlyk::Lock); a pairing started here shows on the
// device and the other way round. Codes, safety numbers and texts never leave the device but to this panel.
const char* orlykLink() {
  switch (orlyk::link()) {
    case orlyk::L_OFF: return "off"; case orlyk::L_NO_WIFI: return "no_wifi"; case orlyk::L_NO_STORE: return "no_store";
    case orlyk::L_CONNECTING: return "connecting"; case orlyk::L_ONLINE: return "online"; case orlyk::L_PHONE: return "online_phone"; default: return "error";
  }
}
const char* pairName(sn::PairState p) {
  static const char* N[] = {"none", "invite_wait", "invite_reply", "join_wait", "done", "failed"};
  return p <= sn::P_FAILED ? N[p] : "none";
}
void putOrlykShort(JsonObject o) {                         // in /api/status: enough to show a badge and to know when to reload
  o["ready"] = orlyk::ready(); o["on"] = orlyk::isOn(); o["link"] = orlykLink(); o["rev"] = orlyk::seq();
  int unread = 0;
  if (orlyk::ready()) { orlyk::Lock k; sn::ContactView v; for (int i = 0; k.e.contactView(i, v); i++) unread += v.unread; }
  o["unread"] = unread;
}
void putOrlyk(JsonDocument& d) {
  d["ready"] = orlyk::ready();
  d["on"] = orlyk::isOn(); d["link"] = orlykLink(); d["linkError"] = orlyk::linkError();
  d["relay"] = orlyk::relay(); d["pace"] = orlyk::pace(); d["rev"] = orlyk::seq();
  d["maxBytes"] = sn::MAX_TEXT; d["maxContacts"] = sn::MAX_CONTACTS;
  time_t now = time(nullptr); if (now > 1600000000) d["now"] = (uint32_t)now;
  if (!orlyk::ready()) return;
  orlyk::Lock k;
  JsonObject pr = d["pair"].to<JsonObject>();
  sn::PairState ps = k.e.pairState();
  pr["state"] = pairName(ps);
  if (ps == sn::P_INVITE_WAIT || ps == sn::P_INVITE_REPLY || ps == sn::P_JOIN_WAIT) pr["left"] = k.e.pairLeftMs() / 1000;
  if ((ps == sn::P_INVITE_WAIT || ps == sn::P_INVITE_REPLY) && k.e.inviteCode()[0]) {
    pr["code"] = k.e.inviteCode();
    static QRCode q; static uint8_t qb[160];                // the same QR the device shows (version 2, ECC M)
    if (qrcode_initText(&q, qb, 2, ECC_MEDIUM, k.e.inviteCode()) == 0) {
      JsonArray rows = pr["qr"].to<JsonArray>(); char row[64];
      for (int y = 0; y < q.size; y++) { for (int x = 0; x < q.size; x++) row[x] = qrcode_getModule(&q, x, y) ? '1' : '0'; row[q.size] = 0; rows.add(row); }
    }
  }
  if (ps == sn::P_DONE && k.e.pairContactId()) pr["contact"] = k.e.pairContactId();
  JsonArray a = d["contacts"].to<JsonArray>();
  int unread = 0;
  sn::ContactView v;
  for (int i = 0; k.e.contactView(i, v); i++) {
    JsonObject o = a.add<JsonObject>();
    o["id"] = v.id; o["name"] = v.name; o["verified"] = v.verified; o["unread"] = v.unread; unread += v.unread;
    if (v.lastHeard) o["heard"] = v.lastHeard;
    char sas[16]; sn::Engine::sasText(v.sas, sas); o["sas"] = sas;
    int n = k.e.msgCount(v.id);
    sn::Msg m;
    if (n && k.e.msgGet(v.id, n - 1, m)) { char pv[64]; snprintf(pv, sizeof(pv), "%.60s", m.text); o["preview"] = pv; o["mine"] = m.out; o["ts"] = m.unixT; }
  }
  d["unread"] = unread;
}
int orlykErr(String& out, int code, const char* why) { JsonDocument d; d["error"] = why; serializeJson(d, out); return code; }
bool orlykFind(orlyk::Lock& k, uint32_t id, sn::ContactView& v) {
  for (int i = 0; k.e.contactView(i, v); i++) if (v.id == id) return true;
  return false;
}
int putOrlykMsgs(const char* q, String& out) {
  if (!orlyk::ready()) return orlykErr(out, 503, "ORLYK did not start (no memory)");
  char is[12]; qval(q, "id", is, sizeof(is));
  uint32_t id = (uint32_t)strtoul(is, nullptr, 10);
  JsonDocument d;
  orlyk::Lock k; sn::ContactView v;
  if (!id || !orlykFind(k, id, v)) return bad(out, "id", "no such contact");
  d["id"] = v.id; d["name"] = v.name; d["verified"] = v.verified;
  char sas[16]; sn::Engine::sasText(v.sas, sas); d["sas"] = sas;
  if (v.lastHeard) d["heard"] = v.lastHeard;
  d["maxBytes"] = sn::MAX_TEXT;
  JsonArray a = d["msgs"].to<JsonArray>();
  sn::Msg m;
  for (int i = 0, n = k.e.msgCount(id); i < n; i++) if (k.e.msgGet(id, i, m)) {
    JsonObject o = a.add<JsonObject>();
    o["mine"] = m.out; o["ts"] = m.unixT; o["text"] = m.text;
    if (m.out) o["st"] = m.status;                          // 0 queued, 1 sent, 2 delivered, 3 not delivered
  }
  serializeJson(d, out);
  return 200;
}
// every change: POST /api/orlyk/<what>
int orlykPost(const char* op, const char* body, String& out) {
  if (!orlyk::ready()) return orlykErr(out, 503, "ORLYK did not start (no memory)");
  JsonDocument in; if (body[0] && deserializeJson(in, body)) return bad(out, "", "bad json");
  JsonDocument d;
  uint32_t id = in["id"] | 0u;
  if (!strcmp(op, "orlyk.set")) {
    if (in["relay"].is<const char*>() && !orlyk::setRelay(in["relay"])) return bad(out, "relay", "https://... (up to 95 characters)");
    if (in["pace"].is<int>()) { int p = in["pace"]; if (p != 5 && p != 15 && p != 30) return bad(out, "pace", "5, 15 or 30"); orlyk::setPace(p); }
    if (in["on"].is<bool>()) orlyk::setOn(in["on"]);
  } else if (!strcmp(op, "orlyk.invite")) {
    if (!orlyk::isOn()) orlyk::setOn(true);                 // a code needs the relay
    char c[15]; bool ok; { orlyk::Lock k; ok = k.e.inviteStart(c); }
    if (!ok) return bad(out, "", "12 contacts already: delete one first");
  } else if (!strcmp(op, "orlyk.join")) {
    const char* c = in["code"] | "";
    if (!orlyk::isOn()) orlyk::setOn(true);
    bool ok; { orlyk::Lock k; ok = k.e.joinStart(c); }
    if (!ok) return bad(out, "code", "not a valid code (12 characters), or 12 contacts already");
  } else if (!strcmp(op, "orlyk.cancel")) {
    orlyk::Lock k; if (k.e.pairState() != sn::P_DONE) k.e.pairCancel();
  } else {
    static const char* PER[] = {"orlyk.verify", "orlyk.rename", "orlyk.remove", "orlyk.read", "orlyk.send"};
    bool known = false; for (const char* x : PER) known |= !strcmp(op, x);
    if (!known) return orlykErr(out, 404, "unknown");
    orlyk::Lock k; sn::ContactView v;
    if (!id || !orlykFind(k, id, v)) return bad(out, "id", "no such contact");
    const char* name = in["name"] | "";
    if (strlen(name) >= sizeof(v.name)) return bad(out, "name", "up to 23 bytes");
    if (!strcmp(op, "orlyk.verify")) k.e.verify(id, name);
    else if (!strcmp(op, "orlyk.rename")) k.e.rename(id, name);
    else if (!strcmp(op, "orlyk.remove")) k.e.remove(id);
    else if (!strcmp(op, "orlyk.read")) k.e.markRead(id);
    else if (!strcmp(op, "orlyk.send")) {
      const char* t = in["text"] | "";
      if (!v.verified) return bad(out, "", "compare the safety numbers first");
      if (!t[0]) return bad(out, "text", "empty");
      if (strlen(t) > (size_t)sn::MAX_TEXT) return bad(out, "text", "too long: 320 bytes at most");
      if (!k.e.send(id, t)) return bad(out, "", "the outbox is full: wait for the queued messages");
      standby::poke();
    }
  }
  drawFrame();                                              // the device screen shows the change too
  d["ok"] = true; d["rev"] = orlyk::seq(); serializeJson(d, out); return 200;
}

// ---- SICH NETWORK (spec 10, 13): who is in it, invite / join with a code, certify, exclude ----
// the fingerprint people read to each other: the first 8 bytes of SHA-256(ed) as "AB12 CD34 EF56 7890"
void netFp(const uint8_t ed[32], char* out) {
  uint8_t h[32]; sec::sha256(ed, 32, h);
  snprintf(out, 24, "%02X%02X %02X%02X %02X%02X %02X%02X", h[0], h[1], h[2], h[3], h[4], h[5], h[6], h[7]);
}
void netHex(const uint8_t* b, int n, char* out) { for (int i = 0; i < n; i++) snprintf(out + 2 * i, 3, "%02x", b[i]); }
bool netUnhex(const char* h, uint8_t* o, int n) {
  if (!h || (int)strlen(h) != 2 * n) return false;
  for (int i = 0; i < n; i++) { unsigned v; if (sscanf(h + 2 * i, "%2x", &v) != 1) return false; o[i] = (uint8_t)v; }
  return true;
}
void putNet(JsonDocument& d) {
  d["ready"] = mid::ready();
  if (!mid::ready()) return;
  char fp[24]; netFp(mid::edPub(), fp);
  d["name"] = mid::netName(); d["role"] = mid::myRole(); d["fp"] = fp; d["gen"] = mid::gen(); d["excluded"] = mid::outMe();
  JsonArray a = d["members"].to<JsonArray>();
  {
    mid::Lock l;
    for (int i = 0; i < mid::peerCount(); i++) {
      mid::Peer* p = mid::peerAt(i); if (!p) continue;
      JsonObject o = a.add<JsonObject>();
      char id[12], nm[40], eh[65]; snprintf(id, sizeof(id), "!%08x", (unsigned)p->id); mesh::nodeName(p->id, nm, sizeof(nm));
      netFp(p->ed, fp); netHex(p->ed, 32, eh);
      o["id"] = id; o["name"] = nm; o["role"] = p->role; o["fp"] = fp; o["ed"] = eh;
    }
  }
  JsonObject j = d["join"].to<JsonObject>();
  static const char* ST[] = {"idle", "wait", "link", "done", "failed"};
  static const char* WHY[] = {"", "timeout", "code", "tries", "bad", "cancel"};
  const join::State st = join::state(); const join::Why w = join::why();
  j["state"] = st <= join::J_FAILED ? ST[st] : "idle"; j["inviter"] = join::inviter();
  j["left"] = join::secondsLeft();
  if (join::inviter() && st == join::J_WAIT) { j["code"] = join::code(); j["tries"] = join::triesLeft(); }
  if (st == join::J_FAILED) j["why"] = w <= join::W_CANCEL ? WHY[w] : "bad";
  if (st == join::J_LINK || st == join::J_DONE) {
    j["peer"] = join::peerName(); j["grantedRole"] = join::grantedRole();
    if (join::inviter()) { netFp(join::peerEd(), fp); j["peerFp"] = fp; }
  }
}
int netPost(const char* op, const char* body, String& out) {
  if (!mid::ready()) return bad(out, "", "the device has no network keys (locked?)");
  JsonDocument in; if (body[0] && deserializeJson(in, body)) return bad(out, "", "bad json");
  if (!strcmp(op, "net.invite")) {
    if (!join::invite()) return bad(out, "", "only a certified member can invite");
  } else if (!strcmp(op, "net.join")) {
    if (!join::start(mesh::ownerName(), in["code"] | "")) return bad(out, "code", "8 digits");
  } else if (!strcmp(op, "net.cancel")) {
    join::cancel(); join::idle();
  } else if (!strcmp(op, "net.certify") || !strcmp(op, "net.exclude")) {
    uint8_t ed[1][32];
    if (!netUnhex(in["ed"] | "", ed[0], 32)) return bad(out, "ed", "the member's key (64 hex)");
    if (!strcmp(op, "net.certify")) {
      const int role = in["role"] | 1;
      if (role != mid::ROLE_MEMBER && role != mid::ROLE_ADMIN) return bad(out, "role", "1 member, 2 admin");
      if (!mesh::certifyEd(ed[0], (uint8_t)role)) return bad(out, "", "not allowed (founder: member or admin; admin: member)");
    } else if (!mesh::excludeEds(ed, 1)) return bad(out, "", "only the founder can exclude");
  } else return bad(out, "", "unknown");
  drawFrame();
  JsonDocument d; putNet(d); serializeJson(d, out); return 200;
}

// ---------------------------------------------------------------- THE AIR: the LoRa scanner (scan.h)
//  POST scan.on {bands: 1 = 868, 2 = 433, 3 = both (none: as last time); view: "nodes" | "heard" | "chans"}: runs the
//       device on these bands until scan.off (or OFF on its screen), the phone asleep or not; gets the summary and
//       one list. On 868 the mesh pauses meanwhile.
//  POST scan.off, scan.focus {band, t} (t -1 = walk all channels), scan.clear
//  GET  scan?view=...: the same, without turning anything on. Nothing of a message's text is ever given.
const char* scanKind(const scan::Node& n) {
  switch (n.kind) {
    case foreign::K_MC_CHAT: return "chat"; case foreign::K_MC_REPEATER: return "repeater";
    case foreign::K_MC_ROOM: return "room"; case foreign::K_MC_SENSOR: return "sensor";
    case foreign::K_LW_JOIN: return "join"; case foreign::K_LW_UP: return "device"; case foreign::K_LW_DOWN: return "gateway";
  }
  if (n.proto != foreign::P_MESHTASTIC) return "";
  return n.defaultKey ? "public" : (n.direct ? "direct" : "private");
}
void scanChanText(int band, int t, char* o, int n) {
  const scan::Target& tg = scan::target(band, t);
  if (tg.proto == foreign::P_LORAWAN) { snprintf(o, n, "%s", tg.label); return; }
  char f[16]; snprintf(f, sizeof(f), "%.4f", tg.freq); int k = strlen(f); while (k > 0 && f[k - 1] == '0') f[--k] = 0;
  snprintf(o, n, "%s \xC2\xB7 %s", tg.label, f);
}
void scanId(uint8_t proto, uint8_t kind, uint32_t id, uint64_t eui, char* o, int n) {
  if (proto == foreign::P_MESHTASTIC) snprintf(o, n, "!%08lx", (unsigned long)id);
  else if (proto == foreign::P_LORAWAN && kind == foreign::K_LW_JOIN) snprintf(o, n, "%016llX", (unsigned long long)eui);
  else snprintf(o, n, "%08lX", (unsigned long)id);
}
void putScan(JsonDocument& d, const char* view) {
  uint32_t now = millis();
  d["has868"] = mesh::has868(); d["has433"] = mesh::has433();
  d["on868"] = scan::on(scan::B868); d["on433"] = scan::on(scan::B433);
  d["bands"] = os::scanui::s_bands;                   // what the scanner runs on (0: off; an SOS may hold 868 back)
  d["focus868"] = scan::focus(scan::B868); d["focus433"] = scan::focus(scan::B433);
  d["sweeps868"] = scan::sweeps(scan::B868); d["sweeps433"] = scan::sweeps(scan::B433);
  d["nodeN"] = scan::nodeCount(); d["heardN"] = scan::heardCount();
  d["view"] = view;
  char b[48];
  if (!strcmp(view, "heard")) {
    JsonArray a = d["heard"].to<JsonArray>();
    for (int i = 0; i < scan::heardCount(); i++) {
      scan::Heard h; if (!scan::heard(i, h)) continue;
      JsonObject o = a.add<JsonObject>();
      o["p"] = foreign::protoTag(h.f.proto);
      if (h.f.proto != foreign::P_LORA && (h.f.id || h.f.eui)) {
        scanId(h.f.proto, h.f.kind, h.f.id, h.f.eui, b, sizeof(b)); o["id"] = b;
        scan::Node nd; if (h.f.id && scan::nodeById(h.f.proto, h.f.id, nd) && nd.name[0]) o["name"] = nd.name;
      }
      const char* w = foreign::whatName(h.f, false); if (w) o["what"] = w;
      scanChanText(h.band, h.target, b, sizeof(b)); o["ch"] = b;
      o["rssi"] = h.rssi; o["snr"] = h.snr; o["len"] = h.len; o["age"] = (now - h.ms) / 1000;
    }
  } else if (!strcmp(view, "chans")) {
    JsonArray a = d["chans"].to<JsonArray>();
    for (int band = 0; band < scan::BAND_N; band++)
      for (int t = 0; t < scan::targetCount(band); t++) {
        const scan::Target& tg = scan::target(band, t);
        scan::Activity ac = scan::activity(band, t);
        JsonObject o = a.add<JsonObject>();
        o["b"] = band; o["t"] = t; o["label"] = tg.label; o["f"] = tg.freq; o["bw"] = tg.bw; o["sf"] = tg.sf;
        o["cad"] = ac.cad; o["pkts"] = ac.pkts;
        if (ac.pkts) o["rssi"] = ac.rssi;
        if (ac.lastMs) o["age"] = (now - ac.lastMs) / 1000;
        if (scan::focus(band) == t) o["focus"] = true;
      }
  } else {
    JsonArray a = d["nodes"].to<JsonArray>();
    static scan::Node (&ns)[scan::MAX_NODES] = psArray<scan::Node, scan::MAX_NODES>();
    int nn = scan::nodes(ns, scan::MAX_NODES);
    for (int i = 0; i < nn; i++) {
      const scan::Node& nd = ns[i];
      JsonObject o = a.add<JsonObject>();
      o["p"] = foreign::protoTag(nd.proto);
      scanId(nd.proto, nd.kind, nd.id, nd.eui, b, sizeof(b)); o["id"] = b;
      if (nd.name[0]) o["name"] = nd.name;
      if (nd.shortName[0]) o["short"] = nd.shortName;
      const char* k = scanKind(nd); if (k[0]) o["kind"] = k;
      if (nd.hasPos) { JsonArray ps = o["pos"].to<JsonArray>(); ps.add(nd.latE7 / 1e7); ps.add(nd.lonE7 / 1e7); }
      o["rssi"] = nd.rssi; o["snr"] = nd.snr;
      if (nd.hops >= 0) o["hops"] = nd.hops;
      o["n"] = nd.count; o["age"] = (now - nd.lastMs) / 1000;
      scanChanText(nd.band, nd.target, b, sizeof(b)); o["ch"] = b;
      if (nd.proto == foreign::P_MESHTASTIC) o["hash"] = nd.chHash;
    }
  }
}
const char* scanView(const char* v) { return v && (!strcmp(v, "heard") || !strcmp(v, "chans")) ? v : "nodes"; }
int scanOp(const char* op, const char* body, String& out) {
  JsonDocument d;
  if (!strcmp(op, "scan")) {                          // GET: the query string
    const char* v = strstr(body, "view=heard") ? "heard" : (strstr(body, "view=chans") ? "chans" : "nodes");
    putScan(d, v); serializeJson(d, out); return 200;
  }
  JsonDocument in; if (body[0] && deserializeJson(in, body)) return bad(out, "", "bad json");
  if (!strcmp(op, "scan.on")) {
    int bands = in["bands"] | os::scanui::s_last;          // none given: the bands it ran on last
    if (bands < 1 || bands > 3) return bad(out, "bands", "1, 2 or 3 expected");
    os::scanui::start(bands);
  } else if (!strcmp(op, "scan.off")) {
    os::scanui::stop();
  } else if (!strcmp(op, "scan.focus")) {
    int band = in["band"] | -1, t = in["t"] | -2;
    if (band < 0 || band >= scan::BAND_N) return bad(out, "band", "0 (868) or 1 (433) expected");
    if (t < -1 || t >= scan::targetCount(band)) return bad(out, "t", "a channel number or -1 expected");
    scan::setFocus(band, t);
  } else if (!strcmp(op, "scan.clear")) {
    scan::clear();
  } else return bad(out, "op", "unknown");
  putScan(d, scanView(in["view"] | "nodes")); serializeJson(d, out); return 200;
}

// fw.begin / fw.data / fw.end / fw.abort: a firmware from the phone (phonefw, above)
int phoneFw(const char* op, const char* body, String& out) {
  using namespace phonefw;
  JsonDocument in, d;
  // only the app writes a firmware this way; the web panel has its own upload (websrv: whole file, _fw.can)
  if (!s_viaPhone) { out = "{\"error\":\"only from the SICH Mesh app\"}"; return 403; }
  if (deserializeJson(in, body)) return bad(out, "", "the body is not JSON");
  if (strcmp(op, "fw.begin")) {                         // the rest belong to one transfer: its token
    const char* t = in["t"] | "";
    if (!s_on) { out = "{\"error\":\"no firmware transfer is running\"}"; return 409; }
    if (strcmp(t, s_tok)) { out = "{\"error\":\"another transfer is running\"}"; return 409; }
  }
  if (!strcmp(op, "fw.abort")) { drop("cancelled in the app"); out = "{\"ok\":true}"; return 200; }

  if (!strcmp(op, "fw.begin")) {
    // only the one paired phone gets here (s_viaPhone): its new start replaces its own earlier one that
    // lost its answers (a dropped link, a fw.begin answer that never arrived). This holds because phonelink stops
    // advertising while a phone is connected (one connection at a time): keep it so, or tie the transfer to s_conn.
    if (s_on) drop("started again from the app");
    char m[96]; const char* why = blocker(m, sizeof(m));
    if (!why && websrv::transferring()) why = "an upload is running: wait for it to finish";
    if (why) { bad(out, "", why); return 409; }
    const char* hb = in["hdr"] | "";
    size_t size = in["size"] | (size_t)0, hl = 0;
    uint8_t h[fwupd::HDR];
    if (mbedtls_base64_decode(h, sizeof(h), &hl, (const uint8_t*)hb, strlen(hb)) || hl != fwupd::HDR) return bad(out, "hdr", "not a firmware header");
    if (size < fwupd::HDR + 1024 || size > (8u << 20)) return bad(out, "size", "wrong size");
    fwupd::Hdr x;
    int e = fwupd::parseHeader(h, x);                   // the signature first: nothing unsigned goes further
    if (!e && fwupd::cmpVersion(x.version, FW_VERSION) <= 0) {
      d["error"] = "not newer than the running firmware"; d["running"] = FW_VERSION; d["offered"] = x.version;
      serializeJson(d, out); return 409;
    }
    s_buf = e ? nullptr : (uint8_t*)heap_caps_malloc(BLOCK, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    if (!e && !s_buf) { out = "{\"error\":\"out of memory\"}"; return 503; }
    if (!e) e = fwupd::begin(h, size);
    if (e) {
      free(s_buf); s_buf = nullptr;
      d["error"] = fwupd::errText(e); d["code"] = e; serializeJson(d, out); return 422;
    }
    s_on = true; s_off = fwupd::HDR; s_total = size; s_lastOff = (size_t)-1; s_lastLen = 0; s_t = millis();
    snprintf(s_ver, sizeof(s_ver), "%s", x.version);
    snprintf(s_tok, sizeof(s_tok), "%08lx%08lx", (unsigned long)esp_random(), (unsigned long)esp_random());
    Serial.printf("FW (phone): %s -> %s, %u bytes\n", FW_VERSION, s_ver, (unsigned)size);
    d["ok"] = true; d["version"] = s_ver; d["t"] = s_tok; d["block"] = BLOCK; d["next"] = s_off;
    serializeJson(d, out); return 200;
  }

  if (!strcmp(op, "fw.data")) {
    size_t off = in["off"] | (size_t)0, n = 0;
    const char* b64 = in["d"] | "";
    if (mbedtls_base64_decode(s_buf, BLOCK, &n, (const uint8_t*)b64, strlen(b64)) || !n) return bad(out, "d", "not base64 / too long");
    if (off == s_lastOff && n == s_lastLen && off + n == s_off) {   // its answer was lost: the phone sent it again
      d["ok"] = true; d["next"] = s_off; d["pct"] = fwupd::percent(); serializeJson(d, out); return 200;
    }
    if (off != s_off) { d["error"] = "wrong offset"; d["next"] = s_off; serializeJson(d, out); return 409; }
    if (s_off + n > s_total) { drop("more data than the header said"); return bad(out, "d", "more data than the header said"); }
    int e = fwupd::write(s_buf, n);
    if (e) {                                            // fwupd already threw the half-written slot away
      drop(fwupd::errText(e));
      d["error"] = fwupd::errText(e); d["code"] = e; serializeJson(d, out); return 422;
    }
    s_lastOff = off; s_lastLen = n; s_off += n; s_t = millis();
    d["ok"] = true; d["next"] = s_off; d["pct"] = fwupd::percent(); serializeJson(d, out); return 200;
  }

  if (!strcmp(op, "fw.end")) {
    if (s_off != s_total) { d["error"] = "not all of the file arrived"; d["next"] = s_off; serializeJson(d, out); return 409; }
    int e = fwupd::finish();                            // the image hash, then the bootloader's own image check
    s_on = false; free(s_buf); s_buf = nullptr;
    if (e) {
      Serial.printf("FW (phone): %s refused at the end: %s\n", s_ver, fwupd::errText(e));
      d["error"] = fwupd::errText(e); d["code"] = e; serializeJson(d, out); return 422;
    }
    Serial.printf("FW (phone): %s written, restarting into it\n", s_ver);
    s_restartAt = millis() + 1500;                      // the answer goes out first; the new one starts on probation
    d["ok"] = true; d["version"] = s_ver; d["restart"] = true; serializeJson(d, out); return 200;
  }
  return bad(out, "op", "unknown");
}

int api(const char* op, const char* body, String& out) {
  JsonDocument d;
  if (ks::locked()) {                                   // keystore.h: nothing personal before the PIN
    if (!strcmp(op, "status")) { d["locked"] = true; d["ks"] = (int)ks::state(); serializeJson(d, out); return 200; }
    d["error"] = "locked: enter the PIN on the device"; serializeJson(d, out); return 423;
  }
#ifdef SICH_HELTEC_V4
  // what this board has no hardware for (status "hw" tells the app): a clear answer instead of half-working
  // (Wi-Fi would start next to Bluetooth in the little internal RAM; no map, compass, speaker or second radio)
  if (!strncmp(op, "wifi.", 5) || !strcmp(op, "scan.on") || !strcmp(op, "map") || !strcmp(op, "map.profile") || !strcmp(op, "files.use") ||
      !strcmp(op, "nav.cal") || !strcmp(op, "compass.retry") || !strcmp(op, "voice.play")) {
    d["error"] = "not on this board (Heltec V4)"; serializeJson(d, out); return 404;
  }
#endif
  if (!strcmp(op, "scan") || !strncmp(op, "scan.", 5)) return scanOp(op, body, out);
  if (!strcmp(op, "orlyk")) { putOrlyk(d); serializeJson(d, out); return 200; }
  if (!strcmp(op, "orlyk.msgs")) return putOrlykMsgs(body, out);
  if (!strncmp(op, "orlyk.", 6)) return orlykPost(op, body, out);
  if (!strcmp(op, "status")) { putStatus(d); serializeJson(d, out); return 200; }
  if (!strcmp(op, "nav")) { putNav(d); serializeJson(d, out); return 200; }
  if (!strcmp(op, "nav.cal")) {                                  // start the compass calibration again (turn the device round)
    if (!compass::available()) return bad(out, "", "no compass found");
    compass::resetCal(); putNav(d); serializeJson(d, out); return 200;
  }
  if (!strcmp(op, "nav.announce")) {                             // send our position to the mesh now
    if (!mesh::isEnabled() || !mesh::radioOk()) return bad(out, "", "LoRa is off");
    if (!mesh::sharePos()) return bad(out, "", "sharing the position is off (SETTINGS)");
    if (!gps::hasFix()) return bad(out, "", "no GPS fix yet");
    mesh::announceNow(); putNav(d); d["sent"] = true; serializeJson(d, out); return 200;
  }
  if (!strcmp(op, "monitor")) { putMonitor(d); serializeJson(d, out); return 200; }
  if (!strcmp(op, "feed")) { putFeed(d); serializeJson(d, out); return 200; }
  if (!strcmp(op, "feed.read")) { mesh::markAllRead(); drawFrame(); putFeed(d); serializeJson(d, out); return 200; }
  if (!strcmp(op, "diag")) { putDiag(d); serializeJson(d, out); return 200; }
  if (!strcmp(op, "captive.clear")) { captlog::clear(); putDiag(d); serializeJson(d, out); return 200; }
  if (!strcmp(op, "compass.retry")) { compass::retry(); putDiag(d); serializeJson(d, out); return 200; }
  if (!strcmp(op, "device")) { putDevice(d); serializeJson(d, out); return 200; }
  if (!strcmp(op, "device.set")) return setDevice(body, out);
  if (!strcmp(op, "wifi")) { putWifi(d); serializeJson(d, out); return 200; }
  if (!strcmp(op, "wifi.scan")) {
    if (dev::wifiScanState() == 1 || dev::wifiScanState() == 3) return bad(out, "", "a developer Wi-Fi scan is running");
    if (webctl::s_scan != 1) {
      if (!(WiFi.getMode() & WIFI_MODE_STA)) { WiFi.mode(WIFI_AP_STA); webctl::s_scanStaOn = true; }
      WiFi.scanDelete();
      if (WiFi.scanNetworks(true) == WIFI_SCAN_FAILED) { webctl::s_scan = 0; return bad(out, "", "scan failed (Wi-Fi busy)"); }
      webctl::s_scan = 1;
    }
    putWifi(d); serializeJson(d, out); return 200;
  }
  if (!strcmp(op, "wifi.connect")) {
    JsonDocument in;
    if (deserializeJson(in, body)) return bad(out, "", "bad json");
    const char* s = in["ssid"] | ""; const char* p = in["pass"] | "";
    if (!s[0] || strlen(s) > 32) return bad(out, "ssid", "1-32 characters");
    if (strlen(p) > 63 || (p[0] && strlen(p) < 8)) return bad(out, "pass", "8-63 characters (or empty for an open network)");
    webctl::s_scanStaOn = false;
    wifinet::connect(s, p);
    putWifi(d); serializeJson(d, out); return 200;
  }
  if (!strcmp(op, "wifi.forget")) { wifinet::forget(); putWifi(d); serializeJson(d, out); return 200; }
  if (!strcmp(op, "wifi.enable")) {
    JsonDocument in; deserializeJson(in, body);
    if (!in["on"].is<bool>()) return bad(out, "on", "true / false expected");
    bool on = in["on"];
    if (!on && !webctl::s_hot) return bad(out, "on", "the hotspot is off: switching the home Wi-Fi off would cut the panel");
    wifinet::setEnabled(on); webctl::s_scanStaOn = false;
    putWifi(d); serializeJson(d, out); return 200;
  }
  if (!strcmp(op, "radio")) { putRadio(d); serializeJson(d, out); return 200; }
  if (!strcmp(op, "radio.region") || !strcmp(op, "radio.antenna")) {   // {r} | {gain}: dBi of the antenna (ERP cap)
    JsonDocument in; deserializeJson(in, body);
    if (radiotrial::s_on) radiotrial::revert("the region / antenna changed");
    if (op[6] == 'r') {
      if (!in["r"].is<int>()) return bad(out, "r", "a region index");
      if (in["r"].as<int>() == mesh::REG_FREE && !(in["accept"] | false))      // the user takes the responsibility, explicitly
        return bad(out, "accept", "FREE: frequency, power and airtime are the user's own responsibility - send accept: true");
      if (!mesh::setRegion(in["r"])) return bad(out, "r", "a region index");
    }
    else { float g = in["gain"] | -1.0f; if (!(g >= 0 && g <= 15)) return bad(out, "gain", "0-15 dBi"); mesh::setAntGain10((int)lroundf(g * 10)); }
    drawFrame(); putRadio(d); serializeJson(d, out); return 200;
  }
  if (!strcmp(op, "radio.try")) return radioTry(body, out);
  if (!strcmp(op, "radio.keep") || !strcmp(op, "radio.revert")) {
    if (!radiotrial::s_on) {                       // too late: tick() already put the old ones back
      d["error"] = String("no trial running: ") + (radiotrial::s_last[0] ? radiotrial::s_last : "nothing to do");
      putRadio(d); serializeJson(d, out); return 409;
    }
    if (op[6] == 'k') radiotrial::keep(); else { radiotrial::revert("reverted from the panel"); drawFrame(); }
    putRadio(d); serializeJson(d, out); return 200;
  }
  if (!strcmp(op, "radio.enable")) {
    JsonDocument in; deserializeJson(in, body);
    if (!in["on"].is<bool>()) return bad(out, "on", "true / false expected");
    if (radiotrial::s_on) radiotrial::revert(in["on"] ? "LoRa switched on" : "LoRa switched off during the trial");   // untested settings never stay
    mesh::setEnabled(in["on"]); drawFrame();
    putRadio(d); serializeJson(d, out); return 200;
  }
  if (!strcmp(op, "backup")) { putBackup(d); serializeJson(d, out); return 200; }
  if (!strcmp(op, "restore")) return restore(body, out);
  if (!strcmp(op, "chats")) { putChats(d); serializeJson(d, out); return 200; }
  if (!strcmp(op, "chat")) return putThread(body, out);
  if (!strcmp(op, "chat.send")) {
    JsonDocument in; if (deserializeJson(in, body)) return bad(out, "", "bad json");
    uint32_t peer = peerOf(in["peer"] | "");
    const char* t = in["text"] | "";
    if (!peer) return bad(out, "peer", "all, open or !xxxxxxxx");
    if (!t[0]) return bad(out, "text", "empty");
    if ((int)strlen(t) > mesh::MAX_TEXT) return bad(out, "text", "too long for one LoRa message");
    if (peer == mesh::OPEN_CH) return bad(out, "peer", "the open network is receive only");
    if (!chat::sendText(peer, t)) return bad(out, "", "the chat queue is full");
    chat::markRead(peer);
    standby::poke();
    d["ok"] = true; d["rev"] = chat::changed(); serializeJson(d, out); return 200;
  }
  if (!strcmp(op, "chat.delete")) {                             // a personal chat goes away; a channel keeps, emptied
    JsonDocument in; deserializeJson(in, body);
    uint32_t peer = peerOf(in["peer"] | "");
    if (!peer) return bad(out, "peer", "all, open or !xxxxxxxx");
    d["removed"] = chat::clearConv(peer); drawFrame();
    d["ok"] = true; d["rev"] = chat::changed(); serializeJson(d, out); return 200;
  }
  if (!strcmp(op, "chat.read")) {
    JsonDocument in; deserializeJson(in, body);
    uint32_t peer = peerOf(in["peer"] | "");
    if (!peer) return bad(out, "peer", "all, open or !xxxxxxxx");
    chat::markRead(peer); drawFrame();
    d["unread"] = chat::unread(); serializeJson(d, out); return 200;
  }
  if (!strcmp(op, "voice.play")) {
    JsonDocument in; deserializeJson(in, body);
    if (!in["id"].is<uint32_t>()) return bad(out, "id", "message id expected");
    voice::play(in["id"].as<uint32_t>());
    d["playing"] = voice::playingId(); serializeJson(d, out); return 200;
  }
  if (!strcmp(op, "net")) { putNet(d); serializeJson(d, out); return 200; }
  if (!strncmp(op, "net.", 4)) return netPost(op, body, out);
  if (!strcmp(op, "nodes")) { putNodes(d); serializeJson(d, out); return 200; }
  if (!strcmp(op, "node")) {
    char ids[16]; qval(body, "id", ids, sizeof(ids));
    uint32_t id = peerOf(ids); mesh::NodeInfo ni;
    if (!id || id == chat::ALL || !mesh::nodeFind(id, ni)) return bad(out, "id", "unknown node");
    double la = 0, lo = 0; bool hp = ourPos(la, lo);
    putNode(d["node"].to<JsonObject>(), ni, hp, la, lo);
    int8_t rs[64]; uint32_t ag[64]; int k = mesh::rssiHistory(id, rs, ag, 64);
    JsonArray h = d["hist"].to<JsonArray>();
    for (int i = 0; i < k; i++) { JsonArray p = h.add<JsonArray>(); p.add(rs[i]); p.add(ag[i] / 1000); }
    serializeJson(d, out); return 200;
  }
  if (!strcmp(op, "ping")) { putPing(d); serializeJson(d, out); return 200; }
  if (!strcmp(op, "ping.start")) {
    JsonDocument in; deserializeJson(in, body);
    uint32_t id = peerOf(in["id"] | "");
    if (!id || id == chat::ALL) return bad(out, "id", "!xxxxxxxx expected");
    if (mesh::pingBusy()) { d["error"] = "a ping is already running"; serializeJson(d, out); return 409; }
    uint32_t seq = mesh::ping(id);
    if (!seq) { d["error"] = "not sent (LoRa off or a ping is running)"; serializeJson(d, out); return 409; }
    s_webPing = seq;
    putPing(d); serializeJson(d, out); return 200;
  }
  if (!strcmp(op, "map")) { putMap(d); serializeJson(d, out); return 200; }
  if (!strcmp(op, "map.marks")) { putMarks(d); serializeJson(d, out); return 200; }
  if (!strcmp(op, "map.profile")) return profile(body, out);
  if (!strcmp(op, "files")) { putFiles(d); serializeJson(d, out); return 200; }
  if (!strcmp(op, "files.del")) return filesDel(body, out);
  if (!strcmp(op, "files.use")) return filesUse(body, out);
  if (!strcmp(op, "fw")) { putFw(d); serializeJson(d, out); return 200; }
  if (!strncmp(op, "fw.", 3) && strcmp(op, "fw.rollback")) return phoneFw(op, body, out);
  if (!strcmp(op, "fw.rollback")) {
    if (sos::active()) { bad(out, "", "an SOS is on: no restart now"); return 409; }
    if (websrv::transferring() || fwupd::active() || phonefw::active()) { bad(out, "", "an upload is running: wait for it to finish"); return 409; }
    int e = fwupd::rollback();
    if (e) { d["error"] = "no earlier firmware to go back to"; serializeJson(d, out); return 409; }
    webctl::s_rebootAt = millis() + 1500;
    putFw(d); serializeJson(d, out); return 200;
  }
  // internal (asked by the server itself)
  if (!strcmp(op, "_fw.can")) {
    char m[96]; const char* why = phonefw::blocker(m, sizeof(m));
    if (why) { bad(out, "", why); return 409; }
    out = "{\"ok\":true}"; return 200;
  }
  if (!strcmp(op, "_up.can")) return upCan(body, out);
  if (!strcmp(op, "_up.done")) return upDone(body, out);
  if (!strcmp(op, "_dl.chat")) { chatText(out); return 200; }
  if (!strcmp(op, "_dl.diag")) { diagJson(out); return 200; }
  if (!strcmp(op, "reboot")) {
    if ((websrv::transferring() || phonefw::active()) && !fwupd::ready()) { bad(out, "", "an upload is running: wait for it to finish"); return 409; }
    webctl::s_rebootAt = millis() + 800; out = "{\"ok\":true}"; return 200; }
  d["error"] = "unknown"; serializeJson(d, out); return 404;
}

// the API as the phone link calls it (main: phonelink::begin): the same operations, plus the firmware transfer
int phoneApi(const char* op, const char* body, String& out) {
  phonefw::s_viaPhone = true;
  int r = api(op, body, out);
  phonefw::s_viaPhone = false;
  return r;
}

void push(String& out) {
  JsonDocument d; d["t"] = "status";
  if (ks::locked()) { d["locked"] = true; d["ks"] = (int)ks::state(); }
  else putStatus(d);
  serializeJson(d, out);
}

}  // namespace webapi
