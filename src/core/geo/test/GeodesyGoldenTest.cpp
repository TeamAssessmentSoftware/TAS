// Checks distances against recorded results.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <fstream>
#include <string>

#include <nlohmann/json.hpp>

#include "sa/geo/Geodesy.h"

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

TEST_CASE("great-circle distance matches the JS implementation", "[geo][golden]") {
    const json v = loadVectors("geodesy.json");
    CHECK(v.at("earthRadiusM").get<int>() == 6371000);
    REQUIRE(v.at("distances").size() == 6);

    for (const auto& c : v.at("distances")) {
        INFO("vector: " << c.at("name").get<std::string>());
        const double got = sa::geo::distanceMeters(
            c.at("aLat").get<double>(), c.at("aLng").get<double>(),
            c.at("bLat").get<double>(), c.at("bLng").get<double>());
        CHECK_THAT(got, WithinAbs(c.at("expectedMeters").get<double>(), 1e-6));
    }
}
