// Checks boxes against recorded results.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <fstream>
#include <span>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "sa/geo/Bounds.h"

using json = nlohmann::json;
using Catch::Matchers::WithinAbs;
using sa::geo::Bounds;
using sa::geo::LatLng;

namespace {

json loadVectors(const std::string& name) {
    const std::string path = std::string(SA_VECTORS_DIR) + "/" + name;
    std::ifstream in(path);
    REQUIRE_FALSE(in.fail());  // a missing fixture must fail loudly, not vacuously pass
    json j;
    in >> j;
    return j;
}

// A coordinate component travels as a number, or as one of the strings JSON cannot carry.
double component(const json& v) {
    if (v.is_string()) {
        const std::string s = v.get<std::string>();
        if (s == "NaN") return std::nan("");
        if (s == "Infinity") return INFINITY;
        if (s == "-Infinity") return -INFINITY;
        FAIL("unexpected string component: " << s);
    }
    return v.get<double>();
}

}  // namespace

TEST_CASE("lat/lon bounds match the JS latLngBounds", "[geo][golden]") {
    const json v = loadVectors("bounds.json");
    REQUIRE(v.at("cases").size() == 8);

    for (const auto& c : v.at("cases")) {
        INFO("case: " << c.at("name").get<std::string>());

        std::vector<LatLng> points;
        for (const auto& p : c.at("points")) {
            points.push_back({component(p.at("lat")), component(p.at("lng"))});
        }
        const Bounds b = Bounds::fromPoints(std::span<const LatLng>(points));

        // The values must match exactly.
        CHECK(b.south() == c.at("south").get<double>());
        CHECK(b.north() == c.at("north").get<double>());
        CHECK(b.west() == c.at("west").get<double>());
        CHECK(b.east() == c.at("east").get<double>());

        const LatLng ctr = b.center();
        CHECK(ctr.lat == c.at("centerLat").get<double>());
        CHECK(ctr.lng == c.at("centerLng").get<double>());

        for (const auto& probe : c.at("contains")) {
            INFO("  probe " << probe.at("lat") << "," << probe.at("lng"));
            const bool inside = b.contains({probe.at("lat").get<double>(), probe.at("lng").get<double>()});
            CHECK(inside == probe.at("inside").get<bool>());
        }

        const auto& pj = c.at("pad");
        const Bounds padded = b.pad(pj.at("ratio").get<double>());
        // Pad is arithmetic on the span.
        CHECK_THAT(padded.south(), WithinAbs(pj.at("south").get<double>(), 1e-9));
        CHECK_THAT(padded.north(), WithinAbs(pj.at("north").get<double>(), 1e-9));
        CHECK_THAT(padded.west(), WithinAbs(pj.at("west").get<double>(), 1e-9));
        CHECK_THAT(padded.east(), WithinAbs(pj.at("east").get<double>(), 1e-9));
    }
}

TEST_CASE("the corners and toArray agree with the edges", "[geo]") {
    // The corners and the array use the same edges.
    const std::vector<LatLng> pts = {{45.5, -122.5}, {47.6, -122.3}};
    const Bounds b = Bounds::fromPoints(std::span<const LatLng>(pts));

    CHECK(b.southWest().lat == b.south());
    CHECK(b.southWest().lng == b.west());
    CHECK(b.northEast().lat == b.north());
    CHECK(b.northEast().lng == b.east());
    CHECK(b.northWest().lat == b.north());
    CHECK(b.northWest().lng == b.west());
    CHECK(b.southEast().lat == b.south());
    CHECK(b.southEast().lng == b.east());

    const auto arr = b.toArray();
    CHECK(arr[0][0] == b.south());
    CHECK(arr[0][1] == b.west());
    CHECK(arr[1][0] == b.north());
    CHECK(arr[1][1] == b.east());
}
