#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <cmath>
#include <fstream>
#include <limits>
#include <string>
#include <variant>

#include "sa/mavlink/Geometry.h"
#include "sa/mavlink/Mavlink.h"

namespace mv = sa::mavlink;
using Catch::Approx;
using nlohmann::json;

namespace {

const json& vectors() {
    static const json v = [] {
        std::ifstream in(std::string(SA_VECTORS_DIR) + "/mavlink.json");
        return json::parse(in);
    }();
    return v;
}

const json& vec(const char* section, const std::string& name) {
    for (const json& j : vectors()[section]) {
        if (j["name"] == name) {
            return j;
        }
    }
    FAIL("no vector " << name);
    static const json none;
    return none;
}

mv::Bytes unhex(const std::string& hex) {
    mv::Bytes out;
    for (std::size_t i = 0; i + 1 < hex.size(); i += 2) {
        out.push_back(static_cast<std::uint8_t>(std::stoi(hex.substr(i, 2), nullptr, 16)));
    }
    return out;
}

std::string hex(const mv::Bytes& b) {
    static constexpr char k[] = "0123456789abcdef";
    std::string s;
    for (const auto c : b) {
        s.push_back(k[c >> 4]);
        s.push_back(k[c & 15]);
    }
    return s;
}

float arg(const json& a) {
    return a.is_null() ? std::numeric_limits<float>::quiet_NaN() : a.get<float>();
}

std::string frameOf(const mv::Outgoing& o) {
    mv::Encoder enc;
    return hex(enc.encode(o.msgid, o.payload));
}

mv::Message decodeOne(const std::string& name) {
    const json& v = vec("decode", name);
    mv::Parser p;
    p.feed(unhex(v["hex"]));
    auto frames = p.take();
    REQUIRE(frames.size() == 1);
    CHECK(frames[0].msgid == v["msgid"].get<std::uint32_t>());
    CHECK(frames[0].sysid == v["sysid"].get<int>());
    CHECK(frames[0].compid == v["compid"].get<int>());
    CHECK(frames[0].version == v["version"].get<int>());
    auto m = mv::decode(frames[0]);
    REQUIRE(m);
    return *m;
}

}

TEST_CASE("CRC-16/MCRF4XX matches pymavlink's x25crc") {
    const auto& c = vectors()["crc"];
    const mv::Bytes in = unhex(c["input"]);
    CHECK(mv::crcX25(in.data(), in.size()) == c["crc"].get<std::uint16_t>());
}

TEST_CASE("Frames we send are byte-identical to pymavlink") {
    {
        const json& v = vec("encode", "heartbeat_gcs");
        mv::Encoder enc;
        CHECK(hex(enc.encode(mv::msg::Heartbeat, mv::heartbeatPayload())) == v["hex"].get<std::string>());
    }
    for (const char* name : {"arm", "set_mode_copter_guided", "px4_takeoff"}) {
        const json& v = vec("encode", name);
        const json& a = v["args"];
        const std::array<float, 7> p{arg(a[3]), arg(a[4]), arg(a[5]), arg(a[6]), arg(a[7]), arg(a[8]), arg(a[9])};
        const auto o = mv::commandLong(a[0].get<std::uint8_t>(), a[1].get<std::uint8_t>(), a[2].get<std::uint16_t>(), p);
        CHECK(frameOf(o) == v["hex"].get<std::string>());
        CHECK(o.ackCommand == a[2].get<std::uint16_t>());
    }
    {
        const json& v = vec("encode", "reposition");
        const json& a = v["args"];
        const auto o = mv::commandInt(1, 1, a[2].get<std::uint8_t>(), a[3].get<std::uint16_t>(), arg(a[4]), arg(a[5]),
                                      arg(a[6]), arg(a[7]), a[8].get<double>(), a[9].get<double>(), arg(a[10]));
        CHECK(frameOf(o) == v["hex"].get<std::string>());
    }
    {
        const json& v = vec("encode", "guided_target");
        const json& a = v["args"];
        CHECK(frameOf(mv::setPositionTargetGlobalInt(1, 1, a[2].get<double>(), a[3].get<double>(), arg(a[4]))) ==
              v["hex"].get<std::string>());
    }
    CHECK(frameOf(mv::requestDataStream(1, 1, 0, 4, true)) == vec("encode", "data_stream")["hex"].get<std::string>());
    CHECK(frameOf(mv::missionCount(1, 1, 7)) == vec("encode", "mission_count")["hex"].get<std::string>());
    CHECK(frameOf(mv::missionClearAll(1, 1)) == vec("encode", "mission_clear")["hex"].get<std::string>());
    {
        const json& v = vec("encode", "mission_item");
        const json& a = v["args"];
        mv::MissionItem item;
        item.command = a[3].get<std::uint16_t>();
        item.frameId = a[4].get<std::uint8_t>();
        item.p1 = arg(a[5]);
        item.p2 = arg(a[6]);
        item.p3 = arg(a[7]);
        item.p4 = arg(a[8]);
        item.lat = a[9].get<double>();
        item.lon = a[10].get<double>();
        item.alt = arg(a[11]);
        CHECK(frameOf(mv::missionItemInt(1, 1, a[2].get<std::uint16_t>(), item)) == v["hex"].get<std::string>());
    }
}

