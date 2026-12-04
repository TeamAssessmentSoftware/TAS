#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <fstream>
#include <string>
#include <variant>

#include "sa/meshtastic/Meshtastic.h"

namespace mt = sa::meshtastic;

#define EQ(a, j) CHECK((a) == (j).get<std::decay_t<decltype(a)>>())
using nlohmann::json;

namespace {

const json& vectors() {
    static const json v = [] {
        std::ifstream in(std::string(SA_VECTORS_DIR) + "/meshtastic.json");
        return json::parse(in);
    }();
    return v;
}

mt::Bytes unhex(const std::string& hex) {
    mt::Bytes out;
    for (std::size_t i = 0; i + 1 < hex.size(); i += 2) {
        out.push_back(static_cast<std::uint8_t>(std::stoi(hex.substr(i, 2), nullptr, 16)));
    }
    return out;
}

std::string hex(const mt::Bytes& b) {
    static constexpr char k[] = "0123456789abcdef";
    std::string s;
    for (const auto c : b) {
        s.push_back(k[c >> 4]);
        s.push_back(k[c & 15]);
    }
    return s;
}

}  // namespace

TEST_CASE("TAKPacket PLI decodes as the ATAK plugin sends it") {
    const auto& v = vectors()["decode"]["tak_pli"];
    const auto p = mt::decodeTakPli(unhex(v["hex"]));
    REQUIRE(p);
    const auto& e = v["expect"];
    EQ(p->callsign, e["callsign"]);
    EQ(p->uid, e["deviceCallsign"]);
    EQ(p->role, e["role"]);
    EQ(p->team, e["team"]);
    REQUIRE(p->battery);
    EQ(*p->battery, e["battery"]);
    EQ(p->latitudeI, e["latitudeI"]);
    EQ(p->longitudeI, e["longitudeI"]);
    EQ(p->altitude, e["altitude"]);
    EQ(p->speed, e["speed"]);
    EQ(p->course, e["course"]);
}

TEST_CASE("TAKPacket chat splits the message id off the device callsign") {
    const auto& v = vectors()["decode"]["tak_chat"];
    const auto c = mt::decodeTakChat(unhex(v["hex"]));
    REQUIRE(c);
    const auto& e = v["expect"];
    EQ(c->callsign, e["callsign"]);
    EQ(c->uid, e["deviceCallsign"]);
    EQ(c->messageId, e["messageId"]);
    EQ(c->message, e["message"]);
    EQ(c->to, e["to"]);
}

TEST_CASE("a compressed TAKPacket is recognised and not decoded") {
    const auto bytes = unhex(vectors()["decode"]["tak_compressed"]["hex"]);
    CHECK(mt::takPacketCompressed(bytes));
    CHECK_FALSE(mt::decodeTakPli(bytes));
}

TEST_CASE("Position and User decode") {
    const auto& pv = vectors()["decode"]["position"];
    const auto p = mt::decodePosition(unhex(pv["hex"]));
    REQUIRE(p);
    CHECK(p->hasLatLon);
    EQ(p->latitudeI, pv["expect"]["latitudeI"]);
    EQ(p->longitudeI, pv["expect"]["longitudeI"]);
    EQ(p->altitude.value_or(0), pv["expect"]["altitude"]);
    EQ(p->time.value_or(0), pv["expect"]["time"]);
    EQ(p->groundSpeed.value_or(0), pv["expect"]["groundSpeed"]);
    EQ(p->groundTrack.value_or(0), pv["expect"]["groundTrack"]);

    const auto& uv = vectors()["decode"]["user"];
    const auto u = mt::decodeUser(unhex(uv["hex"]));
    REQUIRE(u);
    EQ(u->id, uv["expect"]["id"]);
    EQ(u->longName, uv["expect"]["longName"]);
    EQ(u->shortName, uv["expect"]["shortName"]);
}

namespace {

void checkStream(const std::vector<mt::Event>& events) {
    const auto& expect = vectors()["stream"]["expect_events"];
    std::vector<mt::Event> kept;
    for (const auto& e : events) {
        if (!std::holds_alternative<mt::IgnoredEvent>(e)) {
            kept.push_back(e);
        }
    }
    REQUIRE(kept.size() == expect.size());
    for (std::size_t i = 0; i < kept.size(); ++i) {
        const auto& x = expect[i];
        const std::string kind = x["kind"];
        INFO("event " << i << " " << kind);
        if (kind == "myInfo") {
            EQ(std::get<mt::MyInfo>(kept[i]).nodeNum, x["nodeNum"]);
        } else if (kind == "nodeInfo") {
            const auto& n = std::get<mt::NodeInfo>(kept[i]);
            EQ(n.nodeNum, x["nodeNum"]);
            REQUIRE(n.user);
            EQ(n.user->longName, x["longName"]);
            EQ(n.user->shortName, x["shortName"]);
            REQUIRE(n.position);
            EQ(n.position->latitudeI, x["latitudeI"]);
        } else if (kind == "configComplete") {
            EQ(std::get<mt::ConfigComplete>(kept[i]).id, x["id"]);
        } else if (kind == "takPli") {
            const auto& p = std::get<mt::TakPliEvent>(kept[i]);
            EQ(p.meta.from, x["from"]);
            EQ(p.pli.uid, x["uid"]);
            EQ(p.pli.callsign, x["callsign"]);
            EQ(p.pli.course, x["course"]);
        } else if (kind == "takChat") {
            const auto& c = std::get<mt::TakChatEvent>(kept[i]);
            EQ(c.meta.from, x["from"]);
            EQ(c.chat.uid, x["uid"]);
            EQ(c.chat.callsign, x["callsign"]);
            EQ(c.chat.messageId, x["messageId"]);
            EQ(c.chat.message, x["message"]);
        } else if (kind == "position") {
            const auto& p = std::get<mt::PositionEvent>(kept[i]);
            EQ(p.meta.from, x["from"]);
            EQ(p.position.latitudeI, x["latitudeI"]);
            EQ(p.position.groundTrack.value_or(0), x["groundTrack"]);
        } else if (kind == "text") {
            const auto& t = std::get<mt::TextEvent>(kept[i]);
            EQ(t.meta.from, x["from"]);
            EQ(t.text, x["text"]);
        } else if (kind == "cotXml") {
            const auto& c = std::get<mt::CotXmlEvent>(kept[i]);
            EQ(c.meta.from, x["from"]);
            EQ(c.xml, x["xml"]);
        } else {
            FAIL("unknown kind " << kind);
        }
    }
    const auto ignored = std::count_if(events.begin(), events.end(),
                                       [](const mt::Event& e) { return std::holds_alternative<mt::IgnoredEvent>(e); });
    CHECK(ignored == 1);
}

}  // namespace

