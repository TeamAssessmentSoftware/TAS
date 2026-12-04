// Line of sight over a DEM.

#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace sa::terrain {

// The mean Earth radius.
inline constexpr double kEarthRadiusM = 6371000.0;

struct ViewshedOptions {
    // Ground meters between adjacent columns.
    double cellEastM = 0.0;
    // Ground meters between adjacent rows.
    double cellNorthM = 0.0;
    double observerHeightM = 2.0;
    // The target's height.
    double targetHeightM = 0.0;
    // The effective Earth radius for radio.
    bool radioMode = false;
};

// Finds the cells seen from the center of the grid.
std::optional<std::vector<std::uint8_t>> computeViewshed(std::span<const float> elevations, int n,
                                                         const ViewshedOptions& options);

// How many cells are seen.
int visibleCount(std::span<const std::uint8_t> mask);

}  // namespace sa::terrain
