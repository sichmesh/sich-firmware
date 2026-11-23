// ============================================================
//  dnsreply.h  -  the answer of the hotspot DNS to one query (RFC 1035 4.1)
//  Pure (no Wi-Fi, no Arduino): tested on the PC.
// ============================================================
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
#include <ctype.h>

namespace dnsreply {

// req/n: the query. ip: our IPv4 (4 bytes, network order). out/cap: the answer.
// name: the asked name, lower case with dots ("" when none). qtype: the asked type (0 when none).
// returns the answer length, or 0 = do not answer (a response, too short, or out of room).
inline int build(const uint8_t* req, size_t n, const uint8_t ip[4], uint8_t* out, size_t cap,
                 char* name, size_t nameCap, int& qtype) {
  if (nameCap) name[0] = 0;
  qtype = 0;
  if (n < 12 || cap < 12) return 0;
  uint16_t flags = (uint16_t)(req[2] << 8 | req[3]);
  if (flags & 0x8000) return 0;                                   // QR = 1: a response, not a query
  int opcode = (flags >> 11) & 0xF;
  uint16_t qd = (uint16_t)(req[4] << 8 | req[5]);
  uint16_t an = (uint16_t)(req[6] << 8 | req[7]), ns = (uint16_t)(req[8] << 8 | req[9]);
  // walk the question name: labels of 1..63 bytes, a 0 at the end, no pointers in a question
  size_t p = 12, nl = 0; bool ok = opcode == 0 && qd == 1 && an == 0 && ns == 0;
  while (ok) {
    if (p >= n) { ok = false; break; }
    uint8_t l = req[p];
    if (l == 0) { p++; break; }
    if (l > 63 || p + 1 + l > n || p - 12 + 1 + l > 254) { ok = false; break; }
    for (int i = 0; i < l; i++) {
      if (nl + 2 < nameCap) {
        if (nl && i == 0) name[nl++] = '.';
        char c = (char)req[p + 1 + i];
        name[nl++] = (c >= 32 && c < 127) ? (char)tolower((unsigned char)c) : '?';
      }
    }
    if (nameCap) name[nl < nameCap ? nl : nameCap - 1] = 0;
    p += 1 + l;
  }
  if (ok && p + 4 > n) ok = false;
  // 12-byte header of the answer: same ID, QR=1 AA=1, RD copied, RA=0
  out[0] = req[0]; out[1] = req[1];
  uint16_t rf = 0x8000 | 0x0400 | (flags & 0x0100);
  if (!ok) {                                                       // not one plain query: NXDOMAIN, no question
    rf |= 3;
    out[2] = rf >> 8; out[3] = rf & 0xFF;
    memset(out + 4, 0, 8);
    if (nameCap) name[0] = 0;
    return 12;
  }
  qtype = req[p] << 8 | req[p + 1];
  int qclass = req[p + 2] << 8 | req[p + 3];
  size_t qlen = p + 4 - 12;
  bool giveA = (qtype == 1 || qtype == 255) && (qclass == 1 || qclass == 255);
  size_t need = 12 + qlen + (giveA ? 16 : 0);
  if (need > cap) return 0;
  out[2] = rf >> 8; out[3] = rf & 0xFF;
  out[4] = 0; out[5] = 1;                                          // QDCOUNT 1
  out[6] = 0; out[7] = giveA ? 1 : 0;                              // ANCOUNT
  out[8] = out[9] = out[10] = out[11] = 0;                         // NSCOUNT, ARCOUNT (EDNS not echoed)
  memcpy(out + 12, req + 12, qlen);
  if (giveA) {
    uint8_t* a = out + 12 + qlen;
    a[0] = 0xC0; a[1] = 0x0C;                                      // the name: pointer to the question
    a[2] = 0; a[3] = 1;                                            // type A
    a[4] = 0; a[5] = 1;                                            // class IN
    a[6] = 0; a[7] = 0; a[8] = 0; a[9] = 60;                       // TTL 60 s
    a[10] = 0; a[11] = 4;                                          // RDLENGTH
    memcpy(a + 12, ip, 4);
  }
  return (int)need;
}

}  // namespace dnsreply
