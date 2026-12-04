// Checks the coordinate parser against recorded results.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <fstream>
#include <string>

#include <nlohmann/json.hpp>

#include "sa/geo/CoordParse.h"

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

TEST_CASE("coordinate parsing matches the JS implementation", "[geo][golden]") {
    const json v = loadVectors("coord-parse.json");
    REQUIRE(v.at("cases").size() == 65);
    // Guard the balance the fixture advertises.
    REQUIRE(v.at("_counts").at("parsed").get<int>() == 48);
    REQUIRE(v.at("_counts").at("refused").get<int>() == 17);

    for (const auto& c : v.at("cases")) {
        const auto input = c.at("input").get<std::string>();
        INFO("input: " << input);
        const auto got = sa::geo::parseCoordinate(input);

        if (!c.at("parsed").get<bool>()) {
            CHECK_FALSE(got.has_value());
            continue;
        }

        REQUIRE(got.has_value());
        // The inverse projection is exact to 1e-9 degrees.
        CHECK_THAT(got->lat, WithinAbs(c.at("lat").get<double>(), 1e-9));
        CHECK_THAT(got->lon, WithinAbs(c.at("lon").get<double>(), 1e-9));
        CHECK(std::string(sa::geo::kindName(got->kind)) == c.at("kind").get<std::string>());
        CHECK(got->swapped == c.at("swapped").get<bool>());
    }
}

TEST_CASE("pasted text too long to be a coordinate is refused rather than crashing", "[geo]") {
    // Very long input must not crash.
    const std::string big(400, '1');
    CHECK_FALSE(sa::geo::parseCoordinate(big + ", 2").has_value());
    CHECK_FALSE(sa::geo::parseCoordinate("45.5, " + big).has_value());
    CHECK_FALSE(sa::geo::parseCoordinate(big + "\xC2\xB0" "30'N, 122\xC2\xB0W").has_value());

    // Under the cap the regexes do run, and must neither throw nor accept.
    CHECK_FALSE(sa::geo::parseCoordinate(std::string(240, '1') + ", 2").has_value());
    std::string soup;
    for (int i = 0; i < 60; ++i) {
        soup += "N ";
    }
    CHECK_FALSE(sa::geo::parseCoordinate(soup + "E 1 2").has_value());
}

TEST_CASE("DELIBERATE DIVERGENCE: a real coordinate padded past the cap is refused", "[geo]") {
    const std::string padded = "45.5, -122.5" + std::string(300, ' ');
    REQUIRE(padded.size() > sa::geo::kMaxCoordinateInputBytes);
    CHECK_FALSE(sa::geo::parseCoordinate(padded).has_value());
    CHECK(sa::geo::parseCoordinate("45.5, -122.5" + std::string(200, ' ')).has_value());
}

TEST_CASE("normalizeCoordText matches the JS implementation", "[geo][golden]") {
    const json v = loadVectors("coord-parse.json");
    REQUIRE(v.at("normalise").size() == 10);

    for (const auto& c : v.at("normalise")) {
        const std::string input = c.at("input").is_null() ? "" : c.at("input").get<std::string>();
        INFO("input: " << input);
        CHECK(sa::geo::normalizeCoordText(input) == c.at("output").get<std::string>());
    }
}
