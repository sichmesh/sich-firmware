// ============================================================
//  px565.h  -  RGB565 pixel helpers for the map renderers
//  Buffers hold RGB565 in the LovyanGFX sprite byte order (big-endian).
// ============================================================
#pragma once
#include <stdint.h>

// swapped RGB565 -> 0x0GG0RR0BB-style lanes, so three channels blend in one multiply
static inline uint32_t px_unpack(uint16_t sw) {
  uint32_t c = (uint16_t)((sw >> 8) | (sw << 8));
  return (c | (c << 16)) & 0x07E0F81Fu;
}
static inline uint16_t px_pack(uint32_t x) {
  x &= 0x07E0F81Fu;
  uint16_t c = (uint16_t)(x | (x >> 16));
  return (uint16_t)((c >> 8) | (c << 8));
}
static inline uint32_t px_lerp(uint32_t a, uint32_t b, uint32_t f) {   // f = 0..32
  return ((a * (32 - f) + b * f) >> 5) & 0x07E0F81Fu;
}
// bilinear sample of a 256x256 tile; U,V = texel coordinates in 16.16 fixed point
// (texel centres at integer + 0.5, i.e. pass u - 0.5)
static inline uint16_t px_bilinear(const uint16_t* t, int32_t U, int32_t V) {
  int tu = U >> 16, tv = V >> 16;
  uint32_t fx = (uint32_t)(U >> 11) & 31, fy = (uint32_t)(V >> 11) & 31;
  int tu1 = tu + 1, tv1 = tv + 1;
  if (tu < 0) { tu = 0; fx = 0; } if (tu1 > 255) tu1 = 255; if (tu > 255) tu = 255;
  if (tv < 0) { tv = 0; fy = 0; } if (tv1 > 255) tv1 = 255; if (tv > 255) tv = 255;
  if (tu1 < 0) tu1 = 0; if (tv1 < 0) tv1 = 0;
  const uint16_t* r0 = t + (tv << 8);
  const uint16_t* r1 = t + (tv1 << 8);
  uint32_t top = px_lerp(px_unpack(r0[tu]), px_unpack(r0[tu1]), fx);
  uint32_t bot = px_lerp(px_unpack(r1[tu]), px_unpack(r1[tu1]), fx);
  return px_pack(px_lerp(top, bot, fy));
}
static inline uint16_t px_nearest(const uint16_t* t, int32_t U, int32_t V) {
  int tu = U >> 16, tv = V >> 16;
  if ((unsigned)tu > 255u) tu = tu < 0 ? 0 : 255;
  if ((unsigned)tv > 255u) tv = tv < 0 ? 0 : 255;
  return t[(tv << 8) | tu];
}
