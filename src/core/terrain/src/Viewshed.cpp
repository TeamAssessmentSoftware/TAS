#include "sa/terrain/Viewshed.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdlib>
#include <limits>
#include <stdexcept>

#include "sa/js/Number.h"

namespace sa::terrain {
namespace {

// The tie tolerance.
constexpr double kAngleEpsilon = 1e-9;

}  // namespace

std::optional<std::vector<std::uint8_t>> computeViewshed(std::span<const float> elevations, int n,
                                                         const ViewshedOptions& o) {
    const auto size = static_cast<std::size_t>(n);
    if (n <= 0 || elevations.size() != size * size) {
        throw std::invalid_argument("computeViewshed: the grid is not n by n");
    }
    auto at = [size](int x, int y) { return static_cast<std::size_t>(y) * size + static_cast<std::size_t>(x); };

    const int cx = n >> 1;
    const int cy = n >> 1;
    const double observerGround = elevations[at(cx, cy)];
    if (!std::isfinite(observerGround)) {
        return std::nullopt;
    }
    const double observerElevation = observerGround + o.observerHeightM;
    const double effectiveRadius = o.radioMode ? kEarthRadiusM * 4.0 / 3.0 : kEarthRadiusM;

    std::vector<std::uint8_t> visible(elevations.size(), 0);
    visible[at(cx, cy)] = 1;

    // Casts one ray and marks what it sees.
    auto cast = [&](int toX, int toY) {
        const int dx = toX - cx;
        const int dy = toY - cy;
        const int steps = std::max(std::abs(dx), std::abs(dy));
        if (steps == 0) {
            return;
        }
        const double stepX = static_cast<double>(dx) / steps;
        const double stepY = static_cast<double>(dy) / steps;
        double maxAngle = -std::numeric_limits<double>::infinity();
        double fx = cx;
        double fy = cy;
        for (int s = 1; s <= steps; ++s) {
            fx += stepX;
            fy += stepY;
            // Rounds halves up.
            const int ix = static_cast<int>(js::mathRound(fx));
            const int iy = static_cast<int>(js::mathRound(fy));
            if (ix < 0 || iy < 0 || ix >= n || iy >= n) {
                break;
            }
            const std::size_t index = at(ix, iy);
            const double h = elevations[index];
            // A hole is not an obstruction.
            if (!std::isfinite(h)) {
                continue;
            }
            const double east = (ix - cx) * o.cellEastM;
            const double north = (cy - iy) * o.cellNorthM;
            const double dist = std::hypot(east, north);
            if (dist < 1) {
                continue;  // the observer's own cell, where there is no angle to take
            }
            // The ground falls away with distance.
            const double groundElevation = h - (dist * dist) / (2 * effectiveRadius);
            // Ground blocks the view and targets are seen.
            const double groundAngle = std::atan2(groundElevation - observerElevation, dist);
            const double targetAngle = std::atan2(groundElevation + o.targetHeightM - observerElevation, dist);
            if (targetAngle >= maxAngle - kAngleEpsilon) {
                visible[index] = 1;
            }
            if (groundAngle > maxAngle) {
                maxAngle = groundAngle;
            }
        }
    };
    for (int i = 0; i < n; ++i) {
        cast(i, 0);
        cast(i, n - 1);
        cast(0, i);
        cast(n - 1, i);
    }
    return visible;
}

int visibleCount(std::span<const std::uint8_t> mask) {
    return static_cast<int>(std::count(mask.begin(), mask.end(), std::uint8_t{1}));
}

}  // namespace sa::terrain
