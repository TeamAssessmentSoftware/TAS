#include <catch2/catch_test_macros.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <span>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "sa/terrain/TerrainCompute.h"

using json = nlohmann::json;
using namespace sa::terrain;

namespace {

const json& vectors() {
    static const json j = [] {
        std::ifstream in(std::string(SA_VECTORS_DIR) + "/terrain-compute.json");
        REQUIRE_FALSE(in.fail());
        json parsed;
        in >> parsed;
        return parsed;
    }();
    return j;
}

std::string sha256Hex(std::span<const std::uint8_t> data) {
    static constexpr std::array<std::uint32_t, 64> k = {
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
    std::array<std::uint32_t, 8> h = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a,
                                      0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
    auto rotr = [](std::uint32_t x, unsigned n) { return (x >> n) | (x << (32 - n)); };

    std::vector<std::uint8_t> msg(data.begin(), data.end());
    const std::uint64_t bits = static_cast<std::uint64_t>(data.size()) * 8;
    msg.push_back(0x80);
    while (msg.size() % 64 != 56) {
        msg.push_back(0);
    }
    for (int i = 7; i >= 0; --i) {
        msg.push_back(static_cast<std::uint8_t>(bits >> (8 * i)));
    }

    for (std::size_t chunk = 0; chunk < msg.size(); chunk += 64) {
        std::array<std::uint32_t, 64> w{};
        for (std::size_t i = 0; i < 16; ++i) {
            const std::size_t at = chunk + 4 * i;
            w[i] = (static_cast<std::uint32_t>(msg[at]) << 24) | (static_cast<std::uint32_t>(msg[at + 1]) << 16) |
                   (static_cast<std::uint32_t>(msg[at + 2]) << 8) | static_cast<std::uint32_t>(msg[at + 3]);
        }
        for (std::size_t i = 16; i < 64; ++i) {
            const std::uint32_t s0 = rotr(w[i - 15], 7) ^ rotr(w[i - 15], 18) ^ (w[i - 15] >> 3);
            const std::uint32_t s1 = rotr(w[i - 2], 17) ^ rotr(w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] + s0 + w[i - 7] + s1;
        }
        auto [a, b, c, d, e, f, g, hh] = h;
        for (std::size_t i = 0; i < 64; ++i) {
            const std::uint32_t t1 = hh + (rotr(e, 6) ^ rotr(e, 11) ^ rotr(e, 25)) + ((e & f) ^ (~e & g)) + k[i] + w[i];
            const std::uint32_t t2 = (rotr(a, 2) ^ rotr(a, 13) ^ rotr(a, 22)) + ((a & b) ^ (a & c) ^ (b & c));
            hh = g;
            g = f;
            f = e;
            e = d + t1;
            d = c;
            c = b;
            b = a;
            a = t1 + t2;
        }
        h[0] += a;
        h[1] += b;
        h[2] += c;
        h[3] += d;
        h[4] += e;
        h[5] += f;
        h[6] += g;
        h[7] += hh;
    }

    std::string hex;
    char buf[9];
    for (const std::uint32_t word : h) {
        std::snprintf(buf, sizeof buf, "%08x", static_cast<unsigned>(word));
        hex += buf;
    }
    return hex;
}

std::vector<std::uint8_t> base64(const std::string& text) {
    static const std::string kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::vector<std::uint8_t> out;
    std::uint32_t buffer = 0;
    int bits = 0;
    for (char c : text) {
        const auto at = kAlphabet.find(c);
        if (at == std::string::npos) continue;
        buffer = (buffer << 6) | static_cast<std::uint32_t>(at);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(static_cast<std::uint8_t>((buffer >> bits) & 0xFF));
        }
    }
    return out;
}

const std::vector<std::uint8_t>& dem() {
    static const std::vector<std::uint8_t> d = base64(vectors().at("demBase64").get<std::string>());
    return d;
}

int demSize() { return vectors().at("demSize").get<int>(); }

double mpp() { return vectors().at("tiles").at(0).at("mpp").get<double>(); }

TerrainBands bandsFrom(const json& cfg) {
    TerrainBands out;
    out.variable = bandVariableFromName(cfg.value("variable", std::string())).value_or(BandVariable::Elevation);
    for (const auto& b : cfg.at("bands")) {
        const auto num = [](const json& v) { return v.is_number() ? v.get<double>() : std::nan(""); };
        out.bands.push_back({num(b.at("min")), num(b.at("max")), b.at("color").get<std::string>()});
    }
    return out;
}

}

