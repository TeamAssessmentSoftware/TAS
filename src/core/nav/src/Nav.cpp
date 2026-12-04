#include "sa/nav/Nav.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>

#include "sa/geo/Measure.h"
#include "sa/tak/Event.h"
#include "sa/js/Number.h"

namespace sa::nav {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kRad = kPi / 180.0;
constexpr double kEarthM = 6371008.8;
constexpr double kMilsPerCircle = 6400.0;
constexpr std::int64_t kBullseyeStaleMs = 24LL * 3600 * 1000;

std::string fixed(double value, int places) {
    std::array<char, 64> buf{};
    std::snprintf(buf.data(), buf.size(), "%.*f", places, value);
    return buf.data();
}

std::string flag(bool on) { return on ? "true" : "false"; }

bool flagOf(const tak::Node& n, std::string_view key, bool fallback) {
    const std::string v = n.attrOr(key);
    if (v.empty()) {
        return fallback;
    }
    return v == "true" || v == "1" || v == "True";
}

double numberOf(const tak::Node& n, std::string_view key, double fallback) {
    const std::string v = n.attrOr(key);
    double out = fallback;
    if (!v.empty()) {
        const auto r = sa::js::decimalFromChars(v.data(), v.data() + v.size(), out);
        if (r.ec != std::errc() || !std::isfinite(out)) {
            out = fallback;
        }
    }
    return out;
}

struct Local {
    double x = 0.0;
    double y = 0.0;
};

Local project(LatLon origin, LatLon p) {
    return Local{(p.lon - origin.lon) * kRad * kEarthM * std::cos(origin.lat * kRad), (p.lat - origin.lat) * kRad * kEarthM};
}

LatLon unproject(LatLon origin, Local p) {
    return LatLon{origin.lat + p.y / kEarthM / kRad, origin.lon + p.x / (kEarthM * std::cos(origin.lat * kRad)) / kRad};
}

Local unit(double bearing) { return Local{std::sin(bearing * kRad), std::cos(bearing * kRad)}; }

}  // namespace

double distanceM(LatLon a, LatLon b) {
    const double dLat = (b.lat - a.lat) * kRad;
    const double dLon = (b.lon - a.lon) * kRad;
    const double h = std::sin(dLat / 2) * std::sin(dLat / 2) +
                     std::cos(a.lat * kRad) * std::cos(b.lat * kRad) * std::sin(dLon / 2) * std::sin(dLon / 2);
    return 2 * kEarthM * std::asin(std::min(1.0, std::sqrt(h)));
}

double bearingDeg(LatLon from, LatLon to) {
    const double phi1 = from.lat * kRad;
    const double phi2 = to.lat * kRad;
    const double dLon = (to.lon - from.lon) * kRad;
    const double y = std::sin(dLon) * std::cos(phi2);
    const double x = std::cos(phi1) * std::sin(phi2) - std::sin(phi1) * std::cos(phi2) * std::cos(dLon);
    return normalize(std::atan2(y, x) / kRad);
}

LatLon destination(LatLon from, double bearingTrueDeg, double metres) {
    const double delta = metres / kEarthM;
    const double theta = bearingTrueDeg * kRad;
    const double phi1 = from.lat * kRad;
    const double lambda1 = from.lon * kRad;
    const double phi2 = std::asin(std::sin(phi1) * std::cos(delta) + std::cos(phi1) * std::sin(delta) * std::cos(theta));
    const double lambda2 =
        lambda1 + std::atan2(std::sin(theta) * std::sin(delta) * std::cos(phi1), std::cos(delta) - std::sin(phi1) * std::sin(phi2));
    double lon = lambda2 / kRad;
    lon = std::fmod(lon + 540.0, 360.0) - 180.0;
    return LatLon{phi2 / kRad, lon};
}

double normalize(double degrees) {
    double d = std::fmod(degrees, 360.0);
    if (d < 0.0) {
        d += 360.0;
    }
    return d >= 360.0 ? 0.0 : d;
}

