#pragma once

#include <optional>
#include <string>
#include <vector>

#include "sa/gis/Feature.h"

namespace sa::gis {

inline constexpr double kCalmKmh = 3.0;
inline constexpr double kHalfAngleMinDeg = 14.0;
inline constexpr double kHalfAngleMaxDeg = 75.0;
inline constexpr double kMeanderK = 70.0;
inline constexpr double kMeanderSoft = 2.5;
inline constexpr double kReachMinM = 75.0;
inline constexpr double kReachMaxM = 450.0;
inline constexpr double kReachScaleKmh = 6.0;
inline constexpr double kMixingKmh = 30.0;
inline constexpr double kMixingMaxLoss = 0.35;

struct ScentCone {
    bool calm = false;
    bool ring = false;
    std::optional<double> bearingDeg;
    double halfAngleDeg = 0.0;
    double reachM = 0.0;
    double fromDeg = 0.0;
    double toDeg = 0.0;
};

std::optional<double> downwindBearing(double fromDeg);
double coneHalfAngleDeg(double speedKmh);
double coneReachM(double speedKmh);
std::optional<ScentCone> scentCone(double speedKmh, std::optional<double> directionFromDeg);
std::string compassPoint(double deg);
std::string describeCone(const ScentCone& cone, double speedKmh, std::optional<double> directionFromDeg);
Geometry coneGeometry(const ScentCone& cone, double lon, double lat);

inline constexpr double kCalmKnots = 3.0;

struct Barb {
    bool calm = true;
    int pennants = 0;
    int fulls = 0;
    int halves = 0;
    int rounded = 0;
};

Barb barbComposition(double knots);
std::string windColour(double knots);

struct GridPoint {
    double lat = 0.0;
    double lon = 0.0;
};

std::vector<GridPoint> windGrid(const Bounds& bounds, int max);

}
