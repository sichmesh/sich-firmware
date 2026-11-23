// Host shim of the Arduino-ESP32 API used by the SICH-S3 UI (simulator only)
#pragma once
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <ctype.h>
#include <time.h>
#include <stdarg.h>
#include <string>
#include <algorithm>
#include <functional>

extern uint32_t g_simMs;
inline uint32_t millis() { return g_simMs; }
inline uint32_t micros() { return g_simMs * 1000u; }
void simDelay(uint32_t ms);
inline void delay(uint32_t ms) { simDelay(ms); }
inline void delayMicroseconds(uint32_t) {}
inline void yield() {}

#define HIGH 1
#define LOW 0
#define INPUT 0x01
#define OUTPUT 0x03
#define INPUT_PULLUP 0x05
#define INPUT_PULLDOWN 0x09
#define OUTPUT_OPEN_DRAIN 0x13
#define ANALOG 0xC0
#define F(s) (s)
#define PROGMEM
#define PSTR(s) (s)
#define FPSTR(s) (s)
typedef const char __FlashStringHelper;
typedef uint8_t byte;
typedef bool boolean;
inline void pinMode(int, int) {}
inline void digitalWrite(int, int) {}
inline int digitalRead(int) { return 1; }
inline int analogRead(int) { return 2000; }
inline uint32_t analogReadMilliVolts(int) { return 1950; }
enum { ADC_0db, ADC_2_5db, ADC_6db, ADC_11db };
inline void analogSetPinAttenuation(int, int) {}
inline void analogReadResolution(int) {}
inline bool ledcAttach(int, int, int) { return true; }
inline bool ledcAttachChannel(int, int, int, int) { return true; }
inline bool ledcWrite(int, uint32_t) { return true; }
inline uint32_t ledcWriteTone(int, uint32_t) { return 0; }
inline bool ledcDetach(int) { return true; }
inline void analogWrite(int, int) {}
inline uint32_t esp_random() { static uint32_t s = 0x1234567; s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; }
inline void esp_fill_random(void* b, size_t n) { uint8_t* p = (uint8_t*)b; for (size_t i = 0; i < n; i++) p[i] = (uint8_t)esp_random(); }
inline long random(long a, long b) { return a + (long)(esp_random() % (uint32_t)(b - a)); }
inline long random(long b) { return (long)(esp_random() % (uint32_t)b); }
template <class T, class L, class H> inline T constrain(T x, L l, H h) { return x < l ? l : (x > h ? h : x); }
inline long map(long x, long a, long b, long c, long d) { return (x - a) * (d - c) / (b - a) + c; }
using std::min; using std::max;
#ifndef PI
#define PI 3.14159265358979f
#endif
#define DEG_TO_RAD 0.017453292519943295
#define RAD_TO_DEG 57.29577951308232
#define radians(d) ((d) * DEG_TO_RAD)
#define degrees(r) ((r) * RAD_TO_DEG)
#define IRAM_ATTR
#define DRAM_ATTR
#define EXT_RAM_BSS_ATTR

