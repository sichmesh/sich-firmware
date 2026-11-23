// ============================================================
//  mapview.h  -  offline TAC map from a SICHMAP1 file on the microSD card
//
//  The file is made on a PC by sich-map (scripts/export-sichmap.mjs):
//  256-px tiles of the TAC style (lossless RGB565+zlib, or JPEG) + int16 elevation tiles (Copernicus).
//  This module only reads it: tile lookup (binary search over the index),
//  a PSRAM cache of decoded tiles, drawing into the UI canvas, elevation.
// ============================================================
#pragma once
#include <stdint.h>
#ifndef LGFX_USE_V1
#define LGFX_USE_V1
#endif
#include <LovyanGFX.hpp>

namespace mapview {

struct LL { double lat, lon; };

bool open();                       // find /sdcard/maps/*.smap (or /sdcard/*.smap) and load its index
bool isOpen();
void close();                      // release the file (before formatting / removing the card)
const char* fileName();            // e.g. "sichmap-kyiv.smap"
const char* lastError();           // why open() found no map ("no .smap file in /maps", "no memory ...")
const char* filePath();            // full path of the open file ("" = none)
void setPreferred(const char* name);   // open() tries this file name first (web panel FILES: USE); "" = first found
const char* builtDate();           // OSM date stored in the file
int  minZoom();
int  maxZoom();                    // highest zoom with real tiles (the view may overzoom +2)
LL   center();                     // middle of the exported area
LL   clampToMap(LL p);             // keep a view centre inside the exported area

// draw the map so that `c` is in the middle of a w×h area at zoom z
void draw(LGFX_Sprite& dst, int w, int h, LL c, int z);

// world pixels (256-px Web Mercator at zoom z) of the area w×h starting at left/top
void drawRegion(LGFX_Sprite& dst, int w, int h, double left, double top, int z);
double worldX(double lon, int z);
double worldY(double lat, int z);
LL     fromWorld(double x, double y, int z);

// bilinear elevation in metres (`fallback` outside the data)
float elevationAt(LL p, float fallback);
float elevationW20(double x20, double y20, float fallback);   // same, point in world px at zoom 20
void  boundsW20(double& x0, double& y0, double& x1, double& y1); // exported area, world px at zoom 20

// ---- tile cache (decoded by a background task on core 0) ----
enum TileState : uint8_t { T_READY, T_PENDING, T_MISSING };
// Call once per rendered frame; tiles returned by tileGet() stay valid until the frame after next.
void beginFrame();
// decoded 256x256 tile, RGB565 in the LGFX sprite byte order, or nullptr:
// T_PENDING = being loaded (requested if `request`), T_MISSING = not in the file.
const uint16_t* tileGet(int z, int32_t x, int32_t y, TileState* st = nullptr, bool request = true);
uint32_t loadedCount();            // grows whenever a tile finished loading -> redraw
bool     loading();                // the loader still has work
// texture square (u0,v0,size s) of a tile -> screen square (sx,sy,size D) in a 16-bit buffer W×H
void blitScaled(uint16_t* fb, int W, int H, float sx, float sy, float D, const uint16_t* t, float u0, float v0, float s);

// screen <-> geo for the same view
LL   screenToLL(int sx, int sy, int w, int h, LL c, int z);
void llToScreen(LL p, int w, int h, LL c, int z, float& sx, float& sy);
LL   panBy(LL c, int z, float dx, float dy);    // move the centre by dx,dy screen px

// diagnostics to Serial: read + decode the tile under `c`
void selfTest(LL c, int z);

// elevation in metres from the DEM tiles; false if outside the data
bool elevation(LL p, int& metres);

// ---- the web panel (any task) ----
// raw bytes of a map tile as stored: kind 2 = zlib of 256x256 RGB565 (big-endian), 0 = JPEG.
// buf is malloc'd in PSRAM, the caller frees it. false = no such tile / no map.
bool rawTile(int z, int32_t x, int32_t y, uint8_t*& buf, uint32_t& len, uint8_t& kind);
void bbox(double out[4]);          // west, south, east, north
bool rawKind(uint8_t kind, int z, int32_t x, int32_t y, uint8_t*& buf, uint32_t& len);   // 1 = DEM, 3 = buildings (caller frees)
bool kindInfo(uint8_t kind, int& zmin, int& zmax, uint32_t& count);                      // what the file holds of a kind
int  demZoom();
uint32_t entries();                // tiles in the file (with name + date: a cache key for the browser)
bool demLoading();                 // the elevation data is still being read in the background

// helpers
double distanceM(LL a, LL b);
double bearingDeg(LL a, LL b);

}  // namespace mapview
