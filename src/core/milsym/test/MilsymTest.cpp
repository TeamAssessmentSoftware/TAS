#include <catch2/catch_test_macros.hpp>

#include "sa/milsym/Milsym.h"

using namespace sa;
using namespace sa::milsym;

TEST_CASE("CoT types become 2525C symbol codes and back") {
    CHECK(sidcFromCotType("a-f-G-U-C-I") == std::optional<std::string>("SFGPUCI--------"));
    CHECK(sidcFromCotType("a-h-A-M-F-Q") == std::optional<std::string>("SHAPMFQ--------"));
    CHECK(sidcFromCotType("a-n-S") == std::optional<std::string>("SNSP-----------"));
    CHECK(sidcFromCotType("a-u-G-E-V-A-T") == std::optional<std::string>("SUGPEVAT-------"));
    CHECK(sidcFromCotType("a-f-X") == std::optional<std::string>("SFZP-----------"));
    CHECK_FALSE(sidcFromCotType("b-m-p-s-m"));
    CHECK_FALSE(sidcFromCotType("u-d-f"));
    CHECK_FALSE(sidcFromCotType("a-f-Q"));

    CHECK(cotTypeFromSidc("SFGPUCI----D") == std::optional<std::string>("a-f-G-U-C-I"));
    CHECK(cotTypeFromSidc("SHAPMFQ--------") == std::optional<std::string>("a-h-A-M-F-Q"));
    CHECK(cotTypeFromSidc("sngp-----------") == std::optional<std::string>("a-n-G"));
    for (const char* type : {"a-f-G-U-C-I", "a-h-A-M-F-Q", "a-u-G-E-V-A-T", "a-s-U", "a-j-P"}) {
        CHECK(cotTypeFromSidc(*sidcFromCotType(type)) == std::optional<std::string>(type));
    }
}

TEST_CASE("2525D and E numeric codes give affiliation and a CoT type") {
    CHECK(standardOf("10031000001211000000") == Standard::Number2525);
    CHECK(standardOf("130310000016050000000000000000") == Standard::Number2525);
    CHECK(standardOf("SFGPUCI---") == Standard::Letter2525);
    CHECK_FALSE(standardOf("12345"));
    CHECK(affiliationOf("10031000001211000000") == Affiliation::Friend);
    CHECK(affiliationOf("10061000001211000000") == Affiliation::Hostile);
    CHECK(cotTypeFromSidc("10031000001211000000") == std::optional<std::string>("a-f-G-U"));
    CHECK(cotTypeFromSidc("10060100001101000000") == std::optional<std::string>("a-h-A"));
    CHECK(cotTypeFromSidc("10043000001201000000") == std::optional<std::string>("a-n-S"));
    CHECK(withAffiliation("10031000001211000000", Affiliation::Hostile) == "10061000001211000000");
    CHECK(withAffiliation("SFGPUCI---", Affiliation::Neutral) == "SNGPUCI---");
    CHECK(plausible("10031000001211000000"));
    CHECK(plausible("SFGPUCI----D"));
    CHECK_FALSE(plausible("1003100000121100000"));
    CHECK_FALSE(plausible("QFGPUCI---"));
}

TEST_CASE("a symbol rides in __milicon, and in __milsym too for 2525C, with its modifiers") {
    tak::Event e = tak::makeEvent("U-1", "a-u-G", "h-g-i-g-o", 1700000000000, 60000);
    Symbol s;
    s.sidc = "SFGPUCI----D";
    s.setModifier("T", "A/1-23");
    s.setModifier("H", "Recon");
    applyTo(e, s);
    CHECK(e.type == "a-f-G-U-C-I");
    REQUIRE(e.d({"__milicon"}));
    REQUIRE(e.d({"__milsym"}));
    CHECK(e.d({"__milsym"})->attrOr("id") == "SFGPUCI----D");
    const auto xml = e.xml();
    CHECK(xml.find("<__milicon id=\"SFGPUCI----D\"><unitmodifier code=\"T\">A/1-23</unitmodifier>") != std::string::npos);

    const auto back = tak::parseEvent(xml, 1700000000000);
    REQUIRE(back);
    const auto read = fromEvent(*back);
    REQUIRE(read);
    CHECK(read->sidc == "SFGPUCI----D");
    CHECK(read->modifier("T") == "A/1-23");
    CHECK(read->modifier("H") == "Recon");

    Symbol d;
    d.sidc = "10031000001211000000";
    applyTo(e, d);
    CHECK(e.d({"__milicon"})->attrOr("id") == "10031000001211000000");
    CHECK_FALSE(e.d({"__milsym"}));
    CHECK(e.type == "a-f-G-U");
}

TEST_CASE("an event without a symbol detail still gets a symbol from its type") {
    const tak::Event plain = tak::makeEvent("U-2", "a-h-G-U-C-A", "m-g", 1700000000000, 60000);
    const auto s = fromEvent(plain);
    REQUIRE(s);
    CHECK(s->sidc == "SHGPUCA--------");
    const tak::Event shape = tak::makeEvent("U-3", "u-d-f", "h-e", 1700000000000, 60000);
    CHECK_FALSE(fromEvent(shape));
}

TEST_CASE("a multi-point control point is read from the link") {
    const auto e = tak::parseEvent(
        R"(<event version="2.0" uid="X" type="a-f-G" how="h-e" time="2024-01-01T00:00:00Z" start="2024-01-01T00:00:00Z" stale="2024-01-01T01:00:00Z"><point lat="1" lon="2" hae="0" ce="9999999" le="9999999"/><detail><__milsym id="GFGPGLB----K"><link point="47.5,-122.25,10" uid="a" type="b-m-p-c" relation="c-p"/></__milsym></detail></event>)",
        1704067200000);
    REQUIRE(e);
    const auto s = fromEvent(*e);
    REQUIRE(s);
    CHECK(s->sidc == "GFGPGLB----K");
    REQUIRE(s->controlPoint);
    CHECK(s->controlPoint->lat == 47.5);
    CHECK(s->controlPoint->lon == -122.25);
}

TEST_CASE("modifier codes map to renderer options") {
    Symbol s;
    s.setModifier("T", "1");
    s.setModifier("Q", "45");
    s.setModifier("ZZ", "ignored");
    const auto options = renderOptions(s);
    REQUIRE(options.size() == 2);
    CHECK(options[0] == std::make_pair(std::string("uniqueDesignation"), std::string("1")));
    CHECK(options[1] == std::make_pair(std::string("direction"), std::string("45")));
    s.setModifier("T", "");
    CHECK(s.modifier("T").empty());
}
