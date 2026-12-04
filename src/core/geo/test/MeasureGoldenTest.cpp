// Checks the measure tools against recorded results.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cmath>
#include <cstddef>
#include <fstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "sa/geo/Measure.h"

using json = nlohmann::json;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
using sa::geo::LatLng;
using sa::geo::MeasureSession;
using sa::geo::MeasureTool;

namespace {

json loadVectors(const std::string& name) {
    const std::string path = std::string(SA_VECTORS_DIR) + "/" + name;
    std::ifstream in(path);
    REQUIRE_FALSE(in.fail());  // a missing fixture must fail loudly, not vacuously pass
    json j;
    in >> j;
    return j;
}

LatLng latLng(const json& p) { return LatLng{p.at("lat").get<double>(), p.at("lng").get<double>()}; }

std::vector<LatLng> latLngs(const json& points) {
    std::vector<LatLng> out;
    for (const auto& p : points) {
        out.push_back(latLng(p));
    }
    return out;
}

MeasureSession measured(MeasureTool tool, const std::vector<LatLng>& points) {
    MeasureSession session = MeasureSession::start(tool);
    for (const LatLng& p : points) {
        session = session.tap(p);
    }
    return session;
}

// Two points about 1.2 km apart in Denver, a third that closes a triangle.
constexpr LatLng kA{39.7392, -104.9903};
constexpr LatLng kB{39.7500, -104.9903};
constexpr LatLng kC{39.7500, -104.9750};
constexpr LatLng kNewYork{40.7128, -74.0060};

const bool kYearPinned = (sa::geo::setDeclinationYearForTesting(2026.0), true);

}  // namespace

TEST_CASE("bearings, areas and declinations match the JS", "[geo][golden]") {
    const json v = loadVectors("measure.json");
    REQUIRE_FALSE(v.at("bearings").empty());
    for (const auto& c : v.at("bearings")) {
        INFO(c.dump());
        CHECK_THAT(sa::geo::initialBearingDeg(latLng(c.at("from")), latLng(c.at("to"))),
                   WithinAbs(c.at("deg").get<double>(), 1e-9));
    }
    for (const auto& c : v.at("areas")) {
        INFO(c.at("name").get<std::string>());
        const double expected = c.at("m2").get<double>();
        CHECK_THAT(sa::geo::ringAreaSqM(latLngs(c.at("ring"))), WithinRel(expected, 1e-12));
    }
    for (const auto& c : v.at("declinations")) {
        INFO(c.dump());
        CHECK_THAT(sa::geo::declinationDeg(c.at("lat").get<double>(), c.at("lng").get<double>()),
                   WithinAbs(c.at("deg").get<double>(), 1e-9));
    }
}

TEST_CASE("distances and areas read as the JS writes them", "[geo][golden]") {
    const json v = loadVectors("measure.json");
    REQUIRE_FALSE(v.at("distances").empty());
    for (const auto& c : v.at("distances")) {
        INFO(c.dump());
        CHECK(sa::geo::formatDistance(c.at("metres").get<double>(), c.at("metric").get<bool>()) ==
              c.at("text").get<std::string>());
    }
    for (const auto& c : v.at("areaTexts")) {
        INFO(c.dump());
        const double m2 = c.at("m2").get<double>();
        CHECK(sa::geo::formatArea(m2, true) == c.at("metric").get<std::string>());
        CHECK(sa::geo::formatArea(m2, false) == c.at("imperial").get<std::string>());
        CHECK(sa::geo::formatAreaBoth(m2) == c.at("both").get<std::string>());
    }
}

TEST_CASE("the measure readouts read as the JS writes them", "[geo][golden]") {
    const json v = loadVectors("measure.json");
    for (const auto& c : v.at("bearingReadouts")) {
        INFO(c.dump());
        const bool metric = c.at("metric").get<bool>();
        const MeasureSession bearing = measured(MeasureTool::Bearing, {latLng(c.at("from")), latLng(c.at("to"))});
        REQUIRE(bearing.readout(metric).has_value());
        CHECK(*bearing.readout(metric) == c.at("text").get<std::string>());
    }
    for (const auto& c : v.at("distanceReadouts")) {
        INFO(c.dump());
        const bool metric = c.at("metric").get<bool>();
        const MeasureSession line = measured(MeasureTool::Distance, latLngs(c.at("points")));
        REQUIRE(line.readout(metric).has_value());
        CHECK(*line.readout(metric) == c.at("live").get<std::string>());
        CHECK(*line.finish().readout(metric) == c.at("total").get<std::string>());
    }
    for (const auto& c : v.at("areaReadouts")) {
        INFO(c.dump());
        const MeasureSession area = measured(MeasureTool::Area, latLngs(c.at("ring")));
        REQUIRE(area.readout(false).has_value());
        CHECK(*area.readout(false) == c.at("text").get<std::string>());
        CHECK(*area.finish().readout(true) == c.at("text").get<std::string>());  // both systems, either way
    }
    for (const auto& c : v.at("legs")) {
        INFO(c.dump());
        const auto status =
            sa::geo::legStatus(latLngs(c.at("points")), latLng(c.at("pointer")), c.at("metric").get<bool>());
        REQUIRE(status.has_value());
        CHECK(*status == c.at("text").get<std::string>());
    }
}