std::string compassPoint(double bearing) {
    static constexpr std::array<const char*, 16> kPoints{"N", "NNE", "NE", "ENE", "E", "ESE", "SE", "SSE",
                                                         "S", "SSW", "SW", "WSW", "W", "WNW", "NW", "NNW"};
    const auto index = static_cast<std::size_t>(std::lround(normalize(bearing) / 22.5)) % kPoints.size();
    return kPoints[index];
}

double toMps(double value, SpeedUnit unit) {
    switch (unit) {
        case SpeedUnit::Mph: return value * 0.44704;
        case SpeedUnit::Kmph: return value / 3.6;
        case SpeedUnit::Kts: return value * 1852.0 / 3600.0;
        case SpeedUnit::Mps: return value;
    }
    return value;
}

double fromMps(double mps, SpeedUnit unit) {
    switch (unit) {
        case SpeedUnit::Mph: return mps / 0.44704;
        case SpeedUnit::Kmph: return mps * 3.6;
        case SpeedUnit::Kts: return mps * 3600.0 / 1852.0;
        case SpeedUnit::Mps: return mps;
    }
    return mps;
}

std::string speedLabel(SpeedUnit unit) {
    switch (unit) {
        case SpeedUnit::Mph: return "Mph";
        case SpeedUnit::Kmph: return "Kmph";
        case SpeedUnit::Kts: return "Kts";
        case SpeedUnit::Mps: return "Mps";
    }
    return {};
}

std::string speedName(SpeedUnit unit) {
    switch (unit) {
        case SpeedUnit::Mph: return "mph";
        case SpeedUnit::Kmph: return "kmph";
        case SpeedUnit::Kts: return "kts";
        case SpeedUnit::Mps: return "mps";
    }
    return {};
}

std::optional<SpeedUnit> speedUnitFrom(std::string_view name) {
    for (const SpeedUnit u : {SpeedUnit::Mph, SpeedUnit::Kmph, SpeedUnit::Kts, SpeedUnit::Mps}) {
        if (speedName(u) == name || speedLabel(u) == name) {
            return u;
        }
    }
    return std::nullopt;
}

double gridConvergenceDeg(double lat, double lon) {
    const double zone = std::floor((lon + 180.0) / 6.0) + 1.0;
    const double centralMeridian = (zone - 1.0) * 6.0 - 180.0 + 3.0;
    return std::atan(std::tan((lon - centralMeridian) * kRad) * std::sin(lat * kRad)) / kRad;
}

double northOffsetDeg(NorthRef ref, double lat, double lon) {
    switch (ref) {
        case NorthRef::Magnetic: return geo::declinationDeg(lat, lon);
        case NorthRef::Grid: return gridConvergenceDeg(lat, lon);
        case NorthRef::True: return 0.0;
    }
    return 0.0;
}

double toTrue(double value, AngleUnit unit, NorthRef ref, double lat, double lon) {
    const double degrees = unit == AngleUnit::Mils ? value * 360.0 / kMilsPerCircle : value;
    return normalize(degrees + northOffsetDeg(ref, lat, lon));
}

double fromTrue(double trueDeg, AngleUnit unit, NorthRef ref, double lat, double lon) {
    const double degrees = normalize(trueDeg - northOffsetDeg(ref, lat, lon));
    return unit == AngleUnit::Mils ? degrees * kMilsPerCircle / 360.0 : degrees;
}

std::string northSuffix(NorthRef ref) {
    switch (ref) {
        case NorthRef::Magnetic: return "M";
        case NorthRef::True: return "T";
        case NorthRef::Grid: return "G";
    }
    return {};
}

std::string angleText(double trueDeg, AngleUnit unit, NorthRef ref, double lat, double lon) {
    const double value = fromTrue(trueDeg, unit, ref, lat, lon);
    if (unit == AngleUnit::Mils) {
        return std::to_string(std::lround(value) % 6400) + "mils" + northSuffix(ref);
    }
    return std::to_string(std::lround(value) % 360) + "\xC2\xB0" + northSuffix(ref);
}

