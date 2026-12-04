// Checks UTM and MGRS against recorded results.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>
#include <nlohmann/json.hpp>

#include <cstdint>
#include <fstream>
#include <string>

#include "sa/geo/Utm.h"

using json = nlohmann::json;
using Catch::Matchers::WithinAbs;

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

TEST_CASE("UTM forward matches the JS implementation exactly", "[geo][golden]") {
    const json v = loadVectors("coords-golden.json");
    REQUIRE(v.at("forward").size() == 13);

    for (const auto& c : v.at("forward")) {
        const auto name = c.at("name").get<std::string>();
        INFO("vector: " << name);

        const auto got = sa::geo::components(c.at("lat").get<double>(), c.at("lng").get<double>());
        CHECK(got.zone == c.at("zone").get<int>());
        CHECK(std::string(1, got.band) == c.at("band").get<std::string>());
        CHECK(got.easting == c.at("easting").get<std::int64_t>());
        CHECK(got.northing == c.at("northing").get<std::int64_t>());

        CHECK(sa::geo::toUtmString(c.at("lat").get<double>(), c.at("lng").get<double>()) ==
              c.at("utm").get<std::string>());
        CHECK(sa::geo::toMgrs(c.at("lat").get<double>(), c.at("lng").get<double>()) ==
              c.at("mgrs").get<std::string>());
    }
}

TEST_CASE("UTM inverse matches the JS implementation", "[geo][golden]") {
    const json v = loadVectors("coords-golden.json");
    REQUIRE(v.at("inverse").size() == 13);

    for (const auto& c : v.at("inverse")) {
        INFO("vector: " << c.at("name").get<std::string>());
        const auto got = sa::geo::toLatLon(c.at("zone").get<int>(), c.at("isNorth").get<bool>(),
                                             c.at("easting").get<double>(),
                                             c.at("northing").get<double>());
        CHECK_THAT(got.lat, WithinAbs(c.at("expectedLat").get<double>(), 1e-9));
        CHECK_THAT(got.lon, WithinAbs(c.at("expectedLng").get<double>(), 1e-9));
    }
}

TEST_CASE("south-west Norway widens zone 32", "[geo][regression]") {
    // Bergen is in zone 32.
    CHECK(sa::geo::zoneFor(60.39, 5.32) == 32);
    CHECK(sa::geo::zoneFor(55.9, 5.32) == 31);   // just south of the exception
    CHECK(sa::geo::zoneFor(64.1, 5.32) == 31);   // just north of it
}

TEST_CASE("Svalbard uses zones 31/33/35/37", "[geo][regression]") {
    CHECK(sa::geo::zoneFor(78.2232, 15.6469) == 33);
    CHECK(sa::geo::zoneFor(78.0, 5.0) == 31);
    CHECK(sa::geo::zoneFor(78.0, 25.0) == 35);
    CHECK(sa::geo::zoneFor(78.0, 35.0) == 37);
}

TEST_CASE("band X is 12 degrees tall", "[geo][regression]") {
    // Band X reaches past 80 north.
    CHECK(sa::geo::bandFor(72.0) == 'X');
    CHECK(sa::geo::bandFor(81.5) == 'X');
    CHECK(sa::geo::bandFor(83.999) == 'X');
    CHECK(sa::geo::bandFor(84.0) == 'Z');   // outside UTM
    CHECK(sa::geo::bandFor(-80.0) == 'C');
    CHECK(sa::geo::bandFor(-80.001) == 'Z');
}

TEST_CASE("the antimeridian has one answer, not two", "[geo][defect-001]") {
    // A wrapped longitude must project in its own zone.
    CHECK(sa::geo::toMgrs(45.0, 180.0) == sa::geo::toMgrs(45.0, -180.0));
    CHECK(sa::geo::zoneFor(45.0, 180.0) == 1);
    CHECK(sa::geo::components(45.0, 180.0).easting > 0);
}
