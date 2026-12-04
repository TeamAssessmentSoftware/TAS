#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstdio>
#include <filesystem>
#include <numbers>
#include <string>

#include <cpl_string.h>
#include <gdal_priv.h>

#include "sa/gis/Analysis.h"
#include "sa/gis/Feature.h"
#include "sa/gis/Geoprocess.h"
#include "sa/gis/Raster.h"
#include "sa/gis/VectorIO.h"

using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using namespace sa::gis;

namespace {

void ready() {
    static bool once = [] {
        initialiseGdal(SA_GIS_DATA);
        return true;
    }();
    (void)once;
}

Path square(double west, double south, double size) {
    return Path{Coord{west, south}, Coord{west + size, south}, Coord{west + size, south + size}, Coord{west, south + size}};
}

FeatureSet polygons(const std::vector<Path>& rings) {
    FeatureSet set;
    set.name = "polys";
    set.geomType = GeomType::Polygon;
    set.fields = {Field{"name", FieldType::String}, Field{"pop", FieldType::Integer}};
    std::int64_t id = 1;
    for (const Path& r : rings) {
        Feature f;
        f.id = id;
        f.geometry = Geometry::polygon(r);
        f.values = {std::string("p") + std::to_string(id), id * 10};
        ++id;
        set.features.push_back(f);
    }
    return set;
}

std::string tempPath(const std::string& name) {
    return (std::filesystem::temp_directory_path() / ("sa_gis_" + name)).string();
}

}

TEST_CASE("a one-degree square at the equator has the area a sphere gives it") {
    const Geometry g = Geometry::polygon(square(0.0, 0.0, 1.0));
    CHECK_THAT(areaSqM(g), WithinRel(1.2391e10, 0.002));
    Geometry holed = g;
    holed.polygons.front().push_back(square(0.25, 0.25, 0.5));
    CHECK_THAT(areaSqM(holed), WithinRel(1.2391e10 * 0.75, 0.003));
}

TEST_CASE("a degree of latitude is about 111.2 km of line") {
    const Geometry g = Geometry::line(Path{Coord{10.0, 45.0}, Coord{10.0, 46.0}});
    CHECK_THAT(lengthM(g), WithinRel(111195.0, 0.001));
}

TEST_CASE("a point in a hole is not in the polygon") {
    Polygon p{square(0, 0, 10), square(4, 4, 2)};
    CHECK(pointInPolygon(p, 1, 1));
    CHECK_FALSE(pointInPolygon(p, 5, 5));
    CHECK_FALSE(pointInPolygon(p, 11, 5));
}

TEST_CASE("class breaks: equal interval, quantile and natural breaks find what they should") {
    const std::vector<double> v{1, 2, 3, 10, 11, 12, 20, 21, 22};
    const auto eq = classBreaks(v, 3, ClassMethod::EqualInterval);
    REQUIRE(eq.size() == 3);
    CHECK_THAT(eq[0], WithinAbs(8.0, 1e-9));
    CHECK_THAT(eq[2], WithinAbs(22.0, 1e-9));
    const auto nb = classBreaks(v, 3, ClassMethod::NaturalBreaks);
    REQUIRE(nb.size() == 3);
    CHECK(nb[0] == 3.0);
    CHECK(nb[1] == 12.0);
    CHECK(nb[2] == 22.0);
    const auto q = classBreaks(v, 3, ClassMethod::Quantile);
    REQUIRE(q.size() == 3);
    CHECK(q[0] == 3.0);
    CHECK(classOf(11.0, nb) == 1);
}

TEST_CASE("field statistics count, total and spread a numeric column") {
    const FeatureSet set = polygons({square(0, 0, 1), square(2, 0, 1), square(4, 0, 1)});
    const FieldStats s = fieldStats(set, 1);
    CHECK(s.count == 3);
    CHECK(s.numeric);
    CHECK(*s.sum == 60.0);
    CHECK(*s.mean == 20.0);
    CHECK(*s.median == 20.0);
    CHECK(s.unique == 3);
}

