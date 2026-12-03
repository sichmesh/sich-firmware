// ============================================================
//  websrv.cpp  -  SICH WEB server (see websrv.h)
// ============================================================
#include "websrv.h"
#include "webpkg.h"
#include "seccore.h"
#include "keystore.h"
#include "wifinet.h"
#include "web_recovery.h"
#include "config.h"
#include "mapview.h"
#include "fwupd.h"
#include "vault.h"
#include "captlog.h"
#include <esp_http_server.h>
#include <Preferences.h>
#include <ArduinoJson.h>
#include <lwip/sockets.h>
#include <lwip/inet.h>
#include "esp_heap_caps.h"
#include "freertos/semphr.h"
#include <WiFi.h>
#include <sys/stat.h>
#include <time.h>

namespace websrv {
namespace {

constexpr uint32_t ITER = 20000;               // PBKDF2 rounds (the browser does them at login)
constexpr int      N_NONCE = 8, N_SESS = 6, N_WS = 6;
constexpr uint32_t NONCE_MS = 60000, IDLE_MS = 30 * 60000UL, MAX_SESS_MS = 12 * 3600000UL;
constexpr size_t   BODY_MAX = 4096;

httpd_handle_t s_h = nullptr;
ApiFn  s_api = nullptr;
PushFn s_push = nullptr;
portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

// ---- auth state ----
uint8_t  s_salt[16], s_dk[32];
char     s_shown[16] = "";                     // device-made password, RAM only (never stored: only its hash is)
bool     s_own = false;                        // the user set his own password
// wrong logins are counted per phone (its address): a stranger on the hotspot can lock out only himself
constexpr int N_FAIL = 8;
struct Fail { uint32_t ip; int n; uint32_t t0, ms, last; } s_fail[N_FAIL];
// login challenges: at most 2 live per phone, so nobody can push another phone's challenge out
struct Nonce { uint8_t v[16]; uint32_t t, ip; bool live; } s_nonce[N_NONCE];
// a session works only from the address that logged in (a copied cookie is useless on another phone)
struct Sess { char tok[33]; uint32_t born, last, ip; bool on; } s_sess[N_SESS];
struct Ws { int fd; char tok[33]; } s_ws[N_WS];
int      s_wsN = 0;

// ---- loop() call slot (the server task handles one request at a time) ----
SemaphoreHandle_t s_done = nullptr, s_callMx = nullptr;
volatile bool s_pending = false, s_stopping = false, s_started = false, s_cancel = false;
char     s_op[24];
char*    s_body = nullptr;
String   s_out;
int      s_code = 0;
uint32_t s_nextPush = 0;
volatile bool s_xbusy = false;                 // a big transfer (firmware / map) runs in its own task
volatile int  s_xpct = -1;                     // its progress for the live status (-1 = none)
volatile int  s_xfd = -1;                      // its socket (stop() shuts it down so a blocked recv returns)
volatile int  s_xclose = -1;                   // close this socket after the request is completed
char     s_xwhat[48] = "";

const char* ALPHA = "abcdefghjkmnpqrstuvwxyz23456789";   // no 0/o, 1/l/i

void hex(const uint8_t* b, int n, char* out) { static const char* H = "0123456789abcdef"; for (int i = 0; i < n; i++) { out[2 * i] = H[b[i] >> 4]; out[2 * i + 1] = H[b[i] & 15]; } out[2 * n] = 0; }
bool unhex(const char* s, uint8_t* out, int n) {
  if (!s || (int)strlen(s) != 2 * n) return false;
  for (int i = 0; i < 2 * n; i++) {
    char c = s[i]; int v = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
    if (v < 0) return false;
    if (i & 1) out[i / 2] |= v; else out[i / 2] = v << 4;
  }
  return true;
}

void saveAuth() {
  Preferences p; p.begin("web", false);
  p.putBytes("salt", s_salt, 16); p.putBytes("dk", s_dk, 32); p.putUInt("iter", ITER); p.putBool("own", s_own);
  p.remove("shown");                                // an old record kept the password itself next to its hash
  p.end();
}
void makePassword() {
  uint8_t r[10]; sec::random(r, sizeof(r));
  for (int i = 0; i < 10; i++) s_shown[i] = ALPHA[r[i] % 31];
  s_shown[10] = 0;
  sec::random(s_salt, 16);
  sec::pbkdf2(s_shown, s_salt, 16, ITER, s_dk);
  s_own = false;
  saveAuth();
}

// ---- one-time login code: the ONLY way into the panel on SICH-S3 (no fixed password) ----
// 6 digits from the hardware RNG, shown only on the device screen; made when a phone joins the hotspot or opens
// the login page; lives 2 min, works once (burnt at the first login), 5 wrong tries -> a new one, plus a
// lock-out per phone; the right code over an old / foreign challenge kills it at once. The browser proves the code (PBKDF2 20000 rounds + HMAC over a one-use nonce): the code
// itself never travels, and a captured exchange is useless after the 2 minutes / the first login.
constexpr uint32_t OTP_MS = 120000, OTP_ITER = 20000;
constexpr int OTP_TRIES = 5;
char     s_otp[7] = "";
uint8_t  s_otpSalt[16];
uint32_t s_otpT = 0;
int      s_otpFails = 0;
uint8_t  s_otpDk[32]; bool s_otpDkOk = false;    // PBKDF2 of the live code (made once per code, ~1 s)
volatile bool s_otpShow = false;               // the window should be on the screen (a new code / a phone joined)
portMUX_TYPE s_otpMux = portMUX_INITIALIZER_UNLOCKED;
bool otpLiveL() { return s_otp[0] && millis() - s_otpT < OTP_MS; }     // under s_otpMux
bool otpLive() { portENTER_CRITICAL(&s_otpMux); bool l = otpLiveL(); portEXIT_CRITICAL(&s_otpMux); return l; }
// a new code (always shown: somebody needs it). onlyIfDead: keep a live one (check-and-set in one step)
bool otpMake(bool onlyIfDead = false) {
  uint32_t v; sec::random(&v, sizeof(v));
  char c[7]; snprintf(c, sizeof(c), "%06u", (unsigned)(v % 1000000));
  uint8_t salt[16]; sec::random(salt, 16);
  bool made = false;
  portENTER_CRITICAL(&s_otpMux);
  if (!onlyIfDead || !otpLiveL()) {
    memcpy(s_otp, c, 7); memcpy(s_otpSalt, salt, 16); s_otpT = millis(); s_otpFails = 0; s_otpDkOk = false;
    s_otpShow = true; made = true;
  }
  portEXIT_CRITICAL(&s_otpMux);
  memset(c, 0, sizeof(c));
  return made;
}
void otpClear() {
  portENTER_CRITICAL(&s_otpMux); memset(s_otp, 0, sizeof(s_otp)); s_otpDkOk = false; memset(s_otpDk, 0, 32); s_otpShow = false; portEXIT_CRITICAL(&s_otpMux);
}
// the key of the live code (server task only); false = no live code
bool otpKey(uint8_t dk[32]) {
  char c[7]; uint8_t salt[16]; uint32_t t; bool ok;
  portENTER_CRITICAL(&s_otpMux);
  ok = otpLiveL(); bool have = s_otpDkOk; if (have) memcpy(dk, s_otpDk, 32);
  memcpy(c, s_otp, 7); memcpy(salt, s_otpSalt, 16); t = s_otpT;
  portEXIT_CRITICAL(&s_otpMux);
  if (!ok) return false;
  if (!have) {
    sec::pbkdf2(c, salt, 16, OTP_ITER, dk);
    portENTER_CRITICAL(&s_otpMux);
    if (s_otpT == t && s_otp[0]) { memcpy(s_otpDk, dk, 32); s_otpDkOk = true; }   // still the same code
    else ok = false;                                                                // replaced meanwhile
    portEXIT_CRITICAL(&s_otpMux);
  }
  memset(c, 0, sizeof(c));
  return ok;
}

// ---- who is asking: the phone's address (IPv4, also when the socket is IPv6) ----
uint32_t peerIp(httpd_req_t* r) {
  int fd = httpd_req_to_sockfd(r);
  struct sockaddr_storage a; socklen_t al = sizeof(a);
  if (getpeername(fd, (struct sockaddr*)&a, &al) != 0) return 0;
  if (a.ss_family == AF_INET) return ((struct sockaddr_in*)&a)->sin_addr.s_addr;
  if (a.ss_family == AF_INET6) {
    const uint8_t* b = (const uint8_t*)&((struct sockaddr_in6*)&a)->sin6_addr;
    uint32_t h = 2166136261u; for (int i = 0; i < 16; i++) h = (h ^ b[i]) * 16777619u;   // a real IPv6 address: a 32-bit tag
    bool mapped = b[10] == 0xff && b[11] == 0xff; for (int i = 0; i < 10; i++) if (b[i]) mapped = false;
    if (mapped) { uint32_t v; memcpy(&v, b + 12, 4); return v; }
    return h | 1;
  }
  return 0;
}

// ---- lock-out per phone: 5 wrong -> 30 s, then doubling up to 15 min ----
Fail* failOf(uint32_t ip, bool make) {
  for (auto& f : s_fail) if (f.n && f.ip == ip) return &f;
  if (!make) return nullptr;
  Fail* best = nullptr;
  for (auto& f : s_fail) {                      // a free row, else the oldest one that is not locked now
    if (!f.n) { best = &f; break; }
    bool locked = f.ms && millis() - f.t0 < f.ms;
    if (!locked && (!best || millis() - f.last > millis() - best->last)) best = &f;
  }
  if (!best) { best = &s_fail[0]; for (auto& f : s_fail) if (millis() - f.last > millis() - best->last) best = &f; }
  *best = Fail{ip, 0, 0, 0, millis()};
  return best;
}
bool lockedNow(uint32_t ip, uint32_t& left) {
  left = 0;
  portENTER_CRITICAL(&s_mux);
  Fail* f = failOf(ip, false); bool lk = false;
  if (f && f->ms) {
    uint32_t e = millis() - f->t0;
    if (e >= f->ms) f->ms = 0; else { left = f->ms - e; lk = true; }
  }
  portEXIT_CRITICAL(&s_mux);
  return lk;
}
void failed(uint32_t ip) {
  portENTER_CRITICAL(&s_mux);
  Fail* f = failOf(ip, true);
  f->n++; f->last = millis();
  if (f->n >= 5) {
    uint32_t d = 30000UL << (f->n - 5 > 5 ? 5 : f->n - 5);
    if (d > 15 * 60000UL) d = 15 * 60000UL;
    f->t0 = millis(); f->ms = d;
  }
  portEXIT_CRITICAL(&s_mux);
}
void failsClear(uint32_t ip) {
  portENTER_CRITICAL(&s_mux);
  if (Fail* f = failOf(ip, false)) f->n = 0, f->ms = 0;
  portEXIT_CRITICAL(&s_mux);
}
void failsClearAll() { portENTER_CRITICAL(&s_mux); for (auto& f : s_fail) f.n = 0, f.ms = 0; portEXIT_CRITICAL(&s_mux); }

// ---- sessions ----
int sessFind(const char* tok) {
  if (!tok || strlen(tok) != 32) return -1;
  uint32_t now = millis();
  for (int i = 0; i < N_SESS; i++) {
    Sess& s = s_sess[i];
    if (!s.on) continue;
    if (now - s.last > IDLE_MS || now - s.born > MAX_SESS_MS) { s.on = false; continue; }
    if (sec::ctEqual(s.tok, tok, 32)) return i;
  }
  return -1;
}
bool sessOf(httpd_req_t* r, char* tok) {
  size_t n = 33;
  if (httpd_req_get_cookie_val(r, "sid", tok, &n) != ESP_OK) return false;
  uint32_t ip = peerIp(r);
  portENTER_CRITICAL(&s_mux);
  int i = sessFind(tok);
  if (i >= 0 && s_sess[i].ip != ip) i = -1;            // the cookie came from another phone: not logged in
  if (i >= 0) s_sess[i].last = millis();
  portEXIT_CRITICAL(&s_mux);
  return i >= 0;
}
void sessNew(char* tok, uint32_t ip) {
  uint8_t r[16]; sec::random(r, 16); hex(r, 16, tok);
  portENTER_CRITICAL(&s_mux);
  int slot = 0; uint32_t oldest = 0;
  for (int i = 0; i < N_SESS; i++) {
    if (!s_sess[i].on) { slot = i; break; }
    uint32_t age = millis() - s_sess[i].last;
    if (age >= oldest) { oldest = age; slot = i; }
  }
  Sess& s = s_sess[slot]; memcpy(s.tok, tok, 33); s.born = s.last = millis(); s.ip = ip; s.on = true;
  portEXIT_CRITICAL(&s_mux);
}

// ---- responses ----
const char* statusLine(int c) {
  switch (c) {
    case 200: return "200 OK"; case 304: return "304 Not Modified"; case 302: return "302 Found";
    case 400: return "400 Bad Request"; case 401: return "401 Unauthorized"; case 403: return "403 Forbidden";
    case 404: return "404 Not Found"; case 405: return "405 Method Not Allowed"; case 409: return "409 Conflict"; case 413: return "413 Payload Too Large";
    case 429: return "429 Too Many Requests"; case 503: return "503 Service Unavailable";
  }
  return "500 Internal Server Error";
}
void secHeaders(httpd_req_t* r, bool inlineOk = false) {
  httpd_resp_set_hdr(r, "X-Content-Type-Options", "nosniff");
  httpd_resp_set_hdr(r, "X-Frame-Options", "DENY");
  httpd_resp_set_hdr(r, "Referrer-Policy", "no-referrer");
  httpd_resp_set_hdr(r, "Content-Security-Policy", inlineOk
      ? "default-src 'self'; script-src 'self' 'unsafe-inline'; style-src 'self' 'unsafe-inline'; img-src 'self' data:; connect-src 'self'; frame-ancestors 'none'"
      : "default-src 'self'; style-src 'self' 'unsafe-inline'; img-src 'self' data: blob:; connect-src 'self' ws:; font-src 'self'; worker-src 'self' blob:; frame-ancestors 'none'");
}
esp_err_t sendJson(httpd_req_t* r, int code, const String& j) {
  httpd_resp_set_status(r, statusLine(code));
  httpd_resp_set_type(r, "application/json");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  secHeaders(r);
  return httpd_resp_send(r, j.c_str(), j.length());
}
esp_err_t sendErr(httpd_req_t* r, int code, const char* why) {
  String j = "{\"error\":\""; j += why; j += "\"}";
  return sendJson(r, code, j);
}

// read the request body (small JSON)
bool readBody(httpd_req_t* r, char* buf, size_t max) {
  if (r->content_len >= max) return false;
  size_t got = 0; int tries = 0;
  while (got < r->content_len) {
    int n = httpd_req_recv(r, buf + got, r->content_len - got);
    if (n == HTTPD_SOCK_ERR_TIMEOUT && ++tries < 3) continue;     // a client that stops sending must not hold the server
    if (n <= 0) return false;
    got += n; tries = 0;
  }
  buf[got] = 0;
  return true;
}
bool csrfOk(httpd_req_t* r) {
  char v[4]; return httpd_req_get_hdr_value_str(r, "X-SICH", v, sizeof(v)) == ESP_OK && v[0] == '1';
}

// run an API op in loop()
int callLoopRaw(const char* op, const char* body, String& out, uint32_t waitMs);
int callLoop(const char* op, const char* body, String& out, uint32_t waitMs = 6000) {   // the server task and the transfer task
  if (s_stopping) { out = "{\"error\":\"stopping\"}"; return 503; }
  if (xSemaphoreTake(s_callMx, pdMS_TO_TICKS(8000)) != pdTRUE) { out = "{\"error\":\"device busy\"}"; return 503; }
  int c = callLoopRaw(op, body, out, waitMs);
  xSemaphoreGive(s_callMx);
  return c;
}
bool s_lastRan = false;                        // the last timed-out call had started in loop()
int callLoopRaw(const char* op, const char* body, String& out, uint32_t waitMs) {
  uint32_t t0 = millis();
  while (s_pending && millis() - t0 < 4000) vTaskDelay(pdMS_TO_TICKS(10));   // an earlier call that timed out
  if (s_pending || !s_api) { out = "{\"error\":\"device busy\"}"; return 503; }
  xSemaphoreTake(s_done, 0);
  snprintf(s_op, sizeof(s_op), "%s", op);
  snprintf(s_body, BODY_MAX, "%s", body ? body : "");
  s_started = false; s_cancel = false;
  s_pending = true;
  s_lastRan = false;
  if (xSemaphoreTake(s_done, pdMS_TO_TICKS(waitMs)) != pdTRUE || s_stopping) {
    portENTER_CRITICAL(&s_mux); bool ran = s_started; if (!ran) s_cancel = true; portEXIT_CRITICAL(&s_mux);
    s_lastRan = ran;
    out = ran ? "{\"error\":\"device busy (the change may still apply)\"}" : "{\"error\":\"device busy, nothing changed\"}";
    return 503;
  }
  out = s_out; s_out = String();
  return s_code;
}

// ---- WebSocket list ----
void wsAdd(int fd, const char* tok) {
  portENTER_CRITICAL(&s_mux);
  for (int i = 0; i < s_wsN; i++) if (s_ws[i].fd == fd) { memcpy(s_ws[i].tok, tok, 33); portEXIT_CRITICAL(&s_mux); return; }
  if (s_wsN < N_WS) { s_ws[s_wsN].fd = fd; memcpy(s_ws[s_wsN].tok, tok, 33); s_wsN++; }
  portEXIT_CRITICAL(&s_mux);
}
void wsDel(int fd) {
  portENTER_CRITICAL(&s_mux);
  for (int i = 0; i < s_wsN; i++) if (s_ws[i].fd == fd) { s_ws[i] = s_ws[--s_wsN]; break; }
  portEXIT_CRITICAL(&s_mux);
}
void onClose(httpd_handle_t, int fd) { wsDel(fd); close(fd); }

// in the server task: send one text frame to every live, still logged-in connection
void workSend(void* arg) {
  char* msg = (char*)arg;
  Ws list[N_WS]; int n;
  portENTER_CRITICAL(&s_mux); n = s_wsN; memcpy(list, s_ws, sizeof(Ws) * n); portEXIT_CRITICAL(&s_mux);
  for (int i = 0; i < n; i++) {
    bool ok;
    portENTER_CRITICAL(&s_mux);
    int si = sessFind(list[i].tok);
    if (si >= 0) s_sess[si].last = millis();          // an open live page keeps its session
    portEXIT_CRITICAL(&s_mux);
    ok = si >= 0 && httpd_ws_get_fd_info(s_h, list[i].fd) == HTTPD_WS_CLIENT_WEBSOCKET;
    if (ok) {
      httpd_sess_update_lru_counter(s_h, list[i].fd);   // a live page is in use: never purged first
      httpd_ws_frame_t f = {}; f.type = HTTPD_WS_TYPE_TEXT; f.payload = (uint8_t*)msg; f.len = strlen(msg); f.final = true;
      ok = httpd_ws_send_frame_async(s_h, list[i].fd, &f) == ESP_OK;
    }
    if (!ok) { wsDel(list[i].fd); httpd_sess_trigger_close(s_h, list[i].fd); }
  }
  free(msg);
}
// in the server task: every live page gets "logout" and is closed
void workLogout(void*) {
  Ws list[N_WS]; int n;
  portENTER_CRITICAL(&s_mux); n = s_wsN; memcpy(list, s_ws, sizeof(Ws) * n); s_wsN = 0; portEXIT_CRITICAL(&s_mux);
  static const char* M = "{\"t\":\"logout\"}";
  for (int i = 0; i < n; i++) {
    if (httpd_ws_get_fd_info(s_h, list[i].fd) == HTTPD_WS_CLIENT_WEBSOCKET) {
      httpd_ws_frame_t f = {}; f.type = HTTPD_WS_TYPE_TEXT; f.payload = (uint8_t*)M; f.len = strlen(M); f.final = true;
      httpd_ws_send_frame_async(s_h, list[i].fd, &f);
    }
    httpd_sess_trigger_close(s_h, list[i].fd);
  }
}
void queueSend(const String& j) {
  if (!s_h || !s_wsN) return;
  char* c = strdup(j.c_str());
  if (c && httpd_queue_work(s_h, workSend, c) != ESP_OK) free(c);
}

// ---- host check: a captive-portal probe or a foreign name goes to our own address ----
bool hostOk(httpd_req_t* r, char* local, int ln) {
  int fd = httpd_req_to_sockfd(r);
  struct sockaddr_storage a; socklen_t al = sizeof(a);
  local[0] = 0;
  if (getsockname(fd, (struct sockaddr*)&a, &al) == 0) {
    if (a.ss_family == AF_INET) inet_ntoa_r(((struct sockaddr_in*)&a)->sin_addr, local, ln);
    else if (a.ss_family == AF_INET6) {
      struct sockaddr_in6* s6 = (struct sockaddr_in6*)&a;     // IPv4-mapped
      const uint8_t* b = (const uint8_t*)&s6->sin6_addr;
      bool mapped = b[10] == 0xff && b[11] == 0xff; for (int i = 0; i < 10; i++) if (b[i]) mapped = false;
      if (mapped) { struct in_addr v4; memcpy(&v4, b + 12, 4); inet_ntoa_r(v4, local, ln); }
    }
  }
  char host[72];
  if (httpd_req_get_hdr_value_str(r, "Host", host, sizeof(host)) != ESP_OK) return true;
  char* colon = strchr(host, ':'); if (colon) *colon = 0;
  if (local[0] && !strcmp(host, local)) return true;
  if (!strcmp(host, wifinet::apIp())) return true;
  if (WiFi.status() == WL_CONNECTED) { char sta[20]; snprintf(sta, sizeof(sta), "%s", WiFi.localIP().toString().c_str()); if (!strcmp(host, sta)) return true; }
  char md[48]; snprintf(md, sizeof(md), "%s.local", wifinet::mdnsName());
  if (!strcasecmp(host, md)) return true;
  return false;
}

// API / WebSocket only under our own names (blocks DNS-rebinding pages)
bool apiHostOk(httpd_req_t* r) { char l[48]; return hostOk(r, l, sizeof(l)); }

// ---- captive-portal log: what a phone on the hotspot asked and what it got (captlog.h) ----
void logReq(httpd_req_t* r, int code, const char* note) {
  uint32_t ip = peerIp(r);
  const uint8_t* b = (const uint8_t*)&ip;
  if (!(b[0] == 192 && b[1] == 168 && b[2] == 4)) return;          // only phones on our hotspot
  char who[18]; snprintf(who, sizeof(who), "%u.%u.%u.%u", b[0], b[1], b[2], b[3]);
  char host[48] = "", ua[96] = "";
  httpd_req_get_hdr_value_str(r, "Host", host, sizeof(host));
  httpd_req_get_hdr_value_str(r, "User-Agent", ua, sizeof(ua));
  // who probes: the name the phone's own checker sends
  const char* tag = strstr(ua, "CaptiveNetworkSupport") ? "iOS" : strstr(ua, "Microsoft NCSI") ? "Windows"
                  : strstr(ua, "Dalvik") ? "Android" : strstr(ua, "Android") ? "Android browser"
                  : strstr(ua, "iPhone") || strstr(ua, "iPad") ? "iOS browser" : strstr(ua, "Windows") ? "Windows browser" : ua[0] ? "other" : "no UA";
  char path[48]; snprintf(path, sizeof(path), "%s", r->uri);
  captlog::add(captlog::HTTP, who, code, "%s%s -> %d %s [%s]", host, path, code, note, tag);
}

esp_err_t sendRecovery(httpd_req_t* r) {
  httpd_resp_set_type(r, "text/html; charset=utf-8");
  httpd_resp_set_hdr(r, "Content-Encoding", "gzip");
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  secHeaders(r, true);
  return httpd_resp_send(r, (const char*)WEB_RECOVERY_GZ, WEB_RECOVERY_LEN);
}

// ================================================================= handlers
esp_err_t hFile(httpd_req_t* r) {
  char local[48];
  if (!strncmp(r->uri, "/captive", 8) && (r->uri[8] == 0 || r->uri[8] == '?')) {   // RFC 8908 captive-portal API (for a client that asks for it)
    hostOk(r, local, sizeof(local));
    char j[128]; snprintf(j, sizeof(j), "{\"captive\":true,\"user-portal-url\":\"http://%s/\"}", local[0] ? local : wifinet::apIp());
    logReq(r, 200, "captive API");
    httpd_resp_set_type(r, "application/captive+json");
    httpd_resp_set_hdr(r, "Cache-Control", "private");
    return httpd_resp_send(r, j, HTTPD_RESP_USE_STRLEN);
  }
  if (!hostOk(r, local, sizeof(local))) {
    char loc[64]; snprintf(loc, sizeof(loc), "http://%s/", local[0] ? local : wifinet::apIp());
    logReq(r, 302, loc);
    httpd_resp_set_status(r, "302 Found");
    httpd_resp_set_hdr(r, "Location", loc);
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    return httpd_resp_send(r, nullptr, 0);
  }
  char path[96]; snprintf(path, sizeof(path), "%s", r->uri);
  char* q = strchr(path, '?'); if (q) *q = 0;
  if (!strcmp(path, "/") || !strcmp(path, "/index.html") || !strcmp(path, "/recovery"))
    logReq(r, 200, !strcmp(path, "/recovery") || !webpkg::loaded() ? "recovery page" : "the panel page");   // the window opened
  if (!strcmp(path, "/recovery")) return sendRecovery(r);
  static uint32_t s_tryT = 0;
  if (!webpkg::loaded() && (!s_tryT || millis() - s_tryT > 5000)) { s_tryT = millis(); webpkg::load(); }   // card put in later
  webpkg::File f;
  bool found = webpkg::find(path, f);
  if (!found && webpkg::loaded()) {
    const char* last = strrchr(path, '/');
    if (!strchr(last ? last : path, '.')) found = webpkg::find("/index.html", f);     // app route -> the app
  }
  if (!found) {
    if (!webpkg::loaded()) return sendRecovery(r);       // no panel on the card: the built-in page
    return sendErr(r, 404, "not found");
  }
  char etag[24]; snprintf(etag, sizeof(etag), "\"%08x-%u\"", (unsigned)f.built, (unsigned)f.idx);   // the build that is served
  char inm[24];
  if (httpd_req_get_hdr_value_str(r, "If-None-Match", inm, sizeof(inm)) == ESP_OK && !strcmp(inm, etag)) {
    webpkg::release();
    httpd_resp_set_status(r, "304 Not Modified");
    httpd_resp_set_hdr(r, "ETag", etag);
    return httpd_resp_send(r, nullptr, 0);
  }
  httpd_resp_set_type(r, f.mime);
  if (f.gz) httpd_resp_set_hdr(r, "Content-Encoding", "gzip");
  httpd_resp_set_hdr(r, "ETag", etag);
  httpd_resp_set_hdr(r, "Cache-Control", "no-cache");
  secHeaders(r);
  esp_err_t e = httpd_resp_send(r, (const char*)f.data, f.len);
  webpkg::release();
  return e;
}

// GET /api/auth : what the login needs
esp_err_t hAuth(httpd_req_t* r) {
  if (!apiHostOk(r)) return sendErr(r, 403, "bad host");
  uint32_t ip = peerIp(r);
  uint8_t nv[16]; sec::random(nv, 16);
  portENTER_CRITICAL(&s_mux);
  {                                                    // this phone's challenge: its own older one is replaced first
    int mine = 0, slot = -1, oldMine = -1, oldAny = 0;
    for (int i = 0; i < N_NONCE; i++) {
      Nonce& n = s_nonce[i];
      bool live = n.live && millis() - n.t < NONCE_MS;
      if (!live) { if (slot < 0) slot = i; continue; }
      if (n.ip == ip) { mine++; if (oldMine < 0 || millis() - n.t > millis() - s_nonce[oldMine].t) oldMine = i; }
      if (millis() - n.t > millis() - s_nonce[oldAny].t) oldAny = i;
    }
    if (mine >= 2) slot = oldMine; else if (slot < 0) slot = oldAny;
    Nonce& n = s_nonce[slot]; memcpy(n.v, nv, 16); n.t = millis(); n.ip = ip; n.live = true;
  }
  portEXIT_CRITICAL(&s_mux);
  char sh[33], nh[33]; hex(s_salt, 16, sh); hex(nv, 16, nh);
  uint32_t left = 0; bool lk = lockedNow(ip, left);
  char tok[33]; bool in = sessOf(r, tok);
  bool fresh = !in && !lk && otpMake(true);          // someone is at the login page: a code on the screen (a live one stays)
  String j = "{\"salt\":\""; j += sh; j += "\",\"iter\":"; j += ITER; j += ",\"nonce\":\""; j += nh;
  j += "\",\"lock\":"; j += lk ? left : 0; j += ",\"in\":"; j += in ? "true" : "false";
  j += ",\"panel\":"; j += webpkg::version();
  if (!in && otpLive()) { char os[33]; uint8_t sl[16]; portENTER_CRITICAL(&s_otpMux); memcpy(sl, s_otpSalt, 16); portEXIT_CRITICAL(&s_otpMux); hex(sl, 16, os);
    j += ",\"otp\":{\"salt\":\""; j += os; j += "\",\"iter\":"; j += OTP_ITER; j += ",\"len\":6,\"fresh\":"; j += fresh ? "true" : "false"; j += "}"; }
  j += ",\"pw\":false";                             // no fixed-password login on this device
  j += ",\"board\":\"" FW_BOARD_SHORT "\"}";            // the panel shows the right device name ("S3" / "P4")
  return sendJson(r, 200, j);
}

// take a live nonce of this phone (one use)
bool takeNonce(const char* nh, uint32_t ip, uint8_t out[16]) {
  uint8_t v[16];
  if (!unhex(nh, v, 16)) return false;
  bool ok = false;
  portENTER_CRITICAL(&s_mux);
  for (auto& n : s_nonce) if (n.live && n.ip == ip && millis() - n.t < NONCE_MS && sec::ctEqual(n.v, v, 16)) { n.live = false; ok = true; }
  portEXIT_CRITICAL(&s_mux);
  if (ok) memcpy(out, v, 16);
  return ok;
}
// HMAC(key, tag ":" nonceHex [":" extra...])
void proofOf(const uint8_t* key, const char* tag, const char* nh, const char* extra, uint8_t out[32]) {
  String m = tag; m += ':'; m += nh; if (extra) { m += ':'; m += extra; }
  sec::hmac256(key, 32, m.c_str(), m.length(), out);
}

// POST /api/login {nonce, proof}: only the one-time code from the screen opens the panel (no fixed password on S3)
esp_err_t hLogin(httpd_req_t* r) {
  if (!apiHostOk(r)) return sendErr(r, 403, "bad host");
  if (!csrfOk(r)) return sendErr(r, 403, "missing header");
  uint32_t ip = peerIp(r), left;
  if (lockedNow(ip, left)) { String j = "{\"error\":\"locked\",\"lock\":"; j += left; j += "}"; return sendJson(r, 429, j); }
  char b[256]; if (!readBody(r, b, sizeof(b))) return sendErr(r, 400, "bad request");
  JsonDocument d; if (deserializeJson(d, b)) return sendErr(r, 400, "bad json");
  const char* nh = d["nonce"] | ""; const char* ph = d["proof"] | "";
  uint8_t nv[16], got[32], want[32], dk[32];
  if (!otpKey(dk)) return sendErr(r, 401, "code expired");          // no live code: not a wrong try (a new one comes with /api/auth)
  bool nonceOk = takeNonce(nh, ip, nv);
  proofOf(dk, "SICH-LOGIN", nh, nullptr, want);
  memset(dk, 0, sizeof(dk));
  bool ok = unhex(ph, got, 32) && sec::ctEqual(got, want, 32);
  if (!nonceOk) {
    // the right code over an old / foreign challenge: the exchange was replayed or captured -> that code is dead
    if (ok) { otpMake(); Serial.println("WEB: the code was used with an old challenge - a new one on the screen"); }
    return sendErr(r, 401, "challenge expired");
  }
  if (!ok) {
    bool renew; portENTER_CRITICAL(&s_otpMux); renew = ++s_otpFails >= OTP_TRIES; portEXIT_CRITICAL(&s_otpMux);
    if (renew) otpMake();                                  // too many tries on one code: a new one on the screen
    failed(ip);
    String j = "{\"error\":\"wrong code\",\"lock\":"; uint32_t l = 0; lockedNow(ip, l); j += l; j += "}";
    return sendJson(r, 403, j);
  }
  otpClear();                                              // burnt: works once
  failsClear(ip);
  char tok[33]; sessNew(tok, ip);
  char ck[96]; snprintf(ck, sizeof(ck), "sid=%s; Path=/; HttpOnly; SameSite=Strict", tok);
  httpd_resp_set_hdr(r, "Set-Cookie", ck);
  return sendJson(r, 200, "{\"ok\":true}");
}

esp_err_t hLogout(httpd_req_t* r) {
  if (!apiHostOk(r)) return sendErr(r, 403, "bad host");
  if (!csrfOk(r)) return sendErr(r, 403, "missing header");
  char tok[33];
  if (sessOf(r, tok)) {
    portENTER_CRITICAL(&s_mux); int i = sessFind(tok); if (i >= 0) s_sess[i].on = false; portEXIT_CRITICAL(&s_mux);
  }
  httpd_resp_set_hdr(r, "Set-Cookie", "sid=; Path=/; Max-Age=0; HttpOnly; SameSite=Strict");
  return sendJson(r, 200, "{\"ok\":true}");
}

// POST /api/password {nonce, proof, salt, mask}
//   mask  = newDK xor HMAC(oldDK, "SICH-PWMASK:" nonce)
//   proof = HMAC(oldDK, "SICH-PWCHG:" nonce ":" salt ":" mask)
esp_err_t hPassword(httpd_req_t* r) {
  if (!apiHostOk(r)) return sendErr(r, 403, "bad host");
  char tok[33];
  if (!sessOf(r, tok)) return sendErr(r, 401, "login");
  if (!csrfOk(r)) return sendErr(r, 403, "missing header");
  uint32_t ip = peerIp(r), left;
  if (lockedNow(ip, left)) return sendErr(r, 429, "locked");
  char b[384]; if (!readBody(r, b, sizeof(b))) return sendErr(r, 400, "bad request");
  JsonDocument d; if (deserializeJson(d, b)) return sendErr(r, 400, "bad json");
  const char* nh = d["nonce"] | ""; const char* sh = d["salt"] | ""; const char* mh = d["mask"] | ""; const char* ph = d["proof"] | "";
  uint8_t nv[16], salt[16], mask[32], got[32], want[32];
  if (!takeNonce(nh, ip, nv)) return sendErr(r, 401, "challenge expired");
  if (!unhex(sh, salt, 16) || !unhex(mh, mask, 32) || !unhex(ph, got, 32)) return sendErr(r, 400, "bad fields");
  String extra = sh; extra += ':'; extra += mh;
  proofOf(s_dk, "SICH-PWCHG", nh, extra.c_str(), want);
  if (!sec::ctEqual(got, want, 32)) { failed(ip); return sendErr(r, 403, "wrong password"); }
  uint8_t pad[32]; proofOf(s_dk, "SICH-PWMASK", nh, nullptr, pad);
  for (int i = 0; i < 32; i++) s_dk[i] = mask[i] ^ pad[i];
  memcpy(s_salt, salt, 16); s_shown[0] = 0; s_own = true; failsClear(ip);
  saveAuth();
  logoutAll();
  httpd_resp_set_hdr(r, "Set-Cookie", "sid=; Path=/; Max-Age=0; HttpOnly; SameSite=Strict");
  return sendJson(r, 200, "{\"ok\":true}");
}

// POST /api/webpkg : a new panel package (body = the .pkg file)
esp_err_t hUpload(httpd_req_t* r) {
  if (!apiHostOk(r)) return sendErr(r, 403, "bad host");
  char tok[33];
  if (!sessOf(r, tok)) return sendErr(r, 401, "login");
  if (!csrfOk(r)) return sendErr(r, 403, "missing header");
  if (r->content_len < 64 || r->content_len > webpkg::MAX_PKG) return sendErr(r, 413, "wrong size");
  uint8_t* buf = (uint8_t*)heap_caps_malloc(r->content_len, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!buf) return sendErr(r, 503, "out of memory");
  size_t got = 0; int tries = 0;
  while (got < r->content_len) {
    int n = httpd_req_recv(r, (char*)buf + got, r->content_len - got > 8192 ? 8192 : r->content_len - got);
    if (n == HTTPD_SOCK_ERR_TIMEOUT && ++tries < 10) continue;
    if (n <= 0) { free(buf); return sendErr(r, 400, "upload broken"); }
    got += n; tries = 0;
  }
  int e = webpkg::installBuffer(buf, got);
  free(buf);
  if (e == webpkg::OK) webpkg::load();                 // serve it at once (the recovery page reloads "/")
  String j = "{\"ok\":"; j += e == webpkg::OK ? "true" : "false";
  j += ",\"msg\":\""; j += webpkg::lastMsg(); j += "\",\"panel\":"; j += webpkg::version(); j += "}";
  return sendJson(r, e == webpkg::OK ? 200 : 400, j);
}

// everything else under /api: the firmware answers in loop()
esp_err_t hApi(httpd_req_t* r) {
  if (!apiHostOk(r)) return sendErr(r, 403, "bad host");
  char tok[33];
  if (!sessOf(r, tok)) return sendErr(r, 401, "login");
  bool post = r->method == HTTP_POST;
  if (post && !csrfOk(r)) return sendErr(r, 403, "missing header");
  const char* u = r->uri + 5;                         // after "/api/"
  char op[24]; int k = 0;
  while (u[k] && u[k] != '?' && k < 22) {
    char c = u[k];
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '/' || c == '.')) return sendErr(r, 404, "unknown");   // "_..." ops are internal
    op[k] = c == '/' ? '.' : c; k++;
  }
  op[k] = 0;
  if (post && !strcmp(op, "device")) strcpy(op, "device.set");
  static const char* READ_OPS[] = {"status", "device", "wifi", "radio", "backup", "chats", "chat", "nodes", "node", "ping", "map", "map.marks", "files", "fw",
                                  "nav", "monitor", "feed", "diag", "orlyk", "orlyk.msgs", "net", "scan"};
  bool readOp = false; for (const char* x : READ_OPS) if (!strcmp(op, x)) readOp = true;
  if (post == readOp) return sendErr(r, 405, "method");          // reads are GET, every change is a POST (with X-SICH)
  char* body = nullptr;
  if (post) {
    body = (char*)malloc(BODY_MAX);
    if (!body) return sendErr(r, 503, "out of memory");
    if (!readBody(r, body, BODY_MAX)) { free(body); return sendErr(r, 413, "body too large"); }
  } else {                                            // GET: the query string is the "body" (peer=!a1b2c3d4&before=40)
    const char* q = strchr(r->uri, '?');
    if (q && strlen(q + 1) < 256) body = strdup(q + 1);
  }
  String out;
  int code = callLoop(op, body ? body : "", out);
  free(body);
  return sendJson(r, code, out);
}

