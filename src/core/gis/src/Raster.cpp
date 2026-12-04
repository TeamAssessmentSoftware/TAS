#include "sa/gis/Raster.h"

#include <cpl_string.h>
#include <gdal_alg.h>
#include <gdalgrid.h>
#include <gdal_priv.h>
#include <ogrsf_frmts.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <memory>
#include <numbers>

#include "OgrConvert.h"

namespace sa::gis {
namespace {

constexpr double kPi = std::numbers::pi;
constexpr double kMetresPerDegree = kPi * 6371008.8 / 180.0;
constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();

double rad(double d) { return d * kPi / 180.0; }

GDALDriver* memoryDriver(bool raster) {
    GDALDriverManager* m = GetGDALDriverManager();
    GDALDriver* d = m->GetDriverByName("MEM");
    if (d == nullptr && !raster) {
        d = m->GetDriverByName("Memory");
    }
    return d;
}

std::uint8_t channel(double v) { return static_cast<std::uint8_t>(std::lround(std::clamp(v, 0.0, 255.0))); }

}

bool Grid::valid() const {
    return width > 1 && height > 1 && values.size() == static_cast<std::size_t>(width) * static_cast<std::size_t>(height) &&
           east > west && north > south;
}

float Grid::at(int x, int y) const {
    x = std::clamp(x, 0, width - 1);
    y = std::clamp(y, 0, height - 1);
    return values[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)];
}

double Grid::cellWidthM() const {
    const double midLat = (north + south) / 2.0;
    return (east - west) / std::max(width - 1, 1) * kMetresPerDegree * std::cos(rad(midLat));
}

double Grid::cellHeightM() const { return (north - south) / std::max(height - 1, 1) * kMetresPerDegree; }

Coord Grid::centreOf(int x, int y) const {
    return Coord{west + (east - west) * x / std::max(width - 1, 1), north - (north - south) * y / std::max(height - 1, 1)};
}

const char* surfaceName(Surface s) {
    switch (s) {
        case Surface::Hillshade:
            return "Hillshade";
        case Surface::Slope:
            return "Slope";
        case Surface::Aspect:
            return "Aspect";
        case Surface::Roughness:
            return "Roughness";
        case Surface::Tri:
            return "Terrain Ruggedness";
        case Surface::Tpi:
            return "Topographic Position";
        case Surface::Curvature:
            return "Curvature";
    }
    return "Surface";
}

