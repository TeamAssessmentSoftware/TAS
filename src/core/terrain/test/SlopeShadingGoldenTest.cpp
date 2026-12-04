// Checks shading against recorded pixels.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "sa/terrain/SlopeShading.h"

using json = nlohmann::json;
using Catch::Matchers::WithinAbs;
using sa::terrain::aspectColour;
using sa::terrain::decodeTerrarium;
using sa::terrain::Rgba;
using sa::terrain::shadeSlopeTile;
using sa::terrain::SlopeMode;
using sa::terrain::slopeColour;
using sa::terrain::slopeMetresPerPixel;
using sa::terrain::tileCentreLatitude;

namespace {

const json& fixture() {
    static const json j = [] {
        const std::string path = std::string(SA_VECTORS_DIR) + "/slope.json";
        std::ifstream in(path);
        REQUIRE_FALSE(in.fail());  // a missing fixture must fail loudly, not vacuously pass
        json parsed;
        in >> parsed;
        return parsed;
    }();
    return j;
}

// SHA-256, for the fixture's whole-tile hashes.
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

// The surfaces the generator builds, over integer elevations.
int elevation(const std::string& surface, int x, int y) {
    if (surface == "flat") return 1000;
    if (surface == "east") return 1000 + 20 * x;
    if (surface == "west") return 1000 - 20 * x;
    if (surface == "north") return 1000 + 20 * y;
    if (surface == "diagonal") return 1000 + 10 * x + 10 * y;
    if (surface == "gentle") return 1000 + x;
    if (surface == "cone") return 3000 - 15 * static_cast<int>(std::floor(std::hypot(x - 128.0, y - 128.0) + 0.5));
    if (surface == "cliff") return x < 128 ? 1000 : 3000;
    if (surface == "steepDiagonal") return 1000 + 30 * x + 30 * y;
    FAIL("the fixture names a surface this test cannot build: " << surface);
    return 0;
}

std::vector<std::uint8_t> tile(const std::string& surface, int n) {
    std::vector<std::uint8_t> bytes(static_cast<std::size_t>(n) * static_cast<std::size_t>(n) * 4);
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            const int v = elevation(surface, x, y) + 32768;
            const std::size_t i = (static_cast<std::size_t>(y) * static_cast<std::size_t>(n) + static_cast<std::size_t>(x)) * 4;
            bytes[i] = static_cast<std::uint8_t>(v / 256);
            bytes[i + 1] = static_cast<std::uint8_t>(v % 256);
            bytes[i + 2] = 0;
            bytes[i + 3] = 255;
        }
    }
    return bytes;
}

Rgba pixel(const std::vector<std::uint8_t>& out, int x, int y) {
    const std::size_t i = (static_cast<std::size_t>(y) * 256 + static_cast<std::size_t>(x)) * 4;
    return {out[i], out[i + 1], out[i + 2], out[i + 3]};
}

int opaqueCount(const std::vector<std::uint8_t>& out) {
    int n = 0;
    for (std::size_t i = 3; i < out.size(); i += 4) {
        if (out[i] != 0) ++n;
    }
    return n;
}

std::optional<Rgba> colourOf(const json& c) {
    if (c.is_null()) return std::nullopt;
    return Rgba{c.at(0).get<std::uint8_t>(), c.at(1).get<std::uint8_t>(), c.at(2).get<std::uint8_t>(),
                c.at(3).get<std::uint8_t>()};
}

std::string describe(const std::optional<Rgba>& c) {
    if (!c) return "none";
    return std::to_string((*c)[0]) + "," + std::to_string((*c)[1]) + "," + std::to_string((*c)[2]) + "," +
           std::to_string((*c)[3]);
}

}  // namespace

TEST_CASE("the test's own SHA-256 agrees with FIPS 180-4", "[terrain]") {
    CHECK(sha256Hex({}) == "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855");
    const std::array<std::uint8_t, 3> abc{'a', 'b', 'c'};
    CHECK(sha256Hex(abc) == "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad");
}