// GET /map/tile/z/x/y : the stored tile bytes, straight from the SD card (no loop() round trip)
esp_err_t hTile(httpd_req_t* r) {
  if (!apiHostOk(r)) return sendErr(r, 403, "bad host");
  char tok[33];
  if (!sessOf(r, tok)) return sendErr(r, 401, "login");
  int z, x, y;
  if (sscanf(r->uri, "/map/tile/%d/%d/%d", &z, &x, &y) != 3 || z < 0 || z > 22 || x < 0 || y < 0) return sendErr(r, 400, "z/x/y");
  uint8_t* buf; uint32_t len; uint8_t kind;
  if (!mapview::rawTile(z, x, y, buf, len, kind)) {     // not in the file (cached a while: Leaflet asks the edges a lot)
    httpd_resp_set_status(r, "404 Not Found");
    httpd_resp_set_hdr(r, "Cache-Control", "private, max-age=600");
    return httpd_resp_send(r, nullptr, 0);
  }
  httpd_resp_set_type(r, kind == 0 ? "image/jpeg" : "application/octet-stream");
  httpd_resp_set_hdr(r, "X-Kind", kind == 0 ? "0" : "2");
  httpd_resp_set_hdr(r, "Cache-Control", "private, max-age=86400");   // the URL carries the map's build (?v=)
  secHeaders(r);
  esp_err_t e = httpd_resp_send(r, (const char*)buf, len);
  free(buf);
  return e;
}