Grid derive(const Grid& dem, Surface surface, double azimuthDeg, double altitudeDeg, double zFactor) {
    Grid out = dem;
    if (!dem.valid()) {
        return out;
    }
    const double dx = std::max(dem.cellWidthM(), 1e-6);
    const double dy = std::max(dem.cellHeightM(), 1e-6);
    const double lightX = std::sin(rad(azimuthDeg)) * std::cos(rad(altitudeDeg));
    const double lightY = std::cos(rad(azimuthDeg)) * std::cos(rad(altitudeDeg));
    const double lightZ = std::sin(rad(altitudeDeg));
    for (int y = 0; y < dem.height; ++y) {
        for (int x = 0; x < dem.width; ++x) {
            const float centre = dem.at(x, y);
            float& cell = out.values[static_cast<std::size_t>(y) * static_cast<std::size_t>(dem.width) + static_cast<std::size_t>(x)];
            if (std::isnan(centre)) {
                cell = kNaN;
                continue;
            }
            double z[9];
            int k = 0;
            for (int j = -1; j <= 1; ++j) {
                for (int i = -1; i <= 1; ++i) {
                    const float v = dem.at(x + i, y + j);
                    z[k++] = std::isnan(v) ? centre : v;
                }
            }
            for (double& v : z) {
                v *= zFactor;
            }
            const double c = z[4];
            const double dzdx = ((z[2] + 2 * z[5] + z[8]) - (z[0] + 2 * z[3] + z[6])) / (8.0 * dx);
            const double dzdy = ((z[6] + 2 * z[7] + z[8]) - (z[0] + 2 * z[1] + z[2])) / (8.0 * dy);
            switch (surface) {
                case Surface::Slope:
                    cell = static_cast<float>(std::atan(std::hypot(dzdx, dzdy)) * 180.0 / kPi);
                    break;
                case Surface::Aspect: {
                    if (std::abs(dzdx) < 1e-9 && std::abs(dzdy) < 1e-9) {
                        cell = kNaN;
                        break;
                    }
                    double a = std::atan2(-dzdx, dzdy) * 180.0 / kPi;
                    if (a < 0.0) {
                        a += 360.0;
                    }
                    cell = static_cast<float>(a);
                    break;
                }
                case Surface::Hillshade: {
                    const double nx = -dzdx;
                    const double ny = dzdy;
                    const double len = std::sqrt(nx * nx + ny * ny + 1.0);
                    const double shade = (nx * lightX + ny * lightY + lightZ) / len;
                    cell = static_cast<float>(std::clamp(shade, 0.0, 1.0) * 255.0);
                    break;
                }
                case Surface::Roughness: {
                    double lo = z[0];
                    double hi = z[0];
                    for (double v : z) {
                        lo = std::min(lo, v);
                        hi = std::max(hi, v);
                    }
                    cell = static_cast<float>(hi - lo);
                    break;
                }
                case Surface::Tri: {
                    double sum = 0.0;
                    for (int i = 0; i < 9; ++i) {
                        if (i != 4) {
                            sum += std::abs(z[i] - c);
                        }
                    }
                    cell = static_cast<float>(sum / 8.0);
                    break;
                }
                case Surface::Tpi: {
                    double sum = 0.0;
                    for (int i = 0; i < 9; ++i) {
                        if (i != 4) {
                            sum += z[i];
                        }
                    }
                    cell = static_cast<float>(c - sum / 8.0);
                    break;
                }
                case Surface::Curvature: {
                    const double d = ((z[3] + z[5]) / 2.0 - c) / (dx * dx);
                    const double e = ((z[1] + z[7]) / 2.0 - c) / (dy * dy);
                    cell = static_cast<float>(-2.0 * (d + e) * 100.0);
                    break;
                }
            }
        }
    }
    return out;
}

std::optional<Range> gridRange(const Grid& grid) {
    double lo = std::numeric_limits<double>::max();
    double hi = std::numeric_limits<double>::lowest();
    for (float v : grid.values) {
        if (!std::isnan(v)) {
            lo = std::min(lo, static_cast<double>(v));
            hi = std::max(hi, static_cast<double>(v));
        }
    }
    if (lo > hi) {
        return std::nullopt;
    }
    return Range{lo, hi};
}

Image colourise(const Grid& grid, const std::vector<Rgb>& ramp, double lo, double hi, std::uint8_t alpha) {
    Image img;
    img.width = grid.width;
    img.height = grid.height;
    img.rgba.assign(static_cast<std::size_t>(grid.width) * static_cast<std::size_t>(grid.height) * 4, 0);
    if (ramp.empty()) {
        return img;
    }
    const double span = hi > lo ? hi - lo : 1.0;
    for (std::size_t i = 0; i < grid.values.size(); ++i) {
        const float v = grid.values[i];
        if (std::isnan(v)) {
            continue;
        }
        const double t = std::clamp((v - lo) / span, 0.0, 1.0) * static_cast<double>(ramp.size() - 1);
        const auto a = static_cast<std::size_t>(std::floor(t));
        const std::size_t b = std::min(a + 1, ramp.size() - 1);
        const double u = t - static_cast<double>(a);
        img.rgba[i * 4] = channel(ramp[a].r + (ramp[b].r - ramp[a].r) * u);
        img.rgba[i * 4 + 1] = channel(ramp[a].g + (ramp[b].g - ramp[a].g) * u);
        img.rgba[i * 4 + 2] = channel(ramp[a].b + (ramp[b].b - ramp[a].b) * u);
        img.rgba[i * 4 + 3] = alpha;
    }
    return img;
}

Image greyscale(const Grid& grid, double lo, double hi, std::uint8_t alpha) {
    return colourise(grid, {Rgb{0, 0, 0}, Rgb{255, 255, 255}}, lo, hi, alpha);
}

