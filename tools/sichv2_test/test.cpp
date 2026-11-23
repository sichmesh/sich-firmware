// host test: the C++ core (src/sichv2.cpp) must give the reference bytes (tools/sichv2_ref/sichv2.py)
// and refuse what the reference refuses.
// build: M=<mbedtls host build>; g++ -std=gnu++17 -O1 -g -fsanitize=address,undefined -I../../src -I$M/include \
//        test.cpp ../../src/sichv2.cpp ../../src/monocypher/monocypher.c ../../src/monocypher/monocypher-ed25519.c $M/library/libmbedcrypto.a
#include "../../src/sichv2.h"
#include "expected.h"
#include "mbedtls/sha256.h"
#include "mbedtls/ccm.h"
#include "mbedtls/aes.h"
#include "../../src/monocypher/monocypher.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <cstdlib>
static int g_n = 0, g_fail = 0;
#define CHECK(c) do { g_n++; if (!(c)) { g_fail++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)
static std::string hx(const uint8_t* p, int n) { std::string s; char b[3]; for (int i = 0; i < n; i++) { snprintf(b, 3, "%02x", p[i]); s += b; } return s; }
static int unhex(const char* h, uint8_t* o) { int n = strlen(h) / 2; for (int i = 0; i < n; i++) sscanf(h + 2 * i, "%2hhx", &o[i]); return n; }
static void sha(const char* s, uint8_t o[32]) { mbedtls_sha256((const uint8_t*)s, strlen(s), o, 0); }
#define EQ(buf, n, exp) CHECK(hx(buf, n) == std::string(exp))

using namespace v2;

// a frame built by hand (bypasses build()'s policy) to test that parse() refuses it
static int handFrame(const EpochKeys& k, const uint8_t net[8], const uint8_t sid[SID], uint32_t ctr, uint8_t flags,
                     const uint8_t inner[INNER], int bodyN, uint8_t* out) {
  uint8_t hdr[HDR]; memcpy(hdr, sid, SID); hdr[SID] = ctr; hdr[SID + 1] = ctr >> 8; hdr[SID + 2] = ctr >> 16; hdr[SID + 3] = ctr >> 24;
  hdr[HDR - 1] = (3 << 6) | flags;
  uint8_t ad[6 + 1 + 8 + HDR]; memcpy(ad, "SICHv2", 6); ad[6] = SUITE; memcpy(ad + 7, net, 8); memcpy(ad + 15, hdr, HDR); ad[15 + HDR - 1] &= 0x3F;
  uint8_t n13[13]; n13[0] = (flags & F_PROBE) ? 3 : 1; memcpy(n13 + 1, hdr + SID, 4); memcpy(n13 + 5, sid, SID);
  uint8_t pt[MAX_FRAME] = {0}; memcpy(pt, inner, INNER);
  memcpy(out, hdr, HDR);
  mbedtls_ccm_context c; mbedtls_ccm_init(&c); mbedtls_ccm_setkey(&c, MBEDTLS_CIPHER_ID_AES, k.aead, 256);
  mbedtls_ccm_encrypt_and_tag(&c, INNER + bodyN, n13, 13, ad, sizeof(ad), pt, out + HDR, out + HDR + INNER + bodyN, TAG);
  mbedtls_ccm_free(&c);
  uint8_t m[16]; mbedtls_aes_context a; mbedtls_aes_init(&a); mbedtls_aes_setkey_enc(&a, k.hp, 256);
  mbedtls_aes_crypt_ecb(&a, MBEDTLS_AES_ENCRYPT, out + HDR, m);
  int n = HDR + INNER + bodyN + TAG;
  if (flags & F_TRL) { uint8_t b[16]; memcpy(b, out + HDR, 16); b[0] ^= 0xC0; uint8_t o[16]; mbedtls_aes_crypt_ecb(&a, MBEDTLS_AES_ENCRYPT, b, o); out[n++] = o[0]; }
  mbedtls_aes_free(&a);
  for (int i = 0; i < HDR; i++) out[i] ^= m[i];
  return n;
}

