// ============================================================
//  touch.cpp  -  SICH-S3 has no touch panel
//
//  The screens are shared with the touch build (SICH-P4), so the touch API
//  stays and simply reports nothing. All input on S3 comes from the encoder
//  (mcpx) and the CardKB keyboard.
// ============================================================
#include "touch.h"

namespace touch {
bool begin() { return false; }
bool present() { return false; }
const char* name() { return "-"; }
Gesture poll() { return Gesture(); }
bool down() { return false; }
bool point(int16_t&, int16_t&) { return false; }
void debug(bool) {}
}  // namespace touch
