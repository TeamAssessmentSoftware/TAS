#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <fstream>
#include <string>

#include <nlohmann/json.hpp>

#include "sa/gis/Conditions.h"

using json = nlohmann::json;
using Catch::Matchers::WithinAbs;
using Catch::Matchers::WithinRel;
namespace gis = sa::gis;

namespace {

json loadVectors(const std::string& name) {
    std::ifstream in(std::string(SA_VECTORS_DIR) + "/" + name);
    REQUIRE_FALSE(in.fail());
    json j;
    in >> j;
    return j;
}

const json* responseFor(const json& responses, const std::string& needle) {
    for (const json& r : responses) {
        if (r.at(0).get<std::string>() == needle) {
            return &r.at(1);
        }
    }
    return nullptr;
}

}  // namespace

TEST_CASE("current weather is read from Open-Meteo, then MET Norway, as the web app reads it") {
    const json v = loadVectors("weather-tide.json");
    for (const json& w : v.at("weather")) {
        INFO(w.at("name").get<std::string>());
        const double lat = w.at("lat").get<double>();
        const double lon = w.at("lon").get<double>();
        const bool imperial = w.at("distUnit") != "metric";
        const json& requested = w.at("requested");
        REQUIRE(requested.size() >= 1);
        CHECK(requested.at(0).get<std::string>() == gis::openMeteoCurrentUrl(lat, lon, imperial));
        std::optional<gis::CurrentWeather> got;
        const json* primary = responseFor(w.at("responses"), "api.open-meteo.com");
        if (primary != nullptr && !primary->is_null()) {
            got = gis::parseOpenMeteoCurrent(primary->dump(), imperial);
        }
        if (!got) {
            REQUIRE(requested.size() >= 2);
            CHECK(requested.at(1).get<std::string>() == gis::metNoUrl(lat, lon));
            const json* fallback = responseFor(w.at("responses"), "api.met.no");
            if (fallback != nullptr && !fallback->is_null()) {
                got = gis::parseMetNo(fallback->dump(), imperial);
            }
        }
        const json& expected = w.at("result");
        if (expected.is_null()) {
            CHECK_FALSE(got.has_value());
            continue;
        }
        REQUIRE(got.has_value());
        CHECK_THAT(got->temperature, WithinAbs(expected.at("c").at("temperature_2m").get<double>(), 1e-9));
        CHECK_THAT(got->windSpeed, WithinAbs(expected.at("c").at("wind_speed_10m").get<double>(), 1e-9));
        CHECK(got->code.value_or(-1) == expected.at("c").at("weather_code").get<double>());
        CHECK(got->imperial == expected.at("imperial").get<bool>());
    }
}

TEST_CASE("tides are read from the marine model, and refused away from tidal water, as the web app reads them") {
    const json v = loadVectors("weather-tide.json");
    int withTide = 0;
    for (const json& t : v.at("tides")) {
        INFO(t.at("name").get<std::string>() << " at " << t.at("now").get<double>());
        const double lat = t.at("lat").get<double>();
        const double lon = t.at("lon").get<double>();
        const json& requested = t.at("requested");
        REQUIRE(requested.size() == 1);
        CHECK(requested.at(0).get<std::string>() == gis::tideUrl(lat, lon));
        const json* marine = responseFor(t.at("responses"), "marine-api.open-meteo.com");
        const auto got = marine != nullptr ? gis::parseTide(marine->dump(), lat, lon, t.at("now").get<double>())
                                           : std::nullopt;
        const json& e = t.at("result");
        if (e.is_null()) {
            CHECK_FALSE(got.has_value());
            continue;
        }
        REQUIRE(got.has_value());
        ++withTide;
        if (e.at("cur").is_null()) {
            CHECK_FALSE(got->current.has_value());
            CHECK_FALSE(got->rising.has_value());
        } else {
            REQUIRE(got->current.has_value());
            CHECK_THAT(*got->current, WithinAbs(e.at("cur").get<double>(), 1e-12));
            CHECK(got->rising.value_or(false) == e.at("rising").get<bool>());
        }
        for (const auto& [key, ours] : {std::pair{"nextHigh", got->nextHigh}, std::pair{"nextLow", got->nextLow}}) {
            if (e.at(key).is_null()) {
                CHECK_FALSE(ours.has_value());
            } else {
                REQUIRE(ours.has_value());
                CHECK_THAT(ours->t, WithinRel(e.at(key).at("t").get<double>(), 1e-15));
                CHECK_THAT(ours->h, WithinAbs(e.at(key).at("h").get<double>(), 1e-12));
            }
        }
    }
    CHECK(withTide >= 10);
}

TEST_CASE("weather codes read as the web app names them") {
    CHECK(gis::weatherLabel(0).label == "Clear");
    CHECK(gis::weatherLabel(95).glyph == "storm");
    CHECK(gis::weatherLabel(4).label == "\xE2\x80\x94");
    CHECK(gis::weatherLabel(std::nullopt).glyph == "cloud");
}
