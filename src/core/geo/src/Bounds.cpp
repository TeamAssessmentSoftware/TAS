#include "sa/geo/Bounds.h"

#include <cmath>

namespace sa::geo {

namespace {
// Reads one point.
double finiteOrZero(double v) { return std::isfinite(v) ? v : 0.0; }
}  // namespace

Bounds Bounds::fromPoints(std::span<const LatLng> points) {
    double minLat = INFINITY;
    double minLng = INFINITY;
    double maxLat = -INFINITY;
    double maxLng = -INFINITY;

    for (const LatLng& raw : points) {
        const double lat = finiteOrZero(raw.lat);
        const double lng = finiteOrZero(raw.lng);
        if (lat < minLat) minLat = lat;
        if (lat > maxLat) maxLat = lat;
        if (lng < minLng) minLng = lng;
        if (lng > maxLng) maxLng = lng;
    }

    Bounds b;
    if (!std::isfinite(minLat)) {
        b.south_ = b.north_ = b.west_ = b.east_ = 0.0;
    } else {
        b.south_ = minLat;
        b.north_ = maxLat;
        b.west_ = minLng;
        b.east_ = maxLng;
    }
    return b;
}

Bounds Bounds::pad(double ratio) const {
    const double dLat = (north_ - south_) * ratio;
    const double dLng = (east_ - west_) * ratio;
    const LatLng padded[2] = {{south_ - dLat, west_ - dLng}, {north_ + dLat, east_ + dLng}};
    return fromPoints(padded);
}

}  // namespace sa::geo
