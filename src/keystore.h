// ============================================================
//  keystore.h  -  the key store v2: the device key wrapped with the CHIP KEY and / or a PIN
//
//  The device key (seccore.h) seals the chat history, tracks, ORLYK state and the web panel.
//  Before v2 it sat PLAIN in flash: one `esptool read_flash` gave it away.
//
//  Chip key: a random 256-bit HMAC key burned ONCE into a free eFuse key block (KEY5, else KEY4; KEY0..KEY3 stay
//  free for flash encryption / Secure Boot;
//  purpose HMAC_UP, read-protected: only the chip's HMAC peripheral can use it, nobody can read it out). Only
//  together with a PIN (never alone). Only OUR key: the block our record names, or a free one burned by protect();
//  a block found already holding an HMAC key is never used (it may be a key someone burned and knows).
//  USB / web flashing keep working; a full erase + reflash gives a working device, only the personal data is gone
//  (a later binding takes the other block; with both used: a long passphrase only).
//
//  Wrapping (AES-256-GCM, record A/B in the key area of the "spiffs" partition, sectors 2 and 3):
//    no PIN : KEK0 = HKDF(HMAC_chip("SICH T0 v1" || salt))      -> a flash copy is useless without the chip
//    PIN    : A = Argon2id(PIN, salt, 4 MiB, t), x = A; N x: x = HMAC_chip(x) (about 1.5 s)
//             KEK1 = HKDF(x)                                    -> every guess needs THIS chip, ~1.5 s each
//    no chip: only a long passphrase (Argon2id t=6), shown as "not chip-bound"
//  Recovery code (24 digits, shown once) wraps the same key; a duress PIN wipes silently.
//  10 wrong PINs in a row (or the duress PIN) = wipe: the key records, NVS and the core dump are erased.
//  (The counter is kept by our firmware only: it stops casual attackers, not a lab - the chip key does that.)
//
//  Unlocking: the device boots LOCKED (the key is not in RAM, nothing personal is loaded, and
//  the mesh is off too); the right PIN hands the key over through RTC memory and restarts once: the next boot is open.
//  Honest limit: without a PIN, someone holding the device can flash a firmware of their own that asks the chip
//  key for the same HMAC (no Secure Boot): the chip binding stops copies of the flash, a PIN stops a person.
// ============================================================
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace ks {

enum State : uint8_t {
  PLAIN = 0,      // the old way: the device key in plain flash (or no key store at all)
  OPEN,           // v2, the device key is in RAM
  LOCKED,         // v2 with a PIN: waiting for it
  FOREIGN,        // v2 made on ANOTHER chip (a copied flash) or the chip key is gone: only a wipe helps
  BROKEN,         // both records damaged
};
constexpr int PIN_MIN_CHIP = 6;          // digits when the chip key is used
constexpr int PASS_MIN_NOCHIP = 12;      // characters without the chip key
constexpr int MAX_FAILS = 10;
constexpr int RC_DIGITS = 24;            // the recovery code

void begin();                    // at boot, in place of sec::begin()
State state();
bool locked();                   // LOCKED (or FOREIGN / BROKEN: nothing personal may be shown)
bool chipBound();                // the device key is tied to this chip
bool pinSet();
bool duressSet();
int  chipKey();                  // 1 = our record uses its chip key, 0 = a free key block (can bind), -1 = cannot
int  fails();                    // wrong tries in a row
uint32_t waitMs();               // time before the next try is accepted (0 = now)
const char* why();               // the last error, "" = none

// ---- setting up (needs OPEN or PLAIN) ----
// bind: burn the chip key first if it is not there (irreversible; the caller asked the user)
// pin : nullptr / "" = no PIN (needs the chip key)
// rcOut (RC_DIGITS + 1): a new recovery code is made and returned, show it once
int  protect(bool bind, const char* pin, char* rcOut);
int  setDuress(const char* pin);         // "" = remove
enum Err { OK = 0, E_STATE = 1, E_SHORT, E_CHIP, E_BURN, E_WRITE, E_VERIFY, E_MEM, E_SAME, E_CODE };

// ---- unlocking (LOCKED) ----
enum Try { T_OK = 0, T_WRONG, T_WAIT, T_WIPED, T_ERROR };
int  unlock(const char* pinOrCode);      // T_OK: restarts at once (does not return) on the device

void wipe();                             // erase everything personal and restart
bool hmacError();                        // FOREIGN because the chip key did not answer (a restart may help)
void setBeforeRestart(void (*f)());      // called before every restart (main: confirm a firmware on probation)
void setBeforeWipe(void (*f)());          // called first in a wipe (main: mid::stop, so no mesh record is written meanwhile)

// ---- host tests (KS_HOST only) ----
void testArgon(uint32_t kib, uint32_t tChip, uint32_t tNoChip, uint32_t chainMs);
void testReset();

}  // namespace ks
