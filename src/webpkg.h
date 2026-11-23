// ============================================================
//  webpkg.h  -  the web panel package (lives on the SD card, encrypted)
//
//  sich-web.pkg  (made by tools/build_web.py, copied to the card or uploaded):
//     "SICHPKG1" | AES-256-GCM(transport key){ "SIG1" | ECDSA P-256 r|s | payload }
//  payload: "SICHWEB1" | ver u32 | built u32 | n u16 | 0 u16 | entries | data
//     entry: pathLen u8, path, mimeLen u8, mime, flags u8 (1 = gzip), off u32, len u32
//  Install: transport-open, check the signature and the version (no downgrade),
//  then seal the payload with this device's key -> /sdcard/sich/web.sx and delete
//  the .pkg. web.sx = "SICHWSX1" | ver u32 | AES-256-GCM(device web key){ payload }.
//  A card taken out of the device holds no readable panel code.
//  A second copy (the published .pkg, as is) sits in the flash slot, see FLASH_SLOT.
// ============================================================
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace webpkg {

enum Err : int { OK = 0, NONE = 1, E_NOKEY, E_SIZE, E_TRANSPORT, E_SIG, E_FORMAT, E_OLD, E_SD, E_MEM, E_FLASH };
const char* errText(int e);              // short English reason

constexpr size_t MAX_PKG = 6u << 20;     // 6 MB
// a copy of the published .pkg also lives in flash: the "spiffs" partition after the device key
// (the web flasher writes sich-web-flash.bin there; an upload refreshes it). With it the panel
// works without a card, and a new / empty card gets the panel by itself (syncSd).
// The "spiffs" partition (2 MB at 0x810000):
//   0x000000  64 KB   device key
//   0x010000  1 MB    the web panel package (FLASH_SLOT)        -> flash address 0x820000
//   0x110000  960 KB  the maker names, sich/vendors.bin (VENDOR_SLOT, devtools.cpp) -> 0x920000
// The web flasher writes all three with the firmware; app updates leave them alone.
constexpr size_t FLASH_SLOT  = 0x10000;  // offset inside the partition
constexpr size_t FLASH_MAX   = 0x100000;
constexpr size_t VENDOR_SLOT = 0x110000;
constexpr size_t VENDOR_MAX  = 0x0F0000;

// install a transport package that is already in RAM (upload): sealed to the SD card (if there)
// and copied to the flash slot (if newer). Frees nothing.
int  installBuffer(const uint8_t* pkg, size_t n);
// the card has no panel (or an older one) but the flash slot has one: install it there. NONE = nothing to do
int  syncSd();
// look for sich-web.pkg in /sdcard or /sdcard/sich and install it (deleted on success); NONE = no file
int  installFromSd();                    // a failed file is renamed to .bad (not retried)
bool pendingOnSd();                      // a sich-web.pkg is waiting on the card

// the installed package
bool load();                             // decrypt web.sx into PSRAM (true = ready)
void unload();
bool loaded();
bool installed();                        // a panel is on the card (web.sx, this device's key) or in flash
bool onSd();                             // web.sx on the card
uint32_t flashVersion();                 // the copy in flash (0 = none)
uint32_t version();                      // served one, else the newest available (0 = none)
uint32_t built();                        // unix time of the build
int  source();                           // what is served: 0 nothing, 1 SD card, 2 flash
const char* lastMsg();                   // last install / load result, for the UI

struct File { const char* path; const char* mime; bool gz; const uint8_t* data; uint32_t len; uint16_t idx; uint32_t built; };
// find() pins the loaded package (a new install waits to free it) until release()
bool find(const char* path, File& f);
void release();
void init();                             // create the locks (setup, before any task uses the package)

// pure parsing (host-testable): check a payload and walk its entries
bool parse(const uint8_t* p, size_t n, uint32_t& ver, uint32_t& built, int& files);

}  // namespace webpkg