LatLon deadReckon(LatLon start, double courseTrueDeg, double speedMps, double seconds) {
    if (speedMps <= 0.0 || seconds <= 0.0) {
        return start;
    }
    return destination(start, courseTrueDeg, speedMps * seconds);
}

std::optional<Velocity> velocity(LatLon a, std::int64_t aMs, LatLon b, std::int64_t bMs) {
    if (bMs <= aMs) {
        return std::nullopt;
    }
    const double metres = distanceM(a, b);
    const double seconds = static_cast<double>(bMs - aMs) / 1000.0;
    Velocity v;
    v.speedMps = metres / seconds;
    v.courseDeg = metres > 0.01 ? bearingDeg(a, b) : 0.0;
    return v;
}

Reading bloodhound(const Mover& from, const Mover& to) {
    Reading r;
    r.rangeM = distanceM(from.at, to.at);
    r.bearingTrueDeg = bearingDeg(from.at, to.at);
    const Local target = project(from.at, to.at);
    const Local vf = from.velocity ? Local{unit(from.velocity->courseDeg).x * from.velocity->speedMps,
                                           unit(from.velocity->courseDeg).y * from.velocity->speedMps}
                                   : Local{};
    const Local vt = to.velocity ? Local{unit(to.velocity->courseDeg).x * to.velocity->speedMps,
                                         unit(to.velocity->courseDeg).y * to.velocity->speedMps}
                                 : Local{};
    const double followerSpeed = from.velocity ? from.velocity->speedMps : 0.0;
    const double targetSpeed = to.velocity ? to.velocity->speedMps : 0.0;
    r.lowSpeed = followerSpeed < kLowSpeedMps;
    if (r.rangeM > 0.0) {
        const Local los{target.x / r.rangeM, target.y / r.rangeM};
        const double closing = (vf.x - vt.x) * los.x + (vf.y - vt.y) * los.y;
        r.closingMps = closing;
        if (closing > 0.01) {
            r.etaS = r.rangeM / closing;
        }
    }
    if (targetSpeed > followerSpeed + 0.01) {
        r.targetFasterMps = targetSpeed - followerSpeed;
    }
    if (!r.lowSpeed) {
        const double a = vt.x * vt.x + vt.y * vt.y - followerSpeed * followerSpeed;
        const double b = 2.0 * (target.x * vt.x + target.y * vt.y);
        const double c = target.x * target.x + target.y * target.y;
        std::optional<double> t;
        if (std::fabs(a) < 1e-9) {
            if (b < 0.0) {
                t = -c / b;
            }
        } else {
            const double disc = b * b - 4.0 * a * c;
            if (disc >= 0.0) {
                const double s = std::sqrt(disc);
                const double t1 = (-b - s) / (2.0 * a);
                const double t2 = (-b + s) / (2.0 * a);
                for (const double candidate : {std::min(t1, t2), std::max(t1, t2)}) {
                    if (candidate > 0.0) {
                        t = candidate;
                        break;
                    }
                }
            }
        }
        if (t && *t > 0.0 && std::isfinite(*t)) {
            r.interceptS = *t;
            r.intercept = unproject(from.at, Local{target.x + vt.x * *t, target.y + vt.y * *t});
        }
    }
    return r;
}

EtaBand band(const Reading& reading, double outerMiddleS, double middleInnerS) {
    if (reading.lowSpeed && !reading.etaS) {
        return EtaBand::LowSpeed;
    }
    if (!reading.etaS) {
        return EtaBand::Outer;
    }
    if (*reading.etaS <= middleInnerS) {
        return EtaBand::Inner;
    }
    if (*reading.etaS <= outerMiddleS) {
        return EtaBand::Middle;
    }
    return EtaBand::Outer;
}

bool flashing(const Reading& reading, double thresholdS) { return reading.etaS && *reading.etaS <= thresholdS; }