TEST_CASE("The encoder numbers its frames") {
    mv::Encoder enc;
    const auto a = enc.encode(mv::msg::Heartbeat, mv::heartbeatPayload());
    const auto b = enc.encode(mv::msg::Heartbeat, mv::heartbeatPayload());
    CHECK(a[4] == 0);
    CHECK(b[4] == 1);
    mv::Parser p;
    p.feed(a);
    p.feed(b);
    CHECK(p.take().size() == 2);
}

TEST_CASE("Heartbeats name the autopilot, airframe and mode") {
    for (const char* name : {"heartbeat_copter", "heartbeat_px4_mission", "heartbeat_plane_v1", "signed_heartbeat"}) {
        const json& e = vec("decode", name)["expect"];
        const auto m = decodeOne(name);
        const auto* h = std::get_if<mv::Heartbeat>(&m);
        REQUIRE(h);
        CHECK(h->type == e["type"].get<int>());
        CHECK(h->autopilot == e["autopilot"].get<int>());
        CHECK(h->baseMode == e["baseMode"].get<int>());
        CHECK(h->customMode == e["customMode"].get<std::uint32_t>());
        CHECK(h->armed() == e["armed"].get<bool>());
        const auto ap = mv::autopilotOf(h->autopilot);
        const auto af = mv::airframeOf(h->type);
        CHECK(mv::modeName(ap, af, h->baseMode, h->customMode) == e["mode"].get<std::string>());
        CHECK(mv::airframeName(af) == e["airframe"].get<std::string>());
    }
}

