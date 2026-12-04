#include <catch2/catch_test_macros.hpp>

#include "sa/offline/TilePlan.h"

using namespace sa::offline;

namespace {

Area box() { return Area{46.0, -106.0, 48.0, -104.0, {}}; }

}  // namespace

TEST_CASE("an outline that fills its box plans the same tiles as the box") {
    Area square = box();
    square.outline = {{-106.0, 46.0}, {-104.0, 46.0}, {-104.0, 48.0}, {-106.0, 48.0}};
    CHECK(planTiles(square, 6, 10, "{z}/{x}/{y}").size() == planTiles(box(), 6, 10, "{z}/{x}/{y}").size());
    CHECK(estimateTileCount(square, 6, 10) == estimateTileCount(box(), 6, 10));
}

TEST_CASE("a triangle plans only the tiles it covers, and the estimate counts the same tiles") {
    Area triangle = box();
    triangle.outline = {{-106.0, 46.0}, {-104.0, 46.0}, {-106.0, 48.0}};
    const auto all = planTiles(box(), 10, 10, "{z}/{x}/{y}");
    const auto some = planTiles(triangle, 10, 10, "{z}/{x}/{y}");
    CHECK(some.size() < all.size());
    CHECK(some.size() > all.size() / 2);
    CHECK(estimateTileCount(triangle, 10, 10) == static_cast<std::int64_t>(some.size()));
    // The tile at the box's north-east corner is beyond the triangle's long edge.
    const int x = lonToTileX(-104.01, 10);
    const int y = latToTileY(47.99, 10);
    CHECK_FALSE(tileTouches(triangle, 10, x, y));
    CHECK(tileTouches(triangle, 10, lonToTileX(-105.99, 10), latToTileY(46.01, 10)));
}

TEST_CASE("a lasso shaped like a U leaves out the tiles in its notch") {
    Area u = box();
    u.outline = {{-106.0, 46.0}, {-104.0, 46.0}, {-104.0, 48.0}, {-104.5, 48.0},
                 {-104.5, 46.5}, {-105.5, 46.5}, {-105.5, 48.0}, {-106.0, 48.0}};
    CHECK_FALSE(tileTouches(u, 10, lonToTileX(-105.0, 10), latToTileY(47.5, 10)));
    CHECK(tileTouches(u, 10, lonToTileX(-105.0, 10), latToTileY(46.2, 10)));
    CHECK(tileTouches(u, 10, lonToTileX(-105.8, 10), latToTileY(47.5, 10)));
}

TEST_CASE("an outline smaller than one tile still plans the tile under it") {
    Area tiny{47.0, -104.9, 47.0001, -104.8999, {{-104.9, 47.0}, {-104.8999, 47.0}, {-104.9, 47.0001}}};
    CHECK(planTiles(tiny, 5, 12, "{z}/{x}/{y}").size() == 8);
    CHECK(estimateTileCount(tiny, 5, 12) == 8);
}

TEST_CASE("a huge outlined area is estimated from its share of the box") {
    Area wide{-60.0, -170.0, 70.0, 170.0, {{-170.0, -60.0}, {170.0, -60.0}, {-170.0, 70.0}}};
    const std::int64_t boxed = estimateTileCount(Area{-60.0, -170.0, 70.0, 170.0, {}}, 14, 14);
    const std::int64_t shaped = estimateTileCount(wide, 14, 14);
    CHECK(shaped < boxed);
    CHECK(shaped > boxed / 3);
}
