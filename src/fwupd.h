// ============================================================
//  fwupd.h  -  firmware update from the browser, with automatic rollback
//
//  sich-p4-<ver>-<variant>.sfw (made and signed by tools/build_release.py):
//     header 192 bytes | the app image (firmware.bin)
//     header: "SICHFW01" | variant[16] | version[24] | built u32 | imgLen u32 |
//             imgSha256[32] | elfSha256[32] | 8 x 0 | ECDSA P-256 r|s over SHA-256(bytes 0..127)
//  The signature is checked before a single byte goes to flash, the image hash at the
//  end, then the bootloader checks the image itself (chip id, chip revision, checksums).
//
//  The image goes to the other OTA slot; the running one stays untouched. The new
//  firmware starts "on probation": if it restarts or hangs before it has run for 30 s,
//  the bootloader starts the previous one again. Settings (NVS) and the SD card are
//  not touched, the device key neither.
// ============================================================
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace fwupd {

constexpr size_t HDR = 192;
constexpr uint32_t PROBATION_MS = 30000;

struct Hdr {
  char     variant[17];
  char     version[25];
  uint32_t built, imgLen;
  uint8_t  imgSha[32], elfSha[32];
};

enum Err : int { OK = 0, E_MAGIC = 1, E_SIG, E_VARIANT, E_SIZE, E_CHIP, E_BUSY, E_FLASH, E_HASH, E_IMAGE, E_BROKEN, E_SAME };
const char* errText(int e);

// pure (host-testable): parse + check the signature of a header
int  parseHeader(const uint8_t h[HDR], Hdr& out);
const char* variant();                 // what this build is: "p4-rev1" / "p4-rev3"
int  cmpVersion(const char* a, const char* b);   // <0 a older, 0 same, >0 a newer ("0.2.0-p4")

#ifndef SEC_HOST
// ---- upload (one at a time; called from the transfer task) ----
int  begin(const uint8_t h[HDR], size_t total);   // total = whole .sfw size
int  write(const uint8_t* p, size_t n);
int  finish();                         // hash + image check, then boots the new one on the next restart
void abort();
bool active();                         // an upload is being written
int  percent();
const char* upVersion();               // version being written / just written
bool ready();                          // written and set to boot: waiting for the restart

// ---- state ----
void boot();                           // setup(): remember what runs, notice a rollback
void tick();                           // loop(): end the probation after PROBATION_MS
bool probation();                      // the running firmware is new and not confirmed yet
void confirmIfHealthy();               // a restart asked for by the user: keep the new one if it ran > 10 s
void confirmNow();                     // the right PIN was typed (keystore.h): the new firmware works, keep it
uint32_t probationLeftMs();
const char* note();                    // last event for the panel ("" = none)

struct Slot { bool present, running, valid, known; char label[8]; char version[25]; uint32_t built; char elf[13]; };
void slots(Slot& run, Slot& other);
bool canRollback();
int  rollback();                       // boot the other slot on the next restart
#endif

}  // namespace fwupd
