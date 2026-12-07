// ============================================================
//  sim.cpp  -  the device side of the firmware update through the phone, on the PC
//
//  The real code: src/fwupd.cpp (signature, variant, chip, image hash, slots), the phone transfer
//  out of src/web_api.inc (extract.py: phonefw, phoneFw, phoneApi) and the link's chunks
//  (src/phonelink_core.h, the same answer rules as phonelink.cpp answerApi). What is not real:
//  the flash (two OTA slots in RAM, with the bootloader's image check done here: header, segments,
//  checksum, appended SHA-256), the clock and the radio.
//
//  stdin, one command per line; every answer ends with a line ".":
//    C <hex>          a chunk from the phone (type|id|idx|data); a whole API call is answered with chunks "C <hex>"
//    MTU <n>          the link's ATT MTU (default 256)
//    WEB <op> <hex>   the same API call from the web panel (not the phone): "A <code> <json>"
//    ADV <ms>         the clock jumps forward
//    TICK             one loop pass (phonefw::tick and the restart)
//    SOS <0|1> / HEARD <n> / NET <0|1> / UP <0|1>   an SOS on / heard, the online update busy, a browser upload busy
//    PROB             the running firmware is new and on probation (fwupd::boot)
//    ELF <hex64>      the running firmware's ELF hash (default: none of the test files)
//    STATE            "S <json>": the slots and the transfer
//    DUMP <path>      writes the other slot (what was written) to a file
// ============================================================
#include "Arduino.h"
#include "esp_ota_ops.h"
#include "sdkconfig.h"
#include "mbedtls/base64.h"
#include "mbedtls/sha256.h"
#include <ArduinoJson.h>
#include <chrono>
#include <vector>
#include <iostream>
#include "fwupd.h"
#include "phonelink_core.h"
#include "config.h"

// ---------------------------------------------------------------- the clock, Serial, ESP
static int64_t g_adv = 0;
static auto g_t0 = std::chrono::steady_clock::now();
uint32_t millis() { return (uint32_t)(std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - g_t0).count() + g_adv); }
SerialT Serial;
EspT ESP;
uint16_t EspT::getChipRevision() { return 2; }   // ESP32-S3 v0.2 (SICH-S3 N16R8 and Heltec V4 alike)
uint32_t esp_random() { static uint32_t x = 0x9e3779b9; x ^= x << 13; x ^= x >> 17; x ^= x << 5; return x; }
void* heap_caps_malloc(size_t n, int) { return malloc(n); }
extern "C" void esp_fill_random(void* b, size_t n) { FILE* f = fopen("/dev/urandom", "rb"); size_t r = fread(b, 1, n, f); (void)r; fclose(f); }

// ---------------------------------------------------------------- what phoneFw asks of the rest of the firmware
static bool g_sos = false, g_net = false, g_up = false; static int g_heard = 0;
namespace sos { bool active() { return g_sos; } int inActive() { return g_heard; } }
namespace fwnet { bool busy() { return g_net; } }
namespace websrv { bool transferring() { return g_up; } }

// ---------------------------------------------------------------- two OTA slots in RAM
static esp_partition_t g_part[2] = {{"app0", 0x10000, 0x400000}, {"app1", 0x410000, 0x400000}};
static std::vector<uint8_t> g_slot[2];
static int g_run = 0, g_boot = 0, g_writing = -1;
static esp_ota_img_states_t g_state[2] = {ESP_OTA_IMG_VALID, ESP_OTA_IMG_UNDEFINED};
static esp_app_desc_t g_me = {};
static std::string g_verifyWhy;

