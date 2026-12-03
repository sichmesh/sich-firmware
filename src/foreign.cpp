// ============================================================
//  foreign.cpp  -  reading packets of other LoRa networks (see foreign.h)
// ============================================================
#include "foreign.h"
#include <string.h>
#include "mbedtls/aes.h"
#include "monocypher/monocypher-ed25519.h"

namespace foreign {
namespace {

// Meshtastic: the public default channel key (Channels.h, defaultpsk); PSK index 1 = this key unchanged
const uint8_t MT_DEFAULT_PSK[16] = {0xd4, 0xf1, 0xbb, 0x3a, 0x20, 0x29, 0x07, 0x59,
                                    0xf0, 0xbc, 0xff, 0xab, 0xcf, 0x4e, 0x69, 0x01};

uint32_t le32(const uint8_t* p) { return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
uint16_t le16(const uint8_t* p) { return (uint16_t)(p[0] | p[1] << 8); }

// copy UTF-8 text: only whole, valid characters, no control characters; cut on a character boundary
void copyText(char* dst, int cap, const uint8_t* s, int n) {
  int o = 0, i = 0;
  while (i < n) {
    uint8_t c = s[i]; int len;
    if (c < 0x80) len = 1; else if ((c & 0xE0) == 0xC0) len = 2; else if ((c & 0xF0) == 0xE0) len = 3; else if ((c & 0xF8) == 0xF0) len = 4; else break;
    if (i + len > n) break;
    bool ok = true;
    for (int k = 1; k < len; k++) if ((s[i + k] & 0xC0) != 0x80) ok = false;
    if (!ok || (len == 1 && (c < 0x20 || c == 0x7F)) || (len == 2 && c < 0xC2)) break;
    if (o + len >= cap) break;
    memcpy(dst + o, s + i, len); o += len; i += len;
  }
  dst[o] = 0;
}

// ---- a minimal protobuf reader: walks the fields of one message
struct Pb {
  const uint8_t* p; int n, i = 0;
  Pb(const uint8_t* b, int len) : p(b), n(len) {}
  bool varint(uint64_t& v) {
    v = 0;
    for (int s = 0; s < 64 && i < n; s += 7) { uint8_t b = p[i++]; v |= (uint64_t)(b & 0x7F) << s; if (!(b & 0x80)) return true; }
    return false;
  }
  // next field: number, wire type, and for type 2 its bytes, for 0 / 1 / 5 its value. false = end or broken
  bool next(uint32_t& field, uint8_t& wt, uint64_t& val, const uint8_t*& bytes, int& len, bool& broken) {
    broken = false;
    if (i >= n) return false;
    uint64_t key; if (!varint(key)) { broken = true; return false; }
    field = (uint32_t)(key >> 3); wt = key & 7;
    if (field == 0) { broken = true; return false; }
    switch (wt) {
      case 0: if (!varint(val)) { broken = true; return false; } return true;
      case 1: if (i + 8 > n) { broken = true; return false; } val = (uint64_t)le32(p + i) | (uint64_t)le32(p + i + 4) << 32; i += 8; return true;
      case 5: if (i + 4 > n) { broken = true; return false; } val = le32(p + i); i += 4; return true;
      case 2: { uint64_t l; if (!varint(l) || l > (uint64_t)(n - i)) { broken = true; return false; }
                bytes = p + i; len = (int)l; i += (int)l; return true; }
      default: broken = true; return false;
    }
  }
};

// User { id = 1 ("!" + node number in hex); long_name = 2; short_name = 3 }: the names count only when
// the id is the sender's own number, as Meshtastic always fills it
void mtUser(const uint8_t* b, int n, Frame& f) {
  Pb pb(b, n); uint32_t fld; uint8_t wt; uint64_t v; const uint8_t* s = nullptr; int l = 0; bool br;
  char want[10], ln[40] = "", sn[5] = ""; bool idOk = false;
  static const char* HX = "0123456789abcdef";
  want[0] = '!'; for (int k = 0; k < 8; k++) want[1 + k] = HX[(f.id >> (28 - 4 * k)) & 0xF]; want[9] = 0;
  while (pb.next(fld, wt, v, s, l, br)) {
    if (wt != 2) continue;
    if (fld == 1) idOk = l == 9 && memcmp(s, want, 9) == 0;
    else if (fld == 2) copyText(ln, sizeof(ln), s, l);
    else if (fld == 3) copyText(sn, sizeof(sn), s, l);
  }
  if (br || !idOk) return;
  memcpy(f.name, ln, sizeof(ln)); memcpy(f.shortName, sn, sizeof(sn));
}

void mtPosition(const uint8_t* b, int n, Frame& f) {
  Pb pb(b, n); uint32_t fld; uint8_t wt; uint64_t v; const uint8_t* s; int l; bool br;
  bool la = false, lo = false; int32_t lat = 0, lon = 0;
  while (pb.next(fld, wt, v, s, l, br)) {
    if (wt != 5) continue;
    if (fld == 1) { lat = (int32_t)(uint32_t)v; la = true; }
    else if (fld == 2) { lon = (int32_t)(uint32_t)v; lo = true; }
  }
  if (!br && la && lo && (lat || lon) && lat >= -900000000 && lat <= 900000000 && lon >= -1800000000 && lon <= 1800000000) {
    f.hasPos = true; f.latE7 = lat; f.lonE7 = lon;
  }
}

bool meshtastic(const uint8_t* p, int n, const char* channel, Frame& f) {
  if (n < 16) return false;
  uint32_t to = le32(p), from = le32(p + 4), id = le32(p + 8);
  uint8_t flags = p[12];
  if (from == 0 || from == 0xFFFFFFFF) return false;          // never a node number
  f.proto = P_MESHTASTIC; f.id = from; f.to = to; f.chHash = p[13];
  int limit = flags & 0x07, start = flags >> 5;
  f.hops = (start && start >= limit) ? (int8_t)(start - limit) : -1;   // hop_start 0: an old firmware, unknown
  if (n == 16 || !channel || p[13] != mtDefaultHash(channel)) return true;

  // the default key: AES-128-CTR, nonce = id (u64 LE) | from (u32 LE) | 0 (CryptoEngine::initNonce)
  int m = n - 16;
  if (m > 240) return true;
  uint8_t nc[16] = {0}, sb[16], pt[240]; size_t off = 0;
  nc[0] = id; nc[1] = id >> 8; nc[2] = id >> 16; nc[3] = id >> 24;
  nc[8] = from; nc[9] = from >> 8; nc[10] = from >> 16; nc[11] = from >> 24;
  mbedtls_aes_context a; mbedtls_aes_init(&a); mbedtls_aes_setkey_enc(&a, MT_DEFAULT_PSK, 128);
  mbedtls_aes_crypt_ctr(&a, m, &off, nc, sb, p + 16, pt);
  mbedtls_aes_free(&a);

  // Data { portnum = 1; payload = 2; ... }: the whole message must read, else it is another key
  // whose hash happens to be the same (1 in 256)
  Pb pb(pt, m); uint32_t fld; uint8_t wt; uint64_t v = 0; const uint8_t* s = nullptr; int sl = 0; bool br = false;
  uint64_t port = 0; bool havePort = false; const uint8_t* body = nullptr; int bn = 0;
  while (pb.next(fld, wt, v, s, sl, br)) {
    if (fld == 1 && wt == 0) { port = v; havePort = true; }
    else if (fld == 2 && wt == 2) { body = s; bn = sl; }
  }
  if (br || !havePort || port == 0 || port > 511) return true;
  f.decoded = true; f.defaultKey = true; f.what = (uint16_t)port;
  if (body && port == PORT_NODEINFO) mtUser(body, bn, f);
  else if (body && port == PORT_POSITION) mtPosition(body, bn, f);
  return true;
}

bool meshcore(const uint8_t* p, int n, Frame& f) {
  if (n < 2) return false;
  uint8_t hdr = p[0];
  if (hdr >> 6) return false;                                 // payload version 1 only
  int route = hdr & 3, type = (hdr >> 2) & 0x0F, i = 1;
  if (route == 0 || route == 3) { if (n < 6) return false; i += 4; }   // transport codes
  if (i >= n) return false;
  uint8_t pl = p[i++];
  int hashSize = (pl >> 6) + 1, hops = pl & 0x3F;
  if (hashSize == 4) return false;
  int bl = hops * hashSize;
  if (bl > 64) return false;
  i += bl;
  if (i >= n || n - i > 184) return false;
  const uint8_t* b = p + i; int bn = n - i;
  f.proto = P_MESHCORE; f.what = (uint16_t)type;
  f.hops = (route == 0 || route == 1) ? (int8_t)hops : -1;    // flood: the path grows by one hash a hop
  if (type != 4) return true;                                 // not an advert: only its type is open

  // advert: public key 32, timestamp 4, signature 64, app data (<= 32)
  if (bn < 100 || bn - 100 > 32) return true;
  const uint8_t* pub = b; const uint8_t* sig = b + 36; const uint8_t* app = b + 100; int an = bn - 100;
  uint8_t msg[32 + 4 + 32];
  memcpy(msg, pub, 36); memcpy(msg + 36, app, an);
  if (crypto_ed25519_check(sig, pub, msg, 36 + an) != 0) return true;   // forged or broken: no node
  f.decoded = true;
  f.id = (uint32_t)pub[0] << 24 | (uint32_t)pub[1] << 16 | (uint32_t)pub[2] << 8 | pub[3];
  if (an < 1) return true;
  uint8_t fl = app[0]; int k = 1;
  int t = fl & 0x0F; f.kind = (t >= 1 && t <= 4) ? (uint8_t)t : K_NONE;
  if (fl & 0x10) {
    if (k + 8 > an) return true;
    int32_t la = (int32_t)le32(app + k), lo = (int32_t)le32(app + k + 4); k += 8;
    if ((la || lo) && la >= -90000000 && la <= 90000000 && lo >= -180000000 && lo <= 180000000) {
      f.hasPos = true; f.latE7 = la * 10; f.lonE7 = lo * 10;
    }
  }
  if (fl & 0x20) k += 2;
  if (fl & 0x40) k += 2;
  if ((fl & 0x80) && k < an) copyText(f.name, 32, app + k, an - k);
  return true;
}

bool lorawan(const uint8_t* p, int n, Frame& f) {
  if (n < 1) return false;
  uint8_t mhdr = p[0];
  if ((mhdr & 0x03) != 0 || (mhdr & 0x1C) != 0) return false;   // LoRaWAN R1, RFU bits clear
  int mtype = mhdr >> 5;
  f.what = (uint16_t)mtype;
  switch (mtype) {
    case 0:                                                   // join request
      if (n != 23) return false;
      f.proto = P_LORAWAN; f.kind = K_LW_JOIN; f.decoded = true;
      for (int k = 7; k >= 0; k--) f.eui = f.eui << 8 | p[9 + k];
      f.id = (uint32_t)f.eui;
      return true;
    case 1:                                                   // join accept (encrypted)
      if (n != 17 && n != 33) return false;
      f.proto = P_LORAWAN; f.kind = K_LW_DOWN; return true;
    case 2: case 3: case 4: case 5: {                         // data up / down
      if (n < 12) return false;
      int foptsLen = p[5] & 0x0F;
      if (8 + foptsLen > n - 4) return false;
      f.proto = P_LORAWAN; f.decoded = true;
      f.kind = (mtype == 2 || mtype == 4) ? K_LW_UP : K_LW_DOWN;
      f.id = le32(p + 1); f.fcnt = le16(p + 6);
      return true;
    }
    default: return false;
  }
}

}  // namespace

uint8_t mtDefaultHash(const char* name) {
  uint8_t h = 0;
  for (const char* c = name; *c; c++) h ^= (uint8_t)*c;
  for (int i = 0; i < 16; i++) h ^= MT_DEFAULT_PSK[i];
  return h;
}

bool decode(const uint8_t* p, int n, uint8_t proto, const char* mtChannel, Frame& f) {
  f = Frame();
  if (!p || n <= 0 || n > 255) return false;
  switch (proto) {
    case P_MESHTASTIC: return meshtastic(p, n, mtChannel, f);
    case P_MESHCORE:   return meshcore(p, n, f);
    case P_LORAWAN:    return lorawan(p, n, f);
    default:           return false;
  }
}

const char* protoName(uint8_t p) {
  switch (p) { case P_MESHTASTIC: return "Meshtastic"; case P_MESHCORE: return "MeshCore"; case P_LORAWAN: return "LoRaWAN"; default: return "LoRa"; }
}
const char* protoTag(uint8_t p) {
  switch (p) { case P_MESHTASTIC: return "MT"; case P_MESHCORE: return "MC"; case P_LORAWAN: return "LW"; default: return "?"; }
}
const char* whatName(const Frame& f, bool ua) {
  switch (f.proto) {
    case P_MESHTASTIC:
      if (!f.decoded) return f.chHash == 0 && f.to != 0xFFFFFFFF ? (ua ? "особисте" : "direct") : (ua ? "зашифровано" : "encrypted");
      switch (f.what) {
        case PORT_TEXT: return ua ? "повідомлення" : "message";
        case PORT_POSITION: return ua ? "позиція" : "position";
        case PORT_NODEINFO: return ua ? "дані вузла" : "node info";
        case PORT_ROUTING: return ua ? "підтвердження" : "ack";
        case PORT_TELEMETRY: return ua ? "телеметрія" : "telemetry";
        case PORT_TRACEROUTE: return ua ? "трасування" : "traceroute";
        case PORT_NEIGHBORINFO: return ua ? "сусіди" : "neighbours";
        case PORT_MAPREPORT: return ua ? "звіт для мапи" : "map report";
        default: return ua ? "інше" : "other";
      }
    case P_MESHCORE:
      switch (f.what) {
        case 4: return ua ? "оголошення" : "advert";
        case 2: case 5: return ua ? "повідомлення" : "message";
        case 3: return ua ? "підтвердження" : "ack";
        case 8: return ua ? "маршрут" : "path";
        case 9: return ua ? "трасування" : "trace";
        default: return ua ? "інше" : "other";
      }
    case P_LORAWAN:
      switch (f.kind) {
        case K_LW_JOIN: return ua ? "приєднання" : "join";
        case K_LW_UP: return ua ? "дані від пристрою" : "uplink";
        case K_LW_DOWN: return ua ? "дані до пристрою" : "downlink";
        default: return nullptr;
      }
    default: return nullptr;
  }
}

}  // namespace foreign
