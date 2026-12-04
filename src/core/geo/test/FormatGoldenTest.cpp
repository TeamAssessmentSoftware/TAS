// Checks coordinate formats against recorded results.

#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <string>

#include <nlohmann/json.hpp>

#include "sa/geo/Format.h"
#include "sa/js/Number.h"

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

}  // namespace

TEST_CASE("DMS/DDM/DD formatting matches the JS implementation exactly", "[geo][golden]") {
    const json v = loadVectors("coord-formats.json");
    REQUIRE(v.at("cases").size() == 10);

    for (const auto& c : v.at("cases")) {
        const auto name = c.at("name").get<std::string>();
        INFO("vector: " << name);
        const double lat = c.at("lat").get<double>();
        const double lng = c.at("lng").get<double>();

        CHECK(sa::geo::toDMS(lat, lng) == c.at("dms").get<std::string>());
        CHECK(sa::geo::toDDM(lat, lng) == c.at("ddm").get<std::string>());
        CHECK(sa::geo::toDD(lat, lng) == c.at("dd").get<std::string>());
    }
}

TEST_CASE("toFixed rounds the exact binary value, not the decimal string", "[geo][jsnumber]") {
    CHECK(sa::js::toFixed(-0.001545, 5) == "-0.00154");
    CHECK(sa::js::toFixed(45.5152, 5) == "45.51520");  // trailing zeros padded
    CHECK(sa::js::toFixed(0.0, 3) == "0.000");
    CHECK(sa::js::toFixed(59.9999, 1) == "60.0");      // the value that forces the carry
}
