#pragma once

#include <array>
#include <cstddef>
#include <optional>
#include <utility>
#include <vector>

namespace sa::mavlink {

using LatLon = std::pair<double, double>;

struct SensorPose {
    double lat = 0.0;
    double lon = 0.0;
    double altMslM = 0.0;
    double headingDeg = 0.0;
    double pitchDeg = -45.0;
    double yawDeg = 0.0;
    bool yawInEarthFrame = false;
    double hfovDeg = 66.0;
    double vfovDeg = 41.0;
};

struct Ray {
    double azimuthDeg = 0.0;
    double elevationDeg = 0.0;
};

struct RaySample {
    double lat = 0.0;
    double lon = 0.0;
    double altMslM = 0.0;
    double rangeM = 0.0;
};

struct GroundHit {
    double lat = 0.0;
    double lon = 0.0;
    double groundMslM = 0.0;
    double slantRangeM = 0.0;
    double groundRangeM = 0.0;
};

std::array<Ray, 5> sensorRays(const SensorPose& pose);
std::vector<RaySample> raySamples(const SensorPose& pose, const Ray& ray, double maxRangeM, std::size_t count);
std::optional<GroundHit> firstHit(const SensorPose& pose, const std::vector<RaySample>& samples,
                                  const std::vector<double>& groundMslM);

LatLon destination(double lat, double lon, double bearingDeg, double distanceM);
double distanceM(double lat1, double lon1, double lat2, double lon2);
double bearingDeg(double lat1, double lon1, double lat2, double lon2);

std::vector<LatLon> surveyLines(const std::vector<LatLon>& polygon, double spacingM, double angleDeg);
double surveySpacingM(double altAglM, double hfovDeg, double sideOverlap);
double pathLengthM(const std::vector<LatLon>& path);

}
