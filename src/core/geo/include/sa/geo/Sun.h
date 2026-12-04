// Sunrise, sunset, civil twilight and solar noon.

#pragma once

#include <optional>
#include <string>

namespace sa::geo {

// Milliseconds since the epoch, UTC.
struct SunTimes {
    std::optional<double> sunriseMs;  // empty where the sun does not rise that day
    std::optional<double> sunsetMs;
    std::optional<double> dawnMs;     // The sun 6 degrees below the horizon.
    std::optional<double> duskMs;
    double solarNoonMs = 0.0;

    // Neither a sunrise nor a sunset.
    bool polar() const { return !sunriseMs && !sunsetMs; }
};

// The sun's times on the day around `whenMs` at a place.
SunTimes sunTimes(double lat, double lon, double whenMs);

// Formats a length of time.
std::string formatDuration(double ms);

}  // namespace sa::geo