Image classify(const Grid& grid, const std::vector<double>& breaks, const std::vector<Rgb>& colours, std::uint8_t alpha) {
    Image img;
    img.width = grid.width;
    img.height = grid.height;
    img.rgba.assign(static_cast<std::size_t>(grid.width) * static_cast<std::size_t>(grid.height) * 4, 0);
    if (colours.empty()) {
        return img;
    }
    for (std::size_t i = 0; i < grid.values.size(); ++i) {
        const float v = grid.values[i];
        if (std::isnan(v)) {
            continue;
        }
        const int c = std::clamp(classOf(v, breaks), 0, static_cast<int>(colours.size()) - 1);
        const Rgb& rgb = colours[static_cast<std::size_t>(c)];
        img.rgba[i * 4] = rgb.r;
        img.rgba[i * 4 + 1] = rgb.g;
        img.rgba[i * 4 + 2] = rgb.b;
        img.rgba[i * 4 + 3] = alpha;
    }
    return img;
}

FeatureSet contours(const Grid& dem, double interval, double base, int indexEvery, std::string& error) {
    detail::ensureRegistered();
    FeatureSet out;
    out.name = "Contours";
    out.geomType = GeomType::Line;
    out.fields = {Field{"elev_m", FieldType::Real}, Field{"kind", FieldType::String}};
    if (!dem.valid() || !(interval > 0.0)) {
        error = "contours need elevation and an interval above zero";
        return out;
    }
    GDALDriver* rasterDriver = memoryDriver(true);
    GDALDriver* vectorDriver = memoryDriver(false);
    if (rasterDriver == nullptr || vectorDriver == nullptr) {
        error = "the in-memory driver is not available";
        return out;
    }
    std::unique_ptr<GDALDataset> raster(rasterDriver->Create("", dem.width, dem.height, 1, GDT_Float32, nullptr));
    if (!raster) {
        error = "the elevation could not be prepared";
        return out;
    }
    const double pxW = (dem.east - dem.west) / std::max(dem.width - 1, 1);
    const double pxH = (dem.north - dem.south) / std::max(dem.height - 1, 1);
    double transform[6] = {dem.west - pxW / 2.0, pxW, 0.0, dem.north + pxH / 2.0, 0.0, -pxH};
    raster->SetGeoTransform(transform);
    GDALRasterBand* band = raster->GetRasterBand(1);
    std::vector<float> data = dem.values;
    constexpr float kNoData = -32768.0f;
    for (float& v : data) {
        if (std::isnan(v)) {
            v = kNoData;
        }
    }
    band->SetNoDataValue(kNoData);
    if (band->RasterIO(GF_Write, 0, 0, dem.width, dem.height, data.data(), dem.width, dem.height, GDT_Float32, 0, 0,
                       nullptr) != CE_None) {
        error = "the elevation could not be prepared";
        return out;
    }
    std::unique_ptr<GDALDataset> vectors(vectorDriver->Create("", 0, 0, 0, GDT_Unknown, nullptr));
    OGRLayer* layer = vectors ? vectors->CreateLayer("contours", nullptr, wkbLineString, nullptr) : nullptr;
    if (layer == nullptr) {
        error = "the contour layer could not be made";
        return out;
    }
    OGRFieldDefn id("id", OFTInteger);
    OGRFieldDefn elev("elev", OFTReal);
    if (layer->CreateField(&id) != OGRERR_NONE || layer->CreateField(&elev) != OGRERR_NONE) {
        error = "the contour layer could not be made";
        return out;
    }
    char** options = nullptr;
    options = CSLSetNameValue(options, "LEVEL_INTERVAL", CPLSPrintf("%.10g", interval));
    options = CSLSetNameValue(options, "LEVEL_BASE", CPLSPrintf("%.10g", base));
    options = CSLSetNameValue(options, "ID_FIELD", "0");
    options = CSLSetNameValue(options, "ELEV_FIELD", "1");
    options = CSLSetNameValue(options, "NODATA", CPLSPrintf("%.10g", static_cast<double>(kNoData)));
    const CPLErr err = GDALContourGenerateEx(GDALRasterBand::ToHandle(band), OGRLayer::ToHandle(layer), options,
                                             nullptr, nullptr);
    CSLDestroy(options);
    if (err != CE_None) {
        error = "contours could not be traced";
        return out;
    }
    layer->ResetReading();
    std::int64_t serial = 0;
    for (OGRFeature* raw = layer->GetNextFeature(); raw != nullptr; raw = layer->GetNextFeature()) {
        std::unique_ptr<OGRFeature, void (*)(OGRFeature*)> f(raw, OGRFeature::DestroyFeature);
        const double level = f->GetFieldAsDouble(1);
        Geometry g = detail::fromOgr(f->GetGeometryRef(), GeomType::Line);
        if (g.empty()) {
            continue;
        }
        const double steps = (level - base) / interval;
        const bool index = indexEvery > 0 && std::abs(std::fmod(std::round(steps), static_cast<double>(indexEvery))) < 0.5;
        out.features.push_back(Feature{++serial, std::move(g), {level, std::string(index ? "Index" : "Intermediate")}});
    }
    return out;
}

