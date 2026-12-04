#include "sa/geo/Geodesy.h"

#include <algorithm>
#include <cmath>

namespace sa::geo {

namespace {
constexpr double kPi = 3.14159265358979323846;
double toRad(double deg) { return deg * kPi / 180.0; }
}  // namespace

double distanceMeters(double aLat, double aLon, double bLat, double bLon) {
    const double dLat = toRad(bLat - aLat);
    const double dLng = toRad(bLon - aLon);
    const double sinLat = std::sin(dLat / 2.0);
    const double sinLng = std::sin(dLng / 2.0);
    const double s = sinLat * sinLat +
                     std::cos(toRad(aLat)) * std::cos(toRad(bLat)) * sinLng * sinLng;
    return 2.0 * kEarthRadiusM * std::asin(std::min(1.0, std::sqrt(s)));
}

}  // namespace sa::geo
