// A figure on an elevation profile, in both units.

#pragma once

#include <string>

namespace sa::terrain {

// Formats a height in both units.
std::string elevationBoth(double metres, bool metresFirst);

// Formats a distance in both units.
std::string distanceBoth(double metres, bool metricFirst);

}  // namespace sa::terrain
