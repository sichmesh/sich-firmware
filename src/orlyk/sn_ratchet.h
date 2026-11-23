// ============================================================
//  sn_ratchet.h  -  The Double Ratchet with header encryption (Signal specification, rev 4, 2025:
//  "The Double Ratchet Algorithm", sections 3 and 4), on ORLYK's fixed 256-byte frame body.
//
//    body = enc_header (68) || ciphertext (172) || tag (16)
//    enc_header = nonce (12) || AES-256-GCM_HK(dh 32 | pn u32 | n u32) (40) || tag (16)
//  KDF_RK_HE = HKDF-SHA256(salt = RK, ikm = DH out, info "ORLYK1 ratchet") -> RK, CK, NHK
//  KDF_CK    = HMAC-SHA256(CK, 0x01) -> MK, HMAC-SHA256(CK, 0x02) -> CK   (spec 5.2)
//  ENCRYPT   = AES-256-GCM, key|nonce = HKDF-SHA256(salt 0, MK, info "ORLYK1 message"), AD = AD || enc_header
//  Interoperates with an independent Python version of the spec's pseudocode (tools/orlyk_test).
// ============================================================
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace sn {

constexpr size_t RB_BODY = 256, RB_HDR = 68, RB_PT = 172;   // frame body, encrypted header, plaintext per frame
constexpr int RB_MAX_SKIP = 64;                             // spec MAX_SKIP: how far a gap may be
constexpr int RB_KEEP_SKIPPED = 32;                         // skipped message keys kept (the oldest drop first)

struct RatchetSkipped { uint8_t hk[32]; uint32_t n; uint8_t mk[32]; bool used; };

struct Ratchet {
  uint8_t dhsPriv[32], dhsPub[32], dhr[32]; bool hasDhr;
  uint8_t rk[32], cks[32], ckr[32]; bool hasCks, hasCkr;
  uint8_t hks[32], hkr[32], nhks[32], nhkr[32]; bool hasHks, hasHkr;
  uint32_t ns, nr, pn;
  RatchetSkipped skipped[RB_KEEP_SKIPPED];
  uint8_t ad[32];                                           // the Noise handshake hash: binds both identities

  // spec 4.2 RatchetInitAliceHE / RatchetInitBobHE
  bool initAlice(const uint8_t sk[32], const uint8_t bobPub[32], const uint8_t hka[32], const uint8_t nhkb[32], const uint8_t ad32[32]);
  void initBob(const uint8_t sk[32], const uint8_t bobPriv[32], const uint8_t bobPub[32], const uint8_t hka[32], const uint8_t nhkb[32], const uint8_t ad32[32]);
  // pt: up to RB_PT bytes (the caller pads); body: RB_BODY bytes out / in
  bool encrypt(const uint8_t pt[RB_PT], uint8_t body[RB_BODY]);
  bool decrypt(const uint8_t body[RB_BODY], uint8_t pt[RB_PT]);   // false = not ours / forged / too far: state unchanged
  void wipeAll();
};

}  // namespace sn
