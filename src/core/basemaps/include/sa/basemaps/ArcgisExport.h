// Builds the tile URL for an ArcGIS MapServer.

#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace sa::basemaps {

// Half the Web Mercator world extent in meters.
inline constexpr double kWebMercatorHalf = 20037508.342789244;

// The ArcGIS MapServer /export URL for slippy tile at zoom z.
std::string arcgisExportTileUrl(std::string_view serviceUrl, int x, int y, int z,
                                std::optional<std::string_view> arcgisLayers,
                                std::optional<std::string_view> arcgisDrawing);

std::string arcgisExportTileUrl(std::string_view serviceUrl, int x, int y, int z,
                                std::optional<std::string_view> arcgisLayers = std::nullopt);

// The tile's bounding box in meters.
std::string arcgisBbox(double minX, double minY, double maxX, double maxY);

}  // namespace sa::basemaps
