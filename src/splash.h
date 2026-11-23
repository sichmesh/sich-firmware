// ============================================================
//  splash.h  -  SICH boot screen (logo + flashing bar + log)
// ============================================================
#pragma once
#include "LGFX_SICH.hpp"   // pulls in LovyanGFX (LGFX_Sprite) + config

namespace splash {

// Draw the static logo + "SICH" title, fade the backlight in. Bar at 0%.
void run(LGFX_SICH& lcd, LGFX_Sprite& canvas);

// Smoothly animate the dotted bar to pct (0..100) over durationMs,
// scrolling the code/flash log underneath as it fills.
void fillTo(LGFX_Sprite& canvas, int pct, int durationMs);

// Bar full: show "by BFU ELECTRONICS" in the log area, hold, return.
void finish(LGFX_Sprite& canvas);

// Backlight 0..255 (standby dims it, a touch brings it back).
void backlight(int duty);

}  // namespace splash
