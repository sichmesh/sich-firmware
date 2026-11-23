#pragma once
#include "Arduino.h"
#include <map>
#include <vector>
struct NvsStore { std::map<std::string, std::vector<uint8_t>> kv; };
NvsStore& nvsStore();
class Preferences { std::string ns; bool ro = false;
  std::string k(const char* key) const { return ns + "/" + key; }
  template <class T> T get(const char* key, T d) const { auto& m = nvsStore().kv; auto i = m.find(k(key)); if (i == m.end() || i->second.size() != sizeof(T)) return d; T v; memcpy(&v, i->second.data(), sizeof(T)); return v; }
  template <class T> size_t put(const char* key, T v) { auto& m = nvsStore().kv; std::vector<uint8_t> b(sizeof(T)); memcpy(b.data(), &v, sizeof(T)); m[k(key)] = b; return sizeof(T); }
 public:
  bool begin(const char* n, bool readOnly = false) { ns = n; ro = readOnly; return true; } void end() {}
  bool clear() { auto& m = nvsStore().kv; for (auto it = m.begin(); it != m.end();) { if (it->first.rfind(ns + "/", 0) == 0) it = m.erase(it); else ++it; } return true; }
  bool remove(const char* key) { nvsStore().kv.erase(k(key)); return true; }
  bool isKey(const char* key) { return nvsStore().kv.count(k(key)) > 0; }
  bool getBool(const char* key, bool d = false) { return get<bool>(key, d); } size_t putBool(const char* key, bool v) { return put(key, v); }
  uint8_t getUChar(const char* key, uint8_t d = 0) { return get<uint8_t>(key, d); } size_t putUChar(const char* key, uint8_t v) { return put(key, v); }
  int8_t getChar(const char* key, int8_t d = 0) { return get<int8_t>(key, d); } size_t putChar(const char* key, int8_t v) { return put(key, v); }
  int16_t getShort(const char* key, int16_t d = 0) { return get<int16_t>(key, d); } size_t putShort(const char* key, int16_t v) { return put(key, v); }
  uint16_t getUShort(const char* key, uint16_t d = 0) { return get<uint16_t>(key, d); } size_t putUShort(const char* key, uint16_t v) { return put(key, v); }
  int32_t getInt(const char* key, int32_t d = 0) { return get<int32_t>(key, d); } size_t putInt(const char* key, int32_t v) { return put(key, v); }
  uint32_t getUInt(const char* key, uint32_t d = 0) { return get<uint32_t>(key, d); } size_t putUInt(const char* key, uint32_t v) { return put(key, v); }
  int32_t getLong(const char* key, int32_t d = 0) { return get<int32_t>(key, d); } size_t putLong(const char* key, int32_t v) { return put(key, v); }
  uint32_t getULong(const char* key, uint32_t d = 0) { return get<uint32_t>(key, d); } size_t putULong(const char* key, uint32_t v) { return put(key, v); }
  uint64_t getULong64(const char* key, uint64_t d = 0) { return get<uint64_t>(key, d); } size_t putULong64(const char* key, uint64_t v) { return put(key, v); }
  float getFloat(const char* key, float d = 0) { return get<float>(key, d); } size_t putFloat(const char* key, float v) { return put(key, v); }
  double getDouble(const char* key, double d = 0) { return get<double>(key, d); } size_t putDouble(const char* key, double v) { return put(key, v); }
  String getString(const char* key, const String& d = String()) { auto& m = nvsStore().kv; auto i = m.find(k(key)); if (i == m.end()) return d; return String(std::string(i->second.begin(), i->second.end())); }
  size_t getString(const char* key, char* out, size_t n) { String s = getString(key); s.toCharArray(out, n); return s.length(); }
  size_t putString(const char* key, const char* v) { std::string s(v ? v : ""); nvsStore().kv[k(key)] = std::vector<uint8_t>(s.begin(), s.end()); return s.size(); }
  size_t putString(const char* key, const String& v) { return putString(key, v.c_str()); }
  size_t getBytesLength(const char* key) { auto& m = nvsStore().kv; auto i = m.find(k(key)); return i == m.end() ? 0 : i->second.size(); }
  size_t getBytes(const char* key, void* out, size_t n) { auto& m = nvsStore().kv; auto i = m.find(k(key)); if (i == m.end()) return 0; size_t c = std::min(n, i->second.size()); memcpy(out, i->second.data(), c); return c; }
  size_t putBytes(const char* key, const void* v, size_t n) { nvsStore().kv[k(key)] = std::vector<uint8_t>((const uint8_t*)v, (const uint8_t*)v + n); return n; }
};
