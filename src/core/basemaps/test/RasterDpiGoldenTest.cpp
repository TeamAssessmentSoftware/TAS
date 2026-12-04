// Checks tile sizes against recorded results.

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <fstream>
#include <string>

#include <nlohmann/json.hpp>

#include "sa/basemaps/RasterDpi.h"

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

TEST_CASE("raster zoom shift matches the JS for every tile size", "[basemaps][golden]") {
    const json v = loadVectors("raster-dpi.json");

    CHECK(v.at("tileSizeStd").get<int>() == bm::kRasterTileSizeStd);
    CHECK(v.at("tileSizeHiDpi").get<int>() == bm::kRasterTileSizeHiDpi);

    REQUIRE(v.at("zoomShift").size() == 4);
    for (const auto& c : v.at("zoomShift")) {
        const int size = c.at("size").get<int>();
        INFO("tile size " << size);
        CHECK(bm::rasterZoomShift(size) == c.at("shift").get<int>());
    }
}

TEST_CASE("raster tile size matches the JS on device profile and network", "[basemaps][golden]") {
    const json v = loadVectors("raster-dpi.json");
    REQUIRE(v.at("chooseTileSize").size() == 6);

    for (const auto& c : v.at("chooseTileSize")) {
        const double dpr = c.at("devicePixelRatio").get<double>();
        const bool metered = c.at("metered").get<bool>();
        INFO("dpr " << dpr << " metered " << metered);
        // constrained defaults false, which is what every generated case means.
        CHECK(bm::chooseRasterTileSize(dpr, metered) == c.at("tileSize").get<int>());
    }
}

TEST_CASE("a constrained device declines hi-DPI even when the pixels are there", "[basemaps]") {
    // The shipped terrain perf tier.
    CHECK(bm::chooseRasterTileSize(2.75, false, true) == bm::kRasterTileSizeStd);
    CHECK(bm::chooseRasterTileSize(3.5, false, true) == bm::kRasterTileSizeStd);
    // Unconstrained, the same hi-DPI screen keeps its sharpness.
    CHECK(bm::chooseRasterTileSize(2.75, false, false) == bm::kRasterTileSizeHiDpi);
}

TEST_CASE("a zero or NaN devicePixelRatio reads as 1, as Number(x)||1 does", "[basemaps]") {
    // A missing display ratio means standard tiles.
    CHECK(bm::chooseRasterTileSize(0.0) == bm::kRasterTileSizeStd);
    CHECK(bm::chooseRasterTileSize(std::nan("")) == bm::kRasterTileSizeStd);
}
