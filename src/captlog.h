// ============================================================
//  captlog.h  -  what a phone does when it joins the hotspot (captive-portal log)
//
//  Why the sign-in window does or does not open is decided by the phone, step by
//  step: it joins (Wi-Fi), gets an address (DHCP), asks a name (DNS), fetches its
//  probe page (HTTP, often HTTPS too) and looks at the answer. This log keeps
//  each step with the phone's address, so the reason is read, not guessed:
//    JOIN / LEAVE  - Wi-Fi join and leave (with the reason code on leave)
//    IP            - the address our DHCP gave it
//    DNS           - every name it asked us, the type and what we answered
//    HTTP          - every page it asked (the Host it meant, the path, the answer)
//    TLS           - a connection to port 443 (we have no HTTPS: it fails)
//  The DNS server of the hotspot lives here too (it is what sees the names).
// ============================================================
#pragma once
#include <Arduino.h>

namespace captlog {

enum Kind : uint8_t { JOIN, LEAVE, IP, DNS, HTTP, TLS };

struct Entry {
  uint32_t ms;          // millis() when it happened
  uint8_t  kind;        // Kind
  int16_t  code;        // HTTP status / DNS type / leave reason / 0
  char     who[18];     // the phone: "192.168.4.2" or its MAC
  char     what[72];    // the name, host+path, answer...
};

void add(Kind k, const char* who, int code, const char* fmt, ...) __attribute__((format(printf, 4, 5)));
int  count();                        // entries kept (newest last), at most CAP
bool get(int i, Entry& e);           // 0 = oldest
uint32_t seq();                      // grows with every entry (a screen redraws when it changes)
void clear();
const char* kindName(uint8_t k);     // "JOIN", "DNS", ...
// one short line for a 192 px wide screen, e.g. "4.2 DNS connectivitycheck.gstatic.com"
void shortLine(const Entry& e, char* out, int n);

// the hotspot DNS: every A question -> ip (logged); other types -> an empty answer
bool dnsStart(uint32_t ip);
void dnsStop();
// port 443: accept, log, close (shows whether the phone tries HTTPS too). Call tlsPoll() often.
void tlsStart();
void tlsStop();
void tlsPoll();

}  // namespace captlog
