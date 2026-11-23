// sn_session.cpp - see sn_session.h
#include "sn_session.h"
#include "sn_crypto.h"
#include <string.h>
#include <ctype.h>

namespace sn {
namespace { const char B32[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ"; }   // Crockford: no I L O U

void inviteNew(uint8_t raw[8], char text[15]) {
  random(raw, 8); raw[0] &= 0x0F;                            // 60 bits
  uint64_t v = 0; for (int i = 0; i < 8; i++) v = v << 8 | raw[i];
  int o = 0;
  for (int i = 0; i < 12; i++) {
    if (i && i % 4 == 0) text[o++] = '-';
    text[o++] = B32[(v >> (55 - 5 * i)) & 31];
  }
  text[o] = 0;
}

bool inviteParse(const char* text, uint8_t raw[8]) {
  uint64_t v = 0; int n = 0;
  for (const char* p = text; *p; p++) {
    char c = (char)toupper((unsigned char)*p);
    if (c == '-' || c == ' ' || c == '\t') continue;
    if (c == 'O') c = '0'; if (c == 'I' || c == 'L') c = '1';
    const char* f = strchr(B32, c); if (!f || !c) return false;
    if (++n > 12) return false;
    v = v << 5 | (uint64_t)(f - B32);
  }
  if (n != 12) return false;
  for (int i = 7; i >= 0; i--) { raw[i] = (uint8_t)v; v >>= 8; }
  return true;
}

void inviteKeys(const uint8_t raw[8], InviteKeys& k) {
  static const uint8_t salt[] = "ORLYK1 invite";
  uint8_t o[64]; hkdf(salt, sizeof(salt) - 1, raw, 8, "keys", o, 64);
  memcpy(k.rv, o, 32); memcpy(k.psk, o + 32, 32); wipe(o, 64);
}

void token(const uint8_t key[32], const char label[2], uint32_t counter, uint8_t out[16]) {
  uint8_t m[6] = {(uint8_t)label[0], (uint8_t)label[1], (uint8_t)(counter >> 24), (uint8_t)(counter >> 16), (uint8_t)(counter >> 8), (uint8_t)counter};
  uint8_t h[32]; hmac(key, 32, m, 6, nullptr, 0, h); memcpy(out, h, 16); wipe(h, 32);
}

bool sessionKeys(const NoiseXXpsk3& hs, SessionKeys& out) {
  if (!hs.done()) return false;
  uint8_t k[64]; hs.split(k, k + 32);
  uint8_t o[32 * 5 + 5 + 32];
  bool ok = hkdf(hs.hash(), 32, k, 64, "ORLYK1 session", o, sizeof(o));
  if (ok) {
    memcpy(out.sk, o, 32); memcpy(out.hka, o + 32, 32); memcpy(out.nhkb, o + 64, 32);
    memcpy(out.mbI2R, o + 96, 32); memcpy(out.mbR2I, o + 128, 32); memcpy(out.sas, o + 160, 5); memcpy(out.ack, o + 165, 32);
  }
  wipe(k, 64); wipe(o, sizeof(o));
  return ok;
}

}  // namespace sn