TEST_CASE("declination points the way the field does, within the bound of the dipole", "[geo]") {
    CHECK(sa::geo::declinationDeg(45.52, -122.68) > 0.0);   // Portland, about +15
    CHECK(sa::geo::declinationDeg(39.74, -104.99) > 0.0);   // Denver, about +8
    CHECK(sa::geo::declinationDeg(-33.86, 151.21) > 0.0);   // Sydney, about +12.7
    CHECK(sa::geo::declinationDeg(61.22, -149.90) > 0.0);   // Anchorage, about +15.5
    CHECK(sa::geo::declinationDeg(64.15, -21.94) < 0.0);    // Reykjavik, about -11

    struct Known {
        double lat, lon, real;
    };
    for (const Known k : {Known{45.52, -122.68, 14.5}, Known{39.74, -104.99, 7.5}, Known{51.50, -0.13, 1.2}, Known{44.26, -72.58, -13.7}}) {
        INFO("at " << k.lat << ", " << k.lon);
        CHECK(std::abs(sa::geo::declinationDeg(k.lat, k.lon) - k.real) < sa::geo::kDeclinationUncertaintyDeg);
    }
    // Magnetic is true less an easterly declination.
    const double portland = sa::geo::declinationDeg(45.52, -122.68);
    const std::string answer = sa::geo::bearingReadout({45.52, -122.68}, {45.52, -122.5}, portland, true);
    CHECK(answer.find("Magnetic: 7") != std::string::npos);
}

TEST_CASE("a bearing settles itself on its second point and takes no third", "[geo]") {
    const MeasureSession one = measured(MeasureTool::Bearing, {kA});
    CHECK_FALSE(one.settled);
    CHECK_FALSE(one.readout(true).has_value());

    const MeasureSession two = one.tap(kB);
    CHECK(two.settled);
    CHECK_FALSE(two.armed());
    CHECK(two.readout(true).has_value());
    CHECK(two.tap(kC).points.size() == 2);
    CHECK_FALSE(two.canUndo());
}

TEST_CASE("a measurement finishes at its minimum, and keeps what it drew", "[geo]") {
    CHECK(MeasureSession::minimumPoints(MeasureTool::Distance) == 2);
    CHECK(MeasureSession::minimumPoints(MeasureTool::Profile) == 2);
    CHECK(MeasureSession::minimumPoints(MeasureTool::Area) == 3);

    // Too few points are refused.
    CHECK_FALSE(measured(MeasureTool::Distance, {kA}).finish().settled);
    CHECK_FALSE(measured(MeasureTool::Area, {kA, kB}).finish().settled);
    CHECK_FALSE(measured(MeasureTool::Area, {kA, kB}).readout(true).has_value());  // two points enclose nothing

    const MeasureSession done = measured(MeasureTool::Distance, {kA, kB}).finish();
    CHECK(done.settled);
    CHECK(done.tap(kC).points.size() == 2);
    CHECK(done.readout(true)->starts_with("Total distance: "));
    CHECK(measured(MeasureTool::Distance, {kA, kB}).readout(true)->starts_with("Distance: "));

    // A profile's answer is its chart, not a number while it is drawn.
    const MeasureSession profile = measured(MeasureTool::Profile, {kA, kB});
    CHECK(profile.canFinish());
    CHECK_FALSE(profile.readout(true).has_value());
}

TEST_CASE("undo takes back one point and stops at empty", "[geo]") {
    const MeasureSession two = measured(MeasureTool::Distance, {kA, kB});
    CHECK(two.undo().points.size() == 1);
    CHECK(two.undo().undo().points.empty());
    CHECK(two.undo().undo().undo().armed());  // nothing to take back is not a disarm
}

TEST_CASE("a bearing takes its declination at its first point", "[geo]") {
    // Continental, because the declination rounds to a tenth and a short leg's two ends answer alike.
    const MeasureSession leg = measured(MeasureTool::Bearing, {kA, kNewYork});
    const double atStart = sa::geo::declinationDeg(kA.lat, kA.lng);
    const double atEnd = sa::geo::declinationDeg(kNewYork.lat, kNewYork.lng);
    REQUIRE(atStart != atEnd);
    CHECK(*leg.readout(true) == sa::geo::bearingReadout(kA, kNewYork, atStart, true));
    CHECK(*leg.readout(true) != sa::geo::bearingReadout(kA, kNewYork, atEnd, true));
}

TEST_CASE("the prompt counts the points and says what finishes the tool", "[geo]") {
    CHECK(MeasureSession::start(MeasureTool::Distance).prompt() ==
          "Click to add points · Double-click to finish the measurement");
    CHECK(measured(MeasureTool::Area, {kA}).prompt() == "1 point — 2 more for an area");
    CHECK(measured(MeasureTool::Area, {kA, kB, kC}).prompt() ==
          "3 points — double-click or Done to finish the area");
    CHECK(MeasureSession::start(MeasureTool::Bearing).prompt() == "Click the start point for the bearing line");
    CHECK(measured(MeasureTool::Bearing, {kA}).prompt() == "Now click the second point");
    CHECK(measured(MeasureTool::Bearing, {kA, kB}).prompt().empty());  // Nothing more to add.
}