TEST_CASE("a centroid and a label point sit inside an L-shaped polygon's area") {
    const Path l{Coord{0, 0}, Coord{3, 0}, Coord{3, 1}, Coord{1, 1}, Coord{1, 3}, Coord{0, 3}};
    const Geometry g = Geometry::polygon(l);
    const auto label = labelPoint(g);
    REQUIRE(label);
    CHECK(pointInGeometry(g, label->lon, label->lat));
}

TEST_CASE("a destination and a circle keep their distance from the centre") {
    const Coord d = destination(-110.0, 44.0, 90.0, 10000.0);
    const Geometry line = Geometry::line(Path{Coord{-110.0, 44.0}, d});
    CHECK_THAT(lengthM(line), WithinRel(10000.0, 0.001));
    const Path c = circle(-110.0, 44.0, 5000.0, 64);
    CHECK_THAT(areaSqM(Geometry::polygon(c)), WithinRel(std::numbers::pi * 25.0e6, 0.01));
}

TEST_CASE("a square grid covers its bounds with labelled cells") {
    Bounds b;
    b.include(-110.0, 44.0);
    b.include(-109.99, 44.01);
    const FeatureSet grid = makeGrid(b, 500.0, GridShape::Square, "grid");
    CHECK(grid.features.size() >= 4);
    CHECK(toText(grid.features.front().values.front()) == "A1");
    const FeatureSet hex = makeGrid(b, 500.0, GridShape::Hexagon, "hex");
    REQUIRE_FALSE(hex.features.empty());
    CHECK_THAT(areaSqM(hex.features.front().geometry), WithinRel(500.0 * 500.0 * std::sqrt(3.0) / 2.0, 0.02));
}

TEST_CASE("GeoJSON written to disk reads back with its fields and geometry") {
    ready();
    const FeatureSet set = polygons({square(0, 0, 1), square(2, 0, 1)});
    const std::string path = tempPath("roundtrip.geojson");
    std::string error;
    REQUIRE(writeVector(path, set, error));
    const ReadResult r = readVector(path);
    INFO(r.error);
    REQUIRE(r.layers.size() == 1);
    const FeatureSet& back = r.layers.front();
    CHECK(back.geomType == GeomType::Polygon);
    CHECK(back.features.size() == 2);
    REQUIRE(back.fieldIndex("pop") >= 0);
    CHECK(toText(back.features[1].values[static_cast<std::size_t>(back.fieldIndex("pop"))]) == "20");
    std::filesystem::remove(path);
}

TEST_CASE("every writable format writes and reads back what it can hold") {
    ready();
    FeatureSet points;
    points.name = "pts";
    points.geomType = GeomType::Point;
    points.fields = {Field{"name", FieldType::String}, Field{"elev", FieldType::Real}};
    points.features.push_back(Feature{1, Geometry::point(-110.5, 44.4), {std::string("Summit"), 3120.5}});
    points.features.push_back(Feature{2, Geometry::point(-110.6, 44.5), {std::string("Camp"), 2400.0}});
    for (const char* ext : {"geojson", "kml", "gpx", "shp", "gpkg", "csv", "fgb"}) {
        const std::string path = tempPath(std::string("pts.") + ext);
        std::string error;
        INFO(ext);
        REQUIRE(writeVector(path, points, error));
        const ReadResult r = readVector(path);
        INFO(r.error);
        REQUIRE_FALSE(r.layers.empty());
        std::size_t total = 0;
        for (const FeatureSet& l : r.layers) {
            if (l.geomType == GeomType::Point) {
                total += l.features.size();
            }
        }
        CHECK(total == 2);
    }
}