TEST_CASE("terrarium decodes exactly as the web app decodes it", "[terrain][golden]") {
    const json& decodes = fixture().at("decodes");
    REQUIRE(decodes.size() == 8);
    for (const json& c : decodes) {
        const int r = c.at("r").get<int>();
        const int g = c.at("g").get<int>();
        const int b = c.at("b").get<int>();
        INFO("rgb " << r << "," << g << "," << b);
        CHECK_THAT(decodeTerrarium(r, g, b), WithinAbs(c.at("elevation").get<double>(), 1e-12));
    }
}

TEST_CASE("an integer elevation encodes and decodes without loss", "[terrain]") {
    // The property the whole fixture rests on.
    for (const int metres : {-32768, -1000, 0, 1, 1000, 8848, 32767}) {
        const int v = metres + 32768;
        CHECK(decodeTerrarium(v / 256, v % 256, 0) == static_cast<double>(metres));
    }
}

TEST_CASE("tile centre latitude matches the web app", "[terrain][golden]") {
    const json& centres = fixture().at("centres");
    REQUIRE(centres.size() == 10);
    for (const json& c : centres) {
        INFO("z" << c.at("z").get<int>() << " y" << c.at("y").get<int>());
        CHECK_THAT(tileCentreLatitude(c.at("y").get<int>(), c.at("z").get<int>()),
                   WithinAbs(c.at("lat").get<double>(), 1e-9));
    }
}

TEST_CASE("the same surface is steeper nearer the pole", "[terrain]") {
    // Meters per pixel shrinks toward the poles, so identical elevation steps are steeper there.
    CHECK(slopeMetresPerPixel(200, 12, 256) < slopeMetresPerPixel(2048, 12, 256));
    const auto east = tile("east", 256);
    const auto atEquator = shadeSlopeTile(east, 256, 12, 2048, SlopeMode::Angle, false);
    const auto nearPole = shadeSlopeTile(east, 256, 12, 200, SlopeMode::Angle, false);
    CHECK(pixel(atEquator, 128, 128) != pixel(nearPole, 128, 128));
}

TEST_CASE("a finer source tile is finer ground, not the same ground", "[terrain]") {
    CHECK_THAT(slopeMetresPerPixel(1583, 12, 512), WithinAbs(slopeMetresPerPixel(1583, 12, 256) / 2, 1e-9));
}

TEST_CASE("the slope ramp matches the web app at every band edge", "[terrain][golden]") {
    const json& slopes = fixture().at("slopes");
    REQUIRE(slopes.size() == 28);
    for (const json& c : slopes) {
        const double deg = c.at("deg").get<double>();
        const bool cb = c.at("cb").get<bool>();
        INFO(deg << " degrees" << (cb ? ", colour-blind" : ""));
        const auto expected = colourOf(c.at("color"));
        const auto got = slopeColour(deg, cb);
        INFO("expected " << describe(expected) << ", got " << describe(got));
        CHECK(got == expected);
    }
}

TEST_CASE("the aspect rose matches the web app", "[terrain][golden]") {
    const json& aspects = fixture().at("aspects");
    REQUIRE(aspects.size() == 32);
    for (const json& c : aspects) {
        const double aspect = c.at("aspect").get<double>();
        const double slope = c.at("slope").get<double>();
        const bool cb = c.at("cb").get<bool>();
        INFO(aspect << " degrees at a slope of " << slope << (cb ? ", colour-blind" : ""));
        const auto expected = colourOf(c.at("color"));
        const auto got = aspectColour(aspect, slope, cb);
        INFO("expected " << describe(expected) << ", got " << describe(got));
        CHECK(got == expected);
    }
}

TEST_CASE("the ramp bands are the avalanche literature's, not a gradient", "[terrain]") {
    // 35-45 is where most avalanches release, and it is one color for that reason.
    CHECK_FALSE(slopeColour(26.9, false).has_value());
    CHECK(slopeColour(27.0, false).has_value());
    CHECK(slopeColour(34.9, false) == slopeColour(30.0, false));
    CHECK(slopeColour(35.0, false) != slopeColour(34.9, false));
    CHECK(slopeColour(45.9, false) == slopeColour(35.0, false));
    CHECK(slopeColour(60.0, false) == slopeColour(89.0, false));
}

