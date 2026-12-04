// Checks sampled paths against recorded results.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cstddef>
#include <fstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "sa/geo/Path.h"

using json = nlohmann::json;
using Catch::Matchers::WithinAbs;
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

}  // namespace

TEST_CASE("a line is sampled by distance the way the JS samples it", "[geo][golden]") {
    const json v = loadVectors("profile-resample.json");
    REQUIRE(v.at("resamples").size() == 4);

    for (const auto& c : v.at("resamples")) {
        INFO("line: " << c.at("name").get<std::string>());
        std::vector<LatLng> path;
        for (const auto& p : c.at("points")) {
            path.push_back(LatLng{p.at("lat").get<double>(), p.at("lng").get<double>()});
        }
        CHECK_THAT(sa::geo::pathLengthMeters(path), WithinAbs(c.at("totalM").get<double>(), 1e-6));

        const auto got = sa::geo::resampleByDistance(path, c.at("samples").get<int>());
        REQUIRE(got.has_value());
        const json& expected = c.at("resampled");
        REQUIRE(got->size() == expected.size());
        for (std::size_t i = 0; i < expected.size(); ++i) {
            INFO("sample " << i);
            CHECK_THAT((*got)[i].lat, WithinAbs(expected[i].at("lat").get<double>(), 1e-9));
            CHECK_THAT((*got)[i].lng, WithinAbs(expected[i].at("lng").get<double>(), 1e-9));
            CHECK_THAT((*got)[i].distanceM, WithinAbs(expected[i].at("dist").get<double>(), 1e-6));
        }
    }
}

TEST_CASE("samples are spaced by distance and not by vertex", "[geo]") {
    // One 5 m segment and one 22 km one.
    const std::vector<LatLng> path{{45.0, -122.0}, {45.000045, -122.0}, {45.2, -122.0}};
    const auto got = sa::geo::resampleByDistance(path, 10);
    REQUIRE(got.has_value());
    REQUIRE(got->size() == 11u);

    int inTheShortSegment = 0;
    for (const auto& sample : *got) {
        inTheShortSegment += sample.distanceM < 10.0 ? 1 : 0;
    }
    CHECK(inTheShortSegment == 1);
    for (std::size_t i = 1; i < got->size(); ++i) {
        CHECK_THAT((*got)[i].distanceM - (*got)[i - 1].distanceM, WithinAbs(got->back().distanceM / 10.0, 1e-6));
    }
}

TEST_CASE("the last sample lands on the end and a line with no length has none", "[geo]") {
    const std::vector<LatLng> path{{45.0, -122.0}, {45.5, -122.5}};
    const auto got = sa::geo::resampleByDistance(path, 7);
    REQUIRE(got.has_value());
    CHECK(got->front().distanceM == 0.0);
    CHECK_THAT(got->back().distanceM, WithinAbs(sa::geo::pathLengthMeters(path), 1e-9));
    CHECK_THAT(got->back().lat, WithinAbs(45.5, 1e-9));
    CHECK_THAT(got->back().lng, WithinAbs(-122.5, 1e-9));

    CHECK_FALSE(sa::geo::resampleByDistance(std::vector<LatLng>{{45.0, -122.0}}, 8).has_value());
    CHECK_FALSE(sa::geo::resampleByDistance(std::vector<LatLng>{{45.0, -122.0}, {45.0, -122.0}}, 8).has_value());
}