TEST_CASE("mixed geometry splits into a layer for each kind") {
    ready();
    const std::string text = R"({"type":"FeatureCollection","features":[
        {"type":"Feature","properties":{"n":1},"geometry":{"type":"Point","coordinates":[1,2]}},
        {"type":"Feature","properties":{"n":2},"geometry":{"type":"LineString","coordinates":[[1,2],[3,4]]}},
        {"type":"Feature","properties":{"n":3},"geometry":{"type":"Polygon","coordinates":[[[0,0],[1,0],[1,1],[0,0]]]}}]})";
    const ReadResult r = readVectorText(text, "mixed.geojson");
    REQUIRE(r.layers.size() == 3);
    CHECK(r.layers[0].geomType == GeomType::Point);
    CHECK(r.layers[1].geomType == GeomType::Line);
    CHECK(r.layers[2].geomType == GeomType::Polygon);
}

TEST_CASE("a buffer of a point is a circle of the distance asked for, in metres") {
    ready();
    FeatureSet pts;
    pts.name = "p";
    pts.geomType = GeomType::Point;
    pts.features.push_back(Feature{1, Geometry::point(-110.0, 44.0), {}});
    const ToolResult r = buffer(pts, 1000.0, 16, false);
    INFO(r.error);
    REQUIRE(r.output);
    REQUIRE(r.output->features.size() == 1);
    CHECK_THAT(areaSqM(r.output->features.front().geometry), WithinRel(std::numbers::pi * 1.0e6, 0.01));
}

TEST_CASE("dissolve merges touching squares, and clip cuts a line to an area") {
    ready();
    const FeatureSet two = polygons({square(0, 0, 1), square(1, 0, 1)});
    const ToolResult d = dissolve(two, -1);
    REQUIRE(d.output);
    REQUIRE(d.output->features.size() == 1);
    CHECK(d.output->features.front().geometry.polygons.size() == 1);

    FeatureSet line;
    line.name = "l";
    line.geomType = GeomType::Line;
    line.features.push_back(Feature{1, Geometry::line(Path{Coord{-1, 0.5}, Coord{3, 0.5}}), {}});
    const ToolResult c = clip(line, polygons({square(0, 0, 1)}));
    REQUIRE(c.output);
    REQUIRE(c.output->features.size() == 1);
    CHECK_THAT(lengthM(c.output->features.front().geometry), WithinRel(111195.0, 0.01));
}

TEST_CASE("intersect keeps the overlap and both layers' fields") {
    ready();
    const FeatureSet a = polygons({square(0, 0, 2)});
    const FeatureSet b = polygons({square(1, 1, 2)});
    const ToolResult r = intersect(a, b);
    REQUIRE(r.output);
    REQUIRE(r.output->features.size() == 1);
    CHECK(r.output->fields.size() == 4);
    CHECK(r.output->fieldIndex("pop_2") >= 0);
}

TEST_CASE("an attribute query selects by OGR SQL") {
    ready();
    const FeatureSet set = polygons({square(0, 0, 1), square(2, 0, 1), square(4, 0, 1)});
    std::vector<std::size_t> hits;
    const ToolResult r = selectByAttribute(set, "pop > 15 AND name <> 'p3'", hits);
    INFO(r.error);
    REQUIRE(r.error.empty());
    REQUIRE(hits.size() == 1);
    CHECK(hits.front() == 1);
    CHECK_FALSE(selectByAttribute(set, "pop >>> 2", hits).error.empty());
}

TEST_CASE("a point is projected into UTM on its zone's central meridian") {
    ready();
    std::string error;
    const auto p = projectPoint(-111.0, 43.0, "EPSG:32612", error);
    INFO(error);
    REQUIRE(p);
    CHECK_THAT(p->x, WithinAbs(500000.0, 1.0));
    const auto back = unprojectPoint(p->x, p->y, "EPSG:32612", error);
    REQUIRE(back);
    CHECK_THAT(back->lat, WithinAbs(43.0, 1e-7));
}

