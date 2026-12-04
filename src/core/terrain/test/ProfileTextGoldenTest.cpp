// Checks profile text against recorded results.

#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <string>

#include <nlohmann/json.hpp>

#include "sa/terrain/ProfileText.h"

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

TEST_CASE("profile figures read in both units as the JS writes them", "[terrain][golden]") {
    const json v = loadVectors("profile-text.json");
    REQUIRE(v.at("figures").size() == 22);

    for (const auto& c : v.at("figures")) {
        const double metres = c.at("metres").get<double>();
        INFO("metres: " << c.at("metres").dump());
        CHECK(sa::terrain::elevationBoth(metres, false) == c.at("elevImperialFirst").get<std::string>());
        CHECK(sa::terrain::elevationBoth(metres, true) == c.at("elevMetricFirst").get<std::string>());
        CHECK(sa::terrain::distanceBoth(metres, false) == c.at("distImperialFirst").get<std::string>());
        CHECK(sa::terrain::distanceBoth(metres, true) == c.at("distMetricFirst").get<std::string>());
    }
}
