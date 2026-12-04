#include <catch2/catch_test_macros.hpp>

#include "sa/tak/Alerts.h"

using namespace sa::tak;

TEST_CASE("emergency beacons go out as WinTAK sends them and come back") {
    Emergency e;
    e.senderUid = "S-1-5-21-INDIA";
    e.callsign = "INDIA";
    e.type = EmergencyType::InContact;
    e.lat = 47.10413;
    e.lon = -104.75416;
    const Event event = emergencyEvent(e, 1790000000000);
    CHECK(event.uid == "S-1-5-21-INDIA-9-1-1");
    CHECK(event.type == "b-a-o-opn");
    CHECK(event.how == "h-e");
    const std::string xml = event.xml();
    CHECK(xml.find("<emergency type=\"In Contact\">INDIA</emergency>") != std::string::npos);
    CHECK(xml.find("callsign=\"INDIA-Alert\"") != std::string::npos);
    const auto back = emergencyFrom(*parseEvent(xml, 1790000000000));
    REQUIRE(back);
    CHECK(back->type == EmergencyType::InContact);
    CHECK(back->callsign == "INDIA");
    CHECK(back->senderUid == "S-1-5-21-INDIA");
    CHECK_FALSE(back->cancelled);

    e.cancelled = true;
    const Event cancel = emergencyEvent(e, 1790000060000);
    CHECK(cancel.type == "b-a-o-can");
    CHECK(cancel.uid == event.uid);
    const auto gone = emergencyFrom(*parseEvent(cancel.xml(), 1790000060000));
    REQUIRE(gone);
    CHECK(gone->cancelled);
}

TEST_CASE("an ATAK 911 alert is read as an emergency") {
    const auto event = parseEvent(
        "<event version=\"2.0\" uid=\"ANDROID-abc-9-1-1\" type=\"b-a-o-tbl\" how=\"m-g\" time=\"2026-10-15T10:00:00Z\" "
        "start=\"2026-10-15T10:00:00Z\" stale=\"2026-10-15T10:10:00Z\"><point lat=\"34.1\" lon=\"-84.2\" hae=\"300\" "
        "ce=\"9999999\" le=\"9999999\"/><detail><link uid=\"ANDROID-abc\" type=\"a-f-G-U-C\" relation=\"p-p\"/>"
        "<contact callsign=\"VIPER-Alert\"/><emergency type=\"911 Alert\">VIPER</emergency></detail></event>",
        0);
    REQUIRE(event);
    const auto e = emergencyFrom(*event);
    REQUIRE(e);
    CHECK(e->type == EmergencyType::Alert);
    CHECK(e->callsign == "VIPER");
    CHECK(e->senderUid == "ANDROID-abc");
    CHECK_FALSE(emergencyFrom(*parseEvent("<event version=\"2.0\" uid=\"x\" type=\"a-f-G\" how=\"m-g\"><point lat=\"0\" lon=\"0\"/><detail/></event>", 0)));
}

TEST_CASE("a CASEVAC 9-line round trips through the _medevac_ detail") {
    Casevac c;
    c.uid = "med-1";
    c.title = casevacTitle(9 * 3600000LL + 57 * 60000 + 7000, 15);
    CHECK(c.title == "MED.15.095707");
    c.lat = 47.10418;
    c.lon = -104.75402;
    c.freq = "38.90";
    c.urgent = 2;
    c.priority = 1;
    c.equipmentNone = false;
    c.hoist = true;
    c.litter = 2;
    c.ambulatory = 1;
    c.security = 2;
    c.hlzMarking = 2;
    c.usMilitary = 3;
    c.terrainNone = false;
    c.terrainSlope = true;
    c.terrainSlopeDir = "NE";
    c.windsFrom = "270 at 10 kt";
    c.remarks = "Two litter, one walking";
    c.zmist.push_back(Zmist{"ZMIST 1", "Z1", "GSW", "Left leg", "Conscious", "Tourniquet 0945"});
    const Event event = casevacEvent(c, "S-1-5-INDIA", "INDIA", 1790000000000);
    CHECK(event.type == "b-r-f-h-c");
    const std::string xml = event.xml();
    CHECK(xml.find("<_medevac_ title=\"MED.15.095707\" casevac=\"true\"") != std::string::npos);
    CHECK(xml.find("urgent=\"2\"") != std::string::npos);
    CHECK(xml.find("<zMist title=\"ZMIST 1\"") != std::string::npos);
    const auto back = casevacFrom(*parseEvent(xml, 1790000000000));
    REQUIRE(back);
    CHECK(back->title == "MED.15.095707");
    CHECK(back->urgent == 2);
    CHECK(back->priority == 1);
    CHECK(back->hoist);
    CHECK_FALSE(back->equipmentNone);
    CHECK(back->security == 2);
    CHECK(back->hlzMarking == 2);
    CHECK(back->terrainSlope);
    CHECK(back->terrainSlopeDir == "NE");
    CHECK(back->windsFrom == "270 at 10 kt");
    CHECK(back->remarks == "Two litter, one walking");
    REQUIRE(back->zmist.size() == 1);
    CHECK(back->zmist.front().m == "GSW");
    CHECK(casevacSummary(*back) == "3 patients, 2 urgent, 1 priority; E - Enemy Troops, approach with caution");
}

