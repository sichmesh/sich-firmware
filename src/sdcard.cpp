// ============================================================
//  sdcard.cpp  -  storage of SICH-S3 (see sdcard.h)
//
//  The whole firmware keeps its files under /sdcard (chat history, tracks,
//  maps, the web panel). On S3 that path is one of two things:
//   • a microSD module, if one is wired (S3: SPI on the LoRa bus 5/6/7, CS on
//     GPIO0; Heltec V4: its own bus, CS 48 / MOSI 47 / SCK 33 / MISO 34) — found at boot;
//   • otherwise the "ffat" partition of the internal flash (about 6 MB),
//     FAT with wear levelling, created on the first start.
//  The rest of the code does not care which one it is.
// ============================================================
#include <Arduino.h>
#include <SPI.h>
#include <SD.h>
#include <FFat.h>
#include <ff.h>
#include <esp_heap_caps.h>
#include "config.h"
#include "sdcard.h"
#include "lora_mesh.h"

namespace {

const char* MOUNT = "/sdcard";
enum Kind : uint8_t { K_NONE, K_SD, K_FLASH };
Kind        s_kind = K_NONE;
const char* s_err = "";

// SDFS keeps its FatFs drive number protected; reach it through a member
// pointer taken in a derived class (no casts of the object itself).
struct SdAccess : fs::SDFS {
  static uint8_t fs::SDFS::* member() { return &SdAccess::_pdrv; }
};

#ifdef SICH_HELTEC_V4
SPIClass sdSPI(FSPI);                 // SPI2: the radio has SPI3 (HSPI) to itself
bool     s_sdBus = false;
#endif

bool mountSd() {
  if (pin::SD_CS < 0) return false;
  pinMode(pin::SD_CS, OUTPUT); digitalWrite(pin::SD_CS, HIGH);
#ifdef SICH_HELTEC_V4
  if (!s_sdBus) { sdSPI.begin(pin::SD_SCK, pin::SD_MISO, pin::SD_MOSI, -1); s_sdBus = true; }
  // its own bus and wires a few cm long: 20 MHz, and 4 MHz when a module does not take that
  bool ok = SD.begin(pin::SD_CS, sdSPI, 20000000, MOUNT, 8, false) && SD.cardType() != CARD_NONE;
  if (!ok) { SD.end(); ok = SD.begin(pin::SD_CS, sdSPI, 4000000, MOUNT, 8, false) && SD.cardType() != CARD_NONE; }
  if (!ok) { SD.end(); digitalWrite(pin::SD_CS, HIGH); return false; }      // no card: CS stays high (deselected)
#else
  // 20 MHz on the bus the radios share; SPIClass transactions keep them apart
  bool ok = SD.begin(pin::SD_CS, mesh::spiBus(), 20000000, MOUNT, 8, false) && SD.cardType() != CARD_NONE;
  if (!ok) { SD.end(); pinMode(pin::SD_CS, INPUT_PULLUP); return false; }   // no card: GPIO0 back to a plain input (BOOT button)
#endif
  s_kind = K_SD;
  return true;
}

bool mountFlash() {
  if (!FFat.begin(true, MOUNT, 8, "ffat")) { s_err = "internal storage did not mount"; return false; }
  s_kind = K_FLASH;
  return true;
}

}  // namespace

