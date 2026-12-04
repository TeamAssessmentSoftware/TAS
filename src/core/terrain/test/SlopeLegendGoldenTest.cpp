// Checks legends against recorded results.

#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <string>

#include <nlohmann/json.hpp>

#include "sa/terrain/SlopeShading.h"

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

// "#4678eb" as the three bytes it names.
std::array<std::uint8_t, 3> fromHex(const std::string& hex) {
    REQUIRE(hex.size() == 7);
    REQUIRE(hex[0] == '#');
    std::array<std::uint8_t, 3> rgb{};
    for (std::size_t i = 0; i < rgb.size(); ++i) {
        rgb[i] = static_cast<std::uint8_t>(std::stoi(hex.substr(1 + 2 * i, 2), nullptr, 16));
    }
    return rgb;
}

template <std::size_t N>
void expectLegend(const json& rows, const std::array<sa::terrain::LegendEntry, N>& legend) {
    REQUIRE(rows.size() == N);
    for (std::size_t i = 0; i < N; ++i) {
        INFO("row " << i << ": " << rows[i].dump());
        CHECK(std::string(legend[i].label) == rows[i].at(0).get<std::string>());
        CHECK(legend[i].rgb == fromHex(rows[i].at(1).get<std::string>()));
    }
}

std::array<std::uint8_t, 3> rgbOf(const sa::terrain::Rgba& c) { return {c[0], c[1], c[2]}; }

}  // namespace

TEST_CASE("the slope legends match the web app legends, label for label and colour for colour",
          "[terrain][golden]") {
    const json v = loadVectors("slope-legend.json");
    REQUIRE(v.at("legends").size() == 4);
    for (const auto& legend : v.at("legends")) {
        const std::string layer = legend.at("layer").get<std::string>();
        const bool colourBlind = legend.at("colourBlind").get<bool>();
        INFO("legend: " << layer << (colourBlind ? ", colour-blind" : ""));
        if (layer == "slope") {
            expectLegend(legend.at("rows"), sa::terrain::slopeLegend(colourBlind));
        } else {
            REQUIRE(layer == "aspect");
            expectLegend(legend.at("rows"), sa::terrain::aspectLegend(colourBlind));
        }
    }
}

TEST_CASE("each legend row is the colour its band is drawn in", "[terrain]") {
    for (const bool colourBlind : {false, true}) {
        INFO("colour-blind: " << colourBlind);
        // A slope inside each band, gentlest first.
        const std::array<double, 6> inBand{28.0, 32.0, 40.0, 48.0, 55.0, 70.0};
        const auto slope = sa::terrain::slopeLegend(colourBlind);
        for (std::size_t i = 0; i < inBand.size(); ++i) {
            const auto drawn = sa::terrain::slopeColour(inBand[i], colourBlind);
            REQUIRE(drawn.has_value());
            CHECK(slope[i].rgb == rgbOf(*drawn));
        }
        // Each point of the compass, on ground steep enough to face it.
        const auto aspect = sa::terrain::aspectLegend(colourBlind);
        for (std::size_t i = 0; i < aspect.size(); ++i) {
            const auto drawn = sa::terrain::aspectColour(45.0 * static_cast<double>(i), 30.0, colourBlind);
            REQUIRE(drawn.has_value());
            CHECK(aspect[i].rgb == rgbOf(*drawn));
        }
    }
}
