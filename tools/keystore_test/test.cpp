// host test of src/keystore.cpp: flash, chip key, clock and RTC are simulated here
#include "../../src/keystore.h"
#include "../../src/seccore.h"
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <vector>
#include "mbedtls/md.h"

extern "C" void esp_fill_random(void* buf, size_t len) { FILE* f = fopen("/dev/urandom", "rb"); fread(buf, 1, len, f); fclose(f); }

static uint8_t g_flash[16 * 4096];          // the key area: keystore 0..3, meshid 4..15 (erased by a wipe too)
static int g_chip = 0;                 // 1 ours, 0 free, -1 cannot
static uint8_t g_chipKey[32];
static uint32_t g_ms = 1000;
static bool g_restart = false, g_wiped = false, g_rtc = false;
static uint8_t g_rtcMk[32];
static bool g_failWrite = false, g_failAlloc = false; static int g_hmacFailN = 0;

namespace ks { namespace plat {
bool readAt(uint32_t off, void* b, size_t n) { memcpy(b, g_flash + off, n); return true; }
bool eraseSector(uint32_t off) { memset(g_flash + off, 0xFF, 4096); return true; }
bool writeSector(uint32_t off, const void* b, size_t n) { eraseSector(off); if (g_failWrite) return false; memcpy(g_flash + off, b, n); return true; }
int chipState() { return g_chip; }
bool chipBurn(const uint8_t k[32]) { if (g_chip != 0) return false; memcpy(g_chipKey, k, 32); g_chip = 1; return true; }
bool chipHmac(const void* m, size_t n, uint8_t out[32]) {
  if (g_chip != 1) return false;
  if (g_hmacFailN > 0) { g_hmacFailN--; return false; }
  return mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), g_chipKey, 32, (const uint8_t*)m, n, out) == 0;
}
void trueRandom(void* p, size_t n) { esp_fill_random(p, n); }
uint32_t ms() { static int k = 0; if (++k % 64 == 0) g_ms += 1; return g_ms; }   // calibrate sees ~64 HMAC per ms
void* bigAlloc(size_t n) { return g_failAlloc ? nullptr : malloc(n); }
void bigFree(void* p) { free(p); }
void wipeRest() { g_wiped = true; }
void restart() { g_restart = true; }
bool rtcTake(uint8_t mk[32]) { bool ok = g_rtc; if (ok) memcpy(mk, g_rtcMk, 32); g_rtc = false; memset(g_rtcMk, 0, 32); return ok; }
void rtcPut(const uint8_t mk[32]) { memcpy(g_rtcMk, mk, 32); g_rtc = true; }
}}

static int g_fail = 0, g_n = 0;
#define CHECK(c) do { g_n++; if (!(c)) { g_fail++; printf("FAIL line %d: %s\n", __LINE__, #c); } } while (0)

static uint8_t MK[32];
static void freshDevice(int chip) {
  memset(g_flash, 0xFF, sizeof(g_flash)); g_chip = chip; memset(g_chipKey, 0, 32);
  g_restart = g_wiped = g_rtc = false; ks::testReset();
  for (int i = 0; i < 32; i++) MK[i] = (uint8_t)(i * 7 + 3);
  sec::setKeyForTest(MK);                                        // PLAIN: the old plain device key is loaded
}
static void reboot() { g_restart = false; sec::clearKeys(); ks::testReset(); ks::begin(); }
static bool mkIs(const uint8_t k[32]) { uint8_t m[32]; if (!sec::ready()) return false; sec::masterKey(m); return memcmp(m, k, 32) == 0; }