namespace sdcard {

bool begin() {
  if (mountSd())
    Serial.printf("Storage: SD %s, %llu MB, used %llu MB\n", typeName(), SD.cardSize() >> 20, SD.usedBytes() >> 20);
  else if (mountFlash())
    Serial.printf("Storage: no SD card -> internal flash, %llu KB, used %llu KB\n", (unsigned long long)FFat.totalBytes() >> 10,
                  (unsigned long long)FFat.usedBytes() >> 10);
  else
    Serial.println("Storage: none (no SD, internal partition failed)");
  return s_kind != K_NONE;
}

// a card put in / pulled out while the device runs (called from loop() every few seconds):
//  - SD mounted: one raw sector read; a card that does not answer was pulled (or pulled and put back,
//    then it needs a fresh start) -> mounted again, else the internal flash takes over
//  - internal flash: the card is looked for only when eager (map / storage page open), because FFat
//    has to be unmounted for the try (the same /sdcard path)
// beforeUnmount closes what keeps a file open (the map). Returns true when the storage changed.
bool poll(bool eager, void (*beforeUnmount)()) {
  static uint8_t* sec = nullptr;
  if (s_kind == K_SD) {
    if (!sec) sec = (uint8_t*)heap_caps_malloc(512, MALLOC_CAP_INTERNAL | MALLOC_CAP_DMA | MALLOC_CAP_8BIT);
    if (sec && SD.readRAW(sec, 0)) return false;              // the card answers
    Serial.println("Storage: the SD card does not answer - mounting again");
    if (beforeUnmount) beforeUnmount();
    SD.end(); s_kind = K_NONE;
    if (mountSd()) { Serial.println("Storage: SD card mounted"); return true; }
    mountFlash(); Serial.println("Storage: no SD card -> internal flash");
    return true;
  }
  if (s_kind == K_FLASH && eager && pin::SD_CS >= 0) {
    if (beforeUnmount) beforeUnmount();
    FFat.end(); s_kind = K_NONE;
    if (mountSd()) { Serial.printf("Storage: SD card found, %llu MB\n", SD.cardSize() >> 20); return true; }
    mountFlash();
  }
  return false;
}

// a card is only looked for at boot: the internal storage stays mounted until a restart
bool refresh() {
  if (s_kind == K_SD) return SD.cardType() != CARD_NONE;
  return s_kind == K_FLASH;
}

State state() { return s_kind != K_NONE ? MOUNTED : NONE; }
bool  internal() { return s_kind == K_FLASH; }

const char* typeName() {
  if (s_kind == K_FLASH) return "FLASH";
  if (s_kind != K_SD) return "-";
  switch (SD.cardType()) {
    case CARD_MMC:  return "MMC";
    case CARD_SD:   return "SDSC";
    case CARD_SDHC: return "SDHC/SDXC";
    default:        return "-";
  }
}
uint64_t cardBytes()  { return s_kind == K_SD ? SD.cardSize()  : s_kind == K_FLASH ? FFat.totalBytes() : 0; }
uint64_t totalBytes() { return s_kind == K_SD ? SD.totalBytes() : s_kind == K_FLASH ? FFat.totalBytes() : 0; }
uint64_t usedBytes()  { return s_kind == K_SD ? SD.usedBytes()  : s_kind == K_FLASH ? FFat.usedBytes()  : 0; }
const char* lastError() { return s_err; }

bool format() {
  s_err = "";
  if (s_kind == K_FLASH) {
    FFat.end();
    bool ok = FFat.format(FFAT_WIPE_QUICK, (char*)"ffat") && FFat.begin(false, MOUNT, 8, "ffat");
    if (!ok) { s_err = "internal storage: format failed"; s_kind = K_NONE; return false; }
    Serial.println("Storage format: internal flash OK");
    return true;
  }
  if (s_kind != K_SD) { s_err = "no storage"; return false; }
  uint8_t pdrv = SD.*SdAccess::member();
  char drv[4] = {(char)('0' + pdrv), ':', 0, 0};
  const size_t WORK = 4096;
  void* work = malloc(WORK);
  if (!work) { s_err = "no memory"; return false; }
  MKFS_PARM opt = {(BYTE)FM_ANY, 0, 0, 0, 32 * 1024};      // 32 KB clusters: fast on big cards
  FRESULT r = f_mkfs(drv, &opt, work, WORK);
  free(work);
  Serial.printf("Storage format: SD f_mkfs = %d\n", (int)r);
  if (r != FR_OK) { s_err = "format failed"; return false; }
  SD.end();                                                // remount the fresh file system
  if (!mountSd()) { s_err = "card did not remount"; s_kind = K_NONE; return false; }
  return true;
}

}  // namespace sdcard
