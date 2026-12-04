// Checks sun times against recorded results.

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <fstream>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

#include "sa/geo/Sun.h"

using json = nlohmann::json;

namespace {

json loadVectors(const std::string& name) {
    const std::string path = std::string(SA_VECTORS_DIR) + "/" + name;
    std::ifstream in(path);
    REQUIRE_FALSE(in.fail());  // a missing fixture must fail loudly, not vacuously pass
    json j;
    in >> j;
    return j;
}

std::optional<double> time(const json& c, const char* key) {
    const json& v = c.at(key);
    return v.is_null() ? std::nullopt : std::optional<double>(v.get<double>());
}

bool sameTime(const std::optional<double>& ours, const std::optional<double>& theirs) {
    if (ours.has_value() != theirs.has_value()) {
        return false;
    }
    return !ours || std::abs(*ours - *theirs) <= 1.0;
}

sa::geo::SunTimes worked(const json& c) {
    return sa::geo::sunTimes(c.at("lat").get<double>(), c.at("lng").get<double>(), c.at("when").get<double>());
}

}  // namespace

TEST_CASE("sun times match the JS to the millisecond", "[geo][golden]") {
    const json v = loadVectors("sun.json");
    REQUIRE_FALSE(v.at("times").empty());
    for (const auto& c : v.at("times")) {
        INFO(c.dump());
        const sa::geo::SunTimes s = worked(c);
        CHECK(sameTime(s.sunriseMs, time(c, "sunrise")));
        CHECK(sameTime(s.sunsetMs, time(c, "sunset")));
        CHECK(sameTime(s.dawnMs, time(c, "dawn")));
        CHECK(sameTime(s.duskMs, time(c, "dusk")));
        CHECK(sameTime(s.solarNoonMs, time(c, "solarNoon")));
    }
}

TEST_CASE("polar day and night have neither a sunrise nor a sunset", "[geo][golden]") {
    const json v = loadVectors("sun.json");
    int polar = 0;
    for (const auto& c : v.at("times")) {
        const bool theirs = c.at("sunrise").is_null() && c.at("sunset").is_null();
        INFO(c.dump());
        CHECK(worked(c).polar() == theirs);
        polar += theirs ? 1 : 0;
    }
    // The fixture has to hold some, or the check above proves nothing about them.
    CHECK(polar > 0);
}

TEST_CASE("lengths of time are written as Point Info writes them", "[geo][golden]") {
    const json v = loadVectors("sun.json");
    REQUIRE_FALSE(v.at("durations").empty());
    for (const auto& c : v.at("durations")) {
        INFO(c.dump());
        CHECK(sa::geo::formatDuration(c.at("ms").get<double>()) == c.at("text").get<std::string>());
    }
}