std::string etaText(std::optional<double> seconds) {
    if (!seconds || !std::isfinite(*seconds) || *seconds < 0.0 || *seconds > 360000.0) {
        return "---";
    }
    const long total = std::lround(*seconds);
    const long h = total / 3600;
    const long m = total / 60 % 60;
    const long s = total % 60;
    if (h > 0) {
        return std::to_string(h) + "h " + std::to_string(m) + "m " + std::to_string(s) + "s";
    }
    if (m > 0) {
        return std::to_string(m) + "m " + std::to_string(s) + "s";
    }
    return std::to_string(s) + "s";
}

std::optional<Fix> resection(const std::vector<Sighting>& sightings) {
    if (sightings.size() < 2) {
        return std::nullopt;
    }
    LatLon origin{0.0, 0.0};
    for (const Sighting& s : sightings) {
        origin.lat += s.landmark.lat;
        origin.lon += s.landmark.lon;
    }
    origin.lat /= static_cast<double>(sightings.size());
    origin.lon /= static_cast<double>(sightings.size());
    double a11 = 0.0;
    double a12 = 0.0;
    double a22 = 0.0;
    double b1 = 0.0;
    double b2 = 0.0;
    struct Line {
        Local p;
        Local n;
    };
    std::vector<Line> lines;
    for (const Sighting& s : sightings) {
        const Local p = project(origin, s.landmark);
        const Local d = unit(s.bearingTrueDeg);
        const Local n{d.y, -d.x};
        a11 += n.x * n.x;
        a12 += n.x * n.y;
        a22 += n.y * n.y;
        const double k = n.x * p.x + n.y * p.y;
        b1 += n.x * k;
        b2 += n.y * k;
        lines.push_back(Line{p, n});
    }
    const double det = a11 * a22 - a12 * a12;
    if (std::fabs(det) < 1e-6) {
        return std::nullopt;
    }
    const Local x{(a22 * b1 - a12 * b2) / det, (a11 * b2 - a12 * b1) / det};
    double sum = 0.0;
    for (std::size_t i = 0; i < sightings.size(); ++i) {
        const Local d = unit(sightings[i].bearingTrueDeg);
        const Local toLandmark{lines[i].p.x - x.x, lines[i].p.y - x.y};
        if (toLandmark.x * d.x + toLandmark.y * d.y < 0.0) {
            return std::nullopt;
        }
        const double off = lines[i].n.x * x.x + lines[i].n.y * x.y - (lines[i].n.x * lines[i].p.x + lines[i].n.y * lines[i].p.y);
        sum += off * off;
    }
    Fix f;
    f.at = unproject(origin, x);
    f.errorM = sightings.size() > 2 ? std::sqrt(sum / static_cast<double>(sightings.size())) : 0.0;
    return f;
}

std::string bullseyeCot(const Bullseye& b, std::int64_t nowMs) {
    tak::Event e = tak::makeEvent(b.uid, std::string(kBullseyeType), "h-e", nowMs, kBullseyeStaleMs);
    e.point.lat = b.centre.lat;
    e.point.lon = b.centre.lon;
    e.detail.addNew("archive");
    e.detail.addNew("contact", {{"callsign", b.title}});
    e.detail.addNew("bullseye", {{"title", b.title},
                                 {"edgeToCenter", flag(b.edgeToCenter)},
                                 {"mils", flag(b.mils)},
                                 {"hasRangeRings", flag(b.hasRangeRings)},
                                 {"ringDist", fixed(b.ringDistM, 4)},
                                 {"ringNum", std::to_string(b.ringNum)},
                                 {"rangeRingVisible", flag(b.rangeRingVisible)},
                                 {"distance", fixed(b.radiusM, 2)},
                                 {"bullseyeUID", b.bullseyeUid},
                                 {"bearingRef", northSuffix(b.bearingRef)}});
    if (!b.remarks.empty()) {
        tak::Node remarks("remarks");
        remarks.text = b.remarks;
        e.detail.add(std::move(remarks));
    }
    return e.xml();
}

