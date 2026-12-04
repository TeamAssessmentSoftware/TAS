// Great-circle distance.

#pragma once

namespace sa::geo {

// The Earth's radius in meters.
inline constexpr double kEarthRadiusM = 6371000.0;

// Great-circle distance between two lat/lon points, in meters.
double distanceMeters(double aLat, double aLon, double bLat, double bLon);

}  // namespace sa::geo
