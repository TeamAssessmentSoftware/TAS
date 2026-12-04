// Checks number handling against recorded results.

#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <string_view>
#include <system_error>
#include <tuple>
#include <fstream>
#include <limits>
#include <string>

#include <nlohmann/json.hpp>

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

// The fixture carries NaN, the infinities and -0 as strings.
double decode(const json& v) {
    if (v.is_string()) {
        const auto s = v.get<std::string>();
        if (s == "NaN") {
            return std::numeric_limits<double>::quiet_NaN();
        }
        if (s == "Infinity") {
            return std::numeric_limits<double>::infinity();
        }
        if (s == "-Infinity") {
            return -std::numeric_limits<double>::infinity();
        }
        if (s == "-0") {
            return -0.0;
        }
        FAIL("unrecognised encoded number: " << s);
    }
    return v.get<double>();
}

// Same value, bit for bit.
bool sameNumber(double actual, double expected) {
    if (std::isnan(expected)) {
        return std::isnan(actual);
    }
    return actual == expected && std::signbit(actual) == std::signbit(expected);
}

}  // namespace

TEST_CASE("numberFromString matches Number() exactly", "[js][golden]") {
    const json v = loadVectors("js-number.json");
    REQUIRE(v.at("numberFromString").size() >= 60);

    for (const auto& c : v.at("numberFromString")) {
        const auto input = c.at("input").get<std::string>();
        const double expected = decode(c.at("expected"));
        const double actual = sa::js::numberFromString(input);
        INFO("Number(" << json(input).dump() << ") is " << c.at("expected").dump() << ", got " << actual);
        CHECK(sameNumber(actual, expected));
    }
}

TEST_CASE("mathRound matches Math.round exactly", "[js][golden]") {
    const json v = loadVectors("js-number.json");
    REQUIRE_FALSE(v.at("mathRound").empty());

    for (const auto& c : v.at("mathRound")) {
        const double value = decode(c.at("value"));
        const double actual = sa::js::mathRound(value);
        INFO("Math.round(" << c.at("value").dump() << ") is " << c.at("expected").dump() << ", got " << actual);
        CHECK(sameNumber(actual, decode(c.at("expected"))));
    }
}

TEST_CASE("toFixed matches Number.prototype.toFixed exactly", "[js][golden]") {
    const json v = loadVectors("js-number.json");
    REQUIRE_FALSE(v.at("toFixed").empty());

    for (const auto& c : v.at("toFixed")) {
        const double value = decode(c.at("value"));
        const int digits = c.at("digits").get<int>();
        INFO("(" << c.at("value").dump() << ").toFixed(" << digits << ")");
        CHECK(sa::js::toFixed(value, digits) == c.at("expected").get<std::string>());
    }
}

TEST_CASE("numberToString matches String(Number) exactly", "[js][golden]") {
    const json v = loadVectors("js-number.json");
    REQUIRE_FALSE(v.at("toString").empty());

    for (const auto& c : v.at("toString")) {
        const double value = decode(c.at("value"));
        INFO("String(" << c.at("value").dump() << ")");
        CHECK(sa::js::numberToString(value) == c.at("expected").get<std::string>());
    }
}

TEST_CASE("numberFromString does not read the C locale", "[js]") {
    CHECK(sa::js::numberFromString("45.5") == 45.5);
    CHECK(std::isnan(sa::js::numberFromString("45,5")));
}

TEST_CASE("decimalFromChars reads a double like std::from_chars", "[js]") {
    const auto parse = [](std::string_view s) {
        double v = -7.0;
        const auto r = sa::js::decimalFromChars(s.data(), s.data() + s.size(), v);
        return std::tuple{r.ec, static_cast<std::size_t>(r.ptr - s.data()), v};
    };
    CHECK(parse("45.5") == std::tuple{std::errc{}, std::size_t{4}, 45.5});
    CHECK(parse("-0.25") == std::tuple{std::errc{}, std::size_t{5}, -0.25});
    CHECK(parse("1e3") == std::tuple{std::errc{}, std::size_t{3}, 1000.0});
    CHECK(parse("2.5E-2") == std::tuple{std::errc{}, std::size_t{6}, 0.025});
    CHECK(parse(".5") == std::tuple{std::errc{}, std::size_t{2}, 0.5});
    CHECK(parse("12abc") == std::tuple{std::errc{}, std::size_t{2}, 12.0});
    CHECK(parse("1e") == std::tuple{std::errc{}, std::size_t{1}, 1.0});
    CHECK(parse("3,5") == std::tuple{std::errc{}, std::size_t{1}, 3.0});
    for (const char* bad : {"", "-", ".", "+1", " 1", "abc", "e5"}) {
        INFO(bad);
        const auto [ec, used, v] = parse(bad);
        CHECK(ec == std::errc::invalid_argument);
        CHECK(used == 0);
        CHECK(v == -7.0);
    }
    CHECK(std::get<0>(parse("1e400")) == std::errc::result_out_of_range);
}