// ================================================================= big transfers
// A firmware or a map upload can take minutes: it runs in its own task (async request), so the
// panel, the tiles and the live status keep working meanwhile. One at a time.
enum XKind : uint8_t { X_FW = 1, X_MAP = 2 };
struct Xfer { httpd_req_t* r; uint8_t kind; char arg[64]; };

void touchFd(void* a) { if (s_h) httpd_sess_update_lru_counter(s_h, (int)(intptr_t)a); }   // keep the upload socket from the LRU purge

// receive up to n bytes (fewer only at the end); -1 = broken / stopping
int recvSome(httpd_req_t* r, uint8_t* b, size_t n) {
  int tries = 0;
  for (;;) {
    if (s_stopping) return -1;
    int k = httpd_req_recv(r, (char*)b, n);
    if (k == HTTPD_SOCK_ERR_TIMEOUT && ++tries < 3) continue;
    return k <= 0 ? -1 : k;
  }
}
bool recvAll(httpd_req_t* r, uint8_t* b, size_t n) {
  size_t got = 0;
  while (got < n) { int k = recvSome(r, b + got, n - got); if (k < 0) return false; got += k; }
  return true;
}
void drain(httpd_req_t* r, size_t left, uint8_t* b, size_t bn) {        // read the rest, so the browser sees our answer
  uint8_t tmp[512];
  if (!b) { b = tmp; bn = sizeof(tmp); }
  while (left) { int k = recvSome(r, b, left < bn ? left : bn); if (k < 0) return; left -= k; }
}
esp_err_t xAnswer(httpd_req_t* r, int code, const String& j) { return sendJson(r, code, j); }
String fwErr(int e) { String j = "{\"ok\":false,\"code\":"; j += e; j += ",\"error\":\""; j += fwupd::errText(e); j += "\"}"; return j; }

