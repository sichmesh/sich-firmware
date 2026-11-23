// ============================================================
//  sichv2.h  -  the SICH on-air protocol v2: the crypto core (no radio, no state)
//
//  Byte-exact with the reference tools/sichv2_ref/sichv2.py and the spec docs/sich-packet-v2.md:
//  it gives the same bytes and refuses the same frames.
//  Frame: masked header 13 (sid 8 | ctr 4 | hops+flags 1) | AES-256-CCM [inner 6 | body | Ed25519 sig 64] | tag 12.
//  mbedtls: CCM, AES-ECB (header mask, trailer), HKDF-SHA256, SHA-256.  Monocypher: Ed25519 (RFC 8032), X25519.
// ============================================================
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace v2 {

constexpr uint8_t SUITE = 0x01;
constexpr int TAG = 12, SID = 8, HDR = SID + 5, INNER = 6, SIG = 64;
constexpr int MIN_FRAME = HDR + INNER + TAG;          // 31
constexpr int MAX_FRAME = 255;
constexpr int MAX_BODY = MAX_FRAME - MIN_FRAME;       // 224: an unsigned frame's body
constexpr int MAX_BODY_SIG = MAX_BODY - SIG;          // 160: a signed frame's body
constexpr uint32_t EPOCH0 = 1767225600u, EPOCH_LEN = 86400u;   // 2026-01-01 UTC, one day

// F_PROBE: the start-up probe (a signed CTRQ): its "ctr" is a random number under nonce kind 0x03, not a counter
enum Flag : uint8_t { F_SIG = 0x01, F_DM = 0x02, F_TRL = 0x04, F_PROBE = 0x08, F_RESERVED = 0x30 };
enum Type : uint8_t {
  T_TEXT = 0x01, /* 0x02 reserved: the delivery receipt lives inside a DM */ T_NODE = 0x03, T_POS = 0x04, T_TELE = 0x05, T_TRACE = 0x06, T_VOICE = 0x07,
  T_SOS = 0x08, T_SOS_ALIVE = 0x09, T_SOS_CANCEL = 0x0A, T_DM = 0x0B, T_REKEY = 0x0C, T_CTRQ = 0x0D, T_CTRA = 0x0E,
  T_CERT = 0x0F, T_INVITE = 0x10, T_WRAP = 0x11,
};
// the type policy (spec 4): types 0 and 0x02 are refused; F_DM <=> DM; F_TRL only on TRACE; F_PROBE only on a signed CTRQ; F_SIG on every type but DM, SOS_ALIVE,
// VOICE, CTRA, CERT, REKEY (they carry their own signature), WRAP (checked against the founder's signed REKEY commit)
bool policyOk(uint8_t type, uint8_t flags);

// ---- keys ----
struct EpochKeys { uint8_t aead[32], hp[32]; };
void epochKeys(const uint8_t E[32], const uint8_t netId[8], EpochKeys& out);
void ratchet(uint8_t E[32], const uint8_t netId[8], int n = 1);          // E <- E_{e+n} (in place)
void inject(const uint8_t E[32], const uint8_t fresh[32], uint8_t out[32]);  // rekey: Extract(salt E, ikm fresh)
void netIdOf(const uint8_t founderEd[32], const uint8_t nonce16[16], uint8_t out[8]);
void sidOf(const uint8_t edPub[32], uint8_t sid[SID]);
inline uint32_t epochOf(uint32_t t) { return t < EPOCH0 ? 0 : (t - EPOCH0) / EPOCH_LEN; }

// Ed25519 from a 32-byte seed (the seed is not changed)
void edKeys(const uint8_t seed[32], uint8_t sk64[64], uint8_t pub[32]);
// a public key accepted from the air: canonical and not of small order (anyone can sign for those)
bool edPubOk(const uint8_t pub[32]);
void xPub(const uint8_t sk[32], uint8_t pub[32]);
// X25519; false = an all-zero result (a low-order public key, RFC 7748 6.1): do not use it
bool x25519(uint8_t out[32], const uint8_t sk[32], const uint8_t pub[32]);

// ---- frames ----
struct Inner { uint8_t type = 0; uint16_t dest = 0; uint16_t t2s = 0xFFFF; uint8_t hopStart = 3; uint8_t rv = 0; };
void innerPack(const Inner& in, uint8_t out[INNER]);
void innerUnpack(const uint8_t in[INNER], Inner& out);

// -> frame length (MIN_FRAME..MAX_FRAME), 0 = does not fit / against the policy / error.  edSk64: only with F_SIG
int build(const EpochKeys& k, const uint8_t netId[8], uint32_t epoch, const uint8_t sid[SID], uint32_t ctr,
          uint8_t hops, uint8_t flags, const Inner& in, const uint8_t* body, int bodyN,
          const uint8_t* edSk64, uint8_t out[MAX_FRAME]);

constexpr int TRL_MAX = 4, TRL_ENT = 8;
struct Parsed {
  uint8_t sid[SID]; uint32_t ctr; uint8_t hops, flags;
  uint8_t tag[TAG];               // the CCM tag: with (sid, ctr) it names this exact frame (dedup, copy detector)
  int trlN; uint32_t trlId[TRL_MAX]; int8_t trlSnr[TRL_MAX];   // the traceroute trailer (F_TRL): an insider can forge it
  Inner in; uint8_t inner[INNER];
  uint8_t pt[MAX_FRAME];          // the decrypted inner | body | sig
  const uint8_t* body; int bodyN;
  const uint8_t* sig;             // nullptr without F_SIG
};
// unmask + decrypt + structural and policy checks; false = not this epoch / not ours / damaged. The signature is NOT checked.
bool parse(const EpochKeys& k, const uint8_t netId[8], const uint8_t* frame, int n, Parsed& out);
bool sigOk(const uint8_t edPub[32], const uint8_t netId[8], uint32_t epoch, const Parsed& p);
// the signature covers SHA-256(inner | body): h32 + sig is a compact proof that `sid` used counter `ctr` (CTRA, copy detector)
void sigDigest(const Parsed& p, uint8_t h32[32]);
bool evidenceOk(const uint8_t edPub[32], const uint8_t netId[8], uint32_t epoch, const uint8_t sid[SID], uint32_t ctr,
                uint8_t flags, const uint8_t h32[32], const uint8_t sig[SIG]);
// a relay: hops_left - 1 under a new mask; false = hops_left was 0 (do not relay) / not ours
bool relay(const EpochKeys& k, uint8_t* frame, int n);
// a relay of an F_TRL frame adds itself to the trailer (r: a random byte): -> new length (frame has room for MAX_FRAME),
// 0 = full / bad / no F_TRL
int  trlAppend(const EpochKeys& k, uint8_t* frame, int n, uint32_t nodeId, int8_t snr4, uint8_t r);

// ---- direct messages (spec 7: X3DH, a fresh eph per message). Frame body = sid_B 8 | eph 32 | CCM(K, dm_type | content)
constexpr uint8_t DM_TEXT = 1, DM_ACK = 2, DM_VOICE = 3;
constexpr int DM_HEAD = SID + 32;
constexpr int DM_MAX = MAX_BODY - DM_HEAD - TAG - 1;    // 171 bytes of content
// A -> B with B's prekey of epoch eB. false = a low-order key, or edA == edB (do not send)
bool dmSendKey(const uint8_t netId[8], const uint8_t edA[32], const uint8_t edB[32], const uint8_t xAsk[32],
               const uint8_t xB[32], const uint8_t preB[32], uint32_t eB, const uint8_t ephSk[32], uint8_t k[32]);
// B, for each prekey it still has (this epoch's and the previous one): eph from the frame body
bool dmRecvKey(const uint8_t netId[8], const uint8_t edA[32], const uint8_t edB[32], const uint8_t xBsk[32],
               const uint8_t xA[32], const uint8_t preBsk[32], uint32_t eB, const uint8_t eph[32], uint8_t k[32]);
// epoch + inner: the outer frame's (its time is authenticated with the DM). -> DM_HEAD + 1 + n + TAG, 0 = too long
int  dmSeal(const uint8_t k[32], const uint8_t netId[8], const uint8_t sidA[SID], uint32_t ctr, uint32_t epoch, const uint8_t inner[INNER],
            const uint8_t sidB[SID], const uint8_t eph[32], uint8_t dmType, const uint8_t* content, int n, uint8_t* out, int outCap);
bool dmOpen(const uint8_t k[32], const uint8_t netId[8], const uint8_t sidA[SID], uint32_t ctr, uint32_t epoch, const uint8_t inner[INNER],
            const uint8_t* body, int n, uint8_t& dmType, uint8_t* out, int outCap, int& outN);

// ---- SOS hash chain, bound to the sender: h[n] from the seed, h[i-1] = H(sid, sosId, i, h[i]); h0 is signed ----
constexpr int SOS_STEP_MAX = 1024;
void sosLink(const uint8_t seed[32], const uint8_t sid[SID], uint32_t sosId, int n, int i, uint8_t out[16]);  // h[i]
// hi is link i of the chain whose trusted link anchorI is anchor (anchorI < i <= anchorI + SOS_STEP_MAX)
bool sosCheck(const uint8_t anchor[16], int anchorI, const uint8_t sid[SID], uint32_t sosId, int i, const uint8_t hi[16]);

// ---- certificates (spec 10.2): the issuer's signature over the network, the role, the subject's key, the issue epoch.
// Admins are certified by the founder, members by the founder or an admin. cert = role | issued u32 | issuer sid 8 | sig 64
constexpr uint8_t ROLE_MEMBER = 1, ROLE_ADMIN = 2;
constexpr int CERT_N = 1 + 4 + SID + SIG;                 // 77
void certMake(const uint8_t issuerSk64[64], const uint8_t netId[8], uint8_t role, const uint8_t subjectEd[32], uint32_t issued,
              uint8_t out[CERT_N]);
// the signature checks out with issuerEd, and the issuer sid in it is H(issuerEd); the role is in cert[0]
bool certOk(const uint8_t issuerEd[32], const uint8_t netId[8], const uint8_t subjectEd[32], const uint8_t cert[CERT_N]);

// ---- joining with an invite code (spec 10.1: CPace on X25519) ----
constexpr int INVITE_DIGITS = 8, JOIN_HDR = 13;
// G = Elligator2(SHA-256("SICH invite g v2" | code 8 ASCII | session 8))
void inviteGen(const char code[INVITE_DIGITS], const uint8_t sess[8], uint8_t g[32]);
// Y = X25519(sk, G); false = zero
bool inviteShare(const uint8_t sk[32], const uint8_t g[32], uint8_t y[32]);
// k = X25519(b, Y_J) = X25519(a, Y_M); false = zero k, or Y_J == Y_M. kMJ: member -> joiner, kJM: joiner -> member
bool inviteKeys(const uint8_t sess[8], const uint8_t yJ[32], const uint8_t yM[32], const uint8_t k[32],
                uint8_t t[32], uint8_t tagM[16], uint8_t tagJ[16], uint8_t kMJ[32], uint8_t kJM[32]);
constexpr uint8_t JOIN_M2J = 0x03, JOIN_J2M = 0x04;
// inside the sealed messages: the joiner proves its key ("id"), the member signs what it hands over ("net"); data <= 256 B
constexpr uint8_t JOIN_SIG_ID = 1, JOIN_SIG_NET = 2;
void joinSig(const uint8_t edSk64[64], uint8_t kind, const uint8_t t[32], const uint8_t* data, int n, uint8_t sig[SIG]);
bool joinSigOk(const uint8_t ed[32], uint8_t kind, const uint8_t t[32], const uint8_t* data, int n, const uint8_t sig[SIG]);
int  joinSeal(const uint8_t k[32], uint8_t kind, uint8_t part, const uint8_t t[32], const uint8_t* pt, int n, uint8_t* out, int outCap);  // n + TAG
bool joinOpen(const uint8_t k[32], uint8_t kind, uint8_t part, const uint8_t t[32], const uint8_t* ct, int n,
              uint8_t* out, int outCap, int& outN);

// ---- excluding members: a new network secret (spec 13) ----
// REKEY body (an unsigned frame, any member passes it on): gen u16 | e u32 | commit 32 | n u8 | sid 8 x n | founder sig 64
//   commit = H(net, gen, e, E');  sig = Ed25519(founder, "SICH rekey v2" | suite | net | the body before the sig)
// WRAP body (unsigned): gen u16 | e u32 | sid 8 | pe u32 | eph 32 | CCM(K_w, E') 44  (pe: the epoch of the recipient's
// prekey; K_w from X25519(eph, x) | X25519(eph, prekey): once the prekey is erased, a recorded WRAP stays closed)
constexpr int REKEY_MAX_OUT = 12, REKEY_MIN = 2 + 4 + 32 + 1, WRAP_HEAD = 2 + 4 + SID + 4 + 32, WRAP_N = WRAP_HEAD + 32 + TAG;   // 39, 50, 94
void rekeyCommit(const uint8_t netId[8], uint16_t gen, uint32_t e, const uint8_t eNew[32], uint8_t out[32]);
// -> body length (REKEY_MIN + 8 n + SIG), 0 = n > REKEY_MAX_OUT
int  rekeyMake(const uint8_t founderSk64[64], const uint8_t netId[8], uint16_t gen, uint32_t e, const uint8_t eNew[32],
               const uint8_t (*sids)[SID], int n, uint8_t* out);
// false = malformed / not signed by founderEd; commit and sids point into body
bool rekeyParse(const uint8_t founderEd[32], const uint8_t netId[8], const uint8_t* body, int n, uint16_t& gen, uint32_t& e,
                const uint8_t*& commit, int& outN, const uint8_t*& sids);
bool wrapSeal(const uint8_t netId[8], uint16_t gen, uint32_t e, const uint8_t sid[SID], const uint8_t xTarget[32],
              const uint8_t preTarget[32], uint32_t pe, const uint8_t ephSk[32], const uint8_t eNew[32], uint8_t out[WRAP_N]);
// the epoch of the prekey a WRAP was sealed to (the recipient picks its prekey by it)
inline uint32_t wrapPreEpoch(const uint8_t* body) { const uint8_t* p = body + 14; return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
// for us (mySid), opens with our x key and the prekey of that epoch, and E' matches the founder's signed commit
bool wrapOpen(const uint8_t netId[8], const uint8_t xSk[32], const uint8_t preSk[32], const uint8_t mySid[SID], const uint8_t* body, int n,
              const uint8_t commit[32], uint16_t& gen, uint32_t& e, uint8_t eNew[32]);

// ---- replay window (per sender): 1024 recent counters below the top ----
struct Window {
  uint32_t top = 0; bool any = false; uint32_t bits[32] = {};
  static constexpr uint32_t BELOW = 1024, AHEAD = 4096;
  // not seen and inside the window. strong = signed / pairwise frame (may jump any distance ahead: a device
  // that sent many frames while we did not hear it); weak frames (voice parts) only up to AHEAD above the top
  bool fresh(uint32_t ctr, bool strong) const;
  void mark(uint32_t ctr);               // call only after the frame checked out (signature / pairwise key)
};

}  // namespace v2
