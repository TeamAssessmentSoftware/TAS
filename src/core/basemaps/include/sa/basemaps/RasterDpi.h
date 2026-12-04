// Raster tile size, and the URL zoom that follows from it.

#pragma once

namespace sa::basemaps {

// MapLibre's own transform tile size.
inline constexpr int kTransformTileSize = 512;

// Standard raster tile size.
inline constexpr int kRasterTileSizeStd = 256;

// Hi-DPI raster tile size.
inline constexpr int kRasterTileSizeHiDpi = 128;

// The URL zoom offset the engine applies to a raster source of `tileSize`.
int rasterZoomShift(int tileSize);

// Which tile size to declare for an online raster source.
int chooseRasterTileSize(double devicePixelRatio, bool metered = false, bool constrained = false);

}  // namespace sa::basemaps
