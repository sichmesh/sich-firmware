// ============================================================
//  sn_session.h  -  ORLYK: invite codes, the handshake that makes a contact, mailbox names
//  (docs/orlyk-protocol.md is the full description)
// ============================================================
#pragma once
#include <stdint.h>
#include <stddef.h>
#include "sn_noise.h"
#include "sn_ratchet.h"

namespace sn {

// ---- invite code: 60 random bits as 12 Crockford base32 characters, "K7Q2-M9XD-4TPA" ----
struct InviteKeys { uint8_t rv[32]; uint8_t psk[32]; };
void inviteNew(uint8_t raw[8], char text[15]);                 // text = "XXXX-XXXX-XXXX"
bool inviteParse(const char* text, uint8_t raw[8]);            // tolerant: case, spaces, dashes, O->0, I/L->1
void inviteKeys(const uint8_t raw[8], InviteKeys& k);

// a mailbox name (relay token, 16 bytes): HMAC-SHA256(key, label || u32 counter)[:16]
void token(const uint8_t key[32], const char label[2], uint32_t counter, uint8_t out[16]);

// ---- after the handshake ----
struct SessionKeys {
  uint8_t sk[32], hka[32], nhkb[32];   // the Double Ratchet's start (spec 4.2)
  uint8_t mbI2R[32], mbR2I[32];        // mailbox keys: initiator -> responder, and back
  uint8_t sas[5];                      // short authentication string: both screens show the same symbols
  uint8_t ack[32];                     // acknowledgements: AES-256-GCM outside the ratchet (a lost one must not move it)
};
bool sessionKeys(const NoiseXXpsk3& hs, SessionKeys& out);

// the handshake messages ride in frame bodies of 256 bytes; their lengths are fixed:
constexpr size_t HS1_LEN = 32 + 16;                 // e, empty payload
constexpr size_t HS2_LEN = 32 + 48 + 32 + 16;       // e, s, payload = the responder's first ratchet public key
constexpr size_t HS3_LEN = 48 + 16;                 // s, empty payload

}  // namespace sn