void runFw(httpd_req_t* r) {
  size_t total = r->content_len;
  const size_t BN = 8192;
  uint8_t* b = (uint8_t*)heap_caps_malloc(BN, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);      // flash writes: from internal RAM
  if (!b) { xAnswer(r, 503, "{\"error\":\"out of memory\"}"); return; }
  uint8_t h[fwupd::HDR];
  String why;
  int e = fwupd::OK;
  if (!recvAll(r, h, fwupd::HDR)) e = fwupd::E_BROKEN;
  else e = fwupd::begin(h, total);
  if (e) { drain(r, total > fwupd::HDR ? total - fwupd::HDR : 0, b, BN); xAnswer(r, 400, fwErr(e)); free(b); return; }
  snprintf(s_xwhat, sizeof(s_xwhat), "firmware %s", fwupd::upVersion());
  size_t left = total - fwupd::HDR; uint32_t tT = millis();
  int fd = httpd_req_to_sockfd(r);
  while (left) {
    int k = recvSome(r, b, left < BN ? left : BN);
    if (k < 0) { fwupd::abort(); e = fwupd::E_BROKEN; break; }
    left -= k;
    e = fwupd::write(b, k);
    if (e) { drain(r, left, b, BN); break; }
    s_xpct = fwupd::percent();
    if (millis() - tT > 2000) { tT = millis(); httpd_queue_work(s_h, touchFd, (void*)(intptr_t)fd); }
  }
  if (!e) e = fwupd::finish();
  free(b);
  if (e) { xAnswer(r, e == fwupd::E_BROKEN ? 400 : 422, fwErr(e)); return; }
  String j = "{\"ok\":true,\"version\":\""; j += fwupd::upVersion(); j += "\"}";
  xAnswer(r, 200, j);
}