// ---------------------------------------------------------------- String
class String {
 public:
  std::string s;
  String() {}
  String(const char* c) : s(c ? c : "") {}
  String(const std::string& x) : s(x) {}
  String(char c) : s(1, c) {}
  String(int v) : s(std::to_string(v)) {}
  String(unsigned v) : s(std::to_string(v)) {}
  String(long v) : s(std::to_string(v)) {}
  String(unsigned long v) : s(std::to_string(v)) {}
  String(long long v) : s(std::to_string(v)) {}
  String(unsigned long long v) : s(std::to_string(v)) {}
  String(int v, int base) { char b[40]; if (base == 16) snprintf(b, sizeof(b), "%x", v); else snprintf(b, sizeof(b), "%d", v); s = b; }
  String(unsigned v, int base) { char b[40]; if (base == 16) snprintf(b, sizeof(b), "%x", v); else snprintf(b, sizeof(b), "%u", v); s = b; }
  String(double v, int dec = 2) { char b[64]; snprintf(b, sizeof(b), "%.*f", dec, v); s = b; }
  String(float v, int dec = 2) { char b[64]; snprintf(b, sizeof(b), "%.*f", dec, (double)v); s = b; }
  const char* c_str() const { return s.c_str(); }
  unsigned length() const { return (unsigned)s.size(); }
  bool isEmpty() const { return s.empty(); }
  void reserve(size_t n) { s.reserve(n); }
  String& operator+=(const String& o) { s += o.s; return *this; }
  String& operator+=(const char* o) { if (o) s += o; return *this; }
  String& operator+=(char c) { s += c; return *this; }
  String& operator+=(int v) { s += std::to_string(v); return *this; }
  String& operator+=(unsigned v) { s += std::to_string(v); return *this; }
  String& operator+=(long v) { s += std::to_string(v); return *this; }
  String& operator+=(unsigned long v) { s += std::to_string(v); return *this; }
  String& operator+=(long long v) { s += std::to_string(v); return *this; }
  String& operator+=(unsigned long long v) { s += std::to_string(v); return *this; }
  String& operator+=(double v) { char b[64]; snprintf(b, sizeof(b), "%.2f", v); s += b; return *this; }
  bool concat(const char* c) { if (c) s += c; return true; }
  bool concat(const char* c, size_t n) { if (c) s.append(c, n); return true; }
  bool concat(const String& c) { s += c.s; return true; }
  bool concat(char c) { s += c; return true; }
  bool operator==(const String& o) const { return s == o.s; }
  bool operator==(const char* o) const { return s == (o ? o : ""); }
  bool operator!=(const String& o) const { return s != o.s; }
  bool operator!=(const char* o) const { return s != (o ? o : ""); }
  bool operator<(const String& o) const { return s < o.s; }
  bool equals(const String& o) const { return s == o.s; }
  bool equalsIgnoreCase(const String& o) const { if (s.size() != o.s.size()) return false; for (size_t i = 0; i < s.size(); i++) if (tolower(s[i]) != tolower(o.s[i])) return false; return true; }
  char operator[](unsigned i) const { return i < s.size() ? s[i] : 0; }
  char& operator[](unsigned i) { return s[i]; }
  char charAt(unsigned i) const { return i < s.size() ? s[i] : 0; }
  void setCharAt(unsigned i, char c) { if (i < s.size()) s[i] = c; }
  int indexOf(char c, unsigned from = 0) const { size_t p = s.find(c, from); return p == std::string::npos ? -1 : (int)p; }
  int indexOf(const String& c, unsigned from = 0) const { size_t p = s.find(c.s, from); return p == std::string::npos ? -1 : (int)p; }
  int indexOf(const char* c, unsigned from = 0) const { size_t p = s.find(c, from); return p == std::string::npos ? -1 : (int)p; }
  int lastIndexOf(char c) const { size_t p = s.rfind(c); return p == std::string::npos ? -1 : (int)p; }
  int lastIndexOf(const char* c) const { size_t p = s.rfind(c); return p == std::string::npos ? -1 : (int)p; }
  String substring(unsigned a) const { return a >= s.size() ? String() : String(s.substr(a)); }
  String substring(unsigned a, unsigned b) const { if (a > b) std::swap(a, b); if (a >= s.size()) return String(); return String(s.substr(a, b - a)); }
  void remove(unsigned i) { if (i < s.size()) s.erase(i); }
  void remove(unsigned i, unsigned n) { if (i < s.size()) s.erase(i, n); }
  void trim() { size_t a = s.find_first_not_of(" \t\r\n"); size_t b = s.find_last_not_of(" \t\r\n"); s = a == std::string::npos ? "" : s.substr(a, b - a + 1); }
  void toLowerCase() { for (auto& c : s) c = tolower(c); }
  void toUpperCase() { for (auto& c : s) c = toupper(c); }
  void replace(const String& a, const String& b) { if (a.s.empty()) return; size_t p = 0; while ((p = s.find(a.s, p)) != std::string::npos) { s.replace(p, a.s.size(), b.s); p += b.s.size(); } }
  void replace(char a, char b) { for (auto& c : s) if (c == a) c = b; }
  bool startsWith(const String& p) const { return s.compare(0, p.s.size(), p.s) == 0; }
  bool endsWith(const String& p) const { return s.size() >= p.s.size() && s.compare(s.size() - p.s.size(), p.s.size(), p.s) == 0; }
  long toInt() const { return atol(s.c_str()); }
  float toFloat() const { return (float)atof(s.c_str()); }
  double toDouble() const { return atof(s.c_str()); }
  void getBytes(uint8_t* b, unsigned n) const { if (!n) return; size_t k = std::min((size_t)n - 1, s.size()); memcpy(b, s.data(), k); b[k] = 0; }
  void toCharArray(char* b, unsigned n) const { getBytes((uint8_t*)b, n); }
  operator const char*() const { return s.c_str(); }   // (LovyanGFX drawString(String) on the host)
  // ArduinoJson writer
  size_t write(uint8_t c) { s += (char)c; return 1; }
  size_t write(const uint8_t* p, size_t n) { s.append((const char*)p, n); return n; }
};
inline String operator+(const String& a, const String& b) { String r(a); r += b; return r; }
inline String operator+(const String& a, const char* b) { String r(a); r += b; return r; }
inline String operator+(const char* a, const String& b) { String r(a); r += b; return r; }
inline String operator+(const String& a, char b) { String r(a); r += b; return r; }
inline String operator+(const String& a, int b) { String r(a); r += b; return r; }
inline String operator+(const String& a, unsigned b) { String r(a); r += b; return r; }
inline String operator+(const String& a, long b) { String r(a); r += b; return r; }
inline String operator+(const String& a, unsigned long b) { String r(a); r += b; return r; }

