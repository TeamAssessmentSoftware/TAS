#include "sa/geo/Path.h"

#include <algorithm>
#include <cstddef>

#include "sa/geo/Geodesy.h"

namespace sa::geo {

double pathLengthMeters(std::span<const LatLng> path) {
    double total = 0.0;
    for (std::size_t i = 1; i < path.size(); ++i) {
        total += distanceMeters(path[i - 1].lat, path[i - 1].lng, path[i].lat, path[i].lng);
    }
    return total;
}

std::optional<std::vector<PathSample>> resampleByDistance(std::span<const LatLng> path, int samples) {
    if (path.size() < 2) {
        return std::nullopt;
    }
    samples = std::max(samples, 1);

    // The running distance.
    std::vector<double> cumulative(path.size(), 0.0);
    for (std::size_t i = 1; i < path.size(); ++i) {
        cumulative[i] = cumulative[i - 1] + distanceMeters(path[i - 1].lat, path[i - 1].lng, path[i].lat, path[i].lng);
    }
    const double total = cumulative.back();
    if (!(total > 0.0)) {
        return std::nullopt;  // This also catches NaN.
    }

    std::vector<PathSample> out;
    out.reserve(static_cast<std::size_t>(samples) + 1);
    // The segment only ever moves forward.
    std::size_t seg = 1;
    for (int s = 0; s <= samples; ++s) {
        const double target = (total * s) / samples;
        while (seg < path.size() - 1 && cumulative[seg] < target) {
            ++seg;
        }
        const double d0 = cumulative[seg - 1];
        const double d1 = cumulative[seg];
        const double t = d1 > d0 ? (target - d0) / (d1 - d0) : 0.0;
        const LatLng& a = path[seg - 1];
        const LatLng& b = path[seg];
        out.push_back(PathSample{a.lat + (b.lat - a.lat) * t, a.lng + (b.lng - a.lng) * t, target});
    }
    return out;
}

}  // namespace sa::geo