void runMap(httpd_req_t* r, const char* name) {
  size_t total = r->content_len;
  char part[96], body[96];
  snprintf(part, sizeof(part), "/sdcard/maps/%s.part", name);
  mkdir("/sdcard/maps", 0775);
  const size_t BN = 16384;
  uint8_t* b = (uint8_t*)heap_caps_malloc(BN, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA);
  FILE* f = b ? fopen(part, "wb") : nullptr;
  if (!f) { free(b); xAnswer(r, 503, "{\"error\":\"cannot write to the SD card\"}"); httpd_sess_trigger_close(s_h, httpd_req_to_sockfd(r)); return; }
  snprintf(s_xwhat, sizeof(s_xwhat), "map %s", name);
  size_t left = total, done = 0; uint32_t tT = millis();
  int fd = httpd_req_to_sockfd(r);
  const char* err = nullptr;
  while (left) {
    int k = recvSome(r, b, left < BN ? left : BN);
    if (k < 0) { err = "the upload broke off"; break; }
    if (done == 0 && (k < 8 || memcmp(b, "SICHMAP1", 8) != 0)) { err = "not a SICH map (.smap from sich-map)"; break; }
    if (fwrite(b, 1, k, f) != (size_t)k) { err = "SD card write failed (full?)"; break; }
    left -= k; done += k;
    s_xpct = (int)((uint64_t)done * 100 / total);
    if (millis() - tT > 2000) { tT = millis(); httpd_queue_work(s_h, touchFd, (void*)(intptr_t)fd); }
  }
  if (fflush(f) != 0 && !err) err = "SD card write failed";
  fclose(f);
  free(b);
  if (err) {
    remove(part);
    String j = "{\"ok\":false,\"error\":\""; j += err; j += "\"}";
    if (left && left <= (8u << 20)) { drain(r, left, nullptr, 0); left = 0; }   // short rest: read it, so the browser sees the reason
    if (left) { httpd_resp_set_hdr(r, "Connection", "close"); s_xclose = fd; }   // a long rest: answer and drop the connection
    xAnswer(r, 400, j);
    return;
  }
  snprintf(body, sizeof(body), "{\"name\":\"%s\"}", name);
  String out;
  int code = callLoop("_up.done", body, out, 40000);    // close / rename / open: in loop(), where the map is used (may take a while)
  if (code != 200 && !(code == 503 && s_lastRan)) remove(part);   // if loop() already took it, loop() owns the file now
  xAnswer(r, code, out);
}

