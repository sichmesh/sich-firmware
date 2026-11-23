// ============================================================
//  crumb.h  -  "black box" of SICH-S3: what the device was doing when it restarted
//  Two numbers in RTC memory (kept over a crash / watchdog / brown-out restart, lost at power-on):
//  one per core. After a restart main.cpp reads them with the reset reason and shows it on the screen.
// ============================================================
#pragma once
#include <stdint.h>
extern volatile uint32_t g_crumbUi;     // core 1: the UI (map open / draw / 3D)
extern volatile uint32_t g_crumbLd;     // core 0: the map tile loader
inline void crumbUi(uint32_t v) { g_crumbUi = v; }
inline void crumbLd(uint32_t v) { g_crumbLd = v; }
// map steps (UI core)
enum : uint32_t { CR_NONE = 0, CR_MAP_OPEN = 10, CR_MAP_OPENED = 11, CR_MAP_LOAD = 12, CR_MAP_DRAW = 13,
                  CR_MAP_DRAWN = 14, CR_MAP_3D = 15, CR_MAP_SHOWN = 16 };
// loader steps (core 0)
enum : uint32_t { CR_LD_IDLE = 0, CR_LD_READ = 20, CR_LD_INFLATE = 21, CR_LD_JPEG = 22, CR_LD_DEM = 23 };
