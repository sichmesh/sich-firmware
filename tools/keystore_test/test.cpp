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
static int g_bst[5] = {-1, -1, -1, -1, -1}; static uint8_t g_bkey[5][32]; static int g_burns = 0;
static uint32_t g_ms = 1000;
static bool g_restart = false, g_wiped = false, g_rtc = false;
static uint8_t g_rtcMk[32];
static bool g_failWrite = false, g_failAlloc = false; static int g_hmacFailN = 0;

namespace ks { namespace plat {
bool readAt(uint32_t off, void* b, size_t n) { memcpy(b, g_flash + off, n); return true; }
bool eraseSector(uint32_t off) { memset(g_flash + off, 0xFF, 4096); return true; }
bool writeSector(uint32_t off, const void* b, size_t n) { eraseSector(off); if (g_failWrite) return false; memcpy(g_flash + off, b, n); return true; }
// KEY5 = g_chip / g_chipKey (the tests before more blocks); KEY0..4 = g_bst / g_bkey (occupied unless a test frees one)
int& stOf(int b) { return b == 5 ? g_chip : g_bst[b]; }
uint8_t* keyOf(int b) { return b == 5 ? g_chipKey : g_bkey[b]; }
int keyState(int b) { return b < 0 || b > 5 ? -1 : stOf(b); }
bool chipBurn(int b, const uint8_t k[32]) { if (b < 0 || b > 5 || stOf(b) != 0) return false; memcpy(keyOf(b), k, 32); stOf(b) = 1; g_burns++; return true; }
bool chipHmac(int b, const void* m, size_t n, uint8_t out[32]) {
  if (b < 0 || b > 5 || stOf(b) != 1) return false;
  if (g_hmacFailN > 0) { g_hmacFailN--; return false; }
  return mbedtls_md_hmac(mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), keyOf(b), 32, (const uint8_t*)m, n, out) == 0;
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
  for (int b = 0; b < 5; b++) { g_bst[b] = -1; memset(g_bkey[b], 0, 32); }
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

  // 5. the chip key is never written without a PIN; chip, PIN removed: opens by itself; a copy does not
  freshDevice(0); CHECK(ks::protect(true, "", rc) == ks::E_SHORT && ks::chipKey() == 0 && ks::state() == ks::PLAIN);
  CHECK(ks::protect(true, "121212", rc) == ks::OK); CHECK(ks::protect(false, "", rc) == ks::OK && !ks::pinSet() && ks::chipBound());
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
  freshDevice(0); CHECK(ks::protect(true, "121212", rc) == ks::OK && ks::protect(false, "", rc) == ks::OK); CHECK(ks::protect(false, "778899", rc) == ks::OK);
  memset(g_flash + 2 * 4096, 0xFF, 4096); reboot(); CHECK(ks::state() == ks::LOCKED);
  freshDevice(0); CHECK(ks::protect(true, "121212", rc) == ks::OK && ks::protect(false, "", rc) == ks::OK); CHECK(ks::protect(false, "778899", rc) == ks::OK);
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
  // no memory for Argon2: refused BEFORE the chip key burn (a burnt key with no record would be the worst case)
  g_failAlloc = true; CHECK(ks::protect(true, "123456", rc) == ks::E_MEM && ks::chipKey() == 0 && ks::state() == ks::PLAIN); g_failAlloc = false;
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

  // 15. only OUR chip key: a block found already holding an HMAC key (someone's known key) is never used
  freshDevice(1); g_bst[4] = 0;                                   // KEY5 burned before our first start (key: all zero, known)
  CHECK(ks::chipKey() == 0);                                      // binding still possible: on a free block
  CHECK(ks::protect(true, "121212", rc) == ks::OK && ks::chipBound() && g_bst[4] == 1);
  reboot(); CHECK(ks::state() == ks::LOCKED);
  for (int i = 0; i < 32; i++) g_chipKey[i] ^= 0x55;             // the foreign KEY5 changes nothing: it is not used
  reboot(); CHECK(ks::state() == ks::LOCKED && ks::unlock("121212") == ks::T_OK);
  reboot(); for (int i = 0; i < 32; i++) g_bkey[4][i] ^= 0x55;    // our block's key differs: another chip
  reboot(); CHECK(ks::state() == ks::FOREIGN);
  freshDevice(1);                                                 // a foreign KEY5 and no free block: no binding at all
  CHECK(ks::chipKey() == -1 && ks::protect(true, "121212", rc) == ks::E_CHIP && g_bst[4] == -1);
  CHECK(ks::protect(false, "correct horse battery", rc) == ks::OK && !ks::chipBound());
  // our own KEY5 from before an erase is not trusted either: the new binding takes the next free block
  freshDevice(0); g_bst[4] = 0; g_burns = 0;
  CHECK(ks::protect(true, "121212", rc) == ks::OK && g_chip == 1 && g_bst[4] == 0);
  memset(g_flash, 0xFF, sizeof(g_flash)); ks::testReset(); sec::setKeyForTest(MK);   // erased: PLAIN again, KEY5 stays burned
  CHECK(ks::chipKey() == 0 && ks::protect(true, "343434", rc) == ks::OK && g_bst[4] == 1 && g_burns == 2);
  reboot(); CHECK(ks::state() == ks::LOCKED && ks::unlock("343434") == ks::T_OK);

  // 16. a protect() that fails after the burn costs no second block: the next try uses the same one
  freshDevice(0); g_bst[4] = 0; g_burns = 0; g_failWrite = true;
  CHECK(ks::protect(true, "121212", rc) == ks::E_WRITE && g_chip == 1 && g_burns == 1);
  g_failWrite = false;
  CHECK(ks::chipKey() == 0 && ks::protect(true, "", rc) == ks::E_SHORT);   // still never without a PIN
  CHECK(ks::protect(true, "121212", rc) == ks::OK && g_burns == 1 && g_bst[4] == 0);
  reboot(); CHECK(ks::state() == ks::LOCKED && ks::unlock("121212") == ks::T_OK);
  // KEY0..KEY3 are never taken (flash encryption / Secure Boot)
  freshDevice(1); for (int b = 0; b < 4; b++) g_bst[b] = 0;
  CHECK(ks::chipKey() == -1 && ks::protect(true, "121212", rc) == ks::E_CHIP && g_bst[0] == 0 && g_bst[3] == 0);

  printf("%d checks, %d failed\n", g_n, g_fail);
  return g_fail ? 1 : 0;
}
