#include "sa/geo/Utm.h"

#include <array>
#include <cmath>
#include <string_view>

namespace sa::geo {
namespace {

constexpr double kA = 6378137.0;
constexpr double kF = 1.0 / 298.257223563;
constexpr double kK0 = 0.9996;

constexpr std::array<std::string_view, 3> kCols = {"ABCDEFGH", "JKLMNPQR", "STUVWXYZ"};
constexpr std::string_view kRows = "ABCDEFGHJKLMNPQRSTUV";
constexpr std::string_view kBands = "CDEFGHJKLMNPQRSTUVWX";

// Rounds halves up.
std::int64_t jsRound(double v) { return static_cast<std::int64_t>(std::floor(v + 0.5)); }

// Pads an integer with zeros.
std::string pad(std::int64_t v, std::size_t width) {
    std::string s = std::to_string(v);
    return s.size() >= width ? s : std::string(width - s.size(), '0') + s;
}

constexpr double kPi = 3.14159265358979323846;

}  // namespace

double wrapLongitude(double lon) {
    return std::fmod(std::fmod(lon + 180.0, 360.0) + 360.0, 360.0) - 180.0;
}

int zoneFor(double lat, double lon) {
    const double wrapped = wrapLongitude(lon);
    int zone = static_cast<int>(std::floor((wrapped + 180.0) / 6.0)) + 1;
    if (zone > 60) zone = 60;  // exactly +180 after wrapping
    if (zone < 1) zone = 1;

    // Zone 32 is wider in southwest Norway.
    if (lat >= 56 && lat < 64 && wrapped >= 3 && wrapped < 12) return 32;

    // Svalbard skips zones 32, 34 and 36.
    if (lat >= 72 && lat < 84) {
        if (wrapped >= 0 && wrapped < 9) return 31;
        if (wrapped >= 9 && wrapped < 21) return 33;
        if (wrapped >= 21 && wrapped < 33) return 35;
        if (wrapped >= 33 && wrapped < 42) return 37;
    }
    return zone;
}

char bandFor(double lat) {
    if (lat < -80 || lat >= 84) return 'Z';
    const int idx = std::min(19, static_cast<int>(std::floor((lat + 80.0) / 8.0)));
    return kBands[static_cast<std::size_t>(idx)];
}

std::pair<double, double> projectInto(double lat, double lon, int zone) {
    const double b = kA * (1 - kF);
    const double e2 = 1 - (b * b) / (kA * kA);
    const double latR = lat * kPi / 180.0;
    const double lonR = lon * kPi / 180.0;
    const double lon0 = ((zone - 1) * 6 - 180 + 3) * kPi / 180.0;

    const double n = kA / std::sqrt(1 - e2 * std::pow(std::sin(latR), 2));
    const double t = std::pow(std::tan(latR), 2);
    const double c = (e2 / (1 - e2)) * std::pow(std::cos(latR), 2);
    const double aa = std::cos(latR) * (lonR - lon0);
    const double ep2 = e2 / (1 - e2);

    const double m =
        kA * ((1 - e2 / 4 - 3 * std::pow(e2, 2) / 64 - 5 * std::pow(e2, 3) / 256) * latR -
              (3 * e2 / 8 + 3 * std::pow(e2, 2) / 32 + 45 * std::pow(e2, 3) / 1024) * std::sin(2 * latR) +
              (15 * std::pow(e2, 2) / 256 + 45 * std::pow(e2, 3) / 1024) * std::sin(4 * latR) -
              (35 * std::pow(e2, 3) / 3072) * std::sin(6 * latR));

    const double x =
        kK0 * (n * (aa + ((1 - t + c) * std::pow(aa, 3)) / 6 +
                    ((5 - 18 * t + t * t + 72 * c - 58 * ep2) * std::pow(aa, 5)) / 120)) +
        500000.0;

    double y = kK0 * (m + n * std::tan(latR) *
                              (std::pow(aa, 2) / 2 +
                               ((5 - t + 9 * c + 4 * c * c) * std::pow(aa, 4)) / 24 +
                               ((61 - 58 * t + t * t + 600 * c - 330 * ep2) * std::pow(aa, 6)) / 720));
    if (lat < 0) y += 10000000.0;

    return {x, y};
}

UtmComponents components(double lat, double lon) {
    const double wrappedLon = wrapLongitude(lon);
    const int zone = zoneFor(lat, wrappedLon);
    const char band = bandFor(lat);
    const auto [x, y] = projectInto(lat, wrappedLon, zone);
    return UtmComponents{zone, band, jsRound(x), jsRound(y)};
}

std::string toUtmString(double lat, double lon) {
    const UtmComponents c = components(lat, lon);
    return std::to_string(c.zone) + c.band + " " + std::to_string(c.easting) + "E " +
           std::to_string(c.northing) + "N";
}

std::string toMgrs(double lat, double lon) {
    const UtmComponents c = components(lat, lon);
    const int colIdx = static_cast<int>(std::floor(static_cast<double>(c.easting) / 100000.0)) - 1;
    const std::string_view cols = kCols[static_cast<std::size_t>((c.zone - 1) % 3)];
    int rowIdx = static_cast<int>(std::floor(static_cast<double>(c.northing) / 100000.0)) % 20;
    if (c.zone % 2 == 0) rowIdx = (rowIdx + 5) % 20;  // even zones offset by 5 rows

    if (colIdx < 0 || colIdx >= static_cast<int>(cols.size()) || rowIdx < 0 ||
        rowIdx >= static_cast<int>(kRows.size())) {
        return toUtmString(lat, lon);
    }

    return std::to_string(c.zone) + c.band + cols[static_cast<std::size_t>(colIdx)] +
           kRows[static_cast<std::size_t>(rowIdx)] + " " + pad(c.easting % 100000, 5) + " " +
           pad(c.northing % 100000, 5);
}

LatLon toLatLon(int zone, bool isNorth, double easting, double northing) {
    const double e2 = kF * (2 - kF);
    const double e1 = (1 - std::sqrt(1 - e2)) / (1 + std::sqrt(1 - e2));
    const double x = easting - 500000.0;
    double y = northing;
    if (!isNorth) y -= 10000000.0;

    const double m = y / kK0;
    const double mu = m / (kA * (1 - e2 / 4 - 3 * e2 * e2 / 64 - 5 * std::pow(e2, 3) / 256));
    const double phi1 = mu + (3 * e1 / 2 - 27 * std::pow(e1, 3) / 32) * std::sin(2 * mu) +
                        (21 * e1 * e1 / 16 - 55 * std::pow(e1, 4) / 32) * std::sin(4 * mu) +
                        (151 * std::pow(e1, 3) / 96) * std::sin(6 * mu);

    const double ep2 = e2 / (1 - e2);
    const double c1 = ep2 * std::pow(std::cos(phi1), 2);
    const double t1 = std::pow(std::tan(phi1), 2);
    const double n1 = kA / std::sqrt(1 - e2 * std::pow(std::sin(phi1), 2));
    const double r1 = (kA * (1 - e2)) / std::pow(1 - e2 * std::pow(std::sin(phi1), 2), 1.5);
    const double d = x / (n1 * kK0);

    const double lat =
        phi1 - ((n1 * std::tan(phi1)) / r1) *
                   ((d * d) / 2 -
                    ((5 + 3 * t1 + 10 * c1 - 4 * c1 * c1 - 9 * ep2) * std::pow(d, 4)) / 24 +
                    ((61 + 90 * t1 + 298 * c1 + 45 * t1 * t1 - 252 * ep2 - 3 * c1 * c1) * std::pow(d, 6)) /
                        720);

    const double lon0 = ((zone - 1) * 6 - 180 + 3) * kPi / 180.0;
    const double lon = lon0 + (d - ((1 + 2 * t1 + c1) * std::pow(d, 3)) / 6 +
                               ((5 - 2 * c1 + 28 * t1 - 3 * c1 * c1 + 8 * ep2 + 24 * t1 * t1) *
                                std::pow(d, 5)) /
                                   120) /
                                  std::cos(phi1);

    return LatLon{lat * 180.0 / kPi, lon * 180.0 / kPi};
}

bool isInsideUtm(double lat) { return std::abs(lat) < 84 && lat >= -80; }

}  // namespace sa::geo