TEST_CASE("an aspect sector is centred on its compass point, not started at it", "[terrain]") {
    const auto north = aspectColour(0.0, 30.0, false);
    CHECK(aspectColour(22.0, 30.0, false) == north);
    CHECK(aspectColour(23.0, 30.0, false) != north);
    CHECK(aspectColour(359.0, 30.0, false) == north);
    CHECK(aspectColour(360.0, 30.0, false) == north);
}

TEST_CASE("flat ground faces no direction", "[terrain]") {
    CHECK_FALSE(aspectColour(90.0, 9.9, false).has_value());
    CHECK(aspectColour(90.0, 10.0, false).has_value());
}

TEST_CASE("every shaded tile matches the web app byte for byte", "[terrain][golden]") {
    const json& tiles = fixture().at("tiles");
    REQUIRE(tiles.size() == 21);
    for (const json& c : tiles) {
        const std::string surface = c.at("surface").get<std::string>();
        const int n = c.at("n").get<int>();
        const int z = c.at("z").get<int>();
        const int y = c.at("y").get<int>();
        const std::string mode = c.at("mode").get<std::string>();
        const bool cb = c.at("cb").get<bool>();
        INFO(surface << " " << n << "px z" << z << " y" << y << " " << mode << (cb ? " colour-blind" : ""));

        const auto out =
            shadeSlopeTile(tile(surface, n), n, z, y, mode == "aspect" ? SlopeMode::Aspect : SlopeMode::Angle, cb);
        REQUIRE(out.size() == 256u * 256u * 4u);

        // The named pixels first.
        for (const json& s : c.at("samples")) {
            const int x = s.at("x").get<int>();
            const int py = s.at("y").get<int>();
            const json& rgba = s.at("rgba");
            const Rgba expected{rgba.at(0).get<std::uint8_t>(), rgba.at(1).get<std::uint8_t>(),
                                rgba.at(2).get<std::uint8_t>(), rgba.at(3).get<std::uint8_t>()};
            INFO("pixel " << x << "," << py << ": expected " << describe(expected) << ", got "
                          << describe(pixel(out, x, py)));
            CHECK(pixel(out, x, py) == expected);
        }
        CHECK(opaqueCount(out) == c.at("opaquePixels").get<int>());
        // Checks the whole tile's hash.
        CHECK(sha256Hex(out) == c.at("sha256").get<std::string>());
    }
}

TEST_CASE("flat ground is left entirely transparent", "[terrain]") {
    CHECK(opaqueCount(shadeSlopeTile(tile("flat", 256), 256, 12, 1583, SlopeMode::Angle, false)) == 0);
}

TEST_CASE("east and west facing slopes are the same angle and opposite aspects", "[terrain]") {
    const auto east = tile("east", 256);
    const auto west = tile("west", 256);
    CHECK(pixel(shadeSlopeTile(east, 256, 12, 1583, SlopeMode::Angle, false), 128, 128) ==
          pixel(shadeSlopeTile(west, 256, 12, 1583, SlopeMode::Angle, false), 128, 128));
    CHECK(pixel(shadeSlopeTile(east, 256, 12, 1583, SlopeMode::Aspect, false), 128, 128) !=
          pixel(shadeSlopeTile(west, 256, 12, 1583, SlopeMode::Aspect, false), 128, 128));
}

TEST_CASE("a one-pixel source does not divide by zero", "[terrain]") {
    // Both samples collapse onto the one pixel, so the span is zero.
    const auto out = shadeSlopeTile(tile("east", 1), 1, 12, 1583, SlopeMode::Angle, false);
    CHECK(out.size() == 256u * 256u * 4u);
    CHECK(opaqueCount(out) == 0);
}

TEST_CASE("the output is always 256 square whatever the source", "[terrain]") {
    for (const int n : {1, 128, 256, 512}) {
        CHECK(shadeSlopeTile(tile("east", n), n, 12, 1583, SlopeMode::Angle, false).size() == 256u * 256u * 4u);
    }
}

TEST_CASE("a source too small for its declared size is refused", "[terrain]") {
    // Refuses a source that is too short.
    const std::vector<std::uint8_t> sixteen(16, 0);
    CHECK_THROWS_AS(shadeSlopeTile(sixteen, 256, 12, 1583, SlopeMode::Angle, false), std::invalid_argument);
}
