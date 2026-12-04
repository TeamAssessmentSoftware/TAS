#include "sa/offline/TilePlan.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <numbers>
#include <stdexcept>

namespace sa::offline {
namespace {

void replaceFirst(std::string& s, const std::string& token, const std::string& value) {
    const auto at = s.find(token);
    if (at != std::string::npos) {
        s.replace(at, token.size(), value);
    }
}

double tileLon(int x, int z) { return static_cast<double>(x) / static_cast<double>(1 << z) * 360.0 - 180.0; }

double tileLat(int y, int z) {
    const double n = std::numbers::pi - 2.0 * std::numbers::pi * static_cast<double>(y) / static_cast<double>(1 << z);
    return 180.0 / std::numbers::pi * std::atan(std::sinh(n));
}

using Point = std::array<double, 2>;

bool insideOutline(const std::vector<Point>& ring, double lon, double lat) {
    bool inside = false;
    for (std::size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++) {
        const Point& a = ring[i];
        const Point& b = ring[j];
        if ((a[1] > lat) != (b[1] > lat) && lon < (b[0] - a[0]) * (lat - a[1]) / (b[1] - a[1]) + a[0]) {
            inside = !inside;
        }
    }
    return inside;
}

double cross(const Point& o, const Point& a, const Point& b) {
    return (a[0] - o[0]) * (b[1] - o[1]) - (a[1] - o[1]) * (b[0] - o[0]);
}

bool segmentsCross(const Point& p, const Point& q, const Point& r, const Point& s) {
    const double d1 = cross(r, s, p);
    const double d2 = cross(r, s, q);
    const double d3 = cross(p, q, r);
    const double d4 = cross(p, q, s);
    return ((d1 > 0.0) != (d2 > 0.0)) && ((d3 > 0.0) != (d4 > 0.0));
}

// The polygon's area in squared degrees, for scaling counts too large to make tile by tile.
double outlineArea(const std::vector<Point>& ring) {
    double sum = 0.0;
    for (std::size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++) {
        sum += ring[j][0] * ring[i][1] - ring[i][0] * ring[j][1];
    }
    return std::abs(sum) / 2.0;
}

constexpr std::int64_t kExactCountLimit = 2000000;

}  // namespace

bool tileTouches(const Area& area, int z, int x, int y) {
    if (area.outline.size() < 3) {
        return true;
    }
    const double west = tileLon(x, z);
    const double east = tileLon(x + 1, z);
    const double north = tileLat(y, z);
    const double south = tileLat(y + 1, z);
    for (const Point& p : area.outline) {
        if (p[0] >= west && p[0] <= east && p[1] >= south && p[1] <= north) {
            return true;
        }
    }
    const std::array<Point, 4> corners{Point{west, south}, Point{east, south}, Point{east, north}, Point{west, north}};
    for (const Point& c : corners) {
        if (insideOutline(area.outline, c[0], c[1])) {
            return true;
        }
    }
    for (std::size_t i = 0, j = area.outline.size() - 1; i < area.outline.size(); j = i++) {
        for (std::size_t k = 0; k < corners.size(); ++k) {
            if (segmentsCross(area.outline[j], area.outline[i], corners[k], corners[(k + 1) % corners.size()])) {
                return true;
            }
        }
    }
    return false;
}

int lonToTileX(double lon, int z) {
    return static_cast<int>(std::floor(((lon + 180.0) / 360.0) * static_cast<double>(1 << z)));
}

int latToTileY(double lat, int z) {
    const double s = std::sin((lat * std::numbers::pi) / 180.0);
    return static_cast<int>(
        std::floor((0.5 - std::log((1.0 + s) / (1.0 - s)) / (4.0 * std::numbers::pi)) * static_cast<double>(1 << z)));
}

std::vector<PlannedTile> planTiles(const Area& area, int minZoom, int maxZoom, const std::string& urlTemplate) {
    static const std::array<std::string, 3> kSubdomains{"a", "b", "c"};
    std::vector<PlannedTile> plan;
    for (int z = minZoom; z <= maxZoom; ++z) {
        const int n = 1 << z;
        const int xMin = std::max(0, std::min(n - 1, lonToTileX(area.minLon, z)));
        const int xMax = std::max(0, std::min(n - 1, lonToTileX(area.maxLon, z)));
        const int yMin = std::max(0, std::min(n - 1, latToTileY(area.maxLat, z)));
        const int yMax = std::max(0, std::min(n - 1, latToTileY(area.minLat, z)));
        for (int x = xMin; x <= xMax; ++x) {
            for (int y = yMin; y <= yMax; ++y) {
                if (!tileTouches(area, z, x, y)) {
                    continue;
                }
                std::string url = urlTemplate;
                replaceFirst(url, "{z}", std::to_string(z));
                replaceFirst(url, "{x}", std::to_string(x));
                replaceFirst(url, "{y}", std::to_string(y));
                replaceFirst(url, "{s}", kSubdomains[static_cast<std::size_t>(std::abs(x + y) % 3)]);
                replaceFirst(url, "{r}", "");
                plan.push_back(PlannedTile{z, x, y, std::move(url)});
            }
        }
    }
    return plan;
}

std::int64_t estimateTileCount(const Area& area, int minZoom, int maxZoom) {
    std::int64_t total = 0;
    for (int z = minZoom; z <= maxZoom; ++z) {
        const std::int64_t n = std::int64_t{1} << z;
        const std::int64_t xCount = std::max<std::int64_t>(
            1, std::min<std::int64_t>(n, lonToTileX(area.maxLon, z) - lonToTileX(area.minLon, z) + 1));
        const std::int64_t yCount = std::max<std::int64_t>(
            1, std::min<std::int64_t>(n, latToTileY(area.minLat, z) - latToTileY(area.maxLat, z) + 1));
        if (area.outline.size() < 3) {
            total += xCount * yCount;
        } else if (xCount * yCount <= kExactCountLimit) {
            const int x0 = std::max(0, lonToTileX(area.minLon, z));
            const int y0 = std::max(0, latToTileY(area.maxLat, z));
            for (std::int64_t i = 0; i < xCount; ++i) {
                for (std::int64_t j = 0; j < yCount; ++j) {
                    total += tileTouches(area, z, x0 + static_cast<int>(i), y0 + static_cast<int>(j)) ? 1 : 0;
                }
            }
        } else {
            const double box = (area.maxLon - area.minLon) * (area.maxLat - area.minLat);
            const double share = box > 0.0 ? std::min(1.0, outlineArea(area.outline) / box) : 1.0;
            total += std::max<std::int64_t>(1, static_cast<std::int64_t>(std::ceil(static_cast<double>(xCount * yCount) * share)));
        }
    }
    return total;
}

std::uint64_t tileId(int z, int x, int y) {
    if (z < 0 || z > 26) {
        throw std::out_of_range("zoom out of range");
    }
    const std::int64_t n = std::int64_t{1} << z;
    if (x < 0 || y < 0 || x >= n || y >= n) {
        throw std::out_of_range("tile out of range");
    }
    std::uint64_t acc = 0;
    for (int t = 0; t < z; ++t) {
        acc += std::uint64_t{1} << (2 * t);
    }
    std::uint64_t d = 0;
    std::int64_t tx = x;
    std::int64_t ty = y;
    for (std::int64_t s = n >> 1; s > 0; s >>= 1) {
        const std::int64_t rx = (tx & s) > 0 ? 1 : 0;
        const std::int64_t ry = (ty & s) > 0 ? 1 : 0;
        d += static_cast<std::uint64_t>(s) * static_cast<std::uint64_t>(s) * static_cast<std::uint64_t>((3 * rx) ^ ry);
        if (ry == 0) {
            if (rx == 1) {
                tx = s - 1 - tx;
                ty = s - 1 - ty;
            }
            std::swap(tx, ty);
        }
    }
    return acc + d;
}

}  // namespace sa::offline