std::optional<Bullseye> parseBullseye(std::string_view xml) {
    const auto at = xml.find("<event");
    if (at == std::string_view::npos) {
        return std::nullopt;
    }
    const auto e = tak::parseEvent(xml.substr(at), 0);
    if (!e || e->type != kBullseyeType || e->uid.empty()) {
        return std::nullopt;
    }
    const tak::Node* n = e->detail.child("bullseye");
    if (n == nullptr) {
        return std::nullopt;
    }
    Bullseye b;
    b.uid = e->uid;
    b.centre = LatLon{e->point.lat, e->point.lon};
    b.title = n->attrOr("title", e->callsign());
    if (b.title.empty()) {
        b.title = e->callsign();
    }
    b.edgeToCenter = flagOf(*n, "edgeToCenter", false);
    b.mils = flagOf(*n, "mils", false);
    b.hasRangeRings = flagOf(*n, "hasRangeRings", true);
    b.rangeRingVisible = flagOf(*n, "rangeRingVisible", false);
    b.ringDistM = numberOf(*n, "ringDist", 100.0);
    b.ringNum = std::clamp(static_cast<int>(std::lround(numberOf(*n, "ringNum", 1.0))), 1, kMaxRings);
    b.radiusM = numberOf(*n, "distance", 0.0);
    b.bullseyeUid = n->attrOr("bullseyeUID");
    const std::string ref = n->attrOr("bearingRef", "M");
    b.bearingRef = ref == "T" ? NorthRef::True : ref == "G" ? NorthRef::Grid : NorthRef::Magnetic;
    if (const tak::Node* remarks = e->detail.child("remarks")) {
        b.remarks = remarks->text;
    }
    return b;
}

std::vector<Spoke> spokes(const Bullseye& b) {
    std::vector<Spoke> out;
    const double offset = northOffsetDeg(b.bearingRef, b.centre.lat, b.centre.lon);
    for (int i = 0; i < 12; ++i) {
        const double reference = i * 30.0;
        Spoke s;
        s.trueDeg = normalize(reference + offset);
        s.end = destination(b.centre, s.trueDeg, b.radiusM);
        s.label = destination(b.centre, s.trueDeg, b.radiusM * 1.08);
        const double shown = b.edgeToCenter ? normalize(reference + 180.0) : reference;
        const bool labelledNorth = std::lround(shown) % 360 == 0;
        s.north = i == 0;
        if (b.mils) {
            const long mils = std::lround(shown * kMilsPerCircle / 360.0);
            s.text = std::to_string(mils == 0 ? 6400 : mils);
            if (labelledNorth) {
                s.text += "mils" + northSuffix(b.bearingRef);
            }
        } else {
            const long degrees = std::lround(shown);
            s.text = std::to_string(degrees == 0 ? 360 : degrees);
            if (labelledNorth) {
                s.text += northSuffix(b.bearingRef);
            }
        }
        out.push_back(std::move(s));
    }
    return out;
}

std::vector<LatLon> circle(LatLon centre, double radiusM, int segments) {
    std::vector<LatLon> out;
    out.reserve(static_cast<std::size_t>(segments) + 1);
    for (int i = 0; i <= segments; ++i) {
        out.push_back(destination(centre, 360.0 * i / segments, radiusM));
    }
    return out;
}

std::vector<std::vector<LatLon>> rings(const Bullseye& b, int segments) {
    std::vector<std::vector<LatLon>> out;
    if (!b.hasRangeRings || !b.rangeRingVisible || b.ringDistM <= 0.0) {
        return out;
    }
    for (int i = 1; i <= std::clamp(b.ringNum, 1, kMaxRings); ++i) {
        out.push_back(circle(b.centre, b.ringDistM * i, segments));
    }
    return out;
}

std::vector<LatLon> chevron(const Bullseye& b) {
    const double north = normalize(northOffsetDeg(b.bearingRef, b.centre.lat, b.centre.lon));
    const LatLon tip = destination(b.centre, north, b.radiusM * 0.72);
    const LatLon left = destination(tip, normalize(north + 180.0 - 35.0), b.radiusM * 0.12);
    const LatLon right = destination(tip, normalize(north + 180.0 + 35.0), b.radiusM * 0.12);
    return {left, tip, right};
}

}  // namespace sa::nav