TEST_CASE("WinTAK's empty CASEVAC is read with its defaults") {
    const auto event = parseEvent(
        "<event version=\"2.0\" uid=\"med-x\" type=\"b-r-f-h-c\" how=\"h-g-i-g-o\"><point lat=\"1\" lon=\"2\"/><detail>"
        "<archive/><status readiness='false'/><_medevac_ title='MED.15.095707' casevac='false' freq='0.0' security='0' "
        "hlz_marking='3' terrain_none='true' obstacles='None' zone_prot_selection='0'/></detail></event>",
        0);
    REQUIRE(event);
    const auto c = casevacFrom(*event);
    REQUIRE(c);
    CHECK(c->hlzMarking == 3);
    CHECK(c->terrainNone);
    CHECK(c->equipmentNone);
    CHECK(c->obstacles == "None");
}

TEST_CASE("a geofence fires on entry and exit by its trigger") {
    Geofence fence;
    fence.shapeUid = "shape-1";
    fence.trigger = FenceTrigger::Both;
    fence.monitor = FenceMonitor::Hostile;
    fence.ring = {{47.0, -105.0}, {47.0, -104.0}, {48.0, -104.0}, {48.0, -105.0}};
    CHECK(inside(fence.ring, 47.5, -104.5));
    CHECK_FALSE(inside(fence.ring, 46.5, -104.5));

    Tracked red{"red-1", "R.15.064346", "a-h-G", 46.5, -104.5};
    Tracked blue{"blue-1", "F.15.022843", "a-f-G", 46.5, -104.5};
    CHECK(monitors(fence, red));
    CHECK_FALSE(monitors(fence, blue));

    FenceWatch watch;
    CHECK(watch.update(fence, red) == Crossing::None);
    red.lat = 47.5;
    CHECK(watch.update(fence, red) == Crossing::Entered);
    CHECK(watch.update(fence, red) == Crossing::None);
    red.lat = 48.5;
    CHECK(watch.update(fence, red) == Crossing::Exited);
    CHECK(watch.tracking("shape-1") == 1);

    fence.trigger = FenceTrigger::Entry;
    red.lat = 47.5;
    CHECK(watch.update(fence, red) == Crossing::Entered);
    red.lat = 48.5;
    CHECK(watch.update(fence, red) == Crossing::None);

    fence.elevationMonitored = true;
    fence.minElevationM = 0.0;
    fence.maxElevationM = 500.0;
    CHECK(insideFence(fence, 47.5, -104.5, 100.0));
    CHECK_FALSE(insideFence(fence, 47.5, -104.5, 900.0));
    watch.forget("shape-1");
    CHECK(watch.tracking("shape-1") == 0);
}

TEST_CASE("a fence reports what is first seen inside it") {
    Geofence fence;
    fence.shapeUid = "shape-2";
    fence.ring = {{47.0, -105.0}, {47.0, -104.0}, {48.0, -104.0}, {48.0, -105.0}};
    Tracked marker;
    marker.uid = "marker";
    marker.lat = 47.5;
    marker.lon = -104.5;
    FenceWatch watch;
    CHECK(watch.update(fence, marker) == Crossing::Entered);
    CHECK(watch.update(fence, marker) == Crossing::None);
    watch.forget("shape-2");
    CHECK(watch.update(fence, marker, true) == Crossing::None);
    watch.forget("shape-2");
    fence.trigger = FenceTrigger::Exit;
    CHECK(watch.update(fence, marker) == Crossing::None);
    marker.lat = 49.0;
    CHECK(watch.update(fence, marker) == Crossing::Exited);
}