TEST_CASE("terrain surfaces face the way the ground does") {
    Grid dem;
    dem.width = 21;
    dem.height = 21;
    dem.west = -110.01;
    dem.east = -109.99;
    dem.south = 43.99;
    dem.north = 44.01;
    dem.values.resize(21 * 21);
    for (int y = 0; y < 21; ++y) {
        for (int x = 0; x < 21; ++x) {
            dem.values[static_cast<std::size_t>(y * 21 + x)] = static_cast<float>(1000.0 + x * 20.0);
        }
    }
    const Grid aspect = derive(dem, Surface::Aspect);
    CHECK_THAT(aspect.at(10, 10), WithinAbs(270.0, 0.5));
    const Grid slope = derive(dem, Surface::Slope);
    const double rise = 20.0 / dem.cellWidthM();
    CHECK_THAT(slope.at(10, 10), WithinAbs(std::atan(rise) * 180.0 / std::numbers::pi, 0.2));
    const Grid shade = derive(dem, Surface::Hillshade, 270.0, 45.0);
    const Grid away = derive(dem, Surface::Hillshade, 90.0, 45.0);
    CHECK(shade.at(10, 10) > away.at(10, 10));
}

TEST_CASE("contours ring a cone at every interval") {
    ready();
    Grid dem;
    dem.width = 101;
    dem.height = 101;
    dem.west = -110.05;
    dem.east = -109.95;
    dem.south = 43.95;
    dem.north = 44.05;
    dem.values.resize(101 * 101);
    for (int y = 0; y < 101; ++y) {
        for (int x = 0; x < 101; ++x) {
            const double r = std::hypot(x - 50.0, y - 50.0);
            dem.values[static_cast<std::size_t>(y * 101 + x)] = static_cast<float>(1000.0 - r * 10.0);
        }
    }
    std::string error;
    const FeatureSet lines = contours(dem, 100.0, 0.0, 5, error);
    INFO(error);
    REQUIRE(error.empty());
    CHECK(lines.features.size() >= 4);
    for (const Feature& f : lines.features) {
        const double level = *toNumber(f.values[0]);
        CHECK(std::fmod(level, 100.0) == 0.0);
    }
}

TEST_CASE("kernel density peaks where the points gather") {
    FeatureSet pts;
    pts.geomType = GeomType::Point;
    for (int i = 0; i < 10; ++i) {
        pts.features.push_back(Feature{i + 1, Geometry::point(-110.0 + i * 1e-5, 44.0), {}});
    }
    pts.features.push_back(Feature{99, Geometry::point(-109.95, 44.04), {}});
    Bounds b;
    b.include(-110.05, 43.96);
    b.include(-109.94, 44.05);
    const Grid g = kernelDensity(pts, -1, b, 64, 64, 1500.0);
    const auto range = gridRange(g);
    REQUIRE(range);
    const int cx = static_cast<int>(std::lround((-110.0 - b.west) / (b.east - b.west) * 63));
    const int cy = static_cast<int>(std::lround((b.north - 44.0) / (b.north - b.south) * 63));
    CHECK(g.at(cx, cy) > range->hi * 0.8);
}

TEST_CASE("cut and fill of a flat plateau above a plane is its volume") {
    Grid dem;
    dem.width = 11;
    dem.height = 11;
    dem.west = 0.0;
    dem.east = 0.01;
    dem.south = 0.0;
    dem.north = 0.01;
    dem.values.assign(121, 110.0f);
    const CutFill cf = cutFill(dem, 100.0, nullptr);
    CHECK_THAT(cf.cutM3, WithinRel(10.0 * cf.areaSqM, 1e-6));
    CHECK(cf.fillM3 == 0.0);
}

