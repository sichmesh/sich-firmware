// the device's chunk code (src/phonelink_core.h) for the PC tests: reads commands on stdin
//   split <type> <id> <mtu> <hex|->        -> chunks, one hex per line, then "END" (or "ERR")
//   feed <hex>                             -> "MSG <type> <id> <hex|->" when a message is complete, else "-"
//   reset                                  -> "OK"
#include "phonelink_core.h"
#include <cstdio>
#include <string>
#include <vector>
#include <iostream>
static std::vector<uint8_t> unhex(const std::string& h) { std::vector<uint8_t> v; if (h == "-") return v; for (size_t i = 0; i + 1 < h.size(); i += 2) v.push_back((uint8_t)std::stoi(h.substr(i, 2), nullptr, 16)); return v; }
static std::string hex(const uint8_t* p, size_t n) { if (!n) return "-"; static const char* d = "0123456789abcdef"; std::string s; for (size_t i = 0; i < n; i++) { s += d[p[i] >> 4]; s += d[p[i] & 15]; } return s; }
int main() {
  plink::Assembler as;
  std::string cmd;
  while (std::cin >> cmd) {
    if (cmd == "split") {
      int type, id, mtu; std::string h; std::cin >> type >> id >> mtu >> h;
      auto v = unhex(h);
      std::vector<std::string> out;
      bool ok = plink::split((uint8_t)type, (uint8_t)id, v.data(), v.size(), (uint16_t)mtu, [&](const uint8_t* c, size_t n) { out.push_back(hex(c, n)); return true; });
      if (!ok) { std::cout << "ERR" << std::endl; continue; }
      for (auto& s : out) std::cout << s << "\n";
      std::cout << "END" << std::endl;
    } else if (cmd == "feed") {
      std::string h; std::cin >> h; auto v = unhex(h);
      plink::Assembler::Msg m;
      if (as.feed(v.data(), v.size(), m)) std::cout << "MSG " << (int)m.type << " " << (int)m.id << " " << hex(m.data, m.len) << std::endl;
      else std::cout << "-" << std::endl;
    } else if (cmd == "reset") { as.reset(); std::cout << "OK" << std::endl; }
  }
}