TEST_CASE("Telemetry decodes into SI units") {
    {
        const json& e = vec("decode", "global_position")["expect"];
        const auto g = std::get<mv::GlobalPosition>(decodeOne("global_position"));
        CHECK(g.lat == Approx(e["lat"].get<double>()));
        CHECK(g.lon == Approx(e["lon"].get<double>()));
        CHECK(g.altMslM == Approx(e["altMsl"].get<double>()));
        CHECK(g.altRelM == Approx(e["altRel"].get<double>()));
        CHECK(g.vnMps == Approx(e["vn"].get<double>()));
        CHECK(g.veMps == Approx(e["ve"].get<double>()));
        CHECK(g.vdMps == Approx(e["vd"].get<double>()));
        REQUIRE(g.headingDeg);
        CHECK(*g.headingDeg == Approx(e["heading"].get<double>()));
    }
    {
        const json& e = vec("decode", "sys_status")["expect"];
        const auto s = std::get<mv::SysStatus>(decodeOne("sys_status"));
        CHECK(s.voltageV.value_or(0) == Approx(e["voltage"].get<double>()));
        CHECK(s.currentA.value_or(0) == Approx(e["current"].get<double>()));
        CHECK(s.remainingPct.value_or(-1) == e["remaining"].get<int>());
    }
    {
        const json& e = vec("decode", "gps_raw")["expect"];
        const auto g = std::get<mv::GpsRaw>(decodeOne("gps_raw"));
        CHECK(g.fixType == e["fix"].get<int>());
        CHECK(g.satellites.value_or(0) == e["sats"].get<int>());
        CHECK(g.hdop.value_or(0) == Approx(e["hdop"].get<double>()));
        CHECK(g.speedMps.value_or(0) == Approx(e["speed"].get<double>()));
        CHECK(g.courseDeg.value_or(0) == Approx(e["course"].get<double>()));
    }
    {
        const json& e = vec("decode", "vfr_hud")["expect"];
        const auto v = std::get<mv::VfrHud>(decodeOne("vfr_hud"));
        CHECK(v.airspeedMps == Approx(e["airspeed"].get<double>()));
        CHECK(v.groundspeedMps == Approx(e["groundspeed"].get<double>()));
        CHECK(v.headingDeg == Approx(e["heading"].get<double>()));
        CHECK(v.altMslM == Approx(e["alt"].get<double>()));
        CHECK(v.climbMps == Approx(e["climb"].get<double>()));
        CHECK(v.throttlePct == e["throttle"].get<int>());
    }
    {
        const json& e = vec("decode", "attitude")["expect"];
        const auto a = std::get<mv::Attitude>(decodeOne("attitude"));
        CHECK(a.rollDeg == Approx(e["roll"].get<double>()).margin(1e-4));
        CHECK(a.pitchDeg == Approx(e["pitch"].get<double>()).margin(1e-4));
        CHECK(a.yawDeg == Approx(e["yaw"].get<double>()).margin(1e-4));
    }
    {
        const auto a = std::get<mv::CommandAck>(decodeOne("command_ack"));
        CHECK(a.command == 400);
        CHECK(a.result == 4);
        CHECK(mv::resultText(a.result) == "failed");
    }
    CHECK(std::get<mv::MissionRequest>(decodeOne("mission_request_int")).asInt);
    CHECK(std::get<mv::MissionRequest>(decodeOne("mission_request_int")).seq == 3);
    CHECK_FALSE(std::get<mv::MissionRequest>(decodeOne("mission_request")).asInt);
    CHECK(std::get<mv::MissionAck>(decodeOne("mission_ack")).type == 0);
    {
        const json& e = vec("decode", "home")["expect"];
        const auto h = std::get<mv::HomePosition>(decodeOne("home"));
        CHECK(h.lat == Approx(e["lat"].get<double>()));
        CHECK(h.altMslM == Approx(e["alt"].get<double>()));
    }
    {
        const auto s = std::get<mv::StatusText>(decodeOne("statustext"));
        CHECK(s.severity == 4);
        CHECK(s.text == "PreArm: Need 3D Fix");
    }
    {
        const auto m = std::get<mv::MountOrientation>(decodeOne("mount"));
        CHECK(m.pitchDeg == Approx(-45.0));
        CHECK(m.yawDeg == Approx(10.0));
    }
    {
        const auto g = std::get<mv::GimbalAttitude>(decodeOne("gimbal"));
        CHECK(g.pitchDeg == Approx(-30.0).margin(1e-3));
        CHECK(g.yawDeg == Approx(0.0).margin(1e-3));
        CHECK(g.yawInEarthFrame);
    }
    CHECK(std::get<mv::ExtendedSysState>(decodeOne("extended_state")).landedState == 2);
}

TEST_CASE("The parser finds frames in noise, split reads and unknown messages") {
    mv::Bytes stream = {0x00, 0xFD, 0x13, 0x37, 0xFE};
    for (const json& v : vectors()["decode"]) {
        const auto b = unhex(v["hex"]);
        stream.insert(stream.end(), b.begin(), b.end());
        stream.push_back(0x55);
    }
    mv::Encoder other(1, 1);
    const auto unknown = other.encode(147, mv::Bytes(36, 7));
    stream.insert(stream.end(), unknown.begin(), unknown.end());
    mv::Bytes corrupt = unhex(vectors()["decode"][0]["hex"]);
    corrupt[12] ^= 0xFF;
    stream.insert(stream.end(), corrupt.begin(), corrupt.end());
    mv::Parser p;
    std::size_t got = 0;
    for (std::size_t i = 0; i < stream.size(); i += 7) {
        p.feed(stream.data() + i, std::min<std::size_t>(7, stream.size() - i));
        got += p.take().size();
    }
    CHECK(got == vectors()["decode"].size());
    CHECK(p.unknownFrames() == 1);
    CHECK(p.badFrames() >= 1);
}

