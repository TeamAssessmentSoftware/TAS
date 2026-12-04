#include "sa/gis/Weather.h"

#include <algorithm>
#include <array>
#include <cmath>

#include "sa/gis/Analysis.h"

namespace sa::gis {
namespace {

double wrap(double d) { return std::fmod(std::fmod(d, 360.0) + 360.0, 360.0); }

}

std::optional<double> downwindBearing(double fromDeg) {
    if (!std::isfinite(fromDeg)) {
        return std::nullopt;
    }
    return wrap(fromDeg + 180.0);
}

double coneHalfAngleDeg(double speedKmh) {
    const double s = std::max(0.0, speedKmh);
    return std::clamp(kHalfAngleMinDeg + kMeanderK / (s + kMeanderSoft), kHalfAngleMinDeg, kHalfAngleMaxDeg);
}

double coneReachM(double speedKmh) {
    const double s = std::max(0.0, speedKmh);
    const double rise = 1.0 - std::exp(-s / kReachScaleKmh);
    const double base = kReachMinM + (kReachMaxM - kReachMinM) * rise;
    const double loss = std::clamp((s - kMixingKmh) / 100.0, 0.0, kMixingMaxLoss);
    return base * (1.0 - loss);
}

std::optional<ScentCone> scentCone(double speedKmh, std::optional<double> directionFromDeg) {
    if (!std::isfinite(speedKmh) || speedKmh < 0.0) {
        return std::nullopt;
    }
    ScentCone c;
    c.bearingDeg = directionFromDeg ? downwindBearing(*directionFromDeg) : std::nullopt;
    c.reachM = coneReachM(speedKmh);
    if (speedKmh < kCalmKmh || !c.bearingDeg) {
        c.calm = true;
        c.ring = true;
        c.halfAngleDeg = 180.0;
        c.reachM = kReachMinM;
        c.fromDeg = 0.0;
        c.toDeg = 360.0;
        return c;
    }
    c.halfAngleDeg = coneHalfAngleDeg(speedKmh);
    c.ring = c.halfAngleDeg >= kHalfAngleMaxDeg;
    c.fromDeg = wrap(*c.bearingDeg - c.halfAngleDeg);
    c.toDeg = wrap(*c.bearingDeg + c.halfAngleDeg);
    return c;
}

std::string compassPoint(double deg) {
    static const std::array<const char*, 16> names{"N", "NNE", "NE", "ENE", "E", "ESE", "SE", "SSE",
                                                   "S", "SSW", "SW", "WSW", "W", "WNW", "NW", "NNW"};
    return names[static_cast<std::size_t>(std::lround(wrap(deg) / 22.5)) % 16];
}

std::string describeCone(const ScentCone& cone, double speedKmh, std::optional<double> directionFromDeg) {
    const std::string speed = std::to_string(std::lround(speedKmh)) + " km/h";
    if (cone.calm) {
        return "Calm (" + speed + ") — scent pools, no reliable direction";
    }
    return "From " + (directionFromDeg ? compassPoint(*directionFromDeg) : std::string("?")) + " " + speed +
           " · scent runs " + compassPoint(cone.bearingDeg.value_or(0.0)) + " " +
           std::to_string(std::lround(cone.reachM)) + " m · ±" + std::to_string(std::lround(cone.halfAngleDeg)) + "°";
}

Geometry coneGeometry(const ScentCone& cone, double lon, double lat) {
    if (cone.ring) {
        return Geometry::polygon(circle(lon, lat, cone.reachM, 72));
    }
    return Geometry::polygon(sector(lon, lat, cone.reachM, cone.fromDeg, cone.toDeg, 36));
}

Barb barbComposition(double knots) {
    Barb b;
    if (!std::isfinite(knots) || knots < kCalmKnots) {
        return b;
    }
    b.calm = false;
    int rounded = static_cast<int>(std::lround(knots / 5.0)) * 5;
    rounded = std::max(rounded, 5);
    b.rounded = rounded;
    int rest = rounded;
    b.pennants = rest / 50;
    rest -= b.pennants * 50;
    b.fulls = rest / 10;
    rest -= b.fulls * 10;
    b.halves = rest / 5;
    return b;
}

std::string windColour(double knots) {
    if (!std::isfinite(knots) || knots < 3.0) {
        return "#94a3b8";
    }
    if (knots < 12.0) {
        return "#38bdf8";
    }
    if (knots < 22.0) {
        return "#4ade80";
    }
    if (knots < 34.0) {
        return "#facc15";
    }
    if (knots < 48.0) {
        return "#fb923c";
    }
    return "#ef4444";
}

std::vector<GridPoint> windGrid(const Bounds& bounds, int max) {
    std::vector<GridPoint> out;
    if (!bounds.valid() || max < 1 || bounds.north <= bounds.south || bounds.east <= bounds.west) {
        return out;
    }
    const double aspect = (bounds.east - bounds.west) / (bounds.north - bounds.south);
    int cols = std::max(2, static_cast<int>(std::lround(std::sqrt(max * aspect))));
    int rows = std::max(2, max / cols);
    while (cols * rows > max && cols > 2) {
        --cols;
    }
    while (cols * rows > max && rows > 2) {
        --rows;
    }
    const double dx = (bounds.east - bounds.west) / cols;
    const double dy = (bounds.north - bounds.south) / rows;
    for (int r = 0; r < rows; ++r) {
        for (int c = 0; c < cols; ++c) {
            out.push_back(GridPoint{bounds.south + dy * (r + 0.5), bounds.west + dx * (c + 0.5)});
        }
    }
    return out;
}

}
