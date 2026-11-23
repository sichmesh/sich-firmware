// ============================================================
//  phonelink_core.h  -  the phone link's chunks and messages (docs/phone-link.md), pure C++
//
//  No Bluetooth, no Arduino: the device (phonelink.cpp) and the PC tests (tools/phonelink_test)
//  use the same code.  A chunk = type (1) | id (1) | idx (2, big-endian, bit 15 = last) | data.
// ============================================================
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

namespace plink {

enum : uint8_t {
  T_HELLO = 0x01, T_WELCOME = 0x02,
  T_API = 0x10, T_API_ANSWER = 0x11,
  T_EVENT = 0x20,
  T_NET = 0x30, T_NET_ANSWER = 0x31,
};
constexpr size_t HDR = 4;                     // type, id, idx (2)
constexpr size_t MAX_MSG = 24 * 1024;         // longer messages are dropped
constexpr int    MAX_CHUNKS = 0x8000;         // idx is 15 bits
constexpr uint16_t LAST = 0x8000;

// chunks of one message for a link with this ATT MTU; emit(chunk, len) returns false to stop
// (the link went away). false = too long / MTU too small / stopped.
template <class Emit>
bool split(uint8_t type, uint8_t id, const uint8_t* data, size_t n, uint16_t mtu, Emit emit) {
  if (mtu < 23) return false;
  size_t room = (size_t)mtu - 3 - HDR;        // ATT notification / write header = 3
  if (n > MAX_MSG) return false;
  size_t chunks = n ? (n + room - 1) / room : 1;
  if (chunks > (size_t)MAX_CHUNKS) return false;
  uint8_t buf[HDR + 512];
  if (room > 512) room = 512;
  for (size_t k = 0; k < chunks; k++) {
    size_t off = k * room, len = n - off < room ? n - off : room;
    uint16_t x = (uint16_t)k | (k + 1 == chunks ? LAST : 0);
    buf[0] = type; buf[1] = id; buf[2] = (uint8_t)(x >> 8); buf[3] = (uint8_t)x;
    if (len) memcpy(buf + HDR, data + off, len);
    if (!emit(buf, HDR + len)) return false;
  }
  return true;
}

// reassembles the messages of one direction. One message per type may be in progress.
class Assembler {
 public:
  struct Msg { uint8_t type, id; const uint8_t* data; size_t len; };
  ~Assembler() { for (auto& s : m_s) free(s.buf); }
  // one chunk in; true = a whole message is ready in out (valid until the next feed / reset)
  bool feed(const uint8_t* c, size_t n, Msg& out) {
    if (n < HDR) return false;
    uint8_t type = c[0], id = c[1]; uint16_t x = (uint16_t)(c[2] << 8 | c[3]), idx = x & 0x7FFF; bool last = x & LAST;
    const uint8_t* d = c + HDR; size_t dn = n - HDR;
    Slot* s = slot(type);
    if (!s) return false;
    if (idx == 0) { s->busy = true; s->id = id; s->next = 0; s->len = 0; }
    else if (!s->busy || s->id != id || s->next != idx) { s->busy = false; return false; }   // out of order: drop it
    if (s->len + dn > MAX_MSG) { s->busy = false; return false; }
    if (!grow(*s, s->len + dn)) { s->busy = false; return false; }
    if (dn) memcpy(s->buf + s->len, d, dn);
    s->len += dn; s->next = (uint16_t)(idx + 1);
    if (!last) return false;
    s->busy = false;
    out.type = type; out.id = id; out.data = s->buf; out.len = s->len;
    return true;
  }
  void reset() { for (auto& s : m_s) { s.busy = false; s.len = 0; if (s.buf) memset(s.buf, 0, s.cap); } }   // a new connection

 private:
  struct Slot { uint8_t type = 0; bool used = false, busy = false; uint8_t id = 0; uint16_t next = 0; uint8_t* buf = nullptr; size_t len = 0, cap = 0; };
  Slot m_s[4];
  Slot* slot(uint8_t type) {
    for (auto& s : m_s) if (s.used && s.type == type) return &s;
    for (auto& s : m_s) if (!s.used) { s.used = true; s.type = type; return &s; }
    return nullptr;                                   // more than 4 kinds: not ours
  }
  static bool grow(Slot& s, size_t need) {
    if (need <= s.cap) return true;
    size_t cap = s.cap ? s.cap : 1024; while (cap < need) cap *= 2; if (cap > MAX_MSG) cap = MAX_MSG;
    uint8_t* b = (uint8_t*)realloc(s.buf, cap);
    if (!b) return false;
    s.buf = b; s.cap = cap; return true;
  }
};

// the API ops the app may call: the web panel's names (a-z 0-9 .), nothing internal ("_..."), at most 22 characters
inline bool opOk(const char* op) {
  size_t n = strlen(op);
  if (!n || n > 22 || op[0] == '_') return false;
  for (size_t i = 0; i < n; i++) { char c = op[i]; if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.')) return false; }
  return true;
}

}  // namespace plink