TEST_CASE("Modes round-trip through the set-mode command") {
    using mv::Airframe;
    using mv::Autopilot;
    for (const auto& [ap, af] : {std::pair{Autopilot::ArduPilot, Airframe::Multirotor},
                                 std::pair{Autopilot::ArduPilot, Airframe::FixedWing},
                                 std::pair{Autopilot::ArduPilot, Airframe::Rover}, std::pair{Autopilot::Px4, Airframe::Multirotor},
                                 std::pair{Autopilot::Px4, Airframe::FixedWing}}) {
        for (const std::string& name : mv::modeNames(ap, af)) {
            const auto r = mv::modeRequest(ap, af, name);
            REQUIRE(r);
            std::uint32_t custom = 0;
            if (ap == Autopilot::ArduPilot) {
                custom = static_cast<std::uint32_t>(r->p2);
            } else {
                custom = (static_cast<std::uint32_t>(r->p2) << 16) | (static_cast<std::uint32_t>(r->p3) << 24);
            }
            CHECK(mv::modeName(ap, af, mv::kModeFlagCustom, custom) == name);
        }
    }
}

TEST_CASE("Flight commands suit the autopilot") {
    mv::Target copter{1, 1, mv::Autopilot::ArduPilot, mv::Airframe::Multirotor, 2100.0, false};
    const auto to = mv::takeoffCommands(copter, 40.0);
    REQUIRE(to.size() == 3);
    CHECK(to[0].ackCommand == mv::cmd::DoSetMode);
    CHECK(to[1].ackCommand == mv::cmd::ComponentArmDisarm);
    CHECK(to[2].ackCommand == mv::cmd::NavTakeoff);
    const auto go = mv::goToCommands(copter, 43.7, -110.8, 50.0);
    REQUIRE(go.size() == 2);
    CHECK(go[1].msgid == mv::msg::SetPositionTargetGlobalInt);
    CHECK(mv::orbitCommands(copter, 43.7, -110.8, 80.0, 50.0).empty());

    mv::Target px4{1, 1, mv::Autopilot::Px4, mv::Airframe::Multirotor, 2100.0, true};
    const auto pgo = mv::goToCommands(px4, 43.7, -110.8, 50.0);
    REQUIRE(pgo.size() == 1);
    CHECK(pgo[0].ackCommand == mv::cmd::DoReposition);
    REQUIRE(pgo[0].payload.size() == 35);
    CHECK(pgo[0].payload[32] == mv::frame::GlobalInt);
    CHECK(mv::orbitCommands(px4, 43.7, -110.8, 80.0, 50.0).size() == 1);
    CHECK(mv::takeoffCommands(px4, 30.0).size() == 1);

    mv::Target plane{1, 1, mv::Autopilot::ArduPilot, mv::Airframe::FixedWing, std::nullopt, true};
    CHECK(mv::landCommands(plane).front().ackCommand == mv::cmd::DoLandStart);
    CHECK(mv::orbitCommands(plane, 43.7, -110.8, 150.0, 100.0).size() == 2);

    mv::Target rover{1, 1, mv::Autopilot::ArduPilot, mv::Airframe::Rover, std::nullopt, false};
    CHECK(mv::takeoffCommands(rover, 30.0).empty());
}

