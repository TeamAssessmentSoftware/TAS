#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cmath>
#include <string>

#include "sa/nav/Nav.h"

using namespace sa::nav;
using Catch::Approx;

namespace {

const char* kWinTakBullseye =
    R"(<event version="2.0" uid="4a7f7b04-eb49-40cb-8662-f02566f9f3a2" type="u-r-b-bullseye" time="2026-10-16T05:13:09.23Z" start="2026-10-16T05:13:09.23Z" stale="2026-10-17T05:13:09.23Z" how="h-e"><point lat="47.1152536989756" lon="-104.774098160761" hae="9999999" ce="9999999" le="9999999" /><detail><archive /><contact callsign="Bullseye 1" /><bullseye title="Bullseye 1" edgeToCenter="false" mils="false" hasRangeRings="true" ringDist="100.0000" ringNum="1" rangeRingVisible="false" distance="102.18" bullseyeUID="c57ebaa6-b944-4ab8-8815-6889fd836ae3" bearingRef="M" /></detail></event>)";

}  // namespace

TEST_CASE("destination and bearing agree") {
    const LatLon a{47.1, -104.7};
    const LatLon b = destination(a, 45.0, 1000.0);
    CHECK(distanceM(a, b) == Approx(1000.0).margin(0.5));
    CHECK(bearingDeg(a, b) == Approx(45.0).margin(0.01));
    CHECK(normalize(-30.0) == Approx(330.0));
    CHECK(normalize(720.0) == Approx(0.0));
    CHECK(compassPoint(30.0) == "NNE");
    CHECK(compassPoint(45.0) == "NE");
    CHECK(compassPoint(359.0) == "N");
}

TEST_CASE("speeds and angles in WinTAK's units") {
    CHECK(toMps(36.0, SpeedUnit::Kmph) == Approx(10.0));
    CHECK(toMps(1.0, SpeedUnit::Mph) == Approx(0.44704));
    CHECK(fromMps(toMps(12.0, SpeedUnit::Kts), SpeedUnit::Kts) == Approx(12.0));
    CHECK(speedLabel(SpeedUnit::Kmph) == "Kmph");
    CHECK(speedUnitFrom("kts") == SpeedUnit::Kts);
    CHECK_FALSE(speedUnitFrom("furlongs"));
    CHECK(toTrue(1600.0, AngleUnit::Mils, NorthRef::True, 47.0, -104.0) == Approx(90.0));
    CHECK(fromTrue(90.0, AngleUnit::Mils, NorthRef::True, 47.0, -104.0) == Approx(1600.0));
    const double declination = northOffsetDeg(NorthRef::Magnetic, 47.1, -104.7);
    CHECK(toTrue(90.0, AngleUnit::Degrees, NorthRef::Magnetic, 47.1, -104.7) == Approx(normalize(90.0 + declination)));
    CHECK(fromTrue(toTrue(123.0, AngleUnit::Degrees, NorthRef::Grid, 47.1, -104.7), AngleUnit::Degrees, NorthRef::Grid, 47.1, -104.7) ==
          Approx(123.0));
    CHECK(gridConvergenceDeg(47.0, -105.0) == Approx(0.0).margin(1e-9));
    CHECK(gridConvergenceDeg(47.0, -104.0) > 0.0);
    CHECK(angleText(90.0, AngleUnit::Degrees, NorthRef::True, 0.0, 0.0) == "90\xC2\xB0T");
}

TEST_CASE("dead reckoning moves a marker along its course") {
    const LatLon start{47.11575, -104.77017};
    const LatLon after = deadReckon(start, 90.0, toMps(20.0, SpeedUnit::Kmph), 9.0);
    CHECK(distanceM(start, after) == Approx(50.0).margin(0.1));
    CHECK(bearingDeg(start, after) == Approx(90.0).margin(0.05));
    CHECK(deadReckon(start, 90.0, 0.0, 9.0).lat == start.lat);
    const auto v = velocity(start, 0, after, 9000);
    REQUIRE(v);
    CHECK(v->speedMps == Approx(toMps(20.0, SpeedUnit::Kmph)).margin(0.01));
    CHECK(v->courseDeg == Approx(90.0).margin(0.05));
    CHECK_FALSE(velocity(start, 10, after, 10));
}

