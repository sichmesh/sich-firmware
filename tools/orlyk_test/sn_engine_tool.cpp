// sn_engine_tool - several ORLYK engines (src/orlyk/sn_engine) in one process, driven by engine_test.py,
// which carries their requests to a real sich-relay and their answers back.
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <string>
#include <vector>
#include <iostream>
#include <sstream>
#include "sn_engine.h"
#include "sn_crypto.h"
using namespace sn;
using B = std::vector<uint8_t>;
static B hex(const std::string& s) { B b; if (s == "-") return b; for (size_t i = 0; i + 1 < s.size(); i += 2) b.push_back((uint8_t)strtol(s.substr(i, 2).c_str(), nullptr, 16)); return b; }
static std::string hx(const uint8_t* p, size_t n) { static const char* H = "0123456789abcdef"; std::string s; for (size_t i = 0; i < n; i++) { s += H[p[i] >> 4]; s += H[p[i] & 15]; } return n ? s : "-"; }
static void say(const std::string& s) { std::cout << s << std::endl; }

int main() {
  std::vector<Engine*> E(8, nullptr); std::vector<B> saved(8);
  std::string line;
  while (std::getline(std::cin, line)) {
    std::istringstream in(line); std::string cmd; int i = 0; in >> cmd >> i;
    if (i < 0 || i >= 8) { say("ERR"); continue; }
    if (cmd == "new") { if (!E[i]) E[i] = new Engine(); say(E[i]->fresh() ? "OK" : "ERR"); continue; }
    Engine* e = E[i]; if (!e) { say("ERR"); continue; }
    std::string a, b;
    if (cmd == "time") { unsigned long ms, ux; in >> ms >> ux; e->nowMs = ms; e->unixNow = ux; say("OK"); }
    else if (cmd == "req") { uint8_t r[REQ_SIZE]; e->buildRequest(r); say(std::string(e->dirty() ? "D " : "C ") + hx(r, REQ_SIZE)); }
    else if (cmd == "resp") { in >> a; B r = hex(a); say(e->takeResponse(r.data(), r.size()) ? "OK" : "ERR"); }
    else if (cmd == "invite") { char c[15]; say(e->inviteStart(c) ? c : "ERR"); }
    else if (cmd == "join") { std::getline(in, a); say(e->joinStart(a.c_str()) ? "OK" : "ERR"); }
    else if (cmd == "pair") { say(std::to_string(e->pairState()) + " " + std::to_string(e->pairContact()) + " " + std::to_string(e->contactCount())); }
    else if (cmd == "contacts") { std::string o; ContactView v; for (int k = 0; e->contactView(k, v); k++) { char s[16]; Engine::sasText(v.sas, s);
        o += std::to_string(v.id) + ":" + (v.verified ? "V" : "U") + ":" + std::to_string(v.unread) + ":" + std::string(s) + ";"; } say(o.empty() ? "-" : o); }
    else if (cmd == "verify") { unsigned id; in >> id >> a; say(e->verify(id, a.c_str()) ? "OK" : "ERR"); }
    else if (cmd == "remove") { unsigned id; in >> id; say(e->remove(id) ? "OK" : "ERR"); }
    else if (cmd == "send") { unsigned id; in >> id >> a; B t = hex(a); t.push_back(0); say(e->send(id, (const char*)t.data()) ? "OK" : "ERR"); }
    else if (cmd == "msgs") { unsigned id; in >> id; std::string o; Msg m; for (int k = 0; e->msgGet(id, k, m); k++)
        o += std::string(m.out ? "O" : "I") + std::to_string(m.status) + ":" + hx((const uint8_t*)m.text, strlen(m.text)) + ";"; say(o.empty() ? "-" : o); }
    else if (cmd == "queued") say(std::to_string(e->queued()));
    else if (cmd == "save") { saved[i].assign(e->stateSize(), 0); size_t n = e->save(saved[i].data(), saved[i].size()); say(std::to_string(n)); }
    else if (cmd == "reboot") { Engine* f = new Engine(); bool ok = f->load(saved[i].data(), saved[i].size()); f->nowMs = e->nowMs; f->unixNow = e->unixNow; delete e; E[i] = f; say(ok ? "OK" : "ERR"); }
    else if (cmd == "dbg") { say(e->debug()); }
    else if (cmd == "size") say(std::to_string(sizeof(Engine)) + " " + std::to_string(e->stateSize()));
    else say("?");
  }
}
