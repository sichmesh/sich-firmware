#pragma once
#include "Arduino.h"
#include <map>
#include <vector>
// NVS on the PC: one map for the whole run (namespace + key)
class Preferences {
 public:
  bool begin(const char* ns, bool ro = false) { m_ns = ns; (void)ro; return true; }
  void end() {}
  size_t getBytesLength(const char* k) { auto it = db().find(key(k)); return it == db().end() ? 0 : it->second.size(); }
  size_t getBytes(const char* k, void* p, size_t n) { auto it = db().find(key(k)); if (it == db().end() || it->second.size() > n) return 0; memcpy(p, it->second.data(), it->second.size()); return it->second.size(); }
  size_t putBytes(const char* k, const void* p, size_t n) { db()[key(k)].assign((const uint8_t*)p, (const uint8_t*)p + n); return n; }
  String getString(const char* k, const char* def) { auto it = db().find(key(k)); return it == db().end() ? String(def) : String(it->second.begin(), it->second.end()); }
  size_t putString(const char* k, const char* v) { db()[key(k)].assign(v, v + strlen(v)); return strlen(v); }
  bool remove(const char* k) { return db().erase(key(k)) > 0; }
  static std::map<std::string, std::vector<uint8_t>>& db() { static std::map<std::string, std::vector<uint8_t>> d; return d; }
 private:
  std::string m_ns;
  std::string key(const char* k) { return m_ns + "/" + k; }
};
