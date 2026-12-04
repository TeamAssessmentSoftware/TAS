// Checks viewsheds and profiles against recorded results.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstdint>
#include <fstream>
#include <limits>
#include <stdexcept>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "sa/terrain/ElevationProfile.h"
#include "sa/terrain/Viewshed.h"

using json = nlohmann::json;
using Catch::Matchers::WithinAbs;
using sa::terrain::computeViewshed;
using sa::terrain::ProfilePoint;
using sa::terrain::summariseProfile;
using sa::terrain::ViewshedOptions;
using sa::terrain::visibleCount;

namespace {

const json& fixture() {
    static const json j = [] {
        const std::string path = std::string(SA_VECTORS_DIR) + "/elevation-viewshed.json";
        std::ifstream in(path);
        REQUIRE_FALSE(in.fail());  // a missing fixture must fail loudly, not vacuously pass
        json parsed;
        in >> parsed;
        return parsed;
    }();
    return j;
}

const json& caseNamed(const std::string& name) {
    for (const json& c : fixture().at("viewshed")) {
        if (c.at("name").get<std::string>() == name) {
            return c;
        }
    }
    FAIL("no viewshed case named " << name);
    throw std::logic_error("unreachable");
}

std::vector<float> elevationsOf(const json& c) {
    std::vector<float> out;
    for (const json& v : c.at("elev")) {
        // A hole travels as null, because JSON has no NaN.
        out.push_back(v.is_null() ? std::numeric_limits<float>::quiet_NaN() : static_cast<float>(v.get<double>()));
    }
    return out;
}

ViewshedOptions optionsOf(const json& c) {
    const json& o = c.at("opts");
    ViewshedOptions opt;
    opt.cellEastM = o.at("cellMx").get<double>();
    opt.cellNorthM = o.at("cellMy").get<double>();
    opt.observerHeightM = o.at("obsHeightM").get<double>();
    opt.targetHeightM = o.at("targetHeightM").get<double>();
    opt.radioMode = o.at("radioMode").get<bool>();
    return opt;
}

std::vector<std::uint8_t> maskOf(const json& c) {
    const auto mask = computeViewshed(elevationsOf(c), c.at("n").get<int>(), optionsOf(c));
    REQUIRE(mask.has_value());
    return *mask;
}

ViewshedOptions cells(double metres) {
    ViewshedOptions o;
    o.cellEastM = metres;
    o.cellNorthM = metres;
    return o;
}

}  // namespace

TEST_CASE("every viewshed mask matches the JS cell for cell", "[terrain][golden]") {
    const json& cases = fixture().at("viewshed");
    REQUIRE(cases.size() == 11);
    for (const json& c : cases) {
        INFO("case: " << c.at("name").get<std::string>());
        const std::vector<std::uint8_t> mask = maskOf(c);
        const json& expected = c.at("visible");
        REQUIRE(mask.size() == expected.size());
        std::vector<std::size_t> wrong;
        for (std::size_t i = 0; i < mask.size(); ++i) {
            if (mask[i] != expected[i].get<int>()) {
                wrong.push_back(i);
            }
        }
        INFO("cells that disagree: " << wrong.size() << (wrong.empty() ? "" : ", the first at index ")
                                     << (wrong.empty() ? std::string() : std::to_string(wrong.front())));
        CHECK(wrong.empty());
        CHECK(visibleCount(mask) == c.at("visibleCount").get<int>());
    }
}

TEST_CASE("a ridge casts its shadow away from the observer", "[terrain]") {
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 13
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdangling-reference"
#endif
    const json& c = caseNamed("a ridge casts a shadow behind it");
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 13
#pragma GCC diagnostic pop
#endif
    const int n = c.at("n").get<int>();
    const std::vector<std::uint8_t> mask = maskOf(c);
    const int centre = n / 2;
    int hiddenEast = 0;
    int hiddenWest = 0;
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            if (mask[static_cast<std::size_t>(y * n + x)] != 0) continue;
            if (x >= centre + 3) ++hiddenEast;
            if (x < centre) ++hiddenWest;
        }
    }
    CHECK(hiddenEast > 0);
    CHECK(hiddenWest == 0);
}

TEST_CASE("the radio earth sees past the optical horizon", "[terrain]") {
    const std::vector<std::uint8_t> radio = maskOf(caseNamed("radio mode sees past the optical horizon"));
    const std::vector<std::uint8_t> optical = maskOf(caseNamed("optical mode over the same ground stops sooner"));
    CHECK(visibleCount(radio) > visibleCount(optical));
    // The horizon moved outward.
    int opticalOnly = 0;
    for (std::size_t i = 0; i < radio.size(); ++i) {
        if (optical[i] == 1 && radio[i] == 0) ++opticalOnly;
    }
    CHECK(opticalOnly == 0);
}

TEST_CASE("curvature is subtracted, so the far field is not simply visible", "[terrain]") {
    // Flat ground at 8 km per cell.
    const std::vector<float> flat(21 * 21, 100.0f);
    const auto mask = computeViewshed(flat, 21, cells(8000.0));
    REQUIRE(mask.has_value());
    CHECK(visibleCount(*mask) < 30);
}

