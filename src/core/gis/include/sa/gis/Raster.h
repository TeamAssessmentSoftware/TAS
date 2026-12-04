#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <vector>

#include "sa/gis/Analysis.h"
#include "sa/gis/Feature.h"

namespace sa::gis {

struct Grid {
    int width = 0;
    int height = 0;
    double west = 0.0;
    double south = 0.0;
    double east = 0.0;
    double north = 0.0;
    std::vector<float> values;

    bool valid() const;
    float at(int x, int y) const;
    double cellWidthM() const;
    double cellHeightM() const;
    Coord centreOf(int x, int y) const;
};

enum class Surface { Hillshade, Slope, Aspect, Roughness, Tri, Tpi, Curvature };

const char* surfaceName(Surface s);

Grid derive(const Grid& dem, Surface surface, double azimuthDeg = 315.0, double altitudeDeg = 45.0,
            double zFactor = 1.0);

struct Image {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;
};

Image colourise(const Grid& grid, const std::vector<Rgb>& ramp, double lo, double hi, std::uint8_t alpha);
Image greyscale(const Grid& grid, double lo, double hi, std::uint8_t alpha);
Image classify(const Grid& grid, const std::vector<double>& breaks, const std::vector<Rgb>& colours, std::uint8_t alpha);

struct Range {
    double lo = 0.0;
    double hi = 0.0;
};

std::optional<Range> gridRange(const Grid& grid);

FeatureSet contours(const Grid& dem, double interval, double base, int indexEvery, std::string& error);

Grid interpolateIdw(const FeatureSet& points, int field, const Bounds& bounds, int width, int height, double power,
                    double radiusM, std::string& error);

Grid kernelDensity(const FeatureSet& points, int weightField, const Bounds& bounds, int width, int height,
                   double radiusM);

struct GridStats {
    std::size_t cells = 0;
    std::size_t holes = 0;
    double min = 0.0;
    double max = 0.0;
    double mean = 0.0;
    double stddev = 0.0;
    double areaSqM = 0.0;
};

GridStats gridStats(const Grid& grid, const Geometry* mask);

struct CutFill {
    double cutM3 = 0.0;
    double fillM3 = 0.0;
    double areaSqM = 0.0;
};

CutFill cutFill(const Grid& dem, double planeM, const Geometry* mask);

}