Grid interpolateIdw(const FeatureSet& points, int field, const Bounds& bounds, int width, int height, double power,
                    double radiusM, std::string& error) {
    detail::ensureRegistered();
    Grid out;
    out.width = width;
    out.height = height;
    out.west = bounds.west;
    out.east = bounds.east;
    out.south = bounds.south;
    out.north = bounds.north;
    out.values.assign(static_cast<std::size_t>(width) * static_cast<std::size_t>(height), kNaN);
    if (!bounds.valid() || width < 2 || height < 2) {
        error = "the area to interpolate is empty";
        return out;
    }
    const double midLat = (bounds.north + bounds.south) / 2.0;
    const double kx = kMetresPerDegree * std::cos(rad(midLat));
    const double ky = kMetresPerDegree;
    std::vector<double> xs;
    std::vector<double> ys;
    std::vector<double> zs;
    for (const Feature& f : points.features) {
        if (field < 0 || static_cast<std::size_t>(field) >= f.values.size()) {
            continue;
        }
        const auto v = toNumber(f.values[static_cast<std::size_t>(field)]);
        if (!v) {
            continue;
        }
        for (const Path& p : f.geometry.paths) {
            for (const Coord& c : p) {
                xs.push_back((c.lon - bounds.west) * kx);
                ys.push_back((c.lat - bounds.south) * ky);
                zs.push_back(*v);
            }
        }
    }
    if (xs.size() < 2) {
        error = "interpolation needs at least two points with a number in the field";
        return out;
    }
    const std::string algorithm = std::string("invdistnn:power=") + CPLSPrintf("%.6g", power) +
                                  ":radius=" + CPLSPrintf("%.6g", radiusM > 0 ? radiusM : 1.0e12) +
                                  ":max_points=16:min_points=1:nodata=-3.0e38";
    void* parsed = nullptr;
    GDALGridAlgorithm which = GGA_InverseDistanceToAPowerNearestNeighbor;
    if (GDALGridParseAlgorithmAndOptions(algorithm.c_str(), &which, &parsed) != CE_None) {
        error = "the interpolation could not be set up";
        return out;
    }
    std::vector<float> raster(out.values.size());
    const double spanX = (bounds.east - bounds.west) * kx;
    const double spanY = (bounds.north - bounds.south) * ky;
    const CPLErr err = GDALGridCreate(which, parsed, static_cast<GUInt32>(xs.size()), xs.data(), ys.data(), zs.data(),
                                      0.0, spanX, spanY, 0.0, static_cast<GUInt32>(width), static_cast<GUInt32>(height),
                                      GDT_Float32, raster.data(), nullptr, nullptr);
    CPLFree(parsed);
    if (err != CE_None) {
        error = "the interpolation failed";
        return out;
    }
    for (std::size_t i = 0; i < raster.size(); ++i) {
        out.values[i] = raster[i] < -1.0e37f ? kNaN : raster[i];
    }
    return out;
}