const esp_app_desc_t* esp_app_get_description() { return &g_me; }
static int idx(const esp_partition_t* p) { return p == &g_part[0] ? 0 : p == &g_part[1] ? 1 : -1; }
const esp_partition_t* esp_ota_get_next_update_partition(const esp_partition_t*) { return &g_part[1 - g_run]; }
const esp_partition_t* esp_ota_get_running_partition() { return &g_part[g_run]; }
const esp_partition_t* esp_ota_get_last_invalid_partition() { return nullptr; }
esp_err_t esp_ota_begin(const esp_partition_t* p, size_t, esp_ota_handle_t* h) {
  int i = idx(p); if (i < 0 || i == g_run || g_writing >= 0) return ESP_FAIL;
  g_slot[i].clear(); g_writing = i; g_state[i] = ESP_OTA_IMG_UNDEFINED; *h = 1; return ESP_OK;
}
esp_err_t esp_ota_write(esp_ota_handle_t, const void* p, size_t n) {
  if (g_writing < 0) return ESP_FAIL;
  if (g_slot[g_writing].size() + n > g_part[g_writing].size) return ESP_FAIL;
  g_slot[g_writing].insert(g_slot[g_writing].end(), (const uint8_t*)p, (const uint8_t*)p + n); return ESP_OK;
}
// the bootloader's check of an app image (ESP-IDF esp_image_format.h): header, segments, checksum, SHA-256
static bool imageOk(const std::vector<uint8_t>& b) {
  auto why = [](const char* w) { g_verifyWhy = w; return false; };
  if (b.size() < 24 + 16 || b[0] != 0xE9) return why("magic");
  int segs = b[1];
  uint16_t chip = b[12] | (b[13] << 8);
  if (chip != CONFIG_IDF_FIRMWARE_CHIP_ID) return why("chip id");
  bool hashAppended = b[23] == 1;
  size_t off = 24; uint8_t ck = 0xEF;
  if (segs < 1 || segs > 16) return why("segment count");
  for (int s = 0; s < segs; s++) {
    if (off + 8 > b.size()) return why("segment header past the end");
    uint32_t len = b[off + 4] | (b[off + 5] << 8) | (b[off + 6] << 16) | ((uint32_t)b[off + 7] << 24);
    off += 8;
    if (len % 4 || off + len > b.size()) return why("segment length");
    for (uint32_t i = 0; i < len; i++) ck ^= b[off + i];
    off += len;
  }
  off = (off + 16) & ~(size_t)15;                    // the checksum is the last byte of the 16-byte block
  if (off > b.size() || b[off - 1] != ck) return why("checksum");
  if (hashAppended) {
    if (off + 32 > b.size()) return why("no appended hash");
    uint8_t h[32]; mbedtls_sha256(b.data(), off, h, 0);
    if (memcmp(h, b.data() + off, 32)) return why("appended SHA-256");
    off += 32;
  }
  if (off != b.size()) return why("bytes after the image");
  g_verifyWhy = "ok"; return true;
}
esp_err_t esp_ota_end(esp_ota_handle_t) {
  if (g_writing < 0) return ESP_FAIL;
  int i = g_writing; g_writing = -1;
  if (!imageOk(g_slot[i])) { g_state[i] = ESP_OTA_IMG_INVALID; return ESP_ERR_OTA_VALIDATE_FAILED; }
  g_state[i] = ESP_OTA_IMG_NEW; return ESP_OK;
}
esp_err_t esp_ota_abort(esp_ota_handle_t) { if (g_writing >= 0) { g_state[g_writing] = ESP_OTA_IMG_ABORTED; g_writing = -1; } return ESP_OK; }
esp_err_t esp_ota_set_boot_partition(const esp_partition_t* p) {
  int i = idx(p); if (i < 0 || (i != g_run && g_state[i] != ESP_OTA_IMG_NEW)) return ESP_FAIL;
  g_boot = i; return ESP_OK;
}
esp_err_t esp_ota_get_state_partition(const esp_partition_t* p, esp_ota_img_states_t* s) { int i = idx(p); if (i < 0) return ESP_FAIL; *s = g_state[i]; return ESP_OK; }
esp_err_t esp_ota_get_partition_description(const esp_partition_t*, esp_app_desc_t*) { return ESP_FAIL; }
esp_err_t esp_ota_mark_app_valid_cancel_rollback() { g_state[g_run] = ESP_OTA_IMG_VALID; return ESP_OK; }
const char* esp_err_to_name(esp_err_t e) { return e == ESP_ERR_OTA_VALIDATE_FAILED ? "ESP_ERR_OTA_VALIDATE_FAILED" : e ? "ESP_FAIL" : "ESP_OK"; }

// ---------------------------------------------------------------- the phone transfer itself (src/web_api.inc)
#include "gen_phonefw.inc"

// ---------------------------------------------------------------- the link (phonelink.cpp answerApi, the same rules)
static uint16_t g_mtu = 256;
static plink::Assembler g_in;
static std::string hexOf(const uint8_t* p, size_t n) { static const char* H = "0123456789abcdef"; std::string s; for (size_t i = 0; i < n; i++) { s += H[p[i] >> 4]; s += H[p[i] & 15]; } return s; }
static std::vector<uint8_t> unhex(const std::string& s) { std::vector<uint8_t> v; for (size_t i = 0; i + 1 < s.size(); i += 2) v.push_back((uint8_t)strtol(s.substr(i, 2).c_str(), nullptr, 16)); return v; }