void xferTask(void* a) {
  Xfer* x = (Xfer*)a;
  s_xpct = 0; s_xclose = -1;
  s_xfd = httpd_req_to_sockfd(x->r);
  if (x->kind == X_FW) runFw(x->r); else runMap(x->r, x->arg);
  s_xfd = -1;
  httpd_req_async_handler_complete(x->r);
  if (s_xclose >= 0 && s_h && !s_stopping) httpd_sess_trigger_close(s_h, s_xclose);
  s_xclose = -1;
  delete x;
  s_xpct = -1; s_xwhat[0] = 0;
  s_xbusy = false;
  vTaskDelete(nullptr);
}
esp_err_t startXfer(httpd_req_t* r, uint8_t kind, const char* arg) {
  if (s_xbusy) return sendErr(r, 409, "another upload is running");
  httpd_req_t* c = nullptr;
  if (httpd_req_async_handler_begin(r, &c) != ESP_OK) return sendErr(r, 503, "server busy");
  Xfer* x = new Xfer{c, kind, {0}};
  snprintf(x->arg, sizeof(x->arg), "%s", arg ? arg : "");
  s_xbusy = true;
  if (xTaskCreatePinnedToCore(xferTask, "webxfer", 8192, x, 1, nullptr, 1) != pdPASS) {
    s_xbusy = false;
    sendErr(c, 503, "out of memory");
    httpd_req_async_handler_complete(c);
    delete x;
  }
  return ESP_OK;
}

