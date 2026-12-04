#include "sa/geo/Sun.h"

#include <cmath>
#include <numbers>
#include <string>

#include "sa/js/Number.h"

namespace sa::geo {
namespace {

// Sun position constants.
constexpr double kRad = std::numbers::pi / 180.0;
constexpr double kDayMs = 86400000.0;
constexpr double kJ1970 = 2440588.0;
constexpr double kJ2000 = 2451545.0;
constexpr double kJ0 = 0.0009;

// Days since J2000.
double toDays(double ms) { return (ms / kDayMs - 0.5 + kJ1970) - kJ2000; }

// Converts a Julian day to a time.
double fromJulian(double j) { return std::trunc((j + 0.5 - kJ1970) * kDayMs); }

struct RiseSet {
    std::optional<double> rise;
    std::optional<double> set;
};

}  // namespace

SunTimes sunTimes(double lat, double lon, double whenMs) {
    const double lw = kRad * -lon;
    const double phi = kRad * lat;
    // A Date holds whole milliseconds, and so does the moment it is asked about.
    const double d = toDays(std::trunc(whenMs));
    const double n = js::mathRound(d - kJ0 - lw / (2 * std::numbers::pi));
    const double ds = kJ0 + lw / (2 * std::numbers::pi) + n;  // The approximate solar noon.
    const double m = kRad * (357.5291 + 0.98560028 * ds);      // the solar mean anomaly
    const double l = m + kRad * (1.9148 * std::sin(m) + 0.02 * std::sin(2 * m) + 0.0003 * std::sin(3 * m)) +
                     kRad * 102.9372 + std::numbers::pi;
    const double dec = std::asin(std::sin(kRad * 23.4397) * std::sin(l));
    const double jNoon = kJ2000 + ds + 0.0053 * std::sin(m) - 0.0069 * std::sin(2 * l);

    // When the sun is `hDeg` above the horizon, rising and setting.
    const auto at = [&](double hDeg) -> RiseSet {
        const double h = hDeg * kRad;
        const double w = std::acos((std::sin(h) - std::sin(phi) * std::sin(dec)) / (std::cos(phi) * std::cos(dec)));
        if (std::isnan(w)) {
            return {};
        }
        const double a = kJ0 + (w + lw) / (2 * std::numbers::pi) + n;
        const double jSet = kJ2000 + a + 0.0053 * std::sin(m) - 0.0069 * std::sin(2 * l);
        return {fromJulian(jNoon - (jSet - jNoon)), fromJulian(jSet)};
    };
    const RiseSet sun = at(-0.833);
    const RiseSet civil = at(-6.0);

    SunTimes out;
    out.sunriseMs = sun.rise;
    out.sunsetMs = sun.set;
    out.dawnMs = civil.rise;
    out.duskMs = civil.set;
    out.solarNoonMs = fromJulian(jNoon);
    return out;
}

std::string formatDuration(double ms) {
    if (!(ms > 0)) {
        return "0m";
    }
    const double hours = std::floor(ms / 3600000.0);
    const double minutes = js::mathRound(std::fmod(ms, 3600000.0) / 60000.0);
    const auto whole = [](double v) { return std::to_string(static_cast<long long>(v)); };
    return hours != 0.0 ? whole(hours) + "h " + whole(minutes) + "m" : whole(minutes) + "m";
}

}  // namespace sa::geo