static void answerApi(uint8_t id, char* req) {
  char* nl = strchr(req, '\n');
  const char* body = "";
  if (nl) { *nl = 0; body = nl + 1; }
  String out; int code;
  if (!plink::opOk(req)) { out = "{\"error\":\"unknown\"}"; code = 404; }
  else code = webapi::phoneApi(req, body, out);
  if (out.length() + 2 > plink::MAX_MSG) {
    out = String("{\"error\":\"the answer is too big for Bluetooth\",\"done\":") + (code < 300 ? "true}" : "false}"); code = 413;
  }
  String a; a.reserve(out.length() + 2);
  a += (char)(code >> 8); a += (char)(code & 0xFF); a += out;
  plink::split(plink::T_API_ANSWER, id, (const uint8_t*)a.data(), a.size(), g_mtu, [](const uint8_t* c, size_t n) {
    printf("C %s\n", hexOf(c, n).c_str()); return true;
  });
}

static void tick() {                                  // the part of webctl::tick() that serves the phone transfer
  phonefw::tick();
}

static void state() {
  JsonDocument d;
  d["running"] = g_part[g_run].label; d["boot"] = g_part[g_boot].label;
  int o = 1 - g_run;
  d["otherLen"] = (unsigned)g_slot[o].size();
  uint8_t h[32]; mbedtls_sha256(g_slot[o].data(), g_slot[o].size(), h, 0);
  d["otherSha"] = hexOf(h, 32);
  d["otherState"] = (int)g_state[o];
  d["verify"] = g_verifyWhy;
  d["fwActive"] = fwupd::active(); d["fwReady"] = fwupd::ready(); d["pct"] = fwupd::percent();
  d["phoneOn"] = phonefw::active(); d["restartDue"] = phonefw::restartDue(); d["restartSet"] = phonefw::s_restartAt != 0;
  d["probation"] = fwupd::probation();
  d["running_fw"] = FW_VERSION; d["variant"] = fwupd::variant();
  std::string s; serializeJson(d, s); printf("S %s\n", s.c_str());
}

int main() {
  setvbuf(stdout, nullptr, _IOLBF, 0);
  memset(g_me.app_elf_sha256, 0x11, 32);
  std::string line;
  while (std::getline(std::cin, line)) {
    if (!line.compare(0, 2, "C ")) {
      std::vector<uint8_t> c = unhex(line.substr(2));
      plink::Assembler::Msg m;
      if (g_in.feed(c.data(), c.size(), m) && m.type == plink::T_API) {
        std::string req((const char*)m.data, m.len);   // phonelink.cpp: the whole message, NUL-terminated
        std::vector<char> buf(req.begin(), req.end()); buf.push_back(0);
        answerApi(m.id, buf.data());
      }
    } else if (!line.compare(0, 4, "MTU ")) g_mtu = (uint16_t)atoi(line.c_str() + 4);
    else if (!line.compare(0, 4, "WEB ")) {
      size_t sp = line.find(' ', 4);
      std::string op = line.substr(4, sp - 4); std::vector<uint8_t> b = sp == std::string::npos ? std::vector<uint8_t>() : unhex(line.substr(sp + 1));
      std::string body(b.begin(), b.end()); String out;
      int code = webapi::api(op.c_str(), body.c_str(), out);
      printf("A %d %s\n", code, out.c_str());
    } else if (!line.compare(0, 4, "ADV ")) g_adv += atoll(line.c_str() + 4);
    else if (line == "TICK") tick();
    else if (!line.compare(0, 4, "SOS ")) g_sos = atoi(line.c_str() + 4);
    else if (!line.compare(0, 6, "HEARD ")) g_heard = atoi(line.c_str() + 6);
    else if (!line.compare(0, 4, "NET ")) g_net = atoi(line.c_str() + 4);
    else if (!line.compare(0, 3, "UP ")) g_up = atoi(line.c_str() + 3);
    else if (line == "PROB") { g_state[g_run] = ESP_OTA_IMG_PENDING_VERIFY; fwupd::boot(); }
    else if (!line.compare(0, 4, "ELF ")) { std::vector<uint8_t> e = unhex(line.substr(4)); if (e.size() == 32) memcpy(g_me.app_elf_sha256, e.data(), 32); }
    else if (line == "STATE") state();
    else if (!line.compare(0, 5, "DUMP ")) { FILE* f = fopen(line.c_str() + 5, "wb"); if (f) { fwrite(g_slot[1 - g_run].data(), 1, g_slot[1 - g_run].size(), f); fclose(f); } }
    else if (line == "QUIT") break;
    printf(".\n");
  }
  return 0;
}
