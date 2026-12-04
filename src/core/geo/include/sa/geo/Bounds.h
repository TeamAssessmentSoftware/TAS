// A latitude and longitude box.

#pragma once

#include <array>
#include <span>

namespace sa::geo {

// A single geographic point.
struct LatLng {
    double lat;
    double lng;
};

// An axis-aligned lat/lon box.
class Bounds {
public:
    // Builds a box around points.
    static Bounds fromPoints(std::span<const LatLng> points);

    double south() const { return south_; }
    double north() const { return north_; }
    double west() const { return west_; }
    double east() const { return east_; }

    LatLng southWest() const { return {south_, west_}; }
    LatLng northEast() const { return {north_, east_}; }
    LatLng northWest() const { return {north_, west_}; }
    LatLng southEast() const { return {south_, east_}; }

    // The box's center.
    LatLng center() const { return {(south_ + north_) / 2.0, (west_ + east_) / 2.0}; }

    // Inclusive on every edge.
    bool contains(LatLng p) const {
        return p.lat >= south_ && p.lat <= north_ && p.lng >= west_ && p.lng <= east_;
    }

    // Grows the box by a ratio.
    Bounds pad(double ratio) const;

    // The box as an array.
    std::array<std::array<double, 2>, 2> toArray() const {
        return {{{south_, west_}, {north_, east_}}};
    }

private:
    double south_ = 0.0;
    double north_ = 0.0;
    double west_ = 0.0;
    double east_ = 0.0;
};

}  // namespace sa::geo