TEST_CASE("ArduPilot routes carry a home slot and a takeoff") {
    mv::Target t{1, 1, mv::Autopilot::ArduPilot, mv::Airframe::Multirotor, 2100.0, false};
    mv::RoutePlan plan;
    plan.points = {{43.70, -110.80, 60.0}, {43.71, -110.80, 60.0, 0.0, 50.0, 2.0}, {43.71, -110.81, 70.0, 5.0}};
    plan.takeoffAltRelM = 25.0;
    plan.speedMps = 8.0;
    plan.end = mv::EndAction::Land;
    plan.home = std::make_pair(43.69, -110.79);
    const auto items = mv::buildMission(t, plan);
    REQUIRE(items.size() == 7);
    CHECK(items[0].frameId == mv::frame::Global);
    CHECK(items[0].lat == Approx(43.69));
    CHECK(items[1].command == mv::cmd::NavTakeoff);
    CHECK(items[1].alt == Approx(25.0F));
    CHECK(items[2].command == mv::cmd::DoChangeSpeed);
    CHECK(items[3].command == mv::cmd::NavWaypoint);
    CHECK(items[4].command == mv::cmd::NavLoiterTurns);
    CHECK(items[4].p3 == Approx(50.0F));
    CHECK(items[5].p1 == Approx(5.0F));
    CHECK(items[6].command == mv::cmd::NavLand);

    mv::Target px4{1, 1, mv::Autopilot::Px4, mv::Airframe::FixedWing, std::nullopt, false};
    const auto pitems = mv::buildMission(px4, plan);
    REQUIRE(pitems.size() == 6);
    CHECK(pitems[0].command == mv::cmd::NavTakeoff);
    CHECK(pitems.back().command == mv::cmd::NavReturnToLaunch);
}

TEST_CASE("Mission upload follows the autopilot requests to the ack") {
    mv::Target t{1, 1, mv::Autopilot::ArduPilot, mv::Airframe::Multirotor, std::nullopt, false};
    mv::MissionUpload up;
    std::vector<mv::MissionItem> items(3);
    const auto count = up.start(t, items);
    REQUIRE(count);
    CHECK(count->msgid == mv::msg::MissionCount);
    CHECK(up.state() == mv::MissionUpload::State::Sending);
    CHECK(up.resend()->msgid == mv::msg::MissionCount);
    for (std::uint16_t s = 0; s < 3; ++s) {
        mv::MissionRequest r;
        r.seq = s;
        const auto item = up.onRequest(r);
        REQUIRE(item);
        CHECK(item->msgid == mv::msg::MissionItemInt);
        CHECK((item->payload[28] | (item->payload[29] << 8)) == s);
    }
    mv::MissionRequest beyond;
    beyond.seq = 9;
    CHECK_FALSE(up.onRequest(beyond));
    up.onAck(mv::MissionAck{255, 190, 0, 0});
    CHECK(up.state() == mv::MissionUpload::State::Done);

    mv::MissionUpload refused;
    refused.start(t, items);
    refused.onAck(mv::MissionAck{255, 190, 4, 0});
    CHECK(refused.state() == mv::MissionUpload::State::Failed);
    CHECK(refused.error().find("no space") != std::string::npos);

    mv::MissionUpload silent;
    silent.start(t, items);
    for (int i = 0; i < 5; ++i) {
        CHECK(silent.resend());
    }
    CHECK_FALSE(silent.resend());
    CHECK(silent.state() == mv::MissionUpload::State::Failed);
}

TEST_CASE("Vehicle state follows the autopilot's messages") {
    mv::VehicleState v;
    mv::Frame f;
    f.sysid = 1;
    f.compid = 1;
    CHECK(v.apply(f, decodeOne("heartbeat_copter"), 5000));
    CHECK(v.armed);
    CHECK(v.armedAtMs == 5000);
    CHECK(v.mode == "Loiter");
    CHECK(v.apply(f, decodeOne("global_position"), 5100));
    CHECK(v.hasPosition());
    CHECK(v.altRelM.value_or(0) == Approx(120.5));
    CHECK(v.groundspeedMps.value_or(0) == Approx(5.0));
    CHECK(v.inAir());
    v.apply(f, decodeOne("home"), 5200);
    CHECK(v.target().homeAltMslM.value_or(0) == Approx(2100.0));
    v.apply(f, decodeOne("gimbal"), 5300);
    CHECK(v.gimbalPitchDeg.value_or(0) == Approx(-30.0).margin(1e-3));
}