TEST_CASE("bloodhound reads range, bearing, ETA and the intercept") {
    const LatLon me{47.0, -104.0};
    const LatLon target = destination(me, 30.0, 1000.0);
    Reading still = bloodhound(Mover{me, std::nullopt}, Mover{target, std::nullopt});
    CHECK(still.rangeM == Approx(1000.0).margin(0.5));
    CHECK(still.bearingTrueDeg == Approx(30.0).margin(0.05));
    CHECK_FALSE(still.etaS);
    CHECK(still.lowSpeed);
    CHECK(band(still, 600.0, 300.0) == EtaBand::LowSpeed);
    CHECK(etaText(still.etaS) == "---");

    Reading closing = bloodhound(Mover{me, Velocity{5.0, 30.0}}, Mover{target, std::nullopt});
    REQUIRE(closing.etaS);
    CHECK(*closing.etaS == Approx(200.0).margin(0.5));
    CHECK(etaText(closing.etaS) == "3m 20s");
    CHECK(band(closing, 600.0, 300.0) == EtaBand::Inner);
    CHECK(band(closing, 600.0, 100.0) == EtaBand::Middle);
    CHECK(flashing(closing, 300.0));
    REQUIRE(closing.intercept);
    CHECK(distanceM(*closing.intercept, target) == Approx(0.0).margin(1.0));

    Reading chase = bloodhound(Mover{me, Velocity{10.0, 0.0}}, Mover{target, Velocity{3.0, 90.0}});
    REQUIRE(chase.intercept);
    REQUIRE(chase.interceptS);
    const LatLon targetThen = destination(target, 90.0, 3.0 * *chase.interceptS);
    CHECK(distanceM(*chase.intercept, targetThen) == Approx(0.0).margin(2.0));
    CHECK(distanceM(me, *chase.intercept) == Approx(10.0 * *chase.interceptS).margin(2.0));

    Reading outrun = bloodhound(Mover{me, Velocity{2.0, 30.0}}, Mover{target, Velocity{8.0, 30.0}});
    CHECK_FALSE(outrun.etaS);
    REQUIRE(outrun.targetFasterMps);
    CHECK(*outrun.targetFasterMps == Approx(6.0));
    CHECK(etaText(3725.0) == "1h 2m 5s");
    CHECK(etaText(42.0) == "42s");
}

TEST_CASE("resection crosses the bearings to known points") {
    const LatLon truth{47.11, -104.76};
    const LatLon a{47.13, -104.78};
    const LatLon b{47.12, -104.72};
    const LatLon c{47.09, -104.75};
    std::vector<Sighting> two{{a, bearingDeg(truth, a)}, {b, bearingDeg(truth, b)}};
    const auto fix = resection(two);
    REQUIRE(fix);
    CHECK(distanceM(fix->at, truth) < 5.0);
    std::vector<Sighting> three{{a, bearingDeg(truth, a) + 1.0}, {b, bearingDeg(truth, b) - 1.0}, {c, bearingDeg(truth, c)}};
    const auto rough = resection(three);
    REQUIRE(rough);
    CHECK(distanceM(rough->at, truth) < 80.0);
    CHECK(rough->errorM > 0.0);
    CHECK_FALSE(resection({{a, 10.0}}));
    CHECK_FALSE(resection({{a, 90.0}, {destination(a, 90.0, 500.0), 90.0}}));
    CHECK_FALSE(resection({{a, bearingDeg(truth, a) + 180.0}, {b, bearingDeg(truth, b) + 180.0}}));
}

TEST_CASE("bullseyes are WinTAK's u-r-b-bullseye") {
    const auto b = parseBullseye(kWinTakBullseye);
    REQUIRE(b);
    CHECK(b->uid == "4a7f7b04-eb49-40cb-8662-f02566f9f3a2");
    CHECK(b->title == "Bullseye 1");
    CHECK(b->centre.lat == Approx(47.1152536989756));
    CHECK(b->radiusM == Approx(102.18));
    CHECK(b->ringDistM == Approx(100.0));
    CHECK(b->ringNum == 1);
    CHECK(b->hasRangeRings);
    CHECK_FALSE(b->rangeRingVisible);
    CHECK_FALSE(b->mils);
    CHECK_FALSE(b->edgeToCenter);
    CHECK(b->bearingRef == NorthRef::Magnetic);
    CHECK(b->bullseyeUid == "c57ebaa6-b944-4ab8-8815-6889fd836ae3");

    const std::string xml = bullseyeCot(*b, 1792127589234);
    CHECK(xml.find(R"(type="u-r-b-bullseye")") != std::string::npos);
    CHECK(xml.find(R"(<bullseye title="Bullseye 1" edgeToCenter="false" mils="false" hasRangeRings="true" ringDist="100.0000" ringNum="1" rangeRingVisible="false" distance="102.18" bullseyeUID="c57ebaa6-b944-4ab8-8815-6889fd836ae3" bearingRef="M")") !=
          std::string::npos);
    CHECK(xml.find(R"(<contact callsign="Bullseye 1")") != std::string::npos);
    const auto back = parseBullseye(xml);
    REQUIRE(back);
    CHECK(back->radiusM == Approx(102.18));
    CHECK_FALSE(parseBullseye("<event uid=\"x\" type=\"a-f-G\"/>"));

    Bullseye t = *b;
    t.bearingRef = NorthRef::True;
    const auto s = spokes(t);
    REQUIRE(s.size() == 12);
    CHECK(s[0].text == "360T");
    CHECK(s[1].text == "30");
    CHECK(s[3].text == "90");
    CHECK(s[3].trueDeg == Approx(90.0));
    CHECK(distanceM(t.centre, s[3].end) == Approx(102.18).margin(0.1));
    t.edgeToCenter = true;
    CHECK(spokes(t)[0].text == "180");
    CHECK(spokes(t)[6].text == "360T");
    t.edgeToCenter = false;
    t.mils = true;
    CHECK(spokes(t)[0].text == "6400milsT");
    CHECK(spokes(t)[3].text == "1600");
    CHECK(rings(t).empty());
    t.rangeRingVisible = true;
    t.ringNum = 3;
    CHECK(rings(t).size() == 3);
    CHECK(distanceM(t.centre, rings(t)[2][10]) == Approx(300.0).margin(0.5));
    CHECK(chevron(t).size() == 3);
}
