// ============================================================
//  captlog.cpp  -  captive-portal log + the hotspot DNS (see captlog.h)
//
//  DNS answers (RFC 1035 4.1): the question is copied back; an A (or ANY) question
//  in class IN gets one A record (name = pointer 0xC00C to the question, TTL 60 s,
//  our address); any other type gets an empty answer (NOERROR, no records), so a
//  phone that asks AAAA or HTTPS/SVCB records falls back to the A answer. A packet
//  that is not one plain query gets NXDOMAIN with no question, as the Arduino
//  DNSServer did before.
// ============================================================
#include "captlog.h"
#include "psstack.h"
#include <AsyncUDP.h>
#include <stdarg.h>
#include <lwip/sockets.h>
#include <fcntl.h>
#include "dnsreply.h"

namespace captlog {
namespace {

constexpr int CAP = 48;
Entry (&s_buf)[CAP] = psArray<Entry, CAP>();
int      s_head = 0, s_n = 0;          // s_head = where the next one goes
uint32_t s_seq = 0;
portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;

AsyncUDP s_udp;
bool     s_dnsOn = false;
uint8_t  s_ip[4] = {192, 168, 4, 1};

int      s_tls = -1;                   // the port-443 listening socket

const char* qtypeName(int t, char* tmp) {
  switch (t) {
    case 1: return "A"; case 28: return "AAAA"; case 65: return "HTTPS"; case 64: return "SVCB";
    case 12: return "PTR"; case 16: return "TXT"; case 33: return "SRV"; case 255: return "ANY";
    default: snprintf(tmp, 8, "T%d", t); return tmp;
  }
}

}  // namespace

const char* kindName(uint8_t k) {
  static const char* N[] = {"JOIN", "LEAVE", "IP", "DNS", "HTTP", "TLS"};
  return k <= TLS ? N[k] : "?";
}

void add(Kind k, const char* who, int code, const char* fmt, ...) {
  Entry e;
  e.ms = millis(); e.kind = k; e.code = (int16_t)code;
  snprintf(e.who, sizeof(e.who), "%s", who ? who : "");
  va_list ap; va_start(ap, fmt); vsnprintf(e.what, sizeof(e.what), fmt, ap); va_end(ap);
  bool dup = false;
  portENTER_CRITICAL(&s_mux);
  if (s_n) {                                         // the same thing again within 3 s: once is enough
    const Entry& l = s_buf[(s_head + CAP - 1) % CAP];
    dup = l.kind == e.kind && l.code == e.code && e.ms - l.ms < 3000 && !strcmp(l.who, e.who) && !strcmp(l.what, e.what);
  }
  if (!dup) {
    s_buf[s_head] = e;
    s_head = (s_head + 1) % CAP;
    if (s_n < CAP) s_n++;
    s_seq++;
  }
  portEXIT_CRITICAL(&s_mux);
  if (!dup) Serial.printf("[captive] %6lu.%03lu %-15s %-5s %s\n", (unsigned long)(e.ms / 1000), (unsigned long)(e.ms % 1000), e.who, kindName(k), e.what);
}

int count() { portENTER_CRITICAL(&s_mux); int n = s_n; portEXIT_CRITICAL(&s_mux); return n; }
uint32_t seq() { return s_seq; }
bool get(int i, Entry& e) {
  bool ok = false;
  portENTER_CRITICAL(&s_mux);
  if (i >= 0 && i < s_n) { e = s_buf[(s_head + CAP - s_n + i) % CAP]; ok = true; }
  portEXIT_CRITICAL(&s_mux);
  return ok;
}
void clear() { portENTER_CRITICAL(&s_mux); s_n = 0; s_head = 0; s_seq++; portEXIT_CRITICAL(&s_mux); }

void shortLine(const Entry& e, char* out, int n) {
  const char* w = e.who;                             // the phone, short: "192.168.4.23" -> "4.23", a MAC -> "EE:FF"
  size_t l = strlen(w);
  if (!strncmp(w, "192.168.", 8)) w += 8;
  else if (strchr(w, ':') && l > 5) w += l - 5;
  snprintf(out, n, "%s %s %s", w, kindName(e.kind), e.what);
}

// ------------------------------------------------------------ DNS
bool dnsStart(uint32_t ip) {
  memcpy(s_ip, &ip, 4);                              // IPAddress -> uint32_t keeps network byte order
  if (s_dnsOn) return true;
  if (!s_udp.listen(53)) return false;
  s_udp.onPacket([](AsyncUDPPacket& p) {
    uint8_t out[512]; char name[80]; int qtype = 0;
    int r = dnsreply::build(p.data(), p.length(), s_ip, out, sizeof(out), name, sizeof(name), qtype);
    if (r <= 0) return;                              // not a query: no answer
    p.write(out, r);
    char who[18]; snprintf(who, sizeof(who), "%s", p.remoteIP().toString().c_str());
    char tmp[8];
    if (qtype == 1 || qtype == 255) add(DNS, who, qtype, "%s %s -> %u.%u.%u.%u", qtypeName(qtype, tmp), name, s_ip[0], s_ip[1], s_ip[2], s_ip[3]);
    else if (qtype > 0) add(DNS, who, qtype, "%s %s -> (none)", qtypeName(qtype, tmp), name);
    else add(DNS, who, 0, "odd packet -> NXDOMAIN");
  });
  s_dnsOn = true;
  return true;
}
void dnsStop() { if (s_dnsOn) { s_udp.close(); s_dnsOn = false; } }

// ------------------------------------------------------------ port 443
void tlsStart() {
  if (s_tls >= 0) return;
  int s = lwip_socket(AF_INET, SOCK_STREAM, 0);
  if (s < 0) return;
  int one = 1; lwip_setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  struct sockaddr_in a = {}; a.sin_family = AF_INET; a.sin_port = htons(443); a.sin_addr.s_addr = htonl(INADDR_ANY);
  if (lwip_bind(s, (struct sockaddr*)&a, sizeof(a)) != 0 || lwip_listen(s, 2) != 0) { lwip_close(s); return; }
  lwip_fcntl(s, F_SETFL, lwip_fcntl(s, F_GETFL, 0) | O_NONBLOCK);
  s_tls = s;
}
void tlsStop() { if (s_tls >= 0) { lwip_close(s_tls); s_tls = -1; } }
void tlsPoll() {
  if (s_tls < 0) return;
  for (int k = 0; k < 4; k++) {
    struct sockaddr_in a; socklen_t al = sizeof(a);
    int c = lwip_accept(s_tls, (struct sockaddr*)&a, &al);
    if (c < 0) return;
    char who[18]; inet_ntoa_r(a.sin_addr, who, sizeof(who));
    lwip_close(c);                                   // no HTTPS here: the phone's HTTPS probe fails, as before
    add(TLS, who, 443, "HTTPS probe -> closed (no HTTPS here)");
  }
}

}  // namespace captlog