TEST_CASE("Sensor rays and footprint land where the geometry says") {
    mv::SensorPose pose;
    pose.lat = 43.7;
    pose.lon = -110.8;
    pose.altMslM = 2100.0;
    pose.headingDeg = 90.0;
    pose.pitchDeg = -90.0;
    pose.hfovDeg = 60.0;
    pose.vfovDeg = 40.0;
    const auto rays = mv::sensorRays(pose);
    CHECK(rays[0].elevationDeg == Approx(-90.0).margin(1e-6));
    for (std::size_t i = 1; i < 5; ++i) {
        CHECK(rays[i].elevationDeg == Approx(-55.686).margin(0.01));
    }

    pose.pitchDeg = -45.0;
    pose.headingDeg = 0.0;
    const auto centre = mv::sensorRays(pose)[0];
    CHECK(centre.azimuthDeg == Approx(0.0).margin(1e-6));
    CHECK(centre.elevationDeg == Approx(-45.0));
    const auto samples = mv::raySamples(pose, centre, 400.0, 400);
    const std::vector<double> ground(samples.size(), 2000.0);
    const auto hit = mv::firstHit(pose, samples, ground);
    REQUIRE(hit);
    CHECK(hit->groundRangeM == Approx(100.0).margin(0.5));
    CHECK(hit->slantRangeM == Approx(141.42).margin(0.5));
    const double b = mv::bearingDeg(pose.lat, pose.lon, hit->lat, hit->lon);
    CHECK(std::min(b, 360.0 - b) < 0.01);

    pose.yawDeg = 90.0;
    CHECK(mv::sensorRays(pose)[0].azimuthDeg == Approx(90.0));
    pose.yawInEarthFrame = true;
    pose.headingDeg = 200.0;
    CHECK(mv::sensorRays(pose)[0].azimuthDeg == Approx(90.0));

    mv::SensorPose up = pose;
    up.pitchDeg = 10.0;
    const auto skyward = mv::raySamples(up, mv::sensorRays(up)[0], 2000.0, 50);
    CHECK_FALSE(mv::firstHit(up, skyward, std::vector<double>(skyward.size(), 2000.0)));

    std::vector<double> holes(samples.size(), std::numeric_limits<double>::quiet_NaN());
    CHECK_FALSE(mv::firstHit(pose, samples, holes));
}

TEST_CASE("Survey lines sweep a polygon at the camera spacing") {
    const auto start = std::make_pair(43.7, -110.8);
    const auto ne = mv::destination(start.first, start.second, 90.0, 1000.0);
    const auto nw = mv::destination(start.first, start.second, 0.0, 500.0);
    const auto far = mv::destination(nw.first, nw.second, 90.0, 1000.0);
    const std::vector<mv::LatLon> square{start, ne, far, nw};
    const double spacing = mv::surveySpacingM(100.0, 60.0, 0.3);
    CHECK(spacing == Approx(2.0 * 100.0 * std::tan(30.0 * 3.14159265358979 / 180.0) * 0.7));
    const auto lines = mv::surveyLines(square, 100.0, 90.0);
    CHECK(lines.size() == 10);
    CHECK(mv::distanceM(lines[0].first, lines[0].second, lines[1].first, lines[1].second) == Approx(1000.0).margin(5.0));
    CHECK(mv::bearingDeg(lines[0].first, lines[0].second, lines[1].first, lines[1].second) == Approx(90.0).margin(0.5));
    CHECK(mv::bearingDeg(lines[1].first, lines[1].second, lines[2].first, lines[2].second) == Approx(180.0).margin(0.5));
    CHECK(mv::bearingDeg(lines[2].first, lines[2].second, lines[3].first, lines[3].second) == Approx(270.0).margin(0.5));
    CHECK(mv::bearingDeg(lines[4].first, lines[4].second, lines[5].first, lines[5].second) == Approx(90.0).margin(0.5));
    CHECK(mv::pathLengthM(lines) > 5000.0);
    const auto back = mv::destination(43.7, -110.8, 37.0, 1234.0);
    CHECK(mv::distanceM(43.7, -110.8, back.first, back.second) == Approx(1234.0).margin(0.01));
}