TEST_CASE("a serial stream decodes whole, with debug text in front") {
    mt::StreamDecoder d;
    d.feed(unhex(vectors()["stream"]["noise_prefix_hex"]));
    d.feed(unhex(vectors()["stream"]["from_radio_frames_hex"]));
    checkStream(d.take());
    CHECK(d.skippedBytes() == unhex(vectors()["stream"]["noise_prefix_hex"]).size());
}

TEST_CASE("a serial stream decodes the same fed one byte at a time") {
    mt::StreamDecoder d;
    const auto noise = unhex(vectors()["stream"]["noise_prefix_hex"]);
    const auto bytes = unhex(vectors()["stream"]["from_radio_frames_hex"]);
    for (const auto b : noise) d.feed(&b, 1);
    std::vector<mt::Event> all;
    for (const auto b : bytes) {
        d.feed(&b, 1);
        for (auto& e : d.take()) all.push_back(std::move(e));
    }
    checkStream(all);
}

TEST_CASE("what we send is byte-for-byte what the reference encoder produces") {
    const auto& e = vectors()["encode"];
    EQ(hex(mt::wantConfigFrame(123456)), e["want_config_frame_hex"]);
    EQ(hex(mt::heartbeatFrame()), e["heartbeat_frame_hex"]);

    const auto& pi = e["our_pli"]["input"];
    mt::OurPli pli;
    pli.callsign = pi["callsign"];
    pli.uid = pi["uid"];
    pli.role = pi["role"];
    pli.team = pi["team"];
    pli.battery = pi["battery"].get<std::uint32_t>();
    pli.lat = pi["lat"];
    pli.lon = pi["lon"];
    pli.altitude = pi["altitude"];
    pli.speedMps = pi["speed"];
    pli.courseDeg = pi["course"].get<double>();
    const auto tak = mt::encodeTakPli(pli);
    EQ(hex(tak), e["our_pli"]["tak_hex"]);
    EQ(hex(mt::toRadioFrame(mt::Port::AtakPlugin, tak)), e["our_pli"]["to_radio_frame_hex"]);

    const auto& ci = e["our_chat"]["input"];
    mt::OurChat chat{ci["callsign"], ci["uid"], ci["messageId"], ci["message"]};
    const auto chatBytes = mt::encodeTakChat(chat);
    EQ(hex(chatBytes), e["our_chat"]["tak_hex"]);
    EQ(hex(mt::toRadioFrame(mt::Port::AtakPlugin, chatBytes)), e["our_chat"]["to_radio_frame_hex"]);
}

TEST_CASE("our PLI round-trips through our own decoder") {
    mt::OurPli pli;
    pli.callsign = "Gateway";
    pli.uid = "desktop-1";
    pli.lat = -33.8688197;
    pli.lon = 151.2092955;
    pli.altitude = -12;
    pli.courseDeg = 359.6;
    const auto p = mt::decodeTakPli(mt::encodeTakPli(pli));
    REQUIRE(p);
    CHECK(p->latitudeI == -338688197);
    CHECK(p->longitudeI == 1512092955);
    CHECK(p->altitude == -12);
    CHECK(p->course == 0);
    CHECK(p->team == 10);
}

TEST_CASE("team and role names match the ATAK plugin's spelling") {
    CHECK(mt::teamName(8) == "Dark Blue");
    CHECK(mt::teamName(0) == "Cyan");
    CHECK(mt::teamFromName("Dark Green") == 13);
    CHECK(mt::teamFromName("cyan") == 10);
    CHECK(mt::roleName(6) == "Forward Observer");
    CHECK(mt::roleFromName("Team Lead") == 2);
    CHECK(mt::nodeId(0xA1B2C3D4) == "!a1b2c3d4");
}

TEST_CASE("garbage never crashes the decoder") {
    mt::StreamDecoder d;
    mt::Bytes junk;
    for (int i = 0; i < 4000; ++i) {
        junk.push_back(static_cast<std::uint8_t>((i * 131 + 7) & 0xFF));
        if (i % 97 == 0) {
            junk.push_back(0x94);
            junk.push_back(0xC3);
            junk.push_back(0x00);
            junk.push_back(static_cast<std::uint8_t>(i & 0x3F));
        }
    }
    d.feed(junk);
    (void)d.take();
    SUCCEED();
}