// ---------------------------------------------------------------- Print / Stream / Serial
class Print {
 public:
  virtual ~Print() {}
  virtual size_t write(uint8_t c) { return 1; }
  virtual size_t write(const uint8_t* b, size_t n) { for (size_t i = 0; i < n; i++) write(b[i]); return n; }
  size_t print(const char* s) { return write((const uint8_t*)s, strlen(s)); }
  size_t print(const String& s) { return print(s.c_str()); }
  size_t print(char c) { return write((uint8_t)c); }
  size_t print(int v) { char b[16]; snprintf(b, sizeof(b), "%d", v); return print(b); }
  size_t print(unsigned v) { char b[16]; snprintf(b, sizeof(b), "%u", v); return print(b); }
  size_t print(long v) { char b[24]; snprintf(b, sizeof(b), "%ld", v); return print(b); }
  size_t print(unsigned long v) { char b[24]; snprintf(b, sizeof(b), "%lu", v); return print(b); }
  size_t print(double v, int d = 2) { char b[40]; snprintf(b, sizeof(b), "%.*f", d, v); return print(b); }
  size_t println() { return print("\n"); }
  template <class T> size_t println(T v) { size_t n = print(v); return n + print("\n"); }
  size_t println(double v, int d) { size_t n = print(v, d); return n + print("\n"); }
  size_t printf(const char* f, ...) __attribute__((format(printf, 2, 3))) {
    char b[1024]; va_list a; va_start(a, f); int n = vsnprintf(b, sizeof(b), f, a); va_end(a); print(b); return n;
  }
};
class Stream : public Print {
 public:
  virtual int available() { return 0; }
  virtual int read() { return -1; }
  virtual int peek() { return -1; }
  virtual void flush() {}
  void setTimeout(unsigned long) {}
  size_t readBytes(uint8_t* b, size_t n) { return 0; }
  size_t readBytes(char* b, size_t n) { return 0; }
  String readStringUntil(char) { return String(); }
};
class HWSerial : public Stream {
 public:
  bool quiet = false;
  void begin(unsigned long, int = 0, int = -1, int = -1) {}
  void end() {}
  size_t write(uint8_t c) override { if (!quiet) fputc(c, stderr); return 1; }
  operator bool() const { return true; }
};
extern HWSerial Serial;
extern HWSerial Serial1;
#define SERIAL_8N1 0

// ---------------------------------------------------------------- ESP
class EspClass {
 public:
  uint32_t getFreeHeap() { return 182000; }
  uint32_t getFreePsram() { return 7400000; }
  uint32_t getPsramSize() { return 8388608; }
  uint32_t getHeapSize() { return 327680; }
  uint32_t getMinFreeHeap() { return 150000; }
  uint16_t getChipRevision() { return 2; }
  uint32_t getCpuFreqMHz() { return 240; }
  uint32_t getFlashChipSize() { return 16 << 20; }
  uint64_t getEfuseMac() { return 0x1122334455AAULL; }
  const char* getChipModel() { return "ESP32-S3"; }
  uint32_t getSketchSize() { return 2951559; }
  uint32_t getFreeSketchSpace() { return 4194304 - 2951559; }
  void restart();
};
extern EspClass ESP;

