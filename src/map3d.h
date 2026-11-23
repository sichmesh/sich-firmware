// ============================================================
//  map3d.h  -  perspective terrain view of the offline map (SICH-P4)
//
//  The same camera model as MapLibre in sich-map: centre, zoom, pitch,
//  bearing, vertical field of view 36.87°, relief exaggeration.
//  The ground is a world-aligned grid (16 px cells at the current zoom)
//  lifted by the Copernicus DEM from the .smap file and drawn far -> near
//  (painter's order, no z-buffer), bilinear filtered, on both cores:
//    TEX  - the TAC tiles draped over the relief; every cell takes the zoom
//           whose texels are ~1 per screen pixel (finer near the camera,
//           coarser far away = LOD), a coarser cached tile while loading;
//    WIRE - a hidden-line wireframe of the relief, coloured by height.
//  With pitch 0 it is a flat map that can also be rotated (bearing).
// ============================================================
#pragma once
#include "mapview.h"

namespace map3d {

enum Mode : uint8_t { TEX, WIRE };

struct Cam {
  mapview::LL c;          // point in the middle of the screen
  float zoom;             // web-mercator zoom of the view (fractional while pinching)
  float pitch;            // 0 = straight down, max 60
  float bearing;          // degrees clockwise from north at the top of the screen
  float exag;             // relief exaggeration (sich-map default 1.5)
};

constexpr float MAX_PITCH = 60.0f;

// draw the whole view into `dst` (w×h, 16-bit sprite). fast = nearest-pixel sampling
// (while a finger moves), otherwise bilinear. Returns false while some cells still
// show a coarser tile because the sharp one is being loaded (redraw when it arrives).
bool render(LGFX_Sprite& dst, const Cam& cam, Mode m, bool fast = false);

// with the camera of the last render():
bool project(mapview::LL p, float& sx, float& sy);   // point on the terrain -> screen; false if behind the camera
mapview::LL unproject(float sx, float sy);            // screen -> point on the terrain under it
// new centre after a finger moved from (x0,y0) to (x1,y1): the ground follows the finger
mapview::LL drag(const Cam& cam, float x0, float y0, float x1, float y1);

}  // namespace map3d
