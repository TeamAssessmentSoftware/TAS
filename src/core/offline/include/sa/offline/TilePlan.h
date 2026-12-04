#pragma once

#include <array>
#include <cstdint>
#include <string>
#include <vector>

namespace sa::offline {

struct Area {
    double minLat = 0.0;
    double minLon = 0.0;
    double maxLat = 0.0;
    double maxLon = 0.0;
    // An outline as longitude, latitude pairs inside the box.
    std::vector<std::array<double, 2>> outline;
};

// True when the tile shares any ground with the area's outline, or always for a plain box.
bool tileTouches(const Area& area, int z, int x, int y);

struct PlannedTile {
    int z = 0;
    int x = 0;
    int y = 0;
    std::string url;
};

int lonToTileX(double lon, int z);
int latToTileY(double lat, int z);

std::vector<PlannedTile> planTiles(const Area& area, int minZoom, int maxZoom, const std::string& urlTemplate);

std::int64_t estimateTileCount(const Area& area, int minZoom, int maxZoom);

std::uint64_t tileId(int z, int x, int y);

}  // namespace sa::offline
