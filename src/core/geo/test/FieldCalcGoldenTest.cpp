#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <fstream>
#include <string>

#include <nlohmann/json.hpp>

#include "sa/geo/FieldCalc.h"

using json = nlohmann::json;

namespace {

json loadVectors(const std::string& name) {
    const std::string path = std::string(SA_VECTORS_DIR) + "/" + name;
    std::ifstream in(path);
    REQUIRE_FALSE(in.fail());
    json j;
    in >> j;
    return j;
}

}

TEST_CASE("Munter time and its wording match the web app", "[geo][golden]") {
    const json v = loadVectors("field-calc.json");
    REQUIRE_FALSE(v.at("munter").empty());
    for (const auto& c : v.at("munter")) {
        INFO(c.dump());
        const double h = sa::geo::munterHours(c.at("distanceM").get<double>(), c.at("ascentM").get<double>(),
                                                c.at("descentM").get<double>());
        CHECK(std::abs(h - c.at("hours").get<double>()) < 1e-12);
        CHECK(sa::geo::formatHours(h) == c.at("text").get<std::string>());
    }
}

TEST_CASE("moon phase, light and rise and set match the web app", "[geo][golden]") {
    const json v = loadVectors("field-calc.json");
    REQUIRE_FALSE(v.at("moon").empty());
    int rises = 0;
    for (const auto& c : v.at("moon")) {
        INFO(c.dump());
        const sa::geo::MoonPhase p = sa::geo::moonIllumination(c.at("noon").get<double>());
        CHECK(std::abs(p.fraction - c.at("fraction").get<double>()) < 1e-9);
        CHECK(p.name == c.at("name").get<std::string>());
        const sa::geo::MoonDay t =
            sa::geo::moonTimes(c.at("lat").get<double>(), c.at("lon").get<double>(), c.at("dayStart").get<double>());
        for (const auto& [ours, key] : {std::pair{t.riseMs, "rise"}, std::pair{t.setMs, "set"}}) {
            const json& want = c.at(key);
            CHECK(ours.has_value() == !want.is_null());
            if (ours && !want.is_null()) {
                CHECK(std::abs(*ours - want.get<double>()) <= 1.0);
                rises++;
            }
        }
        CHECK(t.alwaysUp == c.at("alwaysUp").get<bool>());
        CHECK(t.alwaysDown == c.at("alwaysDown").get<bool>());
    }
    CHECK(rises > 10);
}