TEST_CASE("the __geofence detail carries the fence settings") {
    Geofence fence;
    fence.trigger = FenceTrigger::Exit;
    fence.monitor = FenceMonitor::TakUsers;
    fence.elevationMonitored = true;
    fence.minElevationM = 10.0;
    fence.maxElevationM = 200.0;
    Event event = makeEvent("shape-9", "u-d-f", "h-e", 1790000000000, 60000);
    event.detail.addNew("contact", {{"callsign", "Perimeter"}});
    event.detail.add(geofenceNode(fence));
    event.detail.addNew("link", {{"point", "47.0,-105.0"}});
    event.detail.addNew("link", {{"point", "47.0,-104.0"}});
    event.detail.addNew("link", {{"point", "48.0,-104.0"}});
    const auto back = geofenceFrom(*parseEvent(event.xml(), 1790000000000));
    REQUIRE(back);
    CHECK(back->name == "Perimeter");
    CHECK(back->trigger == FenceTrigger::Exit);
    CHECK(back->monitor == FenceMonitor::TakUsers);
    CHECK(back->elevationMonitored);
    CHECK(back->maxElevationM == 200.0);
    CHECK(back->ring.size() == 3);
}

TEST_CASE("a stored CASEVAC written with no clock reads back") {
    Casevac c;
    c.uid = "med-store";
    c.title = "MED.15.031134";
    c.lat = 46.95447;
    c.lon = -105.30417;
    c.urgent = 2;
    const std::string xml = casevacEvent(c, "SA.self", "", 0).xml();
    const auto event = parseEvent(xml, 1790000000000);
    REQUIRE(event);
    const auto back = casevacFrom(*event);
    REQUIRE(back);
    CHECK(back->uid == "med-store");
    CHECK(back->urgent == 2);
}

TEST_CASE("digital pointers go out as WinTAK sends them and come back") {
    Pointer p;
    p.uid = pointerUid("S-1-5-21-INDIA", 1);
    p.callsign = pointerCallsign("INDIA", 1);
    p.ownerUid = "S-1-5-21-INDIA";
    p.ownerType = "a-f-G-U-C-I";
    p.lat = 47.104168712283;
    p.lon = -104.754558852566;
    const Event event = pointerEvent(p, 1790000000000);
    CHECK(event.uid == "S-1-5-21-INDIA.SPI1");
    CHECK(event.type == "b-m-p-s-p-i");
    CHECK(event.how == "h-e");
    CHECK(event.stale - event.time == kPointerStaleMs);
    const std::string xml = event.xml();
    CHECK(xml.find("<contact callsign=\"INDIA.DP1\"/><link uid=\"S-1-5-21-INDIA\" type=\"a-f-G-U-C-I\" relation=\"p-p\"/>") !=
          std::string::npos);
    const auto back = pointerFrom(*parseEvent(xml, 1790000000000));
    REQUIRE(back);
    CHECK(back->callsign == "INDIA.DP1");
    CHECK(back->ownerUid == "S-1-5-21-INDIA");
    CHECK(back->lat == p.lat);

    const Event gone = pointerEvent(p, 1790000005000, true);
    CHECK(gone.stale == gone.time);

    const std::string wintak =
        R"(<event version="2.0" uid="S-1-5-21-100000001-1000000002-1000000003-1001.SPI1" type="b-m-p-s-p-i" how="h-e" )"
        R"(time="2026-10-16T01:28:13.940Z" start="2026-10-16T01:28:13.940Z" stale="2026-10-16T01:28:33.940Z">)"
        R"(<point lat="47.104168712283" lon="-104.754558852566" hae="9999999.0" ce="9999999.0" le="9999999.0"/>)"
        R"(<detail><contact callsign="INDIA.DP1"/><link uid="S-1-5-21-100000001-1000000002-1000000003-1001" type="a-f-G-U-C-I" relation="p-p"/></detail></event>)";
    const auto theirs = pointerFrom(*parseEvent(wintak, 1790000000000));
    REQUIRE(theirs);
    CHECK(theirs->ownerUid == "S-1-5-21-100000001-1000000002-1000000003-1001");
    CHECK(theirs->stale - theirs->time == 20000);
    CHECK_FALSE(pointerFrom(*parseEvent(R"(<event version="2.0" uid="x" type="a-f-G" how="h-e" time="2026-10-16T01:28:13Z" start="2026-10-16T01:28:13Z" stale="2026-10-16T01:28:33Z"><point lat="1" lon="2"/><detail/></event>)", 0)));
}
