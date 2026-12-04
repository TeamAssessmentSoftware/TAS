#include "sa/terrain/ElevationProfile.h"

#include <cmath>
#include <limits>

namespace sa::terrain {

std::optional<ProfileSummary> summariseProfile(std::span<const ProfilePoint> samples) {
    ProfileSummary out;
    for (const ProfilePoint& p : samples) {
        if (std::isfinite(p.elevationM)) {
            out.points.push_back(p);
        }
    }
    if (out.points.size() < 2) {
        return std::nullopt;
    }

    double min = std::numeric_limits<double>::infinity();
    double max = -std::numeric_limits<double>::infinity();
    for (std::size_t i = 0; i < out.points.size(); ++i) {
        const double e = out.points[i].elevationM;
        if (e < min) min = e;
        if (e > max) max = e;
        if (i > 0) {
            // A gap counts as one step.
            const double d = e - out.points[i - 1].elevationM;
            if (d > 0) {
                out.gainM += d;
            } else {
                out.lossM -= d;
            }
        }
    }
    out.minM = min;
    out.maxM = max;
    out.totalDistanceM = samples.back().distanceM;
    return out;
}

}  // namespace sa::terrain
