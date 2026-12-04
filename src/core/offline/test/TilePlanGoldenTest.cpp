#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <string>

#include <nlohmann/json.hpp>

#include "sa/offline/TilePlan.h"

using json = nlohmann::json;
namespace off = sa::offline;

namespace {

json loadVectors(const std::string& name) {
    std::ifstream in(std::string(SA_VECTORS_DIR) + "/" + name);
    REQUIRE_FALSE(in.fail());
    json j;
    in >> j;
    return j;
}

off::Area areaOf(const json& c) {
    return off::Area{c.at("minLat").get<double>(), c.at("minLon").get<double>(), c.at("maxLat").get<double>(),
                     c.at("maxLon").get<double>(), {}};
}

}  // namespace

TEST_CASE("the tile estimate for an area matches the web app, case for case") {
    const json v = loadVectors("offline-plan.json");
    REQUIRE(v.at("cases").size() >= 30);
    for (const json& c : v.at("cases")) {
        INFO(c.at("name").get<std::string>() << " z" << c.at("minZoom") << "-" << c.at("maxZoom"));
        CHECK(off::estimateTileCount(areaOf(c), c.at("minZoom").get<int>(), c.at("maxZoom").get<int>()) ==
              c.at("estimate").get<std::int64_t>());
    }
}

TEST_CASE("the tile plan for an area matches the web app, tile for tile and URL for URL") {
    const json v = loadVectors("offline-plan.json");
    const std::string tpl = v.at("template").get<std::string>();
    int planned = 0;
    for (const json& c : v.at("cases")) {
        if (!c.contains("plan")) {
            continue;
        }
        ++planned;
        INFO(c.at("name").get<std::string>() << " z" << c.at("minZoom") << "-" << c.at("maxZoom"));
        const auto plan = off::planTiles(areaOf(c), c.at("minZoom").get<int>(), c.at("maxZoom").get<int>(), tpl);
        const json& expected = c.at("plan");
        REQUIRE(plan.size() == expected.size());
        for (std::size_t i = 0; i < plan.size(); ++i) {
            const json& e = expected[i];
            CHECK(plan[i].z == e[0].get<int>());
            CHECK(plan[i].x == e[1].get<int>());
            CHECK(plan[i].y == e[2].get<int>());
            CHECK(plan[i].url == e[3].get<std::string>());
            CHECK(off::tileId(plan[i].z, plan[i].x, plan[i].y) == e[4].get<std::uint64_t>());
        }
    }
    CHECK(planned >= 20);
}

TEST_CASE("tiles are numbered along the Hilbert curve as the web app numbers them") {
    const json v = loadVectors("offline-plan.json");
    for (const json& t : v.at("tileIds")) {
        INFO(t.dump());
        CHECK(off::tileId(t[0].get<int>(), t[1].get<int>(), t[2].get<int>()) == t[3].get<std::uint64_t>());
    }
    CHECK_THROWS(off::tileId(27, 0, 0));
    CHECK_THROWS(off::tileId(2, 4, 0));
}
