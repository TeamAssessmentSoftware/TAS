#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sa::nav {

struct LatLon {
    double lat = 0.0;
    double lon = 0.0;
};

double distanceM(LatLon a, LatLon b);
double bearingDeg(LatLon from, LatLon to);
LatLon destination(LatLon from, double bearingTrueDeg, double metres);
double normalize(double degrees);
std::string compassPoint(double bearingDeg);

enum class SpeedUnit { Mph, Kmph, Kts, Mps };
enum class AngleUnit { Degrees, Mils };
enum class NorthRef { Magnetic, True, Grid };

double toMps(double value, SpeedUnit unit);
double fromMps(double mps, SpeedUnit unit);
std::string speedLabel(SpeedUnit unit);
std::string speedName(SpeedUnit unit);
std::optional<SpeedUnit> speedUnitFrom(std::string_view name);

double gridConvergenceDeg(double lat, double lon);
double northOffsetDeg(NorthRef ref, double lat, double lon);
double toTrue(double value, AngleUnit unit, NorthRef ref, double lat, double lon);
double fromTrue(double trueDeg, AngleUnit unit, NorthRef ref, double lat, double lon);
std::string northSuffix(NorthRef ref);
std::string angleText(double trueDeg, AngleUnit unit, NorthRef ref, double lat, double lon);

LatLon deadReckon(LatLon start, double courseTrueDeg, double speedMps, double seconds);

struct Velocity {
    double speedMps = 0.0;
    double courseDeg = 0.0;
};

std::optional<Velocity> velocity(LatLon a, std::int64_t aMs, LatLon b, std::int64_t bMs);

struct Mover {
    LatLon at;
    std::optional<Velocity> velocity;
};

struct Reading {
    double rangeM = 0.0;
    double bearingTrueDeg = 0.0;
    std::optional<double> closingMps;
    std::optional<double> etaS;
    std::optional<LatLon> intercept;
    std::optional<double> interceptS;
    std::optional<double> targetFasterMps;
    bool lowSpeed = false;
};

inline constexpr double kLowSpeedMps = 0.5;

Reading bloodhound(const Mover& from, const Mover& to);

enum class EtaBand { Outer, Middle, Inner, LowSpeed };

EtaBand band(const Reading& reading, double outerMiddleS, double middleInnerS);
bool flashing(const Reading& reading, double thresholdS);
std::string etaText(std::optional<double> seconds);

struct Sighting {
    LatLon landmark;
    double bearingTrueDeg = 0.0;
};

struct Fix {
    LatLon at;
    double errorM = 0.0;
};

std::optional<Fix> resection(const std::vector<Sighting>& sightings);

struct Bullseye {
    std::string uid;
    std::string title;
    LatLon centre;
    double radiusM = 0.0;
    bool edgeToCenter = false;
    bool mils = false;
    bool hasRangeRings = true;
    bool rangeRingVisible = false;
    double ringDistM = 100.0;
    int ringNum = 1;
    std::string bullseyeUid;
    NorthRef bearingRef = NorthRef::Magnetic;
    std::string remarks;
    std::string colour = "#00FF00";
};

inline constexpr int kMaxRings = 25;
inline constexpr std::string_view kBullseyeType = "u-r-b-bullseye";

std::string bullseyeCot(const Bullseye& b, std::int64_t nowMs);
std::optional<Bullseye> parseBullseye(std::string_view xml);

struct Spoke {
    double trueDeg = 0.0;
    LatLon end;
    LatLon label;
    std::string text;
    bool north = false;
};

std::vector<Spoke> spokes(const Bullseye& b);
std::vector<std::vector<LatLon>> rings(const Bullseye& b, int segments = 72);
std::vector<LatLon> circle(LatLon centre, double radiusM, int segments = 72);
std::vector<LatLon> chevron(const Bullseye& b);

}  // namespace sa::nav
