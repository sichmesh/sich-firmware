// ============================================================
//  fwnet.cpp  -  online firmware updates over Wi-Fi (see fwnet.h)
// ============================================================
#include <Arduino.h>
#include <esp_heap_caps.h>
#include <HTTPClient.h>
#include <NetworkClientSecure.h>
#include <ArduinoJson.h>
#include "config.h"
#include "fwnet.h"
#include "fwupd.h"
#include "wifinet.h"
#include "sos.h"
#include "websrv.h"
#include "seccore.h"
#include "web_keys.h"
#include "meshid.h"

int batteryCached();                     // main.cpp: battery %, -1 = unknown

namespace fwnet {
namespace {

constexpr uint32_t FIRST_MS   = 20000;                          // after the network came up
constexpr uint32_t EVERY_MS   = FW_CHECK_HOURS * 3600000UL;
constexpr uint32_t LATER_MS   = 24UL * 3600000UL;
constexpr uint32_t RESTART_MS = 3000;
constexpr uint32_t IDLE_MS    = 20000;                          // no data this long: the download broke off
constexpr int      MAXN       = 4;

volatile State s_st = IDLE;
volatile bool  s_task = false;
volatile int   s_pct = 0;
char     s_ver[25] = "", s_url[200] = "", s_err[96] = "";
uint32_t s_size = 0;
char     s_note[MAXN][2][72];
int      s_noteN = 0;
char     s_laterVer[25] = "";
uint32_t s_laterT = 0, s_doneT = 0;
uint32_t s_lastCheck = 0, s_connT = 0;
bool     s_wasConn = false, s_checkedThisLink = false;
volatile bool s_waitSos = false;
volatile bool s_cancel = false;

// a note line for the screen: whole UTF-8 characters only; bullets / arrows the bitmap fonts lack become '›'
void noteCopy(char* o, size_t n, const char* s) {
  size_t j = 0;
  while (*s && j + 1 < n) {
    const uint8_t u = (uint8_t)*s;
    int l = u < 0x80 ? 1 : (u >> 5) == 6 ? 2 : (u >> 4) == 14 ? 3 : (u >> 3) == 30 ? 4 : 1;
    if (l == 3 && (((uint8_t)s[1] == 0x80 && (uint8_t)s[2] == 0xA2) || (uint8_t)s[1] == 0x86)) { s += 3; if (j + 4 > n) break; memcpy(o + j, "\xE2\x80\xBA", 3); j += 3; continue; }   // • and arrows
    // typography the fonts lack: dashes -> '-', curly quotes / « » -> plain ones
    char rp = 0;
    if (l == 3 && (uint8_t)s[1] == 0x80) { uint8_t c = (uint8_t)s[2]; rp = (c == 0x93 || c == 0x94) ? '-' : (c == 0x98 || c == 0x99) ? '\'' : (c == 0x9C || c == 0x9D) ? '"' : 0; }
    if (l == 2 && u == 0xC2 && ((uint8_t)s[1] == 0xAB || (uint8_t)s[1] == 0xBB)) rp = '"';
    if (rp) { o[j++] = rp; s += l; continue; }
    if (j + l + 1 > n) break;
    for (int k = 0; k < l && s[k]; k++) o[j++] = s[k];
    s += l;
  }
  o[j] = 0;
}

void setErr(const char* e) { snprintf(s_err, sizeof(s_err), "%s", e); Serial.printf("UPDATE: %s\n", e); }

// why the server could not be reached, short enough for the UPDATES row:
//   "feed -1 TLS-7F00 RAM 23/18K"  (HTTP code, <0 = no link; the mbedTLS error if TLS failed; internal RAM free / biggest block)
void netErr(const char* what, int code, NetworkClientSecure& cli) {
  char e[96], tls[8] = "";
  if (code < 0) { char m[64]; int t = cli.lastError(m, sizeof(m)); if (t) snprintf(tls, sizeof(tls), "-%X", (unsigned)(t < 0 ? -t : t)); }
  snprintf(e, sizeof(e), "%s %d%s%s RAM %u/%uK", what, code, tls[0] ? " TLS" : "", tls,
           (unsigned)(heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024), (unsigned)(heap_caps_get_largest_free_block(MALLOC_CAP_INTERNAL) / 1024));
  setErr(e);
}

// a TLS link to the site. Trust does not come from the link: the feed is signed (latest.json.sig) and the
// firmware file carries its own ECDSA signature (fwupd checks it before a byte is written).
bool open(HTTPClient& http, NetworkClientSecure& cli, const char* url) {
  cli.setInsecure();
  http.useHTTP10(true);                                     // a plain body (no chunked transfer) for the stream reads below
  http.setTimeout(15000);
  http.setConnectTimeout(10000);
  http.setFollowRedirects(HTTPC_STRICT_FOLLOW_REDIRECTS);
  http.setUserAgent("SICH-S3/" FW_VERSION);
  if (!http.begin(cli, url)) return false;
  return true;
}

// GET a small file (max bytes); false + s_err on any problem
bool getSmall(const char* url, String& body, size_t max, const char* what) {
  NetworkClientSecure cli; HTTPClient http;
  char e[64];
  if (!open(http, cli, url)) { snprintf(e, sizeof(e), "%s: bad URL", what); setErr(e); return false; }
  int code = http.GET();
  if (code != 200) { netErr(what, code, cli); http.end(); return false; }
  int len = http.getSize();
  if (len > (int)max) { snprintf(e, sizeof(e), "%s: too big", what); setErr(e); http.end(); return false; }
  body = String();                                          // read at most max bytes (also when the length is not given)
  { NetworkClient* in = http.getStreamPtr(); char c[256]; uint32_t t0 = millis();
    while ((len < 0 || (int)body.length() < len) && body.length() <= max && millis() - t0 < 15000) {
      int av = in->available();
      if (av <= 0) { if (!http.connected()) break; delay(5); continue; }
      int k = in->readBytes(c, av < (int)sizeof(c) ? av : (int)sizeof(c));
      if (k > 0) body.concat(c, k);
    } }
  http.end();
  if (body.length() > max) { snprintf(e, sizeof(e), "%s: too big", what); setErr(e); return false; }
  if (len >= 0 && (int)body.length() != len) { snprintf(e, sizeof(e), "%s: cut off", what); setErr(e); return false; }
  return true;
}

void doCheck() {
  String body, sig;
  s_err[0] = 0;                                             // the reason shown is this check's
  if (!getSmall(FW_FEED_URL, body, 8192, "feed")) { s_st = NOFEED; return; }
  // the feed is signed with the release key: nobody between us and the site can show a fake "what is new"
  if (!getSmall(FW_FEED_URL ".sig", sig, 200, "sig")) { s_st = NOFEED; return; }
  { sig.trim();
    uint8_t rs[64], h[32]; bool ok = sig.length() == 128;
    for (int i = 0; ok && i < 64; i++) {
      auto nib = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
      int a = nib(sig[2 * i]), b = nib(sig[2 * i + 1]);
      if (a < 0 || b < 0) ok = false; else rs[i] = (uint8_t)(a << 4 | b);
    }
    if (ok) { sec::sha256(body.c_str(), body.length(), h); ok = sec::ecdsaVerify(WEB_SIGN_PUB, h, rs, 64); }
    if (!ok) { setErr("feed: bad signature"); s_st = NOFEED; return; } }

  JsonDocument d;
  if (deserializeJson(d, body)) { setErr("feed: not JSON"); s_st = NOFEED; return; }
  const char* var = d["variant"] | "";
  const char* ver = d["version"] | "";
  const char* url = d["url"] | "";
  uint32_t size = d["size"] | 0;
  if (strcmp(var, fwupd::variant()) != 0 || !ver[0] || strncmp(url, "https://", 8) != 0 || size < 1024) {
    setErr("feed: incomplete"); s_st = NOFEED; return;
  }
  if (fwupd::cmpVersion(ver, FW_VERSION) <= 0) { s_st = UPTODATE; Serial.printf("UPDATE: %s is the newest\n", FW_VERSION); return; }

  snprintf(s_ver, sizeof(s_ver), "%s", ver);
  snprintf(s_url, sizeof(s_url), "%s", url);
  s_size = size;
  s_noteN = 0;
  JsonArrayConst en = d["notes"]["en"], uk = d["notes"]["uk"];
  for (int i = 0; i < MAXN; i++) {
    const char* a = en[i] | "";
    const char* b = uk[i] | "";
    if (!a[0] && !b[0]) break;
    noteCopy(s_note[i][0], sizeof(s_note[i][0]), a[0] ? a : b);
    noteCopy(s_note[i][1], sizeof(s_note[i][1]), b[0] ? b : a);
    s_noteN = i + 1;
  }
  Serial.printf("UPDATE: %s available (running %s)\n", s_ver, FW_VERSION);
  s_st = AVAILABLE;
}

void doDownload() {
  s_pct = 0;
  NetworkClientSecure cli; HTTPClient http;
  if (!open(http, cli, s_url)) { setErr("download: bad URL"); s_st = FAILED; return; }
  int code = http.GET();
  if (code != 200) { netErr("download", code, cli); http.end(); s_st = FAILED; return; }
  int total = http.getSize();
  if (total <= (int)fwupd::HDR || (uint32_t)total != s_size) { setErr("download: wrong size"); http.end(); s_st = FAILED; return; }
  NetworkClient* in = http.getStreamPtr();

  const size_t BN = 4096;
  uint8_t* buf = (uint8_t*)malloc(BN);
  if (!buf) { setErr("download: no memory"); http.end(); s_st = FAILED; return; }
  uint8_t hdr[fwupd::HDR]; size_t hn = 0, got = 0;
  bool begun = false; int e = 0; uint32_t tData = millis();

  while (got < (size_t)total) {
    if (s_cancel) { e = -2; break; }
    size_t av = in->available();
    if (!av) {
      if (!http.connected() || millis() - tData > IDLE_MS) { e = fwupd::E_BROKEN; break; }
      delay(2); continue;
    }
    size_t want = av < BN ? av : BN;
    if (want > (size_t)total - got) want = total - got;
    int k = in->readBytes(buf, want);
    if (k <= 0) continue;
    tData = millis(); got += k;
    size_t off = 0;
    if (!begun) {                                           // the 192-byte header first: signature checked before any write
      size_t c = (size_t)k < fwupd::HDR - hn ? (size_t)k : fwupd::HDR - hn;
      memcpy(hdr + hn, buf, c); hn += c; off = c;
      if (hn < fwupd::HDR) continue;
      { fwupd::Hdr x;                                       // only the offered, newer version (no going back to an old signed file)
        e = fwupd::parseHeader(hdr, x);
        if (!e && (fwupd::cmpVersion(x.version, FW_VERSION) <= 0 || strcmp(x.version, s_ver) != 0)) { e = -1; setErr("download: not the offered newer version"); break; } }
      if (e) break;
      e = fwupd::begin(hdr, total);
      if (e) break;
      begun = true;
    }
    if (off < (size_t)k && (e = fwupd::write(buf + off, k - off)) != 0) break;
    s_pct = (int)((uint64_t)got * 100 / total);
  }
  free(buf);
  http.end();
  if (!e && begun) e = fwupd::finish();
  else if (begun) fwupd::abort();
  if (e == -2) { setErr("download: cancelled"); later(); s_st = AVAILABLE; return; }   // the user stopped it: the old firmware stays
  if (e) {
    if (e > 0) { char m[96]; snprintf(m, sizeof(m), "%s", fwupd::errText(e)); setErr(m); }
    s_st = FAILED; return;
  }
  s_pct = 100;
  s_doneT = millis();
  s_st = DONE;
  Serial.printf("UPDATE: %s written, restarting\n", s_ver);
}

void task(void* arg) {
  if ((intptr_t)arg == 1) doDownload(); else doCheck();
  s_lastCheck = millis();
  s_task = false;
  vTaskDelete(nullptr);
}

bool run(int what) {
  if (s_task) return false;
  s_task = true;
  s_st = what == 1 ? DOWNLOADING : CHECKING;
  if (xTaskCreatePinnedToCore(task, "fwnet", 12288, (void*)(intptr_t)what, 1, nullptr, 0) != pdPASS) {
    s_task = false; s_st = FAILED; setErr("no task"); return false;
  }
  return true;
}

}  // namespace

void begin() { for (auto& n : s_note) n[0][0] = n[1][0] = 0; }

void tick() {
  if (s_st == DONE) {
    bool sosNow = sos::active() || sos::inActive() > 0;
    if (sosNow) { s_waitSos = true; return; }               // an SOS is on the screen: restart after it
    if (s_waitSos) { s_waitSos = false; s_doneT = millis(); } // SOS gone: the countdown starts again
    if (millis() - s_doneT >= RESTART_MS) { mid::flush(); websrv::stop(); delay(100); ESP.restart(); }
    return;
  }
  bool conn = wifinet::isConnected();
  if (conn && !s_wasConn) { s_connT = millis(); s_checkedThisLink = false; }
  s_wasConn = conn;
  if (!conn || s_task || s_st == DOWNLOADING || fwupd::active() || fwupd::ready()) return;
  bool first = !s_checkedThisLink && millis() - s_connT >= FIRST_MS;
  bool again = s_checkedThisLink && s_st != AVAILABLE && millis() - s_lastCheck >= EVERY_MS;
  if (first || again) { s_checkedThisLink = true; run(0); }
}

State state() { return s_st; }
bool busy() { return s_st == CHECKING || s_st == DOWNLOADING || s_st == DONE; }

bool checkNow() {
  if (!wifinet::isConnected() || s_task || s_st == DOWNLOADING || s_st == DONE) return false;
  s_checkedThisLink = true;
  s_laterVer[0] = 0;                                        // asked by hand: show what it finds
  return run(0);
}

const char* newVersion() { return s_ver; }
int noteCount() { return s_noteN; }
const char* note(int i, bool ua) { return i >= 0 && i < s_noteN ? s_note[i][ua ? 1 : 0] : ""; }

bool offer() {
  if (s_st != AVAILABLE) return false;
  if (s_laterVer[0] && !strcmp(s_laterVer, s_ver) && millis() - s_laterT < LATER_MS) return false;
  return true;
}
void later() { snprintf(s_laterVer, sizeof(s_laterVer), "%s", s_ver); s_laterT = millis(); }
void dismiss() { if (s_st == FAILED) s_st = s_ver[0] ? AVAILABLE : IDLE; later(); }

int install() {
  if (s_st != AVAILABLE && s_st != FAILED) return RF_STATE;
  if (!s_ver[0] || !s_url[0]) return RF_STATE;
  if (!wifinet::isConnected()) return RF_WIFI;
  if (sos::active()) return RF_SOS;
  if (fwupd::probation()) return RF_CHECKING;
  if (fwupd::active() || fwupd::ready()) return RF_BUSY;
  int b = batteryCached();
  if (b >= 0 && b < 25) return RF_BATTERY;
  s_err[0] = 0; s_cancel = false;
  return run(1) ? RF_OK : RF_STATE;
}

const char* why(int r, bool ua) {
  switch (r) {
    case RF_SOS:     return ua ? "спершу скасуйте SOS" : "cancel the SOS first";
    case RF_BATTERY: return ua ? "зарядіть батарею (мін. 25%)" : "charge the battery (25% min)";
    case RF_WIFI:    return ua ? "немає Wi-Fi" : "no Wi-Fi";
    case RF_CHECKING: return ua ? "нова прошивка ще перевіряється (30 с)" : "the new firmware is still being checked (30 s)";
    case RF_BUSY:    return ua ? "прошивка вже записана: перезапустіть" : "a firmware is already written: restart first";
    case RF_STATE:   return ua ? "оновлення недоступне" : "no update to install";
  }
  return "";
}

void cancel() { if (s_st == DOWNLOADING) s_cancel = true; }
int percent() { return s_pct; }
const char* error() { return s_err; }
bool waitingSos() { return s_st == DONE && s_waitSos; }
uint32_t restartInMs() { uint32_t e = millis() - s_doneT; return s_st == DONE && e < RESTART_MS ? RESTART_MS - e : 0; }

}  // namespace fwnet
