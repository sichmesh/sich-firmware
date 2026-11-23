// ============================================================
//  sdcard.h  -  storage at /sdcard on SICH-S3: a microSD card (SPI) if one
//  is wired, otherwise the internal flash partition "ffat". Status + format.
// ============================================================
#pragma once
#include <stdint.h>

namespace sdcard {

enum State : uint8_t { NONE, MOUNTED };

bool  begin();             // try to mount /sdcard (call once at boot)
bool  refresh();           // re-try mount if not mounted (card inserted later)
// card put in / pulled out while running (loop, every few s); eager = also look for a card while on the
// internal flash (map / storage page open). beforeUnmount closes open files. true = the storage changed
bool  poll(bool eager, void (*beforeUnmount)());
State state();
bool  internal();          // true = no card, the files live in the internal flash
const char* typeName();    // "SDHC/SDXC", "SDSC", "MMC", "FLASH" (internal), "-"
uint64_t cardBytes();
uint64_t totalBytes();
uint64_t usedBytes();

// Wipes the card and creates a fresh FAT file system. Blocking (seconds).
// Works on a mounted card and on one that has no valid file system yet.
bool  format();
const char* lastError();

}  // namespace sdcard