TEST_CASE("the dem fixture is intact", "[terrain][golden]") {
    CHECK(sha256Hex(dem()) == vectors().at("demSha256").get<std::string>());
}

TEST_CASE("sun position matches the web app", "[terrain][golden]") {
    for (const auto& c : vectors().at("suns")) {
        INFO(c.dump());
        const SunPosition p = sunPosition(c.at("timeMs").get<double>(), c.at("lat").get<double>(), c.at("lng").get<double>());
        CHECK(std::abs(p.altitudeDeg - c.at("altitudeDeg").get<double>()) < 1e-9);
        CHECK(std::abs(p.azimuthDeg - c.at("azimuthDeg").get<double>()) < 1e-9);
    }
}

TEST_CASE("tile centre and metres per pixel match the web app", "[terrain][golden]") {
    for (const auto& c : vectors().at("tiles")) {
        INFO(c.dump());
        const TileCentre t = tileCentre(c.at("z").get<int>(), c.at("x").get<int>(), c.at("y").get<int>());
        CHECK(std::abs(t.lat - c.at("lat").get<double>()) < 1e-9);
        CHECK(std::abs(t.lon - c.at("lng").get<double>()) < 1e-9);
        CHECK(std::abs(metresPerDemPixel(c.at("z").get<int>(), t.lat, demSize()) - c.at("mpp").get<double>()) < 1e-9);
    }
}

TEST_CASE("sun and shade tiles are byte-identical to the web app", "[terrain][golden]") {
    for (const auto& c : vectors().at("shades")) {
        INFO(c.dump());
        const SunPosition sun{c.at("sun").at("altitudeDeg").get<double>(), c.at("sun").at("azimuthDeg").get<double>()};
        CHECK(sha256Hex(sunShadeTile(dem(), demSize(), mpp(), sun)) == c.at("sha256").get<std::string>());
    }
}

TEST_CASE("terrain bands normalise, key and paint like the web app", "[terrain][golden]") {
    for (const auto& c : vectors().at("bands")) {
        INFO(c.dump());
        const TerrainBands cfg = normaliseBands(bandsFrom(c.at("cfg")));
        CHECK(cfg == normaliseBands(bandsFrom(c.at("normalized"))));
        CHECK(bandsKey(cfg) == c.at("key").get<std::string>());
        CHECK(sha256Hex(bandsTile(dem(), demSize(), mpp(), cfg)) == c.at("sha256").get<std::string>());
    }
}

TEST_CASE("presets match the web app", "[terrain][golden]") {
    const json& presets = vectors().at("presets");
    for (BandVariable v : {BandVariable::Elevation, BandVariable::Slope, BandVariable::Aspect}) {
        CHECK(bandPreset(v) == normaliseBands(bandsFrom(presets.at(std::string(bandVariableName(v))))));
    }
}

TEST_CASE("band text round-trips in the chosen unit", "[terrain]") {
    CHECK(formatBands(bandPreset(BandVariable::Elevation), true).rfind("-1640-3281 #1a9850; 3281-6562 #91cf60", 0) == 0);
    const auto back = parseBands("0-1000 #1a9850; 1000-2000 #FEE08B\nbad line", BandVariable::Elevation, false);
    REQUIRE(back);
    CHECK(back->bands.size() == 2);
    CHECK(back->bands[1].colour == "#FEE08B");
    CHECK_FALSE(parseBands("nothing", BandVariable::Slope, false));
    const auto feet = parseBands("3281-6562 #91cf60", BandVariable::Elevation, true);
    REQUIRE(feet);
    CHECK(std::abs(feet->bands[0].min - 1000.0) < 0.1);
}

TEST_CASE("bands survive the settings and engine encoding exactly", "[terrain]") {
    for (BandVariable v : {BandVariable::Elevation, BandVariable::Slope, BandVariable::Aspect}) {
        const TerrainBands preset = bandPreset(v);
        const auto back = decodeBands(encodeBands(preset));
        REQUIRE(back);
        CHECK(*back == preset);
    }
    const TerrainBands odd{BandVariable::Elevation, {{609.6000000001, 2400.5, "#112233"}}};
    CHECK(decodeBands(encodeBands(odd)) == odd);
    CHECK_FALSE(decodeBands("nonsense;1,2,#ffffff"));
    CHECK_FALSE(decodeBands("slope"));
}