bool authPost(httpd_req_t* r, esp_err_t& e) {           // logged in + our host + the X-SICH header
  char tok[33];
  if (!apiHostOk(r)) { e = sendErr(r, 403, "bad host"); return false; }
  if (!sessOf(r, tok)) { e = sendErr(r, 401, "login"); return false; }
  if (!csrfOk(r)) { e = sendErr(r, 403, "missing header"); return false; }
  return true;
}

// POST /api/fw : a signed firmware (.sfw)
esp_err_t hFw(httpd_req_t* r) {
  esp_err_t e;
  if (!authPost(r, e)) return e;
  if (r->content_len < fwupd::HDR + 1024 || r->content_len > 8u << 20) return sendJson(r, 413, fwErr(fwupd::E_SIZE));
  String out;
  int code = callLoop("_fw.can", "", out);             // not during an SOS, not twice
  if (code != 200) return sendJson(r, code, out);
  return startXfer(r, X_FW, nullptr);
}

// POST /api/up?name=kyiv.smap : a map file to /sdcard/maps
esp_err_t hUp(httpd_req_t* r) {
  esp_err_t e;
  if (!authPost(r, e)) return e;
  char q[96] = "", name[64] = "";
  if (httpd_req_get_url_query_str(r, q, sizeof(q)) != ESP_OK || httpd_query_key_value(q, "name", name, sizeof(name)) != ESP_OK) return sendErr(r, 400, "name");
  char body[128]; snprintf(body, sizeof(body), "{\"name\":\"%s\",\"size\":%u}", name, (unsigned)r->content_len);
  for (const char* c = name; *c; c++) if (*c == '"' || *c == '\\') return sendErr(r, 400, "name");
  String out;
  int code = callLoop("_up.can", body, out);            // name, free space, card
  if (code != 200) return sendJson(r, code, out);
  return startXfer(r, X_MAP, name);
}

// GET /api/dl/<what> : a file to save (track, chat, diag)
esp_err_t hDl(httpd_req_t* r) {
  if (!apiHostOk(r)) return sendErr(r, 403, "bad host");
  char tok[33];
  if (!sessOf(r, tok)) return sendErr(r, 401, "login");
  if (ks::locked()) return sendErr(r, 423, "locked");   // keystore.h: nothing personal before the PIN
  const char* what = r->uri + 8;                        // after "/api/dl/"
  char q[96] = "", name[64] = "";
  if (httpd_req_get_url_query_str(r, q, sizeof(q)) == ESP_OK) httpd_query_key_value(q, "name", name, sizeof(name));
  if (!strncmp(what, "track", 5)) {
    size_t L = strlen(name);
    bool ok = L > 11 && L < 60 && !strncmp(name, "survey-", 7) && !strcasecmp(name + L - 4, ".gpx");
    for (const char* c = name; *c && ok; c++) if (!((*c >= '0' && *c <= '9') || (*c >= 'a' && *c <= 'z') || *c == '-' || *c == '.')) ok = false;
    if (!ok) return sendErr(r, 400, "name");
    char path[96]; snprintf(path, sizeof(path), "%s/%s.sx", vault::FOLDER, name);
    uint8_t* d = nullptr; size_t n = 0;
    bool plain = false;
    if (!vault::open(path, d, n)) {                     // not sealed yet (the migration runs in the background)
      snprintf(path, sizeof(path), "%s/%s", vault::FOLDER, name);
      FILE* f = fopen(path, "rb");
      if (!f) return sendErr(r, 404, "no such track (or sealed by another device)");
      fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
      d = (sz > 0 && sz < (16 << 20)) ? (uint8_t*)heap_caps_malloc(sz, MALLOC_CAP_SPIRAM) : nullptr;
      n = d && fread(d, 1, sz, f) == (size_t)sz ? sz : 0;
      fclose(f); plain = true;
      if (!n) { free(d); return sendErr(r, 500, "read failed"); }
    }
    (void)plain;
    char cd[96]; snprintf(cd, sizeof(cd), "attachment; filename=\"%s\"", name);
    httpd_resp_set_type(r, "application/gpx+xml");
    httpd_resp_set_hdr(r, "Content-Disposition", cd);
    httpd_resp_set_hdr(r, "Cache-Control", "no-store");
    secHeaders(r);
    esp_err_t e = httpd_resp_send(r, (const char*)d, n);
    memset(d, 0, n); free(d);
    return e;
  }
  bool chatDl = !strncmp(what, "chat", 4), diag = !strncmp(what, "diag", 4);
  if (!chatDl && !diag) return sendErr(r, 404, "unknown");
  String out;
  int code = callLoop(chatDl ? "_dl.chat" : "_dl.diag", "", out);
  if (code != 200) return sendJson(r, code, out);
  char id[16]; snprintf(id, sizeof(id), "%s", wifinet::mdnsName());
  time_t now = time(nullptr); struct tm t; gmtime_r(&now, &t);
  char cd[112];
  if (now > 1600000000) snprintf(cd, sizeof(cd), "attachment; filename=\"%s-%s-%04d%02d%02d.%s\"", id, chatDl ? "chat" : "diag", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, chatDl ? "txt" : "json");
  else snprintf(cd, sizeof(cd), "attachment; filename=\"%s-%s.%s\"", id, chatDl ? "chat" : "diag", chatDl ? "txt" : "json");
  httpd_resp_set_type(r, chatDl ? "text/plain; charset=utf-8" : "application/json");
  httpd_resp_set_hdr(r, "Content-Disposition", cd);
  httpd_resp_set_hdr(r, "Cache-Control", "no-store");
  secHeaders(r);
  return httpd_resp_send(r, out.c_str(), out.length());
}

// GET /map/dem/z/x/y : elevation, int16 LE 256x256 metres (-32768 = none)
// GET /map/bld/z/x/y : buildings, a gzipped Mapbox vector tile (layer "buildings")
esp_err_t hMapData(httpd_req_t* r) {
  if (!apiHostOk(r)) return sendErr(r, 403, "bad host");
  char tok[33];
  if (!sessOf(r, tok)) return sendErr(r, 401, "login");
  int z, x, y; char what[4] = "";
  if (sscanf(r->uri, "/map/%3[a-z]/%d/%d/%d", what, &z, &x, &y) != 4 || z < 0 || z > 22 || x < 0 || y < 0) return sendErr(r, 400, "z/x/y");
  bool dem = !strcmp(what, "dem");
  if (!dem && strcmp(what, "bld")) return sendErr(r, 404, "unknown");
  uint8_t* buf; uint32_t len;
  if (!mapview::rawKind(dem ? 1 : 3, z, x, y, buf, len)) {
    httpd_resp_set_status(r, "404 Not Found");
    httpd_resp_set_hdr(r, "Cache-Control", "private, max-age=600");
    return httpd_resp_send(r, nullptr, 0);
  }
  httpd_resp_set_type(r, dem ? "application/octet-stream" : "application/x-protobuf");
  if (!dem && len > 2 && buf[0] == 0x1f && buf[1] == 0x8b) httpd_resp_set_hdr(r, "Content-Encoding", "gzip");
  httpd_resp_set_hdr(r, "Cache-Control", "private, max-age=86400");   // the URL carries the map's build (?v=)
  secHeaders(r);
  esp_err_t e = httpd_resp_send(r, (const char*)buf, len);
  free(buf);
  return e;
}