TEST_CASE("target height is honoured, and it is not the same as observer height", "[terrain]") {
    const int base = visibleCount(maskOf(caseNamed("a ridge casts a shadow behind it")));
    const int raised = visibleCount(maskOf(caseNamed("a ridge with a raised target — the shadow shrinks")));
    CHECK(raised > base);
}

TEST_CASE("a hole in the DEM does not cast a shadow", "[terrain]") {
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 13
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdangling-reference"
#endif
    const json& c = caseNamed("a DEM with holes does not stop a ray");
#if defined(__GNUC__) && !defined(__clang__) && __GNUC__ >= 13
#pragma GCC diagnostic pop
#endif
    const std::vector<std::uint8_t> mask = maskOf(c);
    const std::vector<float> elev = elevationsOf(c);
    // Every cell that has data is visible.
    int blindWithData = 0;
    for (std::size_t i = 0; i < mask.size(); ++i) {
        if (mask[i] == 0 && std::isfinite(elev[i])) ++blindWithData;
    }
    CHECK(blindWithData == 0);
}

TEST_CASE("an observer standing on nothing is refused", "[terrain]") {
    std::vector<float> holed(9 * 9, 100.0f);
    holed[4 * 9 + 4] = std::numeric_limits<float>::quiet_NaN();
    CHECK_FALSE(computeViewshed(holed, 9, cells(30.0)).has_value());
}

TEST_CASE("flat ground within the horizon is entirely visible", "[terrain]") {
    // Nothing blocks flat ground at this range.
    const std::vector<float> flat(21 * 21, 100.0f);
    const auto mask = computeViewshed(flat, 21, cells(100.0));
    REQUIRE(mask.has_value());
    CHECK(visibleCount(*mask) == 21 * 21);
}

TEST_CASE("a ramp at exactly the observer angle occludes itself", "[terrain]") {
    CHECK(visibleCount(maskOf(caseNamed("a ramp at exactly the observer angle"))) == 21);
}

TEST_CASE("a mis-sized grid is refused at the door", "[terrain]") {
    const std::vector<float> ten(10, 0.0f);
    CHECK_THROWS_AS(computeViewshed(ten, 9, cells(1.0)), std::invalid_argument);
    CHECK_THROWS_AS(computeViewshed(ten, 0, cells(1.0)), std::invalid_argument);
}

// -- elevation profile ------------------------------------------------------------

TEST_CASE("profile statistics match the JS", "[terrain][golden]") {
    const json& stats = fixture().at("stats");
    REQUIRE(stats.size() == 7);
    for (const json& c : stats) {
        INFO("series: " << c.at("name").get<std::string>());
        std::vector<ProfilePoint> points;
        double distance = 0.0;
        for (const json& e : c.at("elevs")) {
            points.push_back({distance, e.get<double>()});
            distance += 100.0;
        }
        const auto summary = summariseProfile(points);
        REQUIRE(summary.has_value());
        CHECK_THAT(summary->gainM, WithinAbs(c.at("gain").get<double>(), 1e-9));
        CHECK_THAT(summary->lossM, WithinAbs(c.at("loss").get<double>(), 1e-9));
        CHECK_THAT(summary->minM, WithinAbs(c.at("min").get<double>(), 1e-9));
        CHECK_THAT(summary->maxM, WithinAbs(c.at("max").get<double>(), 1e-9));
    }
}

TEST_CASE("loss is a magnitude, not a negative number", "[terrain]") {
    const std::vector<ProfilePoint> down{{0.0, 500.0}, {100.0, 300.0}};
    const auto out = summariseProfile(down);
    REQUIRE(out.has_value());
    CHECK(out->lossM == 200.0);
    CHECK(out->gainM == 0.0);
}

TEST_CASE("a hole is skipped without renumbering the distance axis", "[terrain]") {
    const std::vector<ProfilePoint> gap{
        {0.0, 100.0}, {1000.0, std::numeric_limits<double>::quiet_NaN()}, {2000.0, 300.0}};
    const auto out = summariseProfile(gap);
    REQUIRE(out.has_value());
    REQUIRE(out->points.size() == 2);
    CHECK(out->points[0].distanceM == 0.0);
    CHECK(out->points[1].distanceM == 2000.0);
    // The climb across a gap counts as one step.
    CHECK(out->gainM == 200.0);
}

TEST_CASE("a hole at the far end does not shorten the route", "[terrain]") {
    const std::vector<ProfilePoint> tail{
        {0.0, 100.0}, {1000.0, 200.0}, {5000.0, std::numeric_limits<double>::quiet_NaN()}};
    const auto out = summariseProfile(tail);
    REQUIRE(out.has_value());
    CHECK(out->totalDistanceM == 5000.0);
}

TEST_CASE("fewer than two readings is not a profile", "[terrain]") {
    CHECK_FALSE(summariseProfile(std::vector<ProfilePoint>{}).has_value());
    CHECK_FALSE(summariseProfile(std::vector<ProfilePoint>{{0.0, 10.0}}).has_value());
    CHECK_FALSE(summariseProfile(
                    std::vector<ProfilePoint>{{0.0, 10.0}, {1.0, std::numeric_limits<double>::quiet_NaN()}})
                    .has_value());
}

TEST_CASE("the sample cap stays inside one open-meteo request", "[terrain]") {
    CHECK(sa::terrain::kDefaultProfileSamples + 1 <= 100);
}
