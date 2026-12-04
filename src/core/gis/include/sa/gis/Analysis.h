#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "sa/gis/Feature.h"

namespace sa::gis {

struct Rgb {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
};

enum class ClassMethod { EqualInterval, Quantile, NaturalBreaks, StandardDeviation };

std::vector<double> classBreaks(std::vector<double> values, int classes, ClassMethod method);
int classOf(double value, const std::vector<double>& breaks);

struct FieldStats {
    std::size_t count = 0;
    std::size_t nulls = 0;
    std::size_t unique = 0;
    std::optional<double> min;
    std::optional<double> max;
    std::optional<double> sum;
    std::optional<double> mean;
    std::optional<double> median;
    std::optional<double> stddev;
    bool numeric = false;
};

FieldStats fieldStats(const FeatureSet& set, int field, const std::vector<std::size_t>* only = nullptr);

std::vector<std::pair<Value, std::size_t>> uniqueValues(const FeatureSet& set, int field, std::size_t limit = 512);

std::vector<double> numericValues(const FeatureSet& set, int field);

const std::vector<std::string>& rampNames();
std::vector<Rgb> ramp(const std::string& name, int n);
Rgb categoryColour(std::size_t index);

double lengthM(const Geometry& g);
double areaSqM(const Geometry& g);
double perimeterM(const Geometry& g);
std::optional<Coord> centroid(const Geometry& g);
std::optional<Coord> labelPoint(const Geometry& g);

bool pointInPolygon(const Polygon& polygon, double lon, double lat);
bool pointInGeometry(const Geometry& g, double lon, double lat);
double distanceToGeometryM(const Geometry& g, double lon, double lat);

Geometry simplify(const Geometry& g, double toleranceM);
Geometry densify(const Geometry& g, double stepM);

enum class GridShape { Square, Hexagon };
FeatureSet makeGrid(const Bounds& bounds, double cellM, GridShape shape, const std::string& name);

FeatureSet rangeRings(double lon, double lat, const std::vector<double>& radiiM, int segments, const std::string& name);
Path circle(double lon, double lat, double radiusM, int segments);
Path sector(double lon, double lat, double radiusM, double fromDeg, double toDeg, int segments);
Coord destination(double lon, double lat, double bearingDeg, double distanceM);

std::vector<std::size_t> selectByBox(const FeatureSet& set, const Bounds& box);
std::vector<std::size_t> selectWithin(const FeatureSet& set, const Geometry& area);

FeatureSet pointsInPolygonCount(const FeatureSet& polygons, const FeatureSet& points, const std::string& countField);

FeatureSet centroids(const FeatureSet& set);
FeatureSet boundingBoxes(const FeatureSet& set);
FeatureSet verticesToPoints(const FeatureSet& set);
FeatureSet linesToPolygons(const FeatureSet& set);
FeatureSet polygonsToLines(const FeatureSet& set);
FeatureSet addGeometryAttributes(FeatureSet set, bool metric);

std::optional<std::size_t> nearestFeature(const FeatureSet& set, double lon, double lat, double maxM);

}
