// ============================================================
//  psstack.h  -  task stacks and big tables in PSRAM
//
//  The internal RAM of the ESP32-S3 is what Wi-Fi, TLS and Bluetooth need; the 8 MB PSRAM is mostly
//  free. Big task stacks (voice 32 KB, ORLYK 16 KB, chat 8 KB) go to PSRAM to leave room for them.
//  ONLY for tasks that never use the flash themselves - no Preferences/NVS, no OTA, no esp_partition:
//  the flash driver switches the cache off and a PSRAM stack cannot be reached then. SD card files are
//  fine (a separate SPI bus). If PSRAM cannot give the stack, it falls back to internal RAM.
// ============================================================
#pragma once
#include <esp_heap_caps.h>
#include <stdlib.h>
#include <new>
#ifndef SIM_HOST                                    // the PC simulator has no FreeRTOS (and no PSRAM to move to)
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>
#include <freertos/idf_additions.h>

inline bool taskInPsram(TaskFunction_t fn, const char* name, uint32_t stack, void* arg, UBaseType_t prio,
                        TaskHandle_t* out, BaseType_t core) {
  TaskHandle_t t = nullptr;
  if (xTaskCreatePinnedToCoreWithCaps(fn, name, stack, arg, prio, &t, core, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT) != pdPASS) {
    t = nullptr;
    if (xTaskCreatePinnedToCore(fn, name, stack, arg, prio, &t, core) != pdPASS) t = nullptr;
  }
  if (out) *out = t;
  return t != nullptr;
}
#endif

// A big table lives in PSRAM instead of a static array (internal RAM, .bss):
//   NodeSeen (&s_nodes)[MAXNODES] = psArray<NodeSeen, MAXNODES>();
// works like the array did (indexing, sizeof, range-for); zeroed, then each element default-constructed.
// Only for tables touched by tasks and loop() - never by an interrupt that runs with the flash cache off.
// Without PSRAM it falls back to internal RAM, as before.
template <class T, size_t N>
T (&psArray())[N] {
  void* p = heap_caps_calloc(1, sizeof(T) * N, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
  if (!p) p = calloc(1, sizeof(T) * N);
  T* a = static_cast<T*>(p);
  for (size_t i = 0; i < N; i++) new (&a[i]) T();
  return *reinterpret_cast<T (*)[N]>(a);
}
