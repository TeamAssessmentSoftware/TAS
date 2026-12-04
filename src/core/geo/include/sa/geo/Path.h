// Evenly spaced points along a line, by distance travelled.

#pragma once

#include <optional>
#include <span>
#include <vector>

#include "sa/geo/Bounds.h"

namespace sa::geo {

// One point along a line, and how far along it sits.
struct PathSample {
    double lat = 0.0;
    double lng = 0.0;
    double distanceM = 0.0;
};

// `samples + 1` points from the start of `path` to its end, `samples` equal steps of distance apart.
std::optional<std::vector<PathSample>> resampleByDistance(std::span<const LatLng> path, int samples);

// The length of `path` along its segments, in meters.
double pathLengthMeters(std::span<const LatLng> path);

}  // namespace sa::geo