// ---------------------------------------------------------------- FreeRTOS shims
typedef void* TaskHandle_t;
typedef void* SemaphoreHandle_t;
typedef void* QueueHandle_t;
typedef uint32_t TickType_t;
typedef int BaseType_t;
typedef unsigned UBaseType_t;
typedef int portMUX_TYPE;
#define portMUX_INITIALIZER_UNLOCKED 0
#define portENTER_CRITICAL(x) ((void)0)
#define portEXIT_CRITICAL(x) ((void)0)
#define portENTER_CRITICAL_ISR(x) ((void)0)
#define portEXIT_CRITICAL_ISR(x) ((void)0)
#define portMAX_DELAY 0xffffffffu
#define portTICK_PERIOD_MS 1
#define pdMS_TO_TICKS(x) (x)
#define pdPASS 1
#define pdFAIL 0
#define pdTRUE 1
#define pdFALSE 0
// tasks are NOT started in the simulator (they would run forever); creating one "succeeds"
// the web panel tasks (webup / webdown) finish by themselves: run them at once
inline BaseType_t xTaskCreatePinnedToCore(void (*f)(void*), const char*, uint32_t, void* a, UBaseType_t, TaskHandle_t* h, int) { (void)f; (void)a; if (h) *h = (void*)1; return pdPASS; }   // mesh_test: tasks are driven by the test
inline BaseType_t xTaskCreate(void (*)(void*), const char*, uint32_t, void*, UBaseType_t, TaskHandle_t* h) { if (h) *h = (void*)1; return pdPASS; }
inline void vTaskDelete(TaskHandle_t) {}
inline void vTaskDelay(TickType_t t) { simDelay(t); }
inline TickType_t xTaskGetTickCount() { return g_simMs; }
inline SemaphoreHandle_t xSemaphoreCreateMutex() { return (void*)1; }
inline SemaphoreHandle_t xSemaphoreCreateRecursiveMutex() { return (void*)1; }
inline SemaphoreHandle_t xSemaphoreCreateBinary() { return (void*)1; }
inline QueueHandle_t xQueueCreate(UBaseType_t, UBaseType_t) { return nullptr; }   // (the host runs everything in one thread)
inline BaseType_t xQueueReceive(QueueHandle_t, void*, TickType_t) { return 0; }
inline BaseType_t xQueueSend(QueueHandle_t, const void*, TickType_t) { return 0; }
inline BaseType_t xSemaphoreTake(SemaphoreHandle_t, TickType_t) { return pdTRUE; }
inline BaseType_t xSemaphoreGive(SemaphoreHandle_t) { return pdTRUE; }
inline BaseType_t xSemaphoreTakeRecursive(SemaphoreHandle_t, TickType_t) { return pdTRUE; }
inline BaseType_t xSemaphoreGiveRecursive(SemaphoreHandle_t) { return pdTRUE; }

// ---------------------------------------------------------------- heap
#define MALLOC_CAP_SPIRAM 1
#define MALLOC_CAP_8BIT 2
#define MALLOC_CAP_INTERNAL 4
#define MALLOC_CAP_DMA 8
inline void* heap_caps_malloc(size_t n, int) { return malloc(n); }
inline void* heap_caps_calloc(size_t n, size_t s, int) { return calloc(n, s); }
inline void* heap_caps_realloc(void* p, size_t n, int) { return realloc(p, n); }
inline void heap_caps_free(void* p) { free(p); }
inline size_t heap_caps_get_free_size(int) { return 4000000; }
inline size_t heap_caps_get_largest_free_block(int) { return 2000000; }
inline void heap_caps_malloc_extmem_enable(size_t) {}
inline void* ps_malloc(size_t n) { return malloc(n); }
inline void* ps_calloc(size_t n, size_t s) { return calloc(n, s); }

// misc ESP-IDF bits used here and there
typedef int esp_err_t;
#define ESP_OK 0
#define ESP_FAIL -1
inline const char* esp_err_to_name(esp_err_t) { return "ERR"; }
struct SPISettings { SPISettings(uint32_t = 0, int = 0, int = 0) {} };
#define MSBFIRST 1
#define SPI_MODE0 0
#define HSPI 2
class SPIClass { public: SPIClass(int = 0) {} void begin(int = -1, int = -1, int = -1, int = -1) {} void end() {}
  void beginTransaction(SPISettings) {} void endTransaction() {} uint8_t transfer(uint8_t) { return 0; } };
