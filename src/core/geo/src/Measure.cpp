#include "sa/geo/Measure.h"

#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <optional>
#include <numbers>
#include <string>

#include "sa/geo/Geodesy.h"
#include "sa/geo/Path.h"
#include "sa/js/Number.h"

namespace sa::geo {
namespace {

constexpr double kPi = std::numbers::pi;  // Math.PI, bit for bit

// formatDist's and formatAreaBoth's own literals.
constexpr double kMilesPerMetre = 0.000621371;
constexpr double kFeetPerMetre = 3.28084;
constexpr double kAcresPerSquareMetre = 0.000247105;

// Meters in a degree.
constexpr double kMetresPerDegree = 111320;

constexpr int kWmmN = 12;
using WmmTable = std::array<std::array<double, kWmmN + 1>, kWmmN + 1>;
constexpr double kWmmEpoch = 2025.0;
constexpr WmmTable kWmmG{{
    {0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {-29351.8, -1410.8, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {-2556.6, 2951.1, 1649.3, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {1361.0, -2404.1, 1243.8, 453.6, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {895.0, 799.5, 55.7, -281.1, 12.1, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {-233.2, 368.9, 187.2, -138.7, -142.0, 20.9, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {64.4, 63.8, 76.9, -115.7, -40.9, 14.9, -60.7, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {79.5, -77.0, -8.8, 59.3, 15.8, 2.5, -11.1, 14.2, 0.0, 0.0, 0.0, 0.0, 0.0},
    {23.2, 10.8, -17.5, 2.0, -21.7, 16.9, 15.0, -16.8, 0.9, 0.0, 0.0, 0.0, 0.0},
    {4.6, 7.8, 3.0, -0.2, -2.5, -13.1, 2.4, 8.6, -8.7, -12.9, 0.0, 0.0, 0.0},
    {-1.3, -6.4, 0.2, 2.0, -1.0, -0.6, -0.9, 1.5, 0.9, -2.7, -3.9, 0.0, 0.0},
    {2.9, -1.5, -2.5, 2.4, -0.6, -0.1, -0.6, -0.1, 1.1, -1.0, -0.2, 2.6, 0.0},
    {-2.0, -0.2, 0.3, 1.2, -1.3, 0.6, 0.6, 0.5, -0.1, -0.4, -0.2, -1.3, -0.7},
}};
constexpr WmmTable kWmmH{{
    {0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {0.0, 4545.4, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {0.0, -3133.6, -815.1, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {0.0, -56.6, 237.5, -549.5, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {0.0, 278.6, -133.9, 212.0, -375.6, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {0.0, 45.4, 220.2, -122.9, 43.0, 106.1, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {0.0, -18.4, 16.8, 48.8, -59.8, 10.9, 72.7, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {0.0, -48.9, -14.4, -1.0, 23.4, -7.4, -25.1, -2.3, 0.0, 0.0, 0.0, 0.0, 0.0},
    {0.0, 7.1, -12.6, 11.4, -9.7, 12.7, 0.7, -5.2, 3.9, 0.0, 0.0, 0.0, 0.0},
    {0.0, -24.8, 12.2, 8.3, -3.3, -5.2, 7.2, -0.6, 0.8, 10.0, 0.0, 0.0, 0.0},
    {0.0, 3.3, 0.0, 2.4, 5.3, -9.1, 0.4, -4.2, -3.8, 0.9, -9.1, 0.0, 0.0},
    {0.0, 0.0, 2.9, -0.6, 0.2, 0.5, -0.3, -1.2, -1.7, -2.9, -1.8, -2.3, 0.0},
    {0.0, -1.3, 0.7, 1.0, -1.4, 0.0, 0.6, -0.1, 0.8, 0.1, -1.0, 0.1, 0.2},
}};
constexpr WmmTable kWmmGDot{{
    {0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {12.0, 9.7, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {-11.6, -5.2, -8.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {-1.3, -4.2, 0.4, -15.6, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {-1.6, -2.4, -6.0, 5.6, -7.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {0.6, 1.4, 0.0, 0.6, 2.2, 0.9, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {-0.2, -0.4, 0.9, 1.2, -0.9, 0.3, 0.9, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {0.0, -0.1, -0.1, 0.5, -0.1, -0.8, -0.8, 0.8, 0.0, 0.0, 0.0, 0.0, 0.0},
    {-0.1, 0.2, 0.0, 0.5, -0.1, 0.3, 0.2, 0.0, 0.2, 0.0, 0.0, 0.0, 0.0},
    {0.0, -0.1, 0.1, 0.3, -0.3, 0.0, 0.3, -0.1, 0.1, -0.1, 0.0, 0.0, 0.0},
    {0.1, 0.0, 0.1, 0.1, 0.0, -0.3, 0.0, -0.1, -0.1, 0.0, 0.0, 0.0, 0.0},
    {0.0, 0.0, 0.0, 0.0, 0.0, -0.1, 0.0, 0.0, -0.1, -0.1, -0.1, -0.1, 0.0},
    {0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.1, 0.0, 0.0, 0.0, -0.1, 0.0, -0.1},
}};
constexpr WmmTable kWmmHDot{{
    {0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {0.0, -21.5, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {0.0, -27.7, -12.1, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {0.0, 4.0, -0.3, -4.1, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {0.0, -1.1, 4.1, 1.6, -4.4, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {0.0, -0.5, 2.2, 0.4, 1.7, 1.9, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {0.0, 0.3, -1.6, -0.4, 0.9, 0.7, 0.9, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0},
    {0.0, 0.6, 0.5, -0.8, 0.0, -1.0, 0.6, -0.2, 0.0, 0.0, 0.0, 0.0, 0.0},
    {0.0, -0.2, 0.5, -0.4, 0.4, -0.5, -0.6, 0.3, 0.2, 0.0, 0.0, 0.0, 0.0},
    {0.0, -0.3, 0.3, -0.3, 0.3, 0.2, -0.1, -0.2, 0.4, 0.1, 0.0, 0.0, 0.0},
    {0.0, 0.0, 0.0, -0.2, 0.1, -0.1, 0.1, 0.0, -0.1, 0.2, 0.0, 0.0, 0.0},
    {0.0, 0.0, 0.1, 0.0, 0.1, 0.0, 0.0, 0.1, 0.0, 0.0, 0.0, 0.0, 0.0},
    {0.0, 0.0, 0.0, -0.1, 0.1, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, 0.0, -0.1},
}};

std::optional<double> gDeclinationYear;

double currentDecimalYear() {
    using namespace std::chrono;
    const auto now = system_clock::now();
    const year_month_day ymd{floor<days>(now)};
    const int y = static_cast<int>(ymd.year());
    const auto start = sys_days{year{y} / January / 1};
    const auto next = sys_days{year{y + 1} / January / 1};
    const double span = duration<double>(next - start).count();
    return y + duration<double>(now - start).count() / span;
}

double wmmDeclination(double decimalYear, double latitude, double longitude) {
    constexpr double a = 6378.137;
    constexpr double b = 6356.7523142;
    constexpr double r0 = 6371.2;
    constexpr std::size_t n_max = static_cast<std::size_t>(kWmmN);
    const double t = decimalYear - kWmmEpoch;
    WmmTable g{};
    WmmTable h{};
    for (std::size_t n = 1; n <= n_max; n++) {
        for (std::size_t m = 0; m <= n; m++) {
            g[n][m] = kWmmG[n][m] + t * kWmmGDot[n][m];
            h[n][m] = kWmmH[n][m] + t * kWmmHDot[n][m];
        }
    }
    const double latRad = latitude * kPi / 180;
    const double lonRad = longitude * kPi / 180;
    const double sinLat = std::sin(latRad);
    const double cosLat = std::cos(latRad);
    const double theta = std::atan2(cosLat * a * a, sinLat * b * b);
    const double r = std::sqrt((a * a * a * a - (a * a * a * a - b * b * b * b) * sinLat * sinLat) /
                               (a * a - (a * a - b * b) * sinLat * sinLat));
    const double c = std::cos(theta);
    const double s = std::sin(theta);
    const double invS = 1 / (s + (s == 0 ? 1e-8 : 0));

    WmmTable P{};
    WmmTable DP{};
    P[0][0] = 1.0;
    P[1][1] = s;
    DP[1][1] = c;
    P[1][0] = c;
    DP[1][0] = -s;
    for (std::size_t n = 2; n <= n_max; n++) {
        const double nd = static_cast<double>(n);
        const double root = std::sqrt((2.0 * nd - 1) / (2.0 * nd));
        P[n][n] = P[n - 1][n - 1] * s * root;
        DP[n][n] = (DP[n - 1][n - 1] * s + P[n - 1][n - 1] * c) * root;
    }
    for (std::size_t m = 0; m <= n_max; m++) {
        const double md = static_cast<double>(m);
        for (std::size_t n = (m + 1 > 2 ? m + 1 : 2); n <= n_max; n++) {
            const double nd = static_cast<double>(n);
            const double r1 = std::sqrt((nd - 1) * (nd - 1) - md * md);
            const double r2 = 1.0 / std::sqrt(nd * nd - md * md);
            P[n][m] = (P[n - 1][m] * c * (2 * nd - 1) - P[n - 2][m] * r1) * r2;
            DP[n][m] = ((DP[n - 1][m] * c - P[n - 1][m] * s) * (2 * nd - 1) - DP[n - 2][m] * r1) * r2;
        }
    }
    std::array<double, kWmmN + 1> sm{};
    std::array<double, kWmmN + 1> cm{};
    for (std::size_t m = 0; m <= n_max; m++) {
        sm[m] = std::sin(static_cast<double>(m) * lonRad);
        cm[m] = std::cos(static_cast<double>(m) * lonRad);
    }
    double br = 0.0;
    double bTheta = 0.0;
    double bPhi = 0.0;
    const double fn0 = r0 / r;
    double fn = fn0 * fn0;
    for (std::size_t n = 1; n <= n_max; n++) {
        double c1n = 0;
        double c2n = 0;
        double c3n = 0;
        for (std::size_t m = 0; m <= n; m++) {
            const double tmp = g[n][m] * cm[m] + h[n][m] * sm[m];
            c1n += tmp * P[n][m];
            c2n += tmp * DP[n][m];
            c3n += static_cast<double>(m) * (g[n][m] * sm[m] - h[n][m] * cm[m]) * P[n][m];
        }
        fn *= fn0;
        br += static_cast<double>(n + 1) * c1n * fn;
        bTheta -= c2n * fn;
        bPhi += c3n * fn * invS;
    }
    const double psi = theta - (kPi / 2 - latRad);
    const double x = -bTheta * std::cos(psi) - br * std::sin(psi);
    const double y = bPhi;
    if (x == 0.0 && y == 0.0) {
        return 0.0;
    }
    return std::atan2(y, x) * 180 / kPi;
}

// Rounds to a whole number.
std::string roundedText(double x) { return js::numberToString(js::mathRound(x)); }

// Wraps into 0 to 360.
double wrap360(double x) { return std::fmod(x + 360, 360); }

}  // namespace

double initialBearingDeg(LatLng from, LatLng to) {
    const double lat1 = from.lat * kPi / 180;
    const double lat2 = to.lat * kPi / 180;
    const double dLng = (to.lng - from.lng) * kPi / 180;
    const double y = std::sin(dLng) * std::cos(lat2);
    const double x = std::cos(lat1) * std::sin(lat2) - std::sin(lat1) * std::cos(lat2) * std::cos(dLng);
    return wrap360(std::atan2(y, x) * 180 / kPi);
}

double ringAreaSqM(std::span<const LatLng> ring) {
    const std::size_t n = ring.size();
    if (n < 3) {
        return 0.0;
    }
    double area = 0;
    for (std::size_t i = 0, j = n - 1; i < n; j = i++) {
        area += (ring[j].lng - ring[i].lng) * (ring[j].lat + ring[i].lat);
    }
    double latSum = 0;
    for (const LatLng& p : ring) {
        latSum += p.lat;
    }
    const double avgLat = latSum / static_cast<double>(n);
    return std::abs(area) * 0.5 * kMetresPerDegree * kMetresPerDegree * std::cos(avgLat * kPi / 180);
}

double declinationDegAt(double lat, double lon, double decimalYear) {
    if (!std::isfinite(lat) || !std::isfinite(lon)) {
        return 0.0;
    }
    const double dec = wmmDeclination(decimalYear, lat, lon);
    return js::mathRound(js::mathRound(dec * 100) / 100 * 10) / 10;
}

double declinationDeg(double lat, double lon) {
    return declinationDegAt(lat, lon, gDeclinationYear ? *gDeclinationYear : currentDecimalYear());
}

void setDeclinationYearForTesting(std::optional<double> decimalYear) { gDeclinationYear = decimalYear; }

std::string formatDistance(double metres, bool metric) {
    if (metric) {
        return metres >= 1000 ? js::toFixed(metres / 1000, 2) + " km" : roundedText(metres) + " m";
    }
    const double mi = metres * kMilesPerMetre;
    const double ft = metres * kFeetPerMetre;
    return mi >= 0.1 ? js::toFixed(mi, 2) + " mi" : roundedText(ft) + " ft";
}

std::string formatArea(double squareMetres, bool metric) {
    if (metric) {
        return js::toFixed(squareMetres / 1000000, 3) + " km²";
    }
    return js::toFixed(squareMetres * kAcresPerSquareMetre, 1) + " ac";
}

std::string formatAreaBoth(double squareMetres) {
    const std::string acres = js::toFixed(squareMetres * kAcresPerSquareMetre, 1);
    const std::string km2 = js::toFixed(squareMetres / 1000000, 4);
    return "Area: " + acres + " ac  (" + km2 + " km²)";
}

std::string bearingReadout(LatLng from, LatLng to, double declinationDegrees, bool metric) {
    const double brng = initialBearingDeg(from, to);
    const double dist = distanceMeters(from.lat, from.lng, to.lat, to.lng);
    const double mag = wrap360(brng - declinationDegrees);
    return "True bearing: " + js::toFixed(brng, 1) + "°  |  Magnetic: " + js::toFixed(mag, 1) +
           "°\nDistance: " + formatDistance(dist, metric);
}

std::optional<std::string> legStatus(std::span<const LatLng> points, LatLng pointer, bool metric) {
    if (points.empty()) {
        return std::nullopt;
    }
    const LatLng& last = points.back();
    const double seg = distanceMeters(last.lat, last.lng, pointer.lat, pointer.lng);
    const double total = pathLengthMeters(points);
    const double brng = initialBearingDeg(last, pointer);
    const double mag = wrap360(brng - declinationDeg(last.lat, last.lng));
    return "Seg: " + formatDistance(seg, metric) + "  Total: " + formatDistance(total + seg, metric) +
           "  TN: " + js::toFixed(brng, 0) + "°  MN: " + js::toFixed(mag, 0) + "°";
}

std::size_t MeasureSession::minimumPoints(MeasureTool tool) { return tool == MeasureTool::Area ? 3 : 2; }

MeasureSession MeasureSession::start(MeasureTool next) {
    MeasureSession session;
    session.tool = next;
    return session;
}

MeasureSession MeasureSession::tap(LatLng at) const {
    if (!armed()) {
        return *this;
    }
    MeasureSession next = *this;
    next.points.push_back(at);
    next.settled = *tool == MeasureTool::Bearing && next.points.size() == 2;
    return next;
}

MeasureSession MeasureSession::undo() const {
    if (!canUndo()) {
        return *this;
    }
    MeasureSession next = *this;
    next.points.pop_back();
    return next;
}

MeasureSession MeasureSession::finish() const {
    if (!canFinish()) {
        return *this;
    }
    MeasureSession next = *this;
    next.settled = true;
    return next;
}

std::optional<std::string> MeasureSession::readout(bool metric) const {
    if (!tool) {
        return std::nullopt;
    }
    switch (*tool) {
        case MeasureTool::Bearing:
            if (points.size() < 2) {
                return std::nullopt;
            }
            return bearingReadout(points[0], points[1], declinationDeg(points[0].lat, points[0].lng), metric);
        case MeasureTool::Distance:
            // There is nothing to show under two points.
            if (points.size() < 2) {
                return std::nullopt;
            }
            return std::string(settled ? "Total distance: " : "Distance: ") +
                   formatDistance(pathLengthMeters(points), metric);
        case MeasureTool::Area:
            if (points.size() < 3) {
                return std::nullopt;
            }
            return formatAreaBoth(ringAreaSqM(points));
        case MeasureTool::Profile:
            return std::nullopt;
    }
    return std::nullopt;
}

std::string MeasureSession::prompt() const {
    if (!armed()) {
        return {};
    }
    const std::size_t n = points.size();
    if (*tool == MeasureTool::Bearing) {
        return n == 0 ? "Click the start point for the bearing line" : "Now click the second point";
    }
    const std::string label = *tool == MeasureTool::Area      ? "area"
                              : *tool == MeasureTool::Profile ? "profile"
                                                              : "measurement";
    if (n == 0) {
        return "Click to add points · Double-click to finish the " + label;
    }
    const std::size_t need = minimumPoints(*tool);
    const std::string noun = std::to_string(n) + (n == 1 ? " point" : " points");
    if (n < need) {
        return noun + " — " + std::to_string(need - n) + " more for " + (label == "area" ? "an " : "a ") + label;
    }
    return noun + " — double-click or Done to finish the " + label;
}

}  // namespace sa::geo
