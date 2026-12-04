#include "sa/terrain/ProfileText.h"

#include <cmath>
#include <cstddef>
#include <string>

#include "sa/js/Number.h"

namespace sa::terrain {
namespace {

constexpr double kFeetPerMetre = 3.28084;
constexpr double kMilesPerMetre = 0.000621371;

// Formats a grouped whole number.
std::string roundedGrouped(double value) {
    const double rounded = js::mathRound(value);
    const std::string digits = js::toFixed(std::abs(rounded), 0);
    std::string out = std::signbit(rounded) ? "-" : "";
    for (std::size_t i = 0; i < digits.size(); ++i) {
        if (i > 0 && (digits.size() - i) % 3 == 0) {
            out += ',';
        }
        out += digits[i];
    }
    return out;
}

}  // namespace

std::string elevationBoth(double metres, bool metresFirst) {
    const std::string feet = roundedGrouped(metres * kFeetPerMetre) + " ft";
    const std::string m = roundedGrouped(metres) + " m";
    return metresFirst ? m + " / " + feet : feet + " / " + m;
}

std::string distanceBoth(double metres, bool metricFirst) {
    const double miles = metres * kMilesPerMetre;
    const std::string imperial =
        miles >= 0.1 ? js::toFixed(miles, 2) + " mi" : roundedGrouped(metres * kFeetPerMetre) + " ft";
    const std::string metric =
        metres >= 1000.0 ? js::toFixed(metres / 1000.0, 2) + " km" : roundedGrouped(metres) + " m";
    return metricFirst ? metric + " / " + imperial : imperial + " / " + metric;
}

}  // namespace sa::terrain