int main() {
  ks::testArgon(64, 2, 3, 20);                                   // small Argon2 + chain for the test
  char rc[ks::RC_DIGITS + 1];

  // 1. chip + PIN
  freshDevice(0);
  CHECK(ks::protect(true, "12345", rc) == ks::E_SHORT);           // too short
  CHECK(ks::chipKey() == 0);                                      // nothing burned on a refusal
  CHECK(ks::protect(true, "123456", rc) == ks::OK);
  CHECK(strlen(rc) == 24);
  CHECK(ks::chipKey() == 1 && ks::chipBound() && ks::pinSet() && ks::state() == ks::OPEN);
  reboot();
  CHECK(ks::state() == ks::LOCKED && !sec::ready());
  CHECK(ks::unlock("111111") == ks::T_WRONG && ks::fails() == 1);
  CHECK(ks::unlock("123456") == ks::T_OK && g_restart && g_rtc);
  CHECK(ks::fails() == 0);
  reboot();                                                       // the RTC hand-over
  CHECK(ks::state() == ks::OPEN && mkIs(MK));
  reboot();                                                       // a power cut: no RTC
  CHECK(ks::state() == ks::LOCKED);
  // recovery code with spaces
  char spaced[40]; snprintf(spaced, sizeof(spaced), "%.4s %.4s %.4s-%.4s %.4s %.4s", rc, rc + 4, rc + 8, rc + 12, rc + 16, rc + 20);
  CHECK(ks::unlock(spaced) == ks::T_OK);
  reboot(); CHECK(ks::state() == ks::OPEN && mkIs(MK));

  // 2. duress
  CHECK(ks::setDuress("123456") == ks::E_SAME);
  CHECK(ks::setDuress("654321") == ks::OK && ks::duressSet());
  reboot(); CHECK(ks::state() == ks::LOCKED);
  CHECK(ks::unlock("654321") == ks::T_WIPED && g_wiped && g_restart);
  { bool erased = true; for (int i = 0; i < 16 * 4096; i++) if (g_flash[i] != 0xFF) erased = false; CHECK(erased); }

  // 3. ten wrong PINs, the wait between tries
  freshDevice(0);
  CHECK(ks::protect(true, "246810", rc) == ks::OK);
  reboot();
  int r = 0;
  for (int i = 0; i < 9; i++) { g_ms += 400000; r = ks::unlock("000000"); }
  CHECK(r == ks::T_WRONG && ks::fails() == 9);
  CHECK(ks::waitMs() > 0 && ks::unlock("000000") == ks::T_WAIT && ks::fails() == 9);   // a wait does not count
  g_ms += 400000; CHECK(ks::waitMs() == 0);
  CHECK(ks::unlock("000000") == ks::T_WIPED);
  freshDevice(0); CHECK(ks::protect(true, "246810", rc) == ks::OK); reboot();
  for (int i = 0; i < 3; i++) { g_ms += 400000; ks::unlock("000000"); }
  CHECK(ks::waitMs() > 0 && ks::unlock("246810") == ks::T_WAIT);
  g_ms += 400000; CHECK(ks::unlock("246810") == ks::T_OK);

  // 4. a copied flash on another chip
  freshDevice(0); CHECK(ks::protect(true, "135791", rc) == ks::OK);
  for (int i = 0; i < 32; i++) g_chipKey[i] ^= 0x5A;              // another chip, same flash
  reboot(); CHECK(ks::state() == ks::FOREIGN && ks::locked());
  CHECK(ks::unlock("135791") == ks::T_ERROR);
  g_chip = 0; reboot(); CHECK(ks::state() == ks::FOREIGN);        // a chip without the key

  // 5. chip, no PIN: opens by itself; a copy does not
  freshDevice(0); CHECK(ks::protect(true, "", rc) == ks::OK && !ks::pinSet());
  reboot(); CHECK(ks::state() == ks::OPEN && mkIs(MK));
  for (int i = 0; i < 32; i++) g_chipKey[i] ^= 1;
  reboot(); CHECK(ks::state() == ks::FOREIGN && !sec::ready());

  // 6. no chip key available: passphrase only
  freshDevice(-1);
  CHECK(ks::protect(true, "123456789012", rc) == ks::E_CHIP);
  CHECK(ks::protect(false, "", rc) == ks::E_SHORT);
  CHECK(ks::protect(false, "short", rc) == ks::E_SHORT);
  CHECK(ks::protect(false, "correct horse battery", rc) == ks::OK && !ks::chipBound());
  reboot(); CHECK(ks::state() == ks::LOCKED);
  CHECK(ks::unlock("correct horse batterY") == ks::T_WRONG);
  CHECK(ks::unlock("correct horse battery") == ks::T_OK);
  reboot(); CHECK(ks::state() == ks::OPEN && mkIs(MK));

  // 7. change the PIN while open; the old one stops working
  CHECK(ks::protect(false, "another long passphrase", rc) == ks::OK);
  reboot(); CHECK(ks::unlock("correct horse battery") == ks::T_WRONG);
  CHECK(ks::unlock("another long passphrase") == ks::T_OK);

  // 8. a damaged newest record: the older one is used
  freshDevice(0); CHECK(ks::protect(true, "112233", rc) == ks::OK); reboot();
  g_ms += 400000; ks::unlock("999999");                           // gen 2 (fails 1)
  // both slots hold gen 2 now: break one, the other is the same record
  g_flash[3 * 4096 + 40] ^= 0xFF;
  reboot(); CHECK(ks::state() == ks::LOCKED && ks::fails() == 1);
  CHECK(ks::unlock("112233") == ks::T_OK);

  // 9. a failing flash write: nothing changes, the plain key stays
  freshDevice(0); g_failWrite = true;
  CHECK(ks::protect(true, "123456", rc) == ks::E_WRITE && ks::state() == ks::PLAIN && sec::ready());
  g_failWrite = false;

  // 10. review C1: no older record stays behind (erasing one sector must not bring back "no PIN" / an old PIN)
  freshDevice(0); CHECK(ks::protect(true, "", rc) == ks::OK); CHECK(ks::protect(false, "778899", rc) == ks::OK);
  memset(g_flash + 2 * 4096, 0xFF, 4096); reboot(); CHECK(ks::state() == ks::LOCKED);
  freshDevice(0); CHECK(ks::protect(true, "", rc) == ks::OK); CHECK(ks::protect(false, "778899", rc) == ks::OK);
  memset(g_flash + 3 * 4096, 0xFF, 4096); reboot(); CHECK(ks::state() == ks::LOCKED);
  char oldRc[ks::RC_DIGITS + 1]; reboot();
  freshDevice(0); CHECK(ks::protect(true, "111222", oldRc) == ks::OK); CHECK(ks::protect(false, "333444", rc) == ks::OK);
  memset(g_flash + 2 * 4096, 0xFF, 4096); reboot();
  CHECK(ks::unlock("111222") == ks::T_WRONG);                       // the old PIN is gone
  g_ms += 400000; CHECK(ks::unlock(oldRc) == ks::T_WRONG);           // the old code too
  g_ms += 400000; CHECK(ks::unlock("333444") == ks::T_OK);
  // fail count cannot be rolled back by erasing one sector
  freshDevice(0); CHECK(ks::protect(true, "555666", rc) == ks::OK); reboot();
  g_ms += 400000; ks::unlock("000000"); g_ms += 400000; ks::unlock("000000");
  memset(g_flash + 2 * 4096, 0xFF, 4096); reboot(); CHECK(ks::fails() == 2);

  // 11. review H1: a 24-digit PIN is refused (it would always be taken for the recovery code)
  freshDevice(0);
  CHECK(ks::protect(true, "123456789012345678901234", rc) == ks::E_CODE && ks::chipKey() == 0);
  CHECK(ks::protect(true, "123456", rc) == ks::OK);
  CHECK(ks::setDuress("1234 5678 9012 3456 7890 1234") == ks::E_CODE);

  // 12. review M1: no memory / the chip not answering does not cost a try
  reboot(); g_failAlloc = true;
  CHECK(ks::unlock("000000") == ks::T_ERROR && ks::fails() == 0); g_failAlloc = false;
  g_hmacFailN = 1000; CHECK(ks::unlock("000000") == ks::T_ERROR && ks::fails() == 0); g_hmacFailN = 0;
  g_hmacFailN = 2; CHECK(ks::unlock("123456") == ks::T_OK);          // two glitches: the third try of the chip answers
  // a glitch at boot is not "another chip" after 3 tries fail -> FOREIGN with hmacError(); a restart helps
  g_hmacFailN = 3; reboot(); CHECK(ks::state() == ks::FOREIGN && ks::hmacError());
  g_hmacFailN = 0; reboot(); CHECK(ks::state() == ks::LOCKED);

  // 13. review L2: a wipe cut short (fails >= MAX at boot) finishes at boot
  freshDevice(0); CHECK(ks::protect(true, "121212", rc) == ks::OK); reboot();
  for (int i = 0; i < 9; i++) { g_ms += 400000; ks::unlock("000000"); }
  // simulate: the 10th count was written but the power went before the wipe
  { g_ms += 400000; g_wiped = false; ks::unlock("000000"); }       // this one wipes
  CHECK(g_wiped);
  freshDevice(0); CHECK(ks::protect(true, "121212", rc) == ks::OK); reboot();
  for (int i = 0; i < 9; i++) { g_ms += 400000; ks::unlock("000000"); }
  CHECK(ks::fails() == 9 && !g_wiped);

  // 14. review L1: the RTC hand-over is erased even when the keys are foreign
  freshDevice(0); CHECK(ks::protect(true, "343434", rc) == ks::OK); reboot();
  CHECK(ks::unlock("343434") == ks::T_OK && g_rtc);
  for (int i = 0; i < 32; i++) g_chipKey[i] ^= 0x33;
  reboot(); CHECK(ks::state() == ks::FOREIGN && !g_rtc);

  printf("%d checks, %d failed\n", g_n, g_fail);
  return g_fail ? 1 : 0;
}
