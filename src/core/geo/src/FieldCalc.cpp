#include <sa/geo/FieldCalc.h>

#include <algorithm>
#include <cmath>
#include <utility>
#include <vector>

namespace sa::geo {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kRad = kPi / 180.0;
constexpr double kDayMs = 86400000.0;
constexpr double kJ1970 = 2440588.0;
constexpr double kJ2000 = 2451545.0;
constexpr double kE = kRad * 23.4397;

double toDays(double ms) { return ms / kDayMs - 0.5 + kJ1970 - kJ2000; }
double rightAscension(double l, double b) { return std::atan2(std::sin(l) * std::cos(kE) - std::tan(b) * std::sin(kE), std::cos(l)); }
double declination(double l, double b) { return std::asin(std::sin(b) * std::cos(kE) + std::cos(b) * std::sin(kE) * std::sin(l)); }
double altitude(double h, double phi, double dec) {
    return std::asin(std::sin(phi) * std::sin(dec) + std::cos(phi) * std::cos(dec) * std::cos(h));
}
double sidereal(double d, double lw) { return kRad * (280.16 + 360.9856235 * d) - lw; }

struct Coords {
    double ra;
    double dec;
    double dist;
};

Coords sunCoords(double d) {
    const double m = kRad * (357.5291 + 0.98560028 * d);
    const double c = kRad * (1.9148 * std::sin(m) + 0.02 * std::sin(2 * m) + 0.0003 * std::sin(3 * m));
    const double l = m + c + kRad * 102.9372 + kPi;
    return {rightAscension(l, 0), declination(l, 0), 0};
}

Coords moonCoords(double d) {
    const double l = kRad * (218.316 + 13.176396 * d);
    const double m = kRad * (134.963 + 13.064993 * d);
    const double f = kRad * (93.272 + 13.22935 * d);
    const double lon = l + kRad * 6.289 * std::sin(m);
    const double lat = kRad * 5.128 * std::sin(f);
    return {rightAscension(lon, lat), declination(lon, lat), 385001 - 20905 * std::cos(m)};
}

double moonAltitude(double ms, double lat, double lon) {
    const double d = toDays(ms);
    const Coords c = moonCoords(d);
    const double h = sidereal(d, kRad * -lon) - c.ra;
    double alt = altitude(h, kRad * lat, c.dec);
    alt += kRad * 0.017 / std::tan(alt + kRad * 10.26 / (alt + kRad * 5.1));
    return alt;
}

}

double munterHours(double distanceM, double ascentM, double descentM, double rateKmh) {
    if (!(rateKmh > 0)) return 0.0;
    const double km = std::max(0.0, distanceM) / 1000.0;
    const double climb = std::max(0.0, ascentM) + std::max(0.0, descentM);
    return (km + climb / 100.0) / rateKmh;
}

std::string formatHours(double hours) {
    if (!(hours > 0)) return "0 min";
    const long long total = std::llround(std::floor(hours * 60 + 0.5));
    if (total < 60) return std::to_string(std::max(1LL, total)) + " min";
    const long long h = total / 60;
    const long long m = total % 60;
    return m ? std::to_string(h) + " h " + std::to_string(m) + " min" : std::to_string(h) + " h";
}

MoonPhase moonIllumination(double whenMs) {
    const double d = toDays(whenMs);
    const Coords s = sunCoords(d);
    const Coords m = moonCoords(d);
    const double sdist = 149598000.0;
    const double phi = std::acos(std::sin(s.dec) * std::sin(m.dec) + std::cos(s.dec) * std::cos(m.dec) * std::cos(s.ra - m.ra));
    const double inc = std::atan2(sdist * std::sin(phi), m.dist - sdist * std::cos(phi));
    const double angle = std::atan2(std::cos(s.dec) * std::sin(s.ra - m.ra),
                                    std::sin(s.dec) * std::cos(m.dec) - std::cos(s.dec) * std::sin(m.dec) * std::cos(s.ra - m.ra));
    MoonPhase out;
    out.fraction = (1 + std::cos(inc)) / 2;
    out.phase = 0.5 + 0.5 * inc * (angle < 0 ? -1 : 1) / kPi;
    static const std::vector<std::pair<double, const char*>> kNames{
        {0.0625, "New moon"}, {0.1875, "Waxing crescent"}, {0.3125, "First quarter"}, {0.4375, "Waxing gibbous"},
        {0.5625, "Full moon"}, {0.6875, "Waning gibbous"}, {0.8125, "Last quarter"}, {0.9375, "Waning crescent"},
        {1.0001, "New moon"},
    };
    for (const auto& [limit, name] : kNames) {
        if (out.phase < limit) {
            out.name = name;
            break;
        }
    }
    return out;
}

MoonDay moonTimes(double lat, double lon, double dayStartMs) {
    const auto at = [dayStartMs](double hours) { return dayStartMs + hours * 3600000.0; };
    const double hc = 0.133 * kRad;
    double h0 = moonAltitude(dayStartMs, lat, lon) - hc;
    std::optional<double> rise;
    std::optional<double> set;
    double ye = 0;
    for (int i = 1; i <= 24; i += 2) {
        const double h1 = moonAltitude(at(i), lat, lon) - hc;
        const double h2 = moonAltitude(at(i + 1), lat, lon) - hc;
        const double a = (h0 + h2) / 2 - h1;
        const double b = (h2 - h0) / 2;
        const double xe = -b / (2 * a);
        ye = (a * xe + b) * xe + h1;
        const double dis = b * b - 4 * a * h1;
        int roots = 0;
        double x1 = 0;
        double x2 = 0;
        if (dis >= 0) {
            const double dx = std::sqrt(dis) / (std::abs(a) * 2);
            x1 = xe - dx;
            x2 = xe + dx;
            if (std::abs(x1) <= 1) roots++;
            if (std::abs(x2) <= 1) roots++;
            if (x1 < -1) x1 = x2;
        }
        if (roots == 1) {
            if (h0 < 0) rise = i + x1;
            else set = i + x1;
        } else if (roots == 2) {
            rise = i + (ye < 0 ? x2 : x1);
            set = i + (ye < 0 ? x1 : x2);
        }
        if (rise && set) break;
        h0 = h2;
    }
    MoonDay out;
    if (rise) out.riseMs = std::trunc(at(*rise));
    if (set) out.setMs = std::trunc(at(*set));
    out.alwaysUp = !rise && !set && ye > 0;
    out.alwaysDown = !rise && !set && ye <= 0;
    return out;
}

}
