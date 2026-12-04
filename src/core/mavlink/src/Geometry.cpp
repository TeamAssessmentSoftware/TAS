#include "sa/mavlink/Geometry.h"

#include <algorithm>
#include <cmath>

namespace sa::mavlink {

namespace {

constexpr double kEarthRadiusM = 6371008.8;
constexpr double kPi = 3.14159265358979323846;
constexpr double kDeg = kPi / 180.0;

double wrap360(double deg) {
    double d = std::fmod(deg, 360.0);
    if (d < 0.0) {
        d += 360.0;
    }
    return d;
}

Ray rayFor(const SensorPose& pose, double sx, double sy) {
    const double x = sx * std::tan(pose.hfovDeg * kDeg / 2.0);
    const double y = sy * std::tan(pose.vfovDeg * kDeg / 2.0);
    const double z = 1.0;
    const double p = pose.pitchDeg * kDeg;
    const double up = y * std::cos(p) + z * std::sin(p);
    const double fwd = -y * std::sin(p) + z * std::cos(p);
    const double az = (pose.yawInEarthFrame ? pose.yawDeg : pose.headingDeg + pose.yawDeg) * kDeg;
    const double east = fwd * std::sin(az) + x * std::cos(az);
    const double north = fwd * std::cos(az) - x * std::sin(az);
    const double len = std::sqrt(east * east + north * north + up * up);
    Ray r;
    r.azimuthDeg = wrap360(std::atan2(east, north) / kDeg);
    r.elevationDeg = std::asin(up / len) / kDeg;
    return r;
}

}

std::array<Ray, 5> sensorRays(const SensorPose& pose) {
    return {rayFor(pose, 0.0, 0.0), rayFor(pose, -1.0, 1.0), rayFor(pose, 1.0, 1.0), rayFor(pose, 1.0, -1.0),
            rayFor(pose, -1.0, -1.0)};
}

LatLon destination(double lat, double lon, double bearing, double distance) {
    const double d = distance / kEarthRadiusM;
    const double b = bearing * kDeg;
    const double p1 = lat * kDeg;
    const double l1 = lon * kDeg;
    const double p2 = std::asin(std::sin(p1) * std::cos(d) + std::cos(p1) * std::sin(d) * std::cos(b));
    const double l2 = l1 + std::atan2(std::sin(b) * std::sin(d) * std::cos(p1), std::cos(d) - std::sin(p1) * std::sin(p2));
    double outLon = l2 / kDeg;
    outLon = std::fmod(outLon + 540.0, 360.0) - 180.0;
    return {p2 / kDeg, outLon};
}

double distanceM(double lat1, double lon1, double lat2, double lon2) {
    const double p1 = lat1 * kDeg;
    const double p2 = lat2 * kDeg;
    const double dp = (lat2 - lat1) * kDeg;
    const double dl = (lon2 - lon1) * kDeg;
    const double a = std::sin(dp / 2) * std::sin(dp / 2) + std::cos(p1) * std::cos(p2) * std::sin(dl / 2) * std::sin(dl / 2);
    return 2.0 * kEarthRadiusM * std::atan2(std::sqrt(a), std::sqrt(1.0 - a));
}

double bearingDeg(double lat1, double lon1, double lat2, double lon2) {
    const double p1 = lat1 * kDeg;
    const double p2 = lat2 * kDeg;
    const double dl = (lon2 - lon1) * kDeg;
    const double y = std::sin(dl) * std::cos(p2);
    const double x = std::cos(p1) * std::sin(p2) - std::sin(p1) * std::cos(p2) * std::cos(dl);
    return wrap360(std::atan2(y, x) / kDeg);
}

std::vector<RaySample> raySamples(const SensorPose& pose, const Ray& ray, double maxRangeM, std::size_t count) {
    std::vector<RaySample> out;
    if (count == 0 || maxRangeM <= 0.0) {
        return out;
    }
    out.reserve(count);
    const double el = ray.elevationDeg * kDeg;
    for (std::size_t i = 1; i <= count; ++i) {
        const double r = maxRangeM * static_cast<double>(i) / static_cast<double>(count);
        const double ground = r * std::cos(el);
        const auto [lat, lon] = destination(pose.lat, pose.lon, ray.azimuthDeg, ground);
        RaySample s;
        s.lat = lat;
        s.lon = lon;
        s.rangeM = r;
        s.altMslM = pose.altMslM + r * std::sin(el) + ground * ground / (2.0 * kEarthRadiusM);
        out.push_back(s);
    }
    return out;
}

std::optional<GroundHit> firstHit(const SensorPose& pose, const std::vector<RaySample>& samples,
                                  const std::vector<double>& groundMslM) {
    if (samples.size() != groundMslM.size()) {
        return std::nullopt;
    }
    double prevRange = 0.0;
    double prevLat = pose.lat;
    double prevLon = pose.lon;
    double prevGap = 0.0;
    bool havePrev = false;
    for (std::size_t i = 0; i < samples.size(); ++i) {
        const double g = groundMslM[i];
        if (std::isnan(g)) {
            havePrev = false;
            continue;
        }
        const double gap = samples[i].altMslM - g;
        if (gap <= 0.0) {
            double t = 1.0;
            if (havePrev && prevGap > 0.0) {
                t = prevGap / (prevGap - gap);
            } else if (i == 0) {
                t = 1.0;
                prevLat = samples[i].lat;
                prevLon = samples[i].lon;
                prevRange = samples[i].rangeM;
            }
            GroundHit h;
            h.lat = prevLat + (samples[i].lat - prevLat) * t;
            h.lon = prevLon + (samples[i].lon - prevLon) * t;
            h.slantRangeM = prevRange + (samples[i].rangeM - prevRange) * t;
            const double prevGround = havePrev ? groundMslM[i - 1] : g;
            h.groundMslM = prevGround + (g - prevGround) * t;
            h.groundRangeM = distanceM(pose.lat, pose.lon, h.lat, h.lon);
            return h;
        }
        prevRange = samples[i].rangeM;
        prevLat = samples[i].lat;
        prevLon = samples[i].lon;
        prevGap = gap;
        havePrev = true;
    }
    return std::nullopt;
}

double surveySpacingM(double altAglM, double hfovDeg, double sideOverlap) {
    const double width = 2.0 * altAglM * std::tan(hfovDeg * kDeg / 2.0);
    return std::max(width * (1.0 - std::clamp(sideOverlap, 0.0, 0.95)), 1.0);
}

std::vector<LatLon> surveyLines(const std::vector<LatLon>& polygon, double spacingM, double angleDeg) {
    std::vector<LatLon> out;
    if (polygon.size() < 3 || spacingM <= 0.0) {
        return out;
    }
    double lat0 = 0.0;
    double lon0 = 0.0;
    for (const auto& [lat, lon] : polygon) {
        lat0 += lat;
        lon0 += lon;
    }
    lat0 /= static_cast<double>(polygon.size());
    lon0 /= static_cast<double>(polygon.size());
    const double mPerLat = kEarthRadiusM * kDeg;
    const double mPerLon = mPerLat * std::cos(lat0 * kDeg);
    const double s = std::sin(angleDeg * kDeg);
    const double c = std::cos(angleDeg * kDeg);
    std::vector<std::pair<double, double>> uv;
    uv.reserve(polygon.size());
    double vmin = 1e300;
    double vmax = -1e300;
    for (const auto& [lat, lon] : polygon) {
        const double e = (lon - lon0) * mPerLon;
        const double n = (lat - lat0) * mPerLat;
        const double u = e * s + n * c;
        const double v = e * c - n * s;
        uv.emplace_back(u, v);
        vmin = std::min(vmin, v);
        vmax = std::max(vmax, v);
    }
    const auto back = [&](double u, double v) {
        const double e = u * s + v * c;
        const double n = u * c - v * s;
        return LatLon{lat0 + n / mPerLat, lon0 + e / mPerLon};
    };
    bool forward = true;
    const std::size_t lines = std::max<std::size_t>(1, static_cast<std::size_t>(std::ceil((vmax - vmin) / spacingM - 0.05)));
    if (lines > 2000) {
        return out;
    }
    const double offset = ((vmax - vmin) - static_cast<double>(lines - 1) * spacingM) / 2.0;
    for (std::size_t k = 0; k < lines; ++k) {
        const double v = vmin + offset + static_cast<double>(k) * spacingM;
        std::vector<double> us;
        for (std::size_t i = 0; i < uv.size(); ++i) {
            const auto& [u1, v1] = uv[i];
            const auto& [u2, v2] = uv[(i + 1) % uv.size()];
            if ((v1 <= v && v2 > v) || (v2 <= v && v1 > v)) {
                us.push_back(u1 + (v - v1) / (v2 - v1) * (u2 - u1));
            }
        }
        if (us.size() < 2) {
            continue;
        }
        const auto [lo, hi] = std::minmax_element(us.begin(), us.end());
        if (forward) {
            out.push_back(back(*lo, v));
            out.push_back(back(*hi, v));
        } else {
            out.push_back(back(*hi, v));
            out.push_back(back(*lo, v));
        }
        forward = !forward;
    }
    return out;
}

double pathLengthM(const std::vector<LatLon>& path) {
    double total = 0.0;
    for (std::size_t i = 1; i < path.size(); ++i) {
        total += distanceM(path[i - 1].first, path[i - 1].second, path[i].first, path[i].second);
    }
    return total;
}

}