Grid kernelDensity(const FeatureSet& points, int weightField, const Bounds& bounds, int width, int height,
                   double radiusM) {
    Grid out;
    out.width = width;
    out.height = height;
    out.west = bounds.west;
    out.east = bounds.east;
    out.south = bounds.south;
    out.north = bounds.north;
    out.values.assign(static_cast<std::size_t>(std::max(width, 0)) * static_cast<std::size_t>(std::max(height, 0)), 0.0f);
    if (!bounds.valid() || width < 2 || height < 2 || radiusM <= 0.0) {
        return out;
    }
    const double cw = out.cellWidthM();
    const double ch = out.cellHeightM();
    const int rx = static_cast<int>(std::ceil(radiusM / cw));
    const int ry = static_cast<int>(std::ceil(radiusM / ch));
    const double norm = 3.0 / (kPi * radiusM * radiusM);
    for (const Feature& f : points.features) {
        double weight = 1.0;
        if (weightField >= 0 && static_cast<std::size_t>(weightField) < f.values.size()) {
            weight = toNumber(f.values[static_cast<std::size_t>(weightField)]).value_or(0.0);
        }
        for (const Path& p : f.geometry.paths) {
            for (const Coord& c : p) {
                const double gx = (c.lon - bounds.west) / (bounds.east - bounds.west) * (width - 1);
                const double gy = (bounds.north - c.lat) / (bounds.north - bounds.south) * (height - 1);
                const int cx = static_cast<int>(std::lround(gx));
                const int cy = static_cast<int>(std::lround(gy));
                for (int y = std::max(cy - ry, 0); y <= std::min(cy + ry, height - 1); ++y) {
                    for (int x = std::max(cx - rx, 0); x <= std::min(cx + rx, width - 1); ++x) {
                        const double d = std::hypot((x - gx) * cw, (y - gy) * ch);
                        if (d >= radiusM) {
                            continue;
                        }
                        const double u = d / radiusM;
                        const double k = norm * (1.0 - u * u) * (1.0 - u * u);
                        out.values[static_cast<std::size_t>(y) * static_cast<std::size_t>(width) + static_cast<std::size_t>(x)] +=
                            static_cast<float>(k * weight * 1.0e6);
                    }
                }
            }
        }
    }
    return out;
}

GridStats gridStats(const Grid& grid, const Geometry* mask) {
    GridStats s;
    if (!grid.valid()) {
        return s;
    }
    double sum = 0.0;
    double sq = 0.0;
    s.min = std::numeric_limits<double>::max();
    s.max = std::numeric_limits<double>::lowest();
    const double cellArea = grid.cellWidthM() * grid.cellHeightM();
    for (int y = 0; y < grid.height; ++y) {
        for (int x = 0; x < grid.width; ++x) {
            if (mask != nullptr) {
                const Coord c = grid.centreOf(x, y);
                if (!pointInGeometry(*mask, c.lon, c.lat)) {
                    continue;
                }
            }
            const float v = grid.at(x, y);
            if (std::isnan(v)) {
                ++s.holes;
                continue;
            }
            ++s.cells;
            sum += v;
            sq += static_cast<double>(v) * v;
            s.min = std::min(s.min, static_cast<double>(v));
            s.max = std::max(s.max, static_cast<double>(v));
        }
    }
    if (s.cells > 0) {
        s.mean = sum / static_cast<double>(s.cells);
        s.stddev = std::sqrt(std::max(sq / static_cast<double>(s.cells) - s.mean * s.mean, 0.0));
        s.areaSqM = cellArea * static_cast<double>(s.cells);
    } else {
        s.min = 0.0;
        s.max = 0.0;
    }
    return s;
}

CutFill cutFill(const Grid& dem, double planeM, const Geometry* mask) {
    CutFill r;
    if (!dem.valid()) {
        return r;
    }
    const double cellArea = dem.cellWidthM() * dem.cellHeightM();
    for (int y = 0; y < dem.height; ++y) {
        for (int x = 0; x < dem.width; ++x) {
            if (mask != nullptr) {
                const Coord c = dem.centreOf(x, y);
                if (!pointInGeometry(*mask, c.lon, c.lat)) {
                    continue;
                }
            }
            const float v = dem.at(x, y);
            if (std::isnan(v)) {
                continue;
            }
            const double d = static_cast<double>(v) - planeM;
            if (d > 0) {
                r.cutM3 += d * cellArea;
            } else {
                r.fillM3 += -d * cellArea;
            }
            r.areaSqM += cellArea;
        }
    }
    return r;
}

}
