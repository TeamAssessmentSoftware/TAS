// Checks ArcGIS export URLs against recorded ones.

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <fstream>
#include <string>

#include <nlohmann/json.hpp>

#include "sa/basemaps/ArcgisExport.h"

using json = nlohmann::json;
namespace bm = sa::basemaps;

namespace {

json loadVectors(const std::string& name) {
    const std::string path = std::string(SA_VECTORS_DIR) + "/" + name;
    std::ifstream in(path);
    REQUIRE_FALSE(in.fail());  // a missing fixture must fail loudly, not vacuously pass
    json j;
    in >> j;
    return j;
}

}  // namespace

TEST_CASE("the Web Mercator constant matches the JS", "[basemaps][golden]") {
    const json v = loadVectors("arcgis-export.json");
    CHECK(v.at("webMercatorHalf").get<double>() == bm::kWebMercatorHalf);
}

TEST_CASE("export URLs match the JS byte for byte", "[basemaps][golden]") {
    const json v = loadVectors("arcgis-export.json");
    REQUIRE(v.at("cases").size() == 5);

    for (const auto& c : v.at("cases")) {
        const auto service = c.at("service").get<std::string>();
        const int x = c.at("x").get<int>();
        const int y = c.at("y").get<int>();
        const int z = c.at("z").get<int>();
        const bool hasLayers = !c.at("layers").is_null();
        const std::string layers = hasLayers ? c.at("layers").get<std::string>() : std::string();

        INFO("z" << z << "/" << x << "/" << y << " " << service);
        const std::string actual =
            hasLayers ? bm::arcgisExportTileUrl(service, x, y, z, layers)
                      : bm::arcgisExportTileUrl(service, x, y, z);
        CHECK(actual == c.at("url").get<std::string>());
    }
}

TEST_CASE("the bbox matches what the map engine computes", "[basemaps][golden]") {
    const json v = loadVectors("arcgis-export.json");
    REQUIRE_FALSE(v.at("engineBbox").empty());

    for (const auto& c : v.at("engineBbox")) {
        const int x = c.at("x").get<int>();
        const int y = c.at("y").get<int>();
        const int z = c.at("z").get<int>();
        const double span = (2.0 * bm::kWebMercatorHalf) / std::pow(2.0, static_cast<double>(z));
        const double minX = -bm::kWebMercatorHalf + x * span;
        const double maxY = bm::kWebMercatorHalf - y * span;

        INFO("engine z" << z << "/" << x << "/" << y);
        CHECK(bm::arcgisBbox(minX, maxY - span, minX + span, maxY) ==
              c.at("bbox").get<std::string>());
    }
}

TEST_CASE("the layers parameter is form-encoded, not left raw", "[basemaps]") {
    // Commas and colons are percent encoded.
    const std::string url =
        bm::arcgisExportTileUrl("https://example.test/MapServer", 0, 0, 1, "show:1,2,3");
    CHECK(url.find("layers=show%3A1%2C2%2C3") != std::string::npos);
    CHECK(url.find("size=256%2C256") != std::string::npos);
    CHECK(url.find("layers=show:1,2,3") == std::string::npos);
}

TEST_CASE("a trailing slash on the service URL does not double up", "[basemaps]") {
    const std::string withSlash = bm::arcgisExportTileUrl("https://example.test/MapServer/", 1, 2, 3);
    const std::string without = bm::arcgisExportTileUrl("https://example.test/MapServer", 1, 2, 3);
    CHECK(withSlash == without);
    CHECK(withSlash.find("/MapServer/export?") != std::string::npos);
}

TEST_CASE("the parameter order is fixed, not whatever a map iterates in", "[basemaps]") {
    // The order is part of the cache key.
    const std::string url =
        bm::arcgisExportTileUrl("https://example.test/MapServer", 0, 0, 1, "show:0");
    const std::string query = url.substr(url.find('?') + 1);
    CHECK(query ==
          "bbox=-20037508.342789244%2C0%2C0%2C20037508.342789244&bboxSR=3857&imageSR=3857"
          "&size=256%2C256&dpi=96&format=png32&transparent=true&f=image&layers=show%3A0");
}
