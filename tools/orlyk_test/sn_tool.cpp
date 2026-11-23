// sn_tool - the ORLYK code (src/orlyk) on the PC, driven line by line from test.py.
// Built against the same mbedTLS 3.6.6 the device uses.
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <string>
#include <vector>
#include <iostream>
#include <sstream>
#include "sn_crypto.h"
#include "sn_noise.h"
#include "sn_ratchet.h"
#include "sn_session.h"
using namespace sn;
using B = std::vector<uint8_t>;

static B hex(const std::string& s) { B b; if (s == "-") return b; for (size_t i = 0; i + 1 < s.size(); i += 2) b.push_back((uint8_t)strtol(s.substr(i, 2).c_str(), nullptr, 16)); return b; }
static std::string hx(const uint8_t* p, size_t n) { static const char* H = "0123456789abcdef"; std::string s; for (size_t i = 0; i < n; i++) { s += H[p[i] >> 4]; s += H[p[i] & 15]; } return n ? s : "-"; }
static void say(const std::string& s) { std::cout << s << std::endl; }

int main() {
  std::string line;
  NoiseXXpsk3 hs; Ratchet* rt = new Ratchet();
  while (std::getline(std::cin, line)) {
    std::istringstream in(line); std::string cmd; in >> cmd;
    std::string a, b, c, d, e, f;
    if (cmd == "pub") { in >> a; B k = hex(a); uint8_t o[32]; say(x25519Pub(k.data(), o) ? hx(o, 32) : "ERR"); }
    else if (cmd == "x25519") { in >> a >> b; B k = hex(a), p = hex(b); uint8_t o[32]; say(x25519(k.data(), p.data(), o) ? hx(o, 32) : "ERR"); }
    else if (cmd == "hmac") { in >> a >> b; B k = hex(a), m = hex(b); uint8_t o[32]; hmac(k.data(), k.size(), m.data(), m.size(), nullptr, 0, o); say(hx(o, 32)); }
    else if (cmd == "hkdf") { in >> a >> b >> c >> d; B s = hex(a), k = hex(b); std::string info = c == "-" ? "" : c; size_t L = atoi(d.c_str()); B o(L);
      say(hkdf(s.data(), s.size(), k.data(), k.size(), info.c_str(), o.data(), L) ? hx(o.data(), L) : "ERR"); }
    else if (cmd == "seal") { in >> a >> b >> c >> d; B k = hex(a), n = hex(b), ad = hex(c), p = hex(d); B o(p.size() + 16);
      say(gcmSeal(k.data(), n.data(), ad.data(), ad.size(), p.data(), p.size(), o.data()) ? hx(o.data(), o.size()) : "ERR"); }
    else if (cmd == "open") { in >> a >> b >> c >> d; B k = hex(a), n = hex(b), ad = hex(c), x = hex(d); B o(x.size() >= 16 ? x.size() - 16 : 0);
      say(gcmOpen(k.data(), n.data(), ad.data(), ad.size(), x.data(), x.size(), o.data()) ? hx(o.data(), o.size()) : "ERR"); }
    // ---- Noise
    else if (cmd == "hs") { in >> a >> b >> c >> d; B s = hex(b), p = hex(c), pro = hex(d); say(hs.init(a == "init", pro.data(), pro.size(), s.data(), p.data()) ? "OK" : "ERR"); }
    else if (cmd == "hsE") { in >> a; B e = hex(a); hs.setEphemeral(e.data()); say("OK"); }
    else if (cmd == "W") { in >> a; B p = hex(a); uint8_t o[512]; size_t ol; say(hs.write(p.data(), p.size(), o, sizeof(o), ol) ? hx(o, ol) : "ERR"); }
    else if (cmd == "R") { in >> a; B m = hex(a); uint8_t o[512]; size_t ol; say(hs.read(m.data(), m.size(), o, sizeof(o), ol) ? hx(o, ol) : "ERR"); }
    else if (cmd == "split") { uint8_t k1[32], k2[32]; hs.split(k1, k2); say(hx(k1, 32) + " " + hx(k2, 32) + " " + hx(hs.hash(), 32) + " " + hx(hs.remoteStatic(), 32)); }
    else if (cmd == "session") { SessionKeys k; if (!sessionKeys(hs, k)) { say("ERR"); continue; }
      say(hx(k.sk, 32) + " " + hx(k.hka, 32) + " " + hx(k.nhkb, 32) + " " + hx(k.mbI2R, 32) + " " + hx(k.mbR2I, 32) + " " + hx(k.sas, 5)); }
    // ---- Double Ratchet
    else if (cmd == "alice") { in >> a >> b >> c >> d >> e; B sk = hex(a), bp = hex(b), hka = hex(c), nhkb = hex(d), ad = hex(e);
      say(rt->initAlice(sk.data(), bp.data(), hka.data(), nhkb.data(), ad.data()) ? "OK" : "ERR"); }
    else if (cmd == "bob") { in >> a >> b >> c >> d >> e; B sk = hex(a), bk = hex(b), hka = hex(c), nhkb = hex(d), ad = hex(e); uint8_t bp[32]; x25519Pub(bk.data(), bp);
      rt->initBob(sk.data(), bk.data(), bp, hka.data(), nhkb.data(), ad.data()); say("OK"); }
    else if (cmd == "E") { in >> a; B p = hex(a); p.resize(RB_PT, 0); uint8_t o[RB_BODY]; say(rt->encrypt(p.data(), o) ? hx(o, RB_BODY) : "ERR"); }
    else if (cmd == "D") { in >> a; B m = hex(a); if (m.size() != RB_BODY) { say("ERR"); continue; } uint8_t o[RB_PT]; say(rt->decrypt(m.data(), o) ? hx(o, RB_PT) : "ERR"); }
    // ---- invite + tokens
    else if (cmd == "invite") { uint8_t raw[8]; char t[15]; inviteNew(raw, t); say(std::string(t) + " " + hx(raw, 8)); }
    else if (cmd == "parse") { std::getline(in, a); uint8_t raw[8]; say(inviteParse(a.c_str(), raw) ? hx(raw, 8) : "ERR"); }
    else if (cmd == "ikeys") { in >> a; B r = hex(a); InviteKeys k; inviteKeys(r.data(), k); say(hx(k.rv, 32) + " " + hx(k.psk, 32)); }
    else if (cmd == "token") { in >> a >> b >> c; B k = hex(a); uint8_t o[16]; token(k.data(), b.c_str(), (uint32_t)strtoul(c.c_str(), nullptr, 10), o); say(hx(o, 16)); }
    else say("?");
  }
  delete rt;
}