esp_err_t hWs(httpd_req_t* r) {
  if (r->method == HTTP_GET) {                        // the handshake
    if (!apiHostOk(r)) return ESP_FAIL;
    char tok[33];
    if (!sessOf(r, tok)) return ESP_FAIL;             // not logged in: closed
    wsAdd(httpd_req_to_sockfd(r), tok);
    s_nextPush = millis();                            // first status at once
    return ESP_OK;
  }
  httpd_ws_frame_t f = {}; f.type = HTTPD_WS_TYPE_TEXT;
  if (httpd_ws_recv_frame(r, &f, 0) != ESP_OK) return ESP_FAIL;
  if (f.len > 1024) return ESP_FAIL;                  // nothing big is expected from the page: close it
  if (f.len) { uint8_t b[1024]; f.payload = b; if (httpd_ws_recv_frame(r, &f, f.len) != ESP_OK) return ESP_FAIL; }
  return ESP_OK;
}

}  // namespace

// ================================================================= public
void setApi(ApiFn f) { s_api = f; }
void setPush(PushFn f) { s_push = f; }

void loadAuth() {
  Preferences p; p.begin("web", false);
  bool have = p.getBytesLength("dk") == 32 && p.getBytesLength("salt") == 16;
  bool legacy = p.isKey("shown");
  if (have) {
    p.getBytes("salt", s_salt, 16); p.getBytes("dk", s_dk, 32);
    s_own = legacy ? p.getString("shown", "").length() == 0 : p.getBool("own", false);
  }
  p.end();
  if (!have) makePassword();
  else if (legacy) saveAuth();                      // drop the stored password, keep the flag
}
bool shownPassword(char* out, int n) { snprintf(out, n, "%s", s_shown); return !s_own; }
void newPassword() { makePassword(); failsClearAll(); otpClear(); logoutAll(); }   // LOG OUT on the device: everyone out, locks and the code gone
bool lockedOut(uint32_t& left) {                     // the longest lock of any phone (for the screen)
  left = 0;
  portENTER_CRITICAL(&s_mux);
  for (auto& f : s_fail) if (f.n && f.ms) { uint32_t e = millis() - f.t0; if (e < f.ms && f.ms - e > left) left = f.ms - e; }
  portEXIT_CRITICAL(&s_mux);
  return left > 0;
}
void otpShowNow() { otpMake(true); s_otpShow = true; }   // a phone joined: the live code, or a new one
void otpHide() { s_otpShow = false; }
bool otpPeek(char* out, uint32_t& leftMs) {
  portENTER_CRITICAL(&s_otpMux);
  bool l = otpLiveL(); memcpy(out, s_otp, 7); uint32_t t = s_otpT;
  portEXIT_CRITICAL(&s_otpMux);
  if (!l) { out[0] = 0; return false; }
  uint32_t e = millis() - t; leftMs = e < OTP_MS ? OTP_MS - e : 0;
  return out[0] != 0;
}
bool otpCode(char* out, uint32_t& leftMs) { if (!s_otpShow) return false; return otpPeek(out, leftMs); }
int  failedLogins() { int n = 0; portENTER_CRITICAL(&s_mux); for (auto& f : s_fail) n += f.n; portEXIT_CRITICAL(&s_mux); return n; }
void logoutAll() {
  portENTER_CRITICAL(&s_mux);
  for (auto& s : s_sess) s.on = false;
  portEXIT_CRITICAL(&s_mux);
  if (s_h && s_wsN && httpd_queue_work(s_h, workLogout, nullptr) != ESP_OK) {}   // the live pages show the login
}

const char* s_startErr = "";
const char* startError() { return s_startErr; }
bool start() {
  if (s_h) return true;
  s_startErr = "";
  if (!s_done) s_done = xSemaphoreCreateBinary();
  if (!s_callMx) s_callMx = xSemaphoreCreateMutex();
  if (!s_body) s_body = (char*)heap_caps_malloc(BODY_MAX, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!s_done || !s_body || !s_callMx) { s_startErr = "memory"; return false; }
  webpkg::load();
  wifinet::mdnsName();                                // made here once (the server task only reads it)
  httpd_config_t c = HTTPD_DEFAULT_CONFIG();
  c.stack_size = 12288;
  c.task_priority = 2;
  c.max_uri_handlers = 20;
  c.max_open_sockets = 10;
  c.lru_purge_enable = true;
  c.recv_wait_timeout = 10;
  c.send_wait_timeout = 10;
  c.close_fn = onClose;
  c.uri_match_fn = httpd_uri_match_wildcard;
  esp_err_t he = httpd_start(&s_h, &c);
  if (he != ESP_OK) { s_h = nullptr; s_startErr = esp_err_to_name(he); return false; }
  static const httpd_uri_t U[] = {
    {"/api/auth",     HTTP_GET,  hAuth,     nullptr, false, false, nullptr},
    {"/api/login",    HTTP_POST, hLogin,    nullptr, false, false, nullptr},
    {"/api/logout",   HTTP_POST, hLogout,   nullptr, false, false, nullptr},
    {"/api/password", HTTP_POST, hPassword, nullptr, false, false, nullptr},
    {"/api/webpkg",   HTTP_POST, hUpload,   nullptr, false, false, nullptr},
    {"/api/fw",       HTTP_POST, hFw,       nullptr, false, false, nullptr},
    {"/api/up",       HTTP_POST, hUp,       nullptr, false, false, nullptr},
    {"/api/dl/*",     HTTP_GET,  hDl,       nullptr, false, false, nullptr},
    {"/api/*",        HTTP_GET,  hApi,      nullptr, false, false, nullptr},
    {"/api/*",        HTTP_POST, hApi,      nullptr, false, false, nullptr},
    {"/ws",           HTTP_GET,  hWs,       nullptr, true,  false, nullptr},
    {"/map/tile/*",   HTTP_GET,  hTile,     nullptr, false, false, nullptr},
    {"/map/dem/*",    HTTP_GET,  hMapData,  nullptr, false, false, nullptr},
    {"/map/bld/*",    HTTP_GET,  hMapData,  nullptr, false, false, nullptr},
    {"/*",            HTTP_GET,  hFile,     nullptr, false, false, nullptr},
  };
  for (auto& u : U) httpd_register_uri_handler(s_h, &u);
  Serial.printf("WEB: server up (panel %s)\n", webpkg::loaded() ? "loaded" : "missing: recovery page");
  return true;
}

void stop() {
  if (!s_h) return;
  s_stopping = true;
  if (s_pending) xSemaphoreGive(s_done);              // a handler waiting for loop() (which is here) returns at once
  { int fd = s_xfd; if (fd >= 0) shutdown(fd, SHUT_RDWR); }   // a transfer blocked in recv() returns at once
  for (int i = 0; s_xbusy && i < 3000; i++) {          // the transfer task sees s_stopping and ends (a flash / SD write finishes first)
    if (s_pending) { s_pending = false; xSemaphoreGive(s_done); }
    vTaskDelay(pdMS_TO_TICKS(20));
  }
  if (s_xbusy) Serial.println("WEB: transfer task still busy after 60 s");
  httpd_stop(s_h); s_h = nullptr;
  s_stopping = false;
  otpClear();                                          // panel off: no code, no window
  portENTER_CRITICAL(&s_mux); s_wsN = 0; portEXIT_CRITICAL(&s_mux);
  if (s_pending) { s_pending = false; xSemaphoreGive(s_done); }
  webpkg::unload();
}
bool running() { return s_h != nullptr; }
int  clients() { return s_wsN; }
bool transferring() { return s_xbusy; }
int  transferPct() { return s_xpct; }
const char* transferWhat() { return s_xwhat; }

void service() {
  if (s_pending) {
    portENTER_CRITICAL(&s_mux); bool cancelled = s_cancel; if (!cancelled) s_started = true; portEXIT_CRITICAL(&s_mux);
    s_out = String();
    if (cancelled) s_code = 503;                      // the browser already gave up on it: do not do it late
    else s_code = s_api ? s_api(s_op, s_body, s_out) : 500;
    if (!s_out.length()) s_out = "{}";
    xSemaphoreGive(s_done);                           // before clearing: a caller that gave up drains it
    s_pending = false;
  }
  if (s_h && s_wsN && s_push && (int32_t)(millis() - s_nextPush) >= 0) {
    s_nextPush = millis() + 1000;
    String j; s_push(j);
    queueSend(j);
  }
}

void event(const char* json) { queueSend(String(json)); }

}  // namespace websrv