TEST_CASE("a field is calculated from an SQL expression over the other fields") {
    ready();
    const FeatureSet set = polygons({square(0, 0, 1), square(2, 0, 1), square(4, 0, 1)});
    std::vector<Value> out;
    std::string error;
    REQUIRE(evaluateExpression(set, "pop * 2 + 1", out, error));
    INFO(error);
    REQUIRE(out.size() == 3);
    CHECK(toText(out[2]) == "61");
    REQUIRE(evaluateExpression(set, "upper(name) || '-x'", out, error));
    CHECK(toText(out[0]) == "P1-x");
    CHECK_FALSE(evaluateExpression(set, "nosuchfield + 1", out, error));
}

#include "sa/gis/Weather.h"

TEST_CASE("a scent cone follows the web app's plume model") {
    CHECK_THAT(coneHalfAngleDeg(0.0), WithinAbs(42.0, 1e-9));
    CHECK_THAT(coneHalfAngleDeg(100.0), WithinAbs(kHalfAngleMinDeg + 70.0 / 102.5, 1e-9));
    CHECK_THAT(coneReachM(0.0), WithinAbs(75.0, 1e-9));
    CHECK_THAT(coneReachM(12.0), WithinAbs(75.0 + 375.0 * (1.0 - std::exp(-2.0)), 1e-6));
    const auto calm = scentCone(2.0, 90.0);
    REQUIRE(calm);
    CHECK(calm->calm);
    CHECK(calm->ring);
    const auto c = scentCone(15.0, 270.0);
    REQUIRE(c);
    CHECK_FALSE(c->calm);
    CHECK_THAT(*c->bearingDeg, WithinAbs(90.0, 1e-9));
    CHECK(compassPoint(270.0) == "W");
    CHECK(compassPoint(22.0) == "NNE");
    CHECK(describeCone(*c, 15.0, 270.0).rfind("From W 15 km/h", 0) == 0);
}

TEST_CASE("wind barbs are composed and coloured as the web app draws them") {
    const Barb b = barbComposition(67.0);
    CHECK_FALSE(b.calm);
    CHECK(b.rounded == 65);
    CHECK(b.pennants == 1);
    CHECK(b.fulls == 1);
    CHECK(b.halves == 1);
    CHECK(barbComposition(2.0).calm);
    CHECK(barbComposition(3.5).rounded == 5);
    CHECK(windColour(15.0) == "#4ade80");
    Bounds box;
    box.include(-111.0, 43.0);
    box.include(-110.0, 44.0);
    const auto grid = windGrid(box, 64);
    CHECK(grid.size() <= 64);
    CHECK(grid.size() >= 49);
}

TEST_CASE("a photo's EXIF position is read and a photo without one is refused") {
    ready();
    std::string error;
    CHECK_FALSE(photoLocation(tempPath("missing.jpg"), error));
    const std::string path = tempPath("geotagged.jpg");
    GDALAllRegister();
    GDALDriver* mem = GetGDALDriverManager()->GetDriverByName("MEM");
    GDALDriver* jpeg = GetGDALDriverManager()->GetDriverByName("JPEG");
    REQUIRE(mem != nullptr);
    REQUIRE(jpeg != nullptr);
    GDALDataset* src = mem->Create("", 8, 8, 3, GDT_Byte, nullptr);
    char** options = nullptr;
    options = CSLSetNameValue(options, "EXIF_THUMBNAIL", "NO");
    src->SetMetadataItem("EXIF_GPSLatitude", "(43) (44) (26.4)");
    src->SetMetadataItem("EXIF_GPSLatitudeRef", "N");
    src->SetMetadataItem("EXIF_GPSLongitude", "(110) (48) (8.64)");
    src->SetMetadataItem("EXIF_GPSLongitudeRef", "W");
    GDALDataset* out = jpeg->CreateCopy(path.c_str(), src, FALSE, options, nullptr, nullptr);
    CSLDestroy(options);
    GDALClose(out);
    GDALClose(src);
    const auto info = photoLocation(path, error);
    INFO(error);
    REQUIRE(info);
    CHECK_THAT(info->lat, WithinAbs(43.7407, 1e-4));
    CHECK_THAT(info->lon, WithinAbs(-110.8024, 1e-4));
}
