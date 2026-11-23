// ============================================================
//  vault.h  -  our own files on the SD card, encrypted to this device
//
//  A sealed file: "SICHVLT1" | AES-256-GCM(device files key, aad = magic){ content }.
//  Used for the site-survey tracks (.gpx.sx). The chat history seals every record
//  (chat.cpp). A card taken out of the device shows only noise; the web panel
//  downloads the plain file.
//  Older plain files of ours are sealed once, then overwritten with zeros and deleted.
// ============================================================
#pragma once
#include <stdint.h>
#include <stddef.h>

namespace vault {

#ifndef SEC_HOST
constexpr const char* FOLDER = "/sdcard/sich";
#else
constexpr const char* FOLDER = "/tmp/sichtest/sich";
#endif

// write content sealed to path (atomic: tmp + rename). false = no key / write error
bool seal(const char* path, const void* data, size_t n);
// read + open a sealed file; caller frees *out (PSRAM). false = missing / other device / damaged
bool open(const char* path, uint8_t*& out, size_t& n);
bool isSealed(const char* path);

// overwrite with zeros, then delete (best effort on flash media)
bool scrub(const char* path);

// seal old plain survey-*.gpx files in /sdcard/sich; returns how many were converted
int  migrate();

// a growing buffer in PSRAM (for building a file before sealing it)
struct Buf {
  uint8_t* p = nullptr; size_t n = 0, cap = 0; bool bad = false;
  void add(const void* d, size_t k);
  void printf(const char* fmt, ...) __attribute__((format(printf, 2, 3)));
  void clear();
};

}  // namespace vault