int main() {
  uint8_t skA[32], skB[32], xa[32], xb[32], pa[32], pb[32];
  sha("test identity A", skA); sha("test identity B", skB);
  sha("test x25519 A", xa); sha("test x25519 B", xb); sha("test prekey A e2", pa); sha("test prekey B e2", pb);
  uint8_t A64[64], A[32], B64[64], B[32];
  edKeys(skA, A64, A); edKeys(skB, B64, B);
  EQ(A, 32, ED_PUB_A); EQ(B, 32, ED_PUB_B);
  uint8_t sidA[SID], sidB[SID]; sidOf(A, sidA); sidOf(B, sidB); EQ(sidA, SID, SID_A); EQ(sidB, SID, SID_B);
  uint8_t n16[16]; for (int i = 0; i < 16; i++) n16[i] = i;
  uint8_t net[8]; netIdOf(A, n16, net); EQ(net, 8, NET_ID);
  uint8_t E[32]; sha("test epoch secret 0", E); ratchet(E, net, 3); EQ(E, 32, E3);
  EpochKeys k; epochKeys(E, net, k); EQ(k.aead, 32, K_AEAD); EQ(k.hp, 32, K_HP);
  uint8_t fr[32], inj[32]; for (int i = 0; i < 32; i++) fr[i] = i; inject(E, fr, inj); EQ(inj, 32, INJECT);
  const uint32_t e = 330;
  // ---- frame 1: signed text
  Inner in; in.type = T_TEXT; in.dest = 0; in.t2s = 1234; in.hopStart = 3; in.rv = 0;
  const char* txt = "Слава Україні";
  uint8_t f1[MAX_FRAME];
  int n1 = build(k, net, e, sidA, 0x01020304, 3, F_SIG, in, (const uint8_t*)txt, strlen(txt), A64, f1);
  EQ(f1, n1, FRAME1);
  Parsed p;
  CHECK(parse(k, net, f1, n1, p) && p.bodyN == (int)strlen(txt) && !memcmp(p.body, txt, p.bodyN) && p.ctr == 0x01020304);
  CHECK(p.in.type == T_TEXT && p.in.t2s == 1234 && p.hops == 3 && !memcmp(p.sid, sidA, SID));
  CHECK(!memcmp(p.tag, f1 + n1 - TAG, TAG));
  CHECK(sigOk(A, net, e, p)); CHECK(!sigOk(B, net, e, p)); CHECK(!sigOk(A, net, e + 1, p));
  { uint8_t net2[8]; memcpy(net2, net, 8); net2[7] ^= 1; CHECK(!sigOk(A, net2, e, p)); }
  uint8_t h1[32]; sigDigest(p, h1); EQ(h1, 32, FRAME1_DIGEST);
  CHECK(evidenceOk(A, net, e, sidA, 0x01020304, F_SIG, h1, p.sig));
  CHECK(!evidenceOk(A, net, e, sidA, 0x01020305, F_SIG, h1, p.sig));
  CHECK(!evidenceOk(A, net, e, sidA, 0x01020304, F_SIG | F_TRL, h1, p.sig));       // the flags are signed too
  CHECK(!evidenceOk(A, net, e, sidB, 0x01020304, F_SIG, h1, p.sig));
  uint8_t f1r[MAX_FRAME]; memcpy(f1r, f1, n1); CHECK(relay(k, f1r, n1)); EQ(f1r, n1, FRAME1R);
  CHECK(parse(k, net, f1r, n1, p) && p.hops == 2 && sigOk(A, net, e, p));     // still valid after the relay
  { uint8_t x[MAX_FRAME]; memcpy(x, f1, n1); relay(k, x, n1); relay(k, x, n1); relay(k, x, n1); CHECK(!relay(k, x, n1)); }
  // damaged (any byte but the hop bits) / wrong epoch / wrong net / truncated
  for (int i = 0; i < n1; i++) for (int b = 0; b < 8; b++) {
    if (i == HDR - 1 && b >= 6) continue;                   // hops_left: not authenticated (spec 4)
    uint8_t x[MAX_FRAME]; memcpy(x, f1, n1); x[i] ^= (uint8_t)(1 << b); CHECK(!parse(k, net, x, n1, p));
  }
  { uint8_t E2[32]; memcpy(E2, E, 32); ratchet(E2, net); EpochKeys k2; epochKeys(E2, net, k2); CHECK(!parse(k2, net, f1, n1, p)); }
  { uint8_t net2[8]; memcpy(net2, net, 8); net2[0] ^= 1; CHECK(!parse(k, net2, f1, n1, p)); }
  CHECK(!parse(k, net, f1, MIN_FRAME - 1, p)); CHECK(!parse(k, net, f1, n1 - 1, p)); CHECK(!parse(k, net, f1, 256, p));
  // build() refuses what is against the rules
  { uint8_t x[MAX_FRAME]; Inner i1 = in;
    i1.hopStart = 1; CHECK(build(k, net, e, sidA, 9, 3, F_SIG, i1, nullptr, 0, A64, x) == 0);   // hops > hop_start
    i1 = in; i1.hopStart = 5; CHECK(build(k, net, e, sidA, 9, 3, F_SIG, i1, nullptr, 0, A64, x) == 0);
    i1 = in; i1.rv = 16; CHECK(build(k, net, e, sidA, 9, 3, F_SIG, i1, nullptr, 0, A64, x) == 0);
    CHECK(build(k, net, e, sidA, 9, 3, 0, in, nullptr, 0, nullptr, x) == 0);                  // an unsigned TEXT
    CHECK(build(k, net, e, sidA, 9, 3, F_SIG | F_DM, in, nullptr, 0, A64, x) == 0);           // TEXT with F_DM
    CHECK(build(k, net, e, sidA, 9, 3, F_SIG | F_TRL, in, nullptr, 0, A64, x) == 0);          // TEXT with F_TRL
    CHECK(build(k, net, e, sidA, 9, 3, F_SIG | 0x80, in, nullptr, 0, A64, x) == 0);           // flag bits that are the hops
    CHECK(build(k, net, e, sidA, 9, 3, F_SIG, in, nullptr, 0, nullptr, x) == 0);              // no key
    uint8_t big[MAX_BODY + 1] = {0};
    CHECK(build(k, net, e, sidA, 9, 3, F_SIG, in, big, MAX_BODY_SIG, A64, x) == MAX_FRAME);
    CHECK(build(k, net, e, sidA, 9, 3, F_SIG, in, big, MAX_BODY_SIG + 1, A64, x) == 0);
    Inner iv; iv.type = T_VOICE;
    CHECK(build(k, net, e, sidA, 9, 3, 0, iv, big, MAX_BODY, nullptr, x) == MAX_FRAME);
    CHECK(build(k, net, e, sidA, 9, 3, 0, iv, big, MAX_BODY + 1, nullptr, x) == 0);
    CHECK(build(k, net, e, sidA, 9, 3, F_SIG, in, nullptr, 0, A64, x) == MIN_FRAME + SIG);  // empty signed body (no UB)
    CHECK(parse(k, net, x, MIN_FRAME + SIG, p) && p.bodyN == 0 && sigOk(A, net, e, p)); }
  // parse() refuses frames against the type policy, and inner reserved bits (made by hand)
  { struct { uint8_t t, f; } bad[] = {{T_TEXT, 0}, {T_DM, 0}, {T_TEXT, F_DM}, {T_POS, F_TRL | F_SIG}, {T_DM, F_DM | F_SIG}, {T_NODE, 0}, {0x02, F_SIG}, {0x00, F_SIG}, {T_REKEY, F_DM}, {T_INVITE, 0}, {T_WRAP, F_DM},
                                        {T_CTRQ, 0}, {T_TEXT, F_PROBE | F_SIG}, {T_CTRQ, F_PROBE}};
    for (auto& b : bad) {
      uint8_t inn[INNER]; Inner ii; ii.type = b.t; innerPack(ii, inn); uint8_t x[MAX_FRAME];
      int n = handFrame(k, net, sidA, 77, b.f, inn, 70, x); CHECK(!parse(k, net, x, n, p));
    }
    uint8_t inn[INNER]; Inner ii; ii.type = T_VOICE; innerPack(ii, inn); uint8_t x[MAX_FRAME];
    int n = handFrame(k, net, sidA, 77, 0, inn, 70, x); CHECK(parse(k, net, x, n, p));        // an unsigned voice part: fine
    inn[5] |= 1; n = handFrame(k, net, sidA, 78, 0, inn, 70, x); CHECK(!parse(k, net, x, n, p));
    uint8_t fb[MAX_FRAME]; int nb = unhex(FRAME_BAD_INNER, fb); CHECK(!parse(k, net, fb, nb, p)); }
  // ---- public keys from the air
  { uint8_t z[32] = {0}; CHECK(!edPubOk(z)); z[0] = 1; CHECK(!edPubOk(z)); z[31] = 0x80; CHECK(!edPubOk(z));
    uint8_t m[32]; memset(m, 0xFF, 32); m[31] = 0x7F; for (int lo = 0xED; lo <= 0xFF; lo++) { m[0] = lo; CHECK(!edPubOk(m)); }
    m[0] = 0xEC; CHECK(!edPubOk(m)); m[31] = 0xFF; CHECK(!edPubOk(m));                    // p - 1 (small order), either sign
    uint8_t s8[32]; unhex("26e8958fc2b227b045c3f489f2ef98f0d5dfac05d3c63339b13802886d53fc05", s8); CHECK(!edPubOk(s8)); s8[31] |= 0x80; CHECK(!edPubOk(s8));
    unhex("c7176a703d4dd84fba3c0b760d10670f2a2053fa2c39ccc64ec7fd7792ac037a", s8); CHECK(!edPubOk(s8));
    CHECK(edPubOk(A) && edPubOk(B));
    // a signature "by" the identity point would verify for anything: refused through edPubOk
    uint8_t id[32] = {1}; uint8_t sg[64] = {1}; uint8_t hh[32] = {0}; CHECK(!evidenceOk(id, net, e, sidA, 1, F_SIG, hh, sg)); }
  // ---- X25519 zero results
  { uint8_t o[32], z[32] = {0}, one[32] = {1}; CHECK(!x25519(o, xa, z)); CHECK(!x25519(o, xa, one)); uint8_t xp[32]; xPub(xb, xp); CHECK(x25519(o, xa, xp)); }
  // ---- frame 2: DM (X3DH: B's prekey of epoch e, a fresh eph)
  uint8_t xpa[32], xpb[32], ppa[32], ppb[32]; xPub(xa, xpa); xPub(xb, xpb); xPub(pa, ppa); xPub(pb, ppb);
  uint8_t ephSk[32], eph[32], kAB[32], kB[32]; sha("test dm eph 1", ephSk); xPub(ephSk, eph); EQ(eph, 32, DM_EPH);
  CHECK(dmSendKey(net, A, B, xa, xpb, ppb, e, ephSk, kAB)); EQ(kAB, 32, DM_K);
  CHECK(dmRecvKey(net, A, B, xb, xpa, pb, e, eph, kB) && !memcmp(kAB, kB, 32));
  CHECK(dmRecvKey(net, A, B, xb, xpa, pa, e, eph, kB) && memcmp(kAB, kB, 32));            // another prekey: another key
  CHECK(dmRecvKey(net, A, B, xb, xpa, pb, e - 1, eph, kB) && memcmp(kAB, kB, 32));        // the prekey's epoch is bound
  { uint8_t z[32] = {0}, kk[32]; CHECK(!dmSendKey(net, A, B, xa, z, ppb, e, ephSk, kk)); CHECK(!dmSendKey(net, A, B, xa, xpb, z, e, ephSk, kk));
    CHECK(!dmRecvKey(net, A, B, xb, z, pb, e, eph, kk)); CHECK(!dmRecvKey(net, A, B, xb, xpa, pb, e, z, kk));
    CHECK(!dmSendKey(net, A, A, xa, xpb, ppb, e, ephSk, kk)); CHECK(!dmRecvKey(net, B, B, xb, xpa, pb, e, eph, kk)); }   // ourselves
  Inner id; id.type = T_DM; id.dest = sidB[0] | (sidB[1] << 8); id.t2s = 0xFFFF;
  uint8_t i2[INNER]; innerPack(id, i2);
  uint8_t blob[MAX_FRAME]; int bn = dmSeal(kAB, net, sidA, 7, e, i2, sidB, eph, DM_TEXT, (const uint8_t*)"hello B", 7, blob, sizeof(blob));
  CHECK(bn == DM_HEAD + 20);
  CHECK(dmSeal(kAB, net, sidA, 7, e, i2, sidB, eph, DM_TEXT, (const uint8_t*)"hello B", 7, blob, DM_HEAD + 19) == 0);   // would not fit
  uint8_t f2[MAX_FRAME]; int n2 = build(k, net, e, sidA, 7, 3, F_DM, id, blob, bn, nullptr, f2); EQ(f2, n2, FRAME2);
  CHECK(parse(k, net, f2, n2, p) && p.flags == F_DM && !p.sig && !memcmp(p.body, sidB, SID) && !memcmp(p.body + SID, eph, 32));
  uint8_t ty, out[MAX_FRAME]; int on = 0;
  CHECK(dmOpen(kB, net, p.sid, p.ctr, e, p.inner, p.body, p.bodyN, ty, out, sizeof(out), on) == false);   // kB is the wrong one now
  CHECK(dmRecvKey(net, A, B, xb, xpa, pb, e, p.body + SID, kB));
  CHECK(dmOpen(kB, net, p.sid, p.ctr, e, p.inner, p.body, p.bodyN, ty, out, sizeof(out), on) && ty == DM_TEXT && on == 7 && !memcmp(out, "hello B", 7));
  CHECK(!dmOpen(kB, net, p.sid, p.ctr, e, p.inner, p.body, p.bodyN, ty, out, 6, on));      // the output would not fit: refused, nothing written past
  CHECK(!dmOpen(kB, net, p.sid, p.ctr + 1, e, p.inner, p.body, p.bodyN, ty, out, sizeof(out), on));
  CHECK(!dmOpen(kB, net, p.sid, p.ctr, e + 1, p.inner, p.body, p.bodyN, ty, out, sizeof(out), on));    // another epoch
  CHECK(!dmOpen(kB, net, sidB, p.ctr, e, p.inner, p.body, p.bodyN, ty, out, sizeof(out), on));         // another sender
  { uint8_t in2[INNER]; memcpy(in2, p.inner, INNER); in2[3] ^= 1; CHECK(!dmOpen(kB, net, p.sid, p.ctr, e, in2, p.body, p.bodyN, ty, out, sizeof(out), on)); }   // re-wrapped with another time
  { uint8_t x[MAX_FRAME]; memcpy(x, p.body, p.bodyN); x[0] ^= 1; CHECK(!dmOpen(kB, net, p.sid, p.ctr, e, p.inner, x, p.bodyN, ty, out, sizeof(out), on)); }   // the recipient is bound
  { uint8_t big[MAX_FRAME] = {0}; CHECK(dmSeal(kAB, net, sidA, 8, e, i2, sidB, eph, DM_TEXT, big, DM_MAX, blob, sizeof(blob)) == MAX_BODY);
    CHECK(dmSeal(kAB, net, sidA, 8, e, i2, sidB, eph, DM_TEXT, big, DM_MAX + 1, blob, sizeof(blob)) == 0);
    uint8_t ack[5] = {7, 0, 0, 0, 0}; int an = dmSeal(kAB, net, sidA, 8, e, i2, sidB, eph, DM_ACK, ack, 5, blob, sizeof(blob));
    EQ(blob + DM_HEAD, an - DM_HEAD, DM_ACK_CT);
    CHECK(!dmOpen(kB, net, sidA, 8, e, i2, blob, DM_HEAD + TAG, ty, out, sizeof(out), on)); }       // too short
  // ---- SOS chain
  uint8_t seed[32], h0[16], h3[16], h5[16]; sha("test sos seed", seed);
  sosLink(seed, sidA, 0xABCD0001, 8, 0, h0); sosLink(seed, sidA, 0xABCD0001, 8, 3, h3); sosLink(seed, sidA, 0xABCD0001, 8, 5, h5);
  EQ(h0, 16, SOS_H0); EQ(h3, 16, SOS_H3);
  CHECK(sosCheck(h0, 0, sidA, 0xABCD0001, 3, h3)); CHECK(sosCheck(h3, 3, sidA, 0xABCD0001, 5, h5));
  CHECK(!sosCheck(h0, 0, sidA, 0xABCD0001, 2, h3)); CHECK(!sosCheck(h0, 0, sidA, 0xABCD0002, 3, h3));
  CHECK(!sosCheck(h0, 0, sidB, 0xABCD0001, 3, h3));                  // another sender's chain
  CHECK(!sosCheck(h3, 3, sidA, 0xABCD0001, 3, h3));                  // an old link again: not "still alive"
  CHECK(!sosCheck(h0, 0, sidA, 0xABCD0001, SOS_STEP_MAX + 1, h3));   // too far: no CPU burn
  // ---- join with an invite code (CPace): code 12345678, session 0x10..0x17
  uint8_t sess[8]; for (int i = 0; i < 8; i++) sess[i] = 16 + i;
  uint8_t g[32]; inviteGen("12345678", sess, g); EQ(g, 32, INVITE_G);
  { uint8_t g2[32]; inviteGen("12345679", sess, g2); CHECK(memcmp(g, g2, 32)); uint8_t s2[8] = {0}; inviteGen("12345678", s2, g2); CHECK(memcmp(g, g2, 32)); }
  uint8_t ja[32], mb[32], yJ[32], yM[32]; sha("test join J", ja); sha("test join M", mb);
  CHECK(inviteShare(ja, g, yJ) && inviteShare(mb, g, yM)); EQ(yJ, 32, INVITE_YJ); EQ(yM, 32, INVITE_YM);
  uint8_t kJ[32], kM[32], t[32], tagM[16], tagJ[16], kmj[32], kjm[32];
  CHECK(x25519(kJ, ja, yM) && x25519(kM, mb, yJ) && !memcmp(kJ, kM, 32));
  CHECK(inviteKeys(sess, yJ, yM, kM, t, tagM, tagJ, kmj, kjm));
  EQ(t, 32, INVITE_T); EQ(tagM, 16, INVITE_TAG_M); EQ(tagJ, 16, INVITE_TAG_J); EQ(kmj, 32, JOIN_KMJ); EQ(kjm, 32, JOIN_KJM);
  { uint8_t z[32] = {0}, t2[32], a[16], b[16], c1[32], c2[32];
    CHECK(!inviteKeys(sess, yJ, yM, z, t2, a, b, c1, c2)); CHECK(!inviteKeys(sess, yJ, yJ, kM, t2, a, b, c1, c2));
    CHECK(!inviteShare(ja, z, t2));
    // a joiner with a wrong code: the member's tag differs from what the joiner expects
    uint8_t gw[32], yw[32], k1[32], k2[32]; inviteGen("87654321", sess, gw); CHECK(inviteShare(ja, gw, yw));
    CHECK(x25519(k1, mb, yw) && x25519(k2, ja, yM));
    uint8_t ta[16], tb[16]; CHECK(inviteKeys(sess, yw, yM, k1, t2, ta, b, c1, c2) && inviteKeys(sess, yw, yM, k2, t2, tb, b, c1, c2));
    CHECK(memcmp(ta, tb, 16)); }
  { uint8_t js[64], jo[64]; CHECK(joinSeal(kmj, JOIN_M2J, 0, t, (const uint8_t*)"network", 7, js, 18) == 0);
    int jn = joinSeal(kmj, JOIN_M2J, 0, t, (const uint8_t*)"network", 7, js, sizeof(js)); EQ(js, jn, JOIN_SEAL);
    int ol = 0; CHECK(joinOpen(kmj, JOIN_M2J, 0, t, js, jn, jo, sizeof(jo), ol) && ol == 7 && !memcmp(jo, "network", 7));
    CHECK(!joinOpen(kmj, JOIN_J2M, 0, t, js, jn, jo, sizeof(jo), ol)); CHECK(!joinOpen(kjm, JOIN_M2J, 0, t, js, jn, jo, sizeof(jo), ol));
    CHECK(!joinOpen(kmj, JOIN_M2J, 1, t, js, jn, jo, sizeof(jo), ol)); CHECK(!joinOpen(kmj, JOIN_M2J, 0, t, js, jn, jo, 6, ol));
    uint8_t z[32] = {0}; CHECK(joinSeal(z, JOIN_M2J, 0, t, (const uint8_t*)"x", 1, js, sizeof(js)) == 0); }
  // ---- certificates: A (founder) makes B an admin, B certifies C; C's CERT frame (unsigned)
  { uint8_t skC[32], C64[64], C[32], sidC[SID]; sha("test identity C", skC); edKeys(skC, C64, C); sidOf(C, sidC);
    uint8_t ca[CERT_N], cm[CERT_N];
    certMake(A64, net, ROLE_ADMIN, B, e, ca); EQ(ca, CERT_N, CERT_ADMIN_B); CHECK(certOk(A, net, B, ca));
    certMake(B64, net, ROLE_MEMBER, C, e + 1, cm); EQ(cm, CERT_N, CERT_MEMBER_C); CHECK(certOk(B, net, C, cm));
    CHECK(!certOk(A, net, C, cm)); CHECK(!certOk(B, net, A, cm));
    { uint8_t n2[8]; memcpy(n2, net, 8); n2[0] ^= 1; CHECK(!certOk(B, n2, C, cm)); }
    { uint8_t x[CERT_N]; memcpy(x, cm, CERT_N); x[0] = ROLE_ADMIN; CHECK(!certOk(B, net, C, x));   // the role is signed
      x[0] = 7; CHECK(!certOk(B, net, C, x));
      memcpy(x, cm, CERT_N); x[1] ^= 1; CHECK(!certOk(B, net, C, x)); }                          // the epoch too
    uint8_t xc[32], pxc[32]; sha("test x25519 C", xc); xPub(xc, pxc);
    uint8_t idd[32 + 32 + 1 + 4]; memcpy(idd, C, 32); memcpy(idd + 32, pxc, 32); idd[64] = 4; memcpy(idd + 65, "Ivan", 4);
    uint8_t js[SIG]; joinSig(C64, JOIN_SIG_ID, t, idd, sizeof(idd), js); EQ(js, SIG, JOIN_ID_SIG);
    CHECK(joinSigOk(C, JOIN_SIG_ID, t, idd, sizeof(idd), js)); CHECK(!joinSigOk(C, JOIN_SIG_NET, t, idd, sizeof(idd), js));
    CHECK(!joinSigOk(B, JOIN_SIG_ID, t, idd, sizeof(idd), js)); CHECK(!joinSigOk(C, JOIN_SIG_ID, t, idd, sizeof(idd) - 1, js));
    // CERT body: subject ed | cert | issuing admin ed | its cert (spec 10.2)
    Inner ic; ic.type = T_CERT; uint8_t body[2 * (32 + CERT_N)];
    memcpy(body, C, 32); memcpy(body + 32, cm, CERT_N); memcpy(body + 32 + CERT_N, B, 32); memcpy(body + 64 + CERT_N, ca, CERT_N);
    uint8_t f5[MAX_FRAME]; int n5 = build(k, net, e, sidC, 11, 3, 0, ic, body, sizeof(body), nullptr, f5); EQ(f5, n5, FRAME5);
    CHECK(parse(k, net, f5, n5, p) && p.in.type == T_CERT && !p.sig && p.bodyN == (int)sizeof(body) && !memcmp(p.body + 32, cm, CERT_N)); }
  // ---- frame 3: TRACE with the trailer, two relays add themselves
  { Inner it; it.type = T_TRACE; it.dest = sidB[0] | (sidB[1] << 8); it.t2s = 0xFFFF;
    uint8_t body[5] = {0, 9, 0, 0, 0}; uint8_t f3[MAX_FRAME];
    int n3 = build(k, net, e, sidA, 9, 3, F_SIG | F_TRL, it, body, 5, A64, f3); EQ(f3, n3, FRAME3);
    CHECK(parse(k, net, f3, n3, p) && p.trlN == 0 && sigOk(A, net, e, p));
    CHECK(relay(k, f3, n3)); n3 = trlAppend(k, f3, n3, 0x11223344, -12, 0x5A);
    CHECK(relay(k, f3, n3)); n3 = trlAppend(k, f3, n3, 0x55667788, 20, 0xC3); EQ(f3, n3, FRAME3R);
    CHECK(parse(k, net, f3, n3, p) && p.trlN == 2 && p.trlId[0] == 0x11223344 && p.trlSnr[0] == -12 && p.trlId[1] == 0x55667788 && p.trlSnr[1] == 20 && p.hops == 1 && sigOk(A, net, e, p));
    for (int i = 0; i < n3; i++) {                       // an outsider changes any trailer byte: refused (no fake hops)
      if (i < n3 - 1 - 2 * TRL_ENT) continue;
      uint8_t x[MAX_FRAME]; memcpy(x, f3, n3); x[i] ^= 0x01; CHECK(!parse(k, net, x, n3, p));
    }
    { uint8_t x[MAX_FRAME]; memcpy(x, f3, n3); CHECK(trlAppend(k, x, n3 - 1, 1, 1, 1) == 0); }   // a damaged trailer: no append
    for (int i = 0; i < 2; i++) n3 = trlAppend(k, f3, n3, 1, 1, (uint8_t)i);
    CHECK(n3 && trlAppend(k, f3, n3, 1, 1, 9) == 0);             // 4 is the most
    CHECK(parse(k, net, f3, n3, p) && p.trlN == 4);
    CHECK(trlAppend(k, f1, n1, 1, 1, 1) == 0); }                  // no F_TRL: nothing added
  // ---- frame 4: the start-up probe (a random number in place of the counter, nonce kind 0x03)
  { Inner iq; iq.type = T_CTRQ; uint8_t body[SID + 9]; memcpy(body, sidA, SID); body[SID] = 2; for (int i = 0; i < 8; i++) body[SID + 1 + i] = i;
    uint8_t f4[MAX_FRAME]; int n4 = build(k, net, e, sidA, 0xA1B2C3D4, 3, F_SIG | F_PROBE, iq, body, sizeof(body), A64, f4); EQ(f4, n4, FRAME4);
    CHECK(parse(k, net, f4, n4, p) && p.flags == (F_SIG | F_PROBE) && p.ctr == 0xA1B2C3D4 && sigOk(A, net, e, p));
    uint8_t x[MAX_FRAME]; CHECK(build(k, net, e, sidA, 1, 3, F_PROBE, iq, body, sizeof(body), nullptr, x) == 0);     // unsigned probe
    uint8_t h4[32]; sigDigest(p, h4); CHECK(!evidenceOk(A, net, e, sidA, 0xA1B2C3D4, F_SIG, h4, p.sig)); }   // a probe is not a counter proof
  // ---- excluding C: REKEY (the founder A's signature inside; passed on by B) and a WRAP of the new secret for B
  { uint8_t skC[32], C64[64], C[32], sidC[SID]; sha("test identity C", skC); edKeys(skC, C64, C); sidOf(C, sidC);
    uint8_t fresh[32], eNew[32]; sha("test rekey fresh", fresh); inject(E, fresh, eNew);
    uint8_t rk[REKEY_MIN + SID * REKEY_MAX_OUT + SIG]; const uint8_t (*outs)[SID] = &sidC;
    int rn = rekeyMake(A64, net, 1, e, eNew, outs, 1, rk); CHECK(rn == REKEY_MIN + SID + SIG); EQ(rk + 6, 32, REKEY_COMMIT);
    EQ(rk + rn - SIG, SIG, REKEY_SIG);
    CHECK(rekeyMake(A64, net, 1, e, eNew, outs, REKEY_MAX_OUT + 1, rk) == 0);
    Inner ir; ir.type = T_REKEY; uint8_t f6[MAX_FRAME];
    int n6 = build(k, net, e, sidB, 12, 3, 0, ir, rk, rn, nullptr, f6); EQ(f6, n6, FRAME6);
    CHECK(parse(k, net, f6, n6, p) && !p.sig);
    uint16_t gen = 0; uint32_t ee = 0; const uint8_t* commit = nullptr; const uint8_t* sids = nullptr; int on2 = 0;
    CHECK(rekeyParse(A, net, p.body, p.bodyN, gen, ee, commit, on2, sids) && gen == 1 && ee == e && on2 == 1 && !memcmp(sids, sidC, SID));
    CHECK(!rekeyParse(B, net, p.body, p.bodyN, gen, ee, commit, on2, sids));                 // only the founder's
    CHECK(!rekeyParse(A, net, p.body, p.bodyN - 1, gen, ee, commit, on2, sids));
    for (int i = 0; i < rn; i += 7) { uint8_t x[256]; memcpy(x, rk, rn); x[i] ^= 1; CHECK(!rekeyParse(A, net, x, rn, gen, ee, commit, on2, sids)); }
    CHECK(rekeyParse(A, net, p.body, p.bodyN, gen, ee, commit, on2, sids));
    uint8_t c0[32]; memcpy(c0, commit, 32);
    uint8_t wsk[32], w[WRAP_N]; sha("test wrap eph", wsk);
    CHECK(wrapSeal(net, 1, e, sidB, xpb, ppb, e, wsk, eNew, w)); EQ(w, WRAP_N, WRAP_B); CHECK(wrapPreEpoch(w) == e);
    uint8_t got[32]; uint16_t g1 = 0; uint32_t e1 = 0;
    CHECK(wrapOpen(net, xb, pb, sidB, w, WRAP_N, c0, g1, e1, got) && g1 == 1 && e1 == e && !memcmp(got, eNew, 32));
    CHECK(!wrapOpen(net, xb, pa, sidB, w, WRAP_N, c0, g1, e1, got));                    // the prekey is needed (erased: closed)
    CHECK(!wrapOpen(net, xa, pb, sidB, w, WRAP_N, c0, g1, e1, got)); CHECK(!wrapOpen(net, xb, pb, sidA, w, WRAP_N, c0, g1, e1, got));
    CHECK(!wrapOpen(net, xb, pb, sidB, w, WRAP_N - 1, c0, g1, e1, got));
    { uint8_t c2[32]; rekeyCommit(net, 2, e, eNew, c2); CHECK(!wrapOpen(net, xb, pb, sidB, w, WRAP_N, c2, g1, e1, got)); }   // another commit
    for (int i = 0; i < WRAP_N; i++) { uint8_t x[WRAP_N]; memcpy(x, w, WRAP_N); x[i] ^= 4; CHECK(!wrapOpen(net, xb, pb, sidB, x, WRAP_N, c0, g1, e1, got)); }
    { uint8_t z[32] = {0}; CHECK(!wrapSeal(net, 1, e, sidB, z, ppb, e, wsk, eNew, w)); CHECK(!wrapSeal(net, 1, e, sidB, xpb, z, e, wsk, eNew, w)); }
    CHECK(wrapSeal(net, 1, e, sidB, xpb, ppb, e, wsk, eNew, w));
    Inner iw; iw.type = T_WRAP; uint8_t f7[MAX_FRAME];
    int n7 = build(k, net, e, sidA, 13, 3, 0, iw, w, WRAP_N, nullptr, f7); EQ(f7, n7, FRAME7);
    CHECK(parse(k, net, f7, n7, p) && !p.sig && p.bodyN == WRAP_N);
    Inner iv2; iv2.type = T_INVITE; uint8_t sec[2] = {600 & 0xFF, 600 >> 8}; uint8_t f8[MAX_FRAME];
    int n8 = build(k, net, e, sidB, 14, 3, F_SIG, iv2, sec, 2, B64, f8); EQ(f8, n8, FRAME8);
    CHECK(parse(k, net, f8, n8, p) && sigOk(B, net, e, p));
    CHECK(build(k, net, e, sidB, 15, 3, 0, iv2, sec, 2, nullptr, f8) == 0); }               // an unsigned INVITE
  // ---- replay window
  Window w;
  CHECK(w.fresh(100, false)); w.mark(100); CHECK(!w.fresh(100, false)); CHECK(w.fresh(99, false)); w.mark(99); CHECK(!w.fresh(99, true));
  CHECK(w.fresh(101, false)); CHECK(w.fresh(100 + 4095, false)); CHECK(!w.fresh(100 + 4096, false)); CHECK(w.fresh(100 + 100000, true));
  w.mark(140); CHECK(!w.fresh(100, true) && !w.fresh(99, true) && w.fresh(120, true));
  w.mark(140 + 1023); CHECK(!w.fresh(140, true)); CHECK(!w.fresh(139, true));
  w.mark(140 + 2000); CHECK(!w.fresh(140 + 1023, true));
  { Window r; srand(1); bool seen[3000] = {}; bool ok = true;
    for (int i = 0; i < 20000; i++) { uint32_t cc = 1000 + rand() % 2000; bool f = r.fresh(cc, true);
      bool exp = !seen[cc] && (!r.any || cc > r.top || r.top - cc < Window::BELOW);
      if (f != exp) ok = false; if (f) { r.mark(cc); seen[cc] = true; } }
    CHECK(ok); }
  // ---- fuzz: random / mutated frames never crash and never parse as something else
  { srand(7); int accepted = 0;
    for (int it = 0; it < 30000; it++) {
      uint8_t x[MAX_FRAME]; int n = MIN_FRAME + rand() % (MAX_FRAME - MIN_FRAME + 1);
      if (it & 1) { memcpy(x, f1, n1); n = n1; x[rand() % n] ^= (uint8_t)(1 + rand() % 255); }
      else for (int i = 0; i < n; i++) x[i] = rand();
      if (parse(k, net, x, n, p)) { accepted++; CHECK(p.bodyN >= 0 && p.bodyN <= MAX_BODY); }
      uint8_t y[MAX_FRAME]; memcpy(y, x, n); trlAppend(k, y, n, 1, 1, 1); relay(k, y, n);
      int on2; dmOpen(kB, net, sidA, 1, e, p.inner, x, n < MAX_BODY ? n : MAX_BODY, ty, out, sizeof(out), on2);
      uint16_t gg; uint32_t e2; const uint8_t* cc; const uint8_t* ss; int nn; rekeyParse(A, net, x, n, gg, e2, cc, nn, ss);
      uint8_t z32[32] = {0}, en[32]; wrapOpen(net, xb, pb, sidB, x, n < WRAP_N ? n : WRAP_N, z32, gg, e2, en);
    }
    CHECK(accepted < 20); }     // only hop-bit flips of f1 may still parse
  printf("%d checks, %d failed\n", g_n, g_fail);
  return g_fail ? 1 : 0;
}
