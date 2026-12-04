#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <fstream>
#include <optional>
#include <variant>
#include <string>

#include <nlohmann/json.hpp>

#include "sa/cot/Cot.h"

using json = nlohmann::json;
using Catch::Matchers::WithinAbs;
namespace cot = sa::cot;

namespace {

json loadVectors(const std::string& name) {
    std::ifstream in(std::string(SA_VECTORS_DIR) + "/" + name);
    REQUIRE_FALSE(in.fail());
    json j;
    in >> j;
    return j;
}

std::string fromHex(const std::string& hex) {
    std::string out;
    for (std::size_t i = 0; i + 1 < hex.size(); i += 2) {
        out.push_back(static_cast<char>(std::stoi(hex.substr(i, 2), nullptr, 16)));
    }
    return out;
}

void checkNumber(const std::optional<double>& ours, const json& theirs) {
    if (theirs.is_null()) {
        CHECK_FALSE(ours.has_value());
    } else {
        REQUIRE(ours.has_value());
        CHECK_THAT(*ours, WithinAbs(theirs.get<double>(), 1e-12));
    }
}

std::optional<cot::Thresholds> thresholdsOf(const json& j) {
    if (j.is_null()) {
        return std::nullopt;
    }
    cot::Thresholds t;
    if (j.contains("autoalert") && j.at("autoalert").is_number()) {
        t.autoalert = j.at("autoalert").get<double>();
    }
    if (j.contains("review") && j.at("review").is_number()) {
        t.review = j.at("review").get<double>();
    }
    return t;
}

}  // namespace

TEST_CASE("frames are classified as the web app classifies them") {
    const json v = loadVectors("cot.json");
    for (const json& f : v.at("frames")) {
        INFO(f.at("name").get<std::string>());
        const std::string bytes = fromHex(f.at("bytes").get<std::string>());
        const cot::Frame frame = cot::classifyFrame(bytes);
        const std::string kind = frame.kind == cot::FrameKind::Xml        ? "xml"
                                 : frame.kind == cot::FrameKind::Protobuf ? "protobuf"
                                                                          : "unknown";
        CHECK(kind == f.at("frame").at("kind").get<std::string>());
        CHECK(frame.version == f.at("frame").at("version").get<int>());
        CHECK(frame.payload.size() == f.at("frame").at("payloadLength").get<std::size_t>());
        CHECK(cot::isOwnEcho(bytes) == f.at("echo").get<bool>());
    }
}

TEST_CASE("CoT XML and TAK protobuf decode to the events the web app decodes") {
    const json v = loadVectors("cot.json");
    const std::int64_t now = v.at("now").get<std::int64_t>();
    REQUIRE(v.at("frames").size() >= 25);
    for (const json& f : v.at("frames")) {
        INFO(f.at("name").get<std::string>());
        const auto event = cot::decodeFrame(fromHex(f.at("bytes").get<std::string>()), now);
        const json& e = f.at("event");
        if (e.is_null()) {
            CHECK_FALSE(event.has_value());
            continue;
        }
        REQUIRE(event.has_value());
        const std::string type = e.at("type").get<std::string>();
        if (type == "cot_chat") {
            REQUIRE(std::holds_alternative<cot::Chat>(*event));
            const auto& c = std::get<cot::Chat>(*event);
            CHECK(c.uid == e.at("uid").get<std::string>());
            CHECK(c.from == e.at("from").get<std::string>());
            CHECK(c.room == e.at("room").get<std::string>());
            CHECK(c.text == e.at("text").get<std::string>());
            CHECK(c.ts == e.at("ts").get<std::int64_t>());
        } else if (type == "cot_control") {
            REQUIRE(std::holds_alternative<cot::Control>(*event));
            const auto& c = std::get<cot::Control>(*event);
            CHECK(c.minProtoVersion == e.at("minProtoVersion").get<double>());
            CHECK(c.maxProtoVersion == e.at("maxProtoVersion").get<double>());
            CHECK(c.contactUid == e.at("contactUid").get<std::string>());
        } else {
            REQUIRE(std::holds_alternative<cot::Detection>(*event));
            const auto& d = std::get<cot::Detection>(*event);
            CHECK(d.uid == e.at("uid").get<std::string>());
            CHECK_THAT(d.lat, WithinAbs(e.at("lat").get<double>(), 1e-12));
            CHECK_THAT(d.lon, WithinAbs(e.at("lon").get<double>(), 1e-12));
            CHECK_THAT(d.hae, WithinAbs(e.at("hae").get<double>(), 1e-12));
            CHECK(d.callsign == e.at("callsign").get<std::string>());
            CHECK(d.remarks == e.at("remarks").get<std::string>());
            CHECK_THAT(d.score, WithinAbs(e.at("score").get<double>(), 1e-12));
            checkNumber(d.thermalScore, e.at("thermal_score"));
            checkNumber(d.rgbScore, e.at("rgb_score"));
            if (e.at("thresholds").is_null()) {
                CHECK_FALSE(d.thresholds.has_value());
            } else {
                REQUIRE(d.thresholds.has_value());
                checkNumber(d.thresholds->autoalert, e.at("thresholds").at("autoalert"));
                checkNumber(d.thresholds->review, e.at("thresholds").at("review"));
            }
            CHECK(d.tier.value_or("<null>") == (e.at("tier").is_null() ? "<null>" : e.at("tier").get<std::string>()));
            if (e.at("source").is_null()) {
                CHECK_FALSE(d.source.has_value());
            } else {
                REQUIRE(d.source.has_value());
                CHECK(d.source->sensor == e.at("source").at("sensor").get<std::string>());
                CHECK(d.source->mode == e.at("source").at("mode").get<std::string>());
                checkNumber(d.source->altitudeAglM, e.at("source").at("altitudeAglM"));
            }
            if (e.at("mission").is_null()) {
                CHECK_FALSE(d.mission.has_value());
            } else {
                REQUIRE(d.mission.has_value());
                CHECK(d.mission->id == e.at("mission").at("id").get<std::string>());
                CHECK(d.mission->op == e.at("mission").at("op").get<std::string>());
            }
            if (e.at("media").is_null()) {
                CHECK_FALSE(d.media.has_value());
            } else {
                REQUIRE(d.media.has_value());
                CHECK(d.media->type == e.at("media").at("type").get<std::string>());
                CHECK(d.media->url == e.at("media").at("url").get<std::string>());
                checkNumber(d.media->bytes, e.at("media").at("bytes"));
            }
            CHECK(d.via == e.at("via").get<std::string>());
            CHECK(d.color.value_or("<null>") == (e.at("color").is_null() ? "<null>" : e.at("color").get<std::string>()));
            CHECK(d.affiliation == e.at("affiliation").get<std::string>());
            CHECK(d.ts == e.at("ts").get<std::int64_t>());
            CHECK(d.cotType == e.at("cot_type").get<std::string>());
            CHECK(d.cotTime == e.at("cot_time").get<std::string>());
            CHECK(d.stale == e.at("stale").get<std::string>());
            CHECK(d.how == e.at("how").get<std::string>());
        }
    }
}

TEST_CASE("position reports, markers and GeoChat are built byte for byte as the web app builds them") {
    const json v = loadVectors("cot.json");
    const std::int64_t now = v.at("now").get<std::int64_t>();
    int count = 0;
    for (const json& b : v.at("built")) {
        const json& a = b.at("args");
        const std::string kind = b.at("kind").get<std::string>();
        INFO(kind << " " << a.dump());
        std::string xml;
        if (kind == "pli") {
            cot::Pli p;
            p.uid = a.at("uid").get<std::string>();
            p.callsign = a.at("callsign").get<std::string>();
            p.lat = a.at("lat").get<double>();
            p.lon = a.at("lon").get<double>();
            p.hae = a.value("hae", 0.0);
            p.role = a.value("role", std::string("Team Member"));
            p.team = a.value("team", std::string("Cyan"));
            p.staleSeconds = a.value("staleSeconds", 60.0);
            p.endpoint = a.value("endpoint", std::string());
            if (a.contains("takv")) {
                const json& t = a.at("takv");
                p.takv = cot::Takv{t.at("device").get<std::string>(), t.at("platform").get<std::string>(),
                                   t.at("os").get<std::string>(), t.at("version").get<std::string>()};
            }
            if (a.contains("battery")) {
                p.battery = a.at("battery").get<int>();
            }
            if (a.contains("course")) {
                p.courseDeg = a.at("course").get<double>();
            }
            if (a.contains("speed")) {
                p.speedMps = a.at("speed").get<double>();
            }
            xml = cot::buildPliCot(p, now);
        } else if (kind == "marker") {
            cot::Marker m;
            m.uid = a.at("uid").get<std::string>();
            m.callsign = a.at("callsign").get<std::string>();
            m.lat = a.at("lat").get<double>();
            m.lon = a.at("lon").get<double>();
            m.cotType = a.value("cotType", std::string("a-f-G"));
            m.remarks = a.value("remarks", std::string());
            m.staleSeconds = a.value("staleSeconds", 3600.0);
            xml = cot::buildMarkerCot(m, now);
        } else {
            cot::GeoChat c;
            c.senderUid = a.at("senderUid").get<std::string>();
            c.callsign = a.at("callsign").get<std::string>();
            c.text = a.at("text").get<std::string>();
            c.room = a.value("room", std::string("All Chat Rooms"));
            c.staleSeconds = a.value("staleSeconds", 120.0);
            xml = cot::buildGeoChatCot(c, now, a.at("mid").get<std::string>());
        }
        CHECK(xml == b.at("xml").get<std::string>());
        ++count;
    }
    CHECK(count >= 10);
}

TEST_CASE("our own events are recognised when the server echoes them back") {
    const json v = loadVectors("cot.json");
    for (const json& e : v.at("echoes")) {
        INFO(e.at("text").get<std::string>());
        CHECK(cot::isOwnEcho(e.at("text").get<std::string>()) == e.at("echo").get<bool>());
    }
    const std::string built = cot::buildGeoChatCot(cot::GeoChat{"SA.me", "Me", "hi"}, 0, cot::randomMessageId());
    CHECK(cot::isOwnEcho(built));
}

TEST_CASE("on the local network only this device's own events are echoes, not every peer device's") {
    cot::Pli mine;
    mine.uid = "SA.dme";
    mine.callsign = "Me";
    cot::Pli other = mine;
    other.uid = "SA.dother";
    const std::string myPli = cot::buildPliCot(mine, 0);
    const std::string otherPli = cot::buildPliCot(other, 0);
    const std::string myChat = cot::buildGeoChatCot(cot::GeoChat{"SA.dme", "Me", "hi"}, 0, cot::randomMessageId());
    const std::string otherChat = cot::buildGeoChatCot(cot::GeoChat{"SA.dother", "Other", "hi"}, 0, cot::randomMessageId());
    CHECK(cot::isOwnEcho(myPli, "SA.dme"));
    CHECK(cot::isOwnEcho(myChat, "SA.dme"));
    CHECK_FALSE(cot::isOwnEcho(otherPli, "SA.dme"));
    CHECK_FALSE(cot::isOwnEcho(otherChat, "SA.dme"));
    CHECK_FALSE(cot::isOwnEcho(myPli, ""));
}

TEST_CASE("a detection is coloured by its score and thresholds, and a friendly track is not a detection") {
    const json v = loadVectors("cot.json");
    for (const json& s : v.at("styles")) {
        INFO(s.dump());
        const auto style = cot::detectionStyle(s.at("score").get<double>(), s.at("cotType").get<std::string>(),
                                               thresholdsOf(s.at("thresholds")));
        CHECK(style.fill == s.at("style").at("fill").get<std::string>());
        CHECK(style.stroke == s.at("style").at("stroke").get<std::string>());
        CHECK(style.tier == s.at("style").at("tier").get<std::string>());
    }
}

TEST_CASE("a message id is sixteen hex digits and changes") {
    const std::string a = cot::randomMessageId();
    const std::string b = cot::randomMessageId();
    CHECK(a.size() == 16);
    CHECK(a.find_first_not_of("0123456789abcdef") == std::string::npos);
    CHECK(a != b);
}

namespace {

std::optional<cot::Event> decodeXml(const std::string& xml) { return cot::decodeFrame(xml, 1790000000000); }

std::string takEvent(const std::string& uid, const std::string& type, const std::string& how, double lat, double lon,
                     const std::string& detail) {
    return "<event version=\"2.0\" uid=\"" + uid + "\" type=\"" + type + "\" how=\"" + how +
           "\" time=\"2026-09-29T20:00:00Z\" start=\"2026-09-29T20:00:00Z\" stale=\"2027-09-29T20:00:00Z\"><point lat=\"" +
           std::to_string(lat) + "\" lon=\"" + std::to_string(lon) +
           "\" hae=\"0\" ce=\"9999999\" le=\"9999999\"/><detail>" + detail + "</detail></event>";
}

}  // namespace

TEST_CASE("TAK markers and shapes become objects, people and detections do not") {
    const auto spot = decodeXml(takEvent("9f1c", "b-m-p-s-m", "h-g-i-g-o", 34.1, -83.9,
                                         "<contact callsign=\"LKP\"/><remarks>last known point</remarks><color argb=\"-65536\"/><archive/>"));
    REQUIRE(spot);
    const auto marker = cot::takObjectFrom(std::get<cot::Detection>(*spot));
    REQUIRE(marker);
    CHECK(marker->shape == cot::TakShape::Point);
    CHECK(marker->name == "LKP");
    CHECK(marker->remarks == "last known point");
    CHECK(marker->colorHex == "#ff0000");

    const auto poly = decodeXml(takEvent(
        "shape-1", "u-d-f", "h-e", 34.05, -84.05,
        "<link point=\"34.0,-84.0\"/><link point=\"34.1,-84.0\"/><link point=\"34.1,-84.1\"/><link point=\"34.0,-84.1\"/>"
        "<link point=\"34.0,-84.0\"/><strokeColor value=\"-16776961\"/><strokeWeight value=\"4.0\"/>"
        "<fillColor value=\"-1761607681\"/><contact callsign=\"Search Area 1\"/><archive/>"));
    const auto area = cot::takObjectFrom(std::get<cot::Detection>(*poly));
    REQUIRE(area);
    CHECK(area->shape == cot::TakShape::Polygon);
    CHECK(area->points.size() == 4);
    CHECK(area->colorHex == "#0000ff");

    const auto circle = decodeXml(takEvent("circle-9", "u-d-c-c", "h-e", 34.0, -84.0,
                                           "<shape><ellipse major=\"250\" minor=\"250\" angle=\"360\"/></shape><contact callsign=\"C\"/>"));
    const auto ring = cot::takObjectFrom(std::get<cot::Detection>(*circle));
    REQUIRE(ring);
    CHECK(ring->shape == cot::TakShape::Circle);
    CHECK_THAT(ring->radius, WithinAbs(250.0, 1e-9));

    const auto pli = decodeXml(takEvent("ANDROID-1", "a-f-G-U-C", "m-g", 34.0, -84.0,
                                        "<contact callsign=\"VIPER\" endpoint=\"10.0.0.9:4242:tcp\"/><takv platform=\"ATAK-CIV\"/>"));
    const auto& person = std::get<cot::Detection>(*pli);
    CHECK(person.endpoint == "10.0.0.9:4242:tcp");
    CHECK(person.takvPlatform == "ATAK-CIV");
    CHECK_FALSE(person.courseDeg.has_value());

    const auto moving = decodeXml(takEvent("ANDROID-2", "a-f-G-U-C", "m-g", 34.0, -84.0,
                                           "<contact callsign=\"ECHO\"/><track course=\"227.5\" speed=\"1.2\"/>"));
    const auto& walker = std::get<cot::Detection>(*moving);
    REQUIRE(walker.courseDeg.has_value());
    CHECK_THAT(*walker.courseDeg, WithinAbs(227.5, 1e-9));
    CHECK_FALSE(cot::isTakMapObject(person));

    const auto sord = decodeXml(takEvent("soRD-0147", "a-u-G", "h-g-i-g-o", 34.0, -84.0, "<remarks>Conf: 91%</remarks>"));
    CHECK_FALSE(cot::isTakMapObject(std::get<cot::Detection>(*sord)));
}

TEST_CASE("ATAK 5.6 markers become map items in their affiliation colour") {
    const std::string head = "<?xml version=\"1.0\" encoding=\"UTF-8\" standalone=\"yes\"?>\n";
    const std::string parent =
        "<link uid=\"ANDROID-0123456789abcdef\" production_time=\"2026-10-07T16:19:00.000Z\" type=\"a-f-G-U-C\" "
        "parent_callsign=\"VIPER\" relation=\"p-p\"/>";
    const auto event = [&](const std::string& uid, const std::string& type, const std::string& how, const std::string& detail) {
        return head + "<event version=\"2.0\" uid=\"" + uid + "\" type=\"" + type +
               "\" time=\"2026-10-07T16:19:00.000Z\" start=\"2026-10-07T16:19:00.000Z\" stale=\"2027-10-07T16:19:00.000Z\" how=\"" +
               how + "\" access=\"Undefined\"><point lat=\"34.2\" lon=\"-83.8\" hae=\"9999999.0\" ce=\"9999999.0\" le=\"9999999.0\"/><detail>" +
               detail + "</detail></event>";
    };

    const auto hostile = cot::decodeFrame(
        event("7b2f4c1e-5d6a-4e8b-9c0d-1e2f3a4b5c6d", "a-h-G", "h-g-i-g-o",
              "<status readiness=\"true\"/><archive/>" + parent +
                  "<contact callsign=\"H.07.161900\"/><remarks/><archive/><color argb=\"-1\"/>"
                  "<usericon iconsetpath=\"COT_MAPPING_2525B/a-h/a-h-G\"/>"),
        0);
    REQUIRE(hostile);
    const auto dropped = cot::takObjectFrom(std::get<cot::Detection>(*hostile));
    REQUIRE(dropped);
    CHECK(dropped->shape == cot::TakShape::Point);
    CHECK(dropped->name == "H.07.161900");
    CHECK(dropped->colorHex == "#ff3b30");
    CHECK(dropped->cotType == "a-h-G");

    const auto entered = cot::decodeFrame(
        event("3d4e5f60-7182-4394-a5b6-c7d8e9f00112", "a-u-G", "h-e",
              "<status readiness=\"true\"/><archive/>" + parent + "<contact callsign=\"U.07.161901\"/><remarks/><color argb=\"-1\"/>"),
        0);
    REQUIRE(entered);
    CHECK(cot::isTakMapObject(std::get<cot::Detection>(*entered)));
    CHECK(cot::takObjectFrom(std::get<cot::Detection>(*entered))->colorHex == "#ffd400");

    const auto spot = cot::decodeFrame(
        event("0c9e8d7f-6a5b-4c3d-2e1f-0a9b8c7d6e5f", "b-m-p-s-m", "h-g-i-g-o",
              parent + "<contact callsign=\"SPOT\"/><color argb=\"-1\"/>"),
        0);
    REQUIRE(spot);
    CHECK(cot::takObjectFrom(std::get<cot::Detection>(*spot))->colorHex == "#ffffff");

    const auto noGps = cot::decodeFrame(
        event("ANDROID-0123456789abcdef", "a-f-G-U-C", "h-e",
              "<takv os=\"36\" version=\"5.6.0.12\" device=\"SAMSUNG SM-X133\" platform=\"ATAK-CIV\"/>"
              "<contact endpoint=\"10.0.0.9:4242:tcp\" callsign=\"VIPER\"/><uid Droid=\"VIPER\"/>"),
        0);
    REQUIRE(noGps);
    CHECK_FALSE(cot::isTakMapObject(std::get<cot::Detection>(*noGps)));
}

TEST_CASE("an ATAK user without a location fix is kept as a contact with no position") {
    const auto noFix = decodeXml(
        "<event version='2.0' uid='ANDROID-0123456789abcdef' type='a-f-G-U-C' time='2026-11-30T11:28:02Z' "
        "start='2026-11-30T11:28:02Z' stale='2026-11-30T11:34:17Z' how='h-g-i-g-o'><point lat='0.0' lon='0.0' "
        "hae='9999999.0' ce='9999999.0' le='9999999.0' /><detail><contact callsign='BADER' endpoint='*:-1:stcp'/>"
        "<__group name='Cyan' role='Team Member'/><uid Droid='BADER'/></detail></event>");
    REQUIRE(noFix);
    const auto& d = std::get<cot::Detection>(*noFix);
    CHECK(d.callsign == "BADER");
    CHECK_FALSE(d.hasPosition);

    const auto marker = decodeXml(
        "<event version='2.0' uid='m1' type='b-m-p-s-m' time='2026-11-30T11:28:02Z' start='2026-11-30T11:28:02Z' "
        "stale='2026-11-30T11:34:17Z' how='h-g-i-g-o'><point lat='0.0' lon='0.0' hae='0.0' ce='9999999.0' "
        "le='9999999.0' /><detail><contact callsign='SPOT'/></detail></event>");
    CHECK_FALSE(marker);
}

TEST_CASE("TAK deletes name their target") {
    const auto del = decodeXml(cot::buildTakDeleteCot("SA.abc.obj.7", 1790000000000));
    REQUIRE(del);
    REQUIRE(std::holds_alternative<cot::Delete>(*del));
    CHECK(std::get<cot::Delete>(*del).uid == "SA.abc.obj.7");
}

TEST_CASE("our objects round trip through CoT") {
    cot::TakObject marker;
    marker.uid = "SA.abc.obj.7";
    marker.name = "Clue 1";
    marker.remarks = "boot print";
    marker.colorHex = "#ef4444";
    marker.points = {{34.0, -84.0}};
    const std::string xml = cot::buildTakObjectCot(marker, "SA.abc", "Condor-74", 1790000000000);
    CHECK(xml.find("type=\"b-m-p-s-m\"") != std::string::npos);
    CHECK(xml.find("<archive/>") != std::string::npos);
    const auto back = cot::takObjectFrom(std::get<cot::Detection>(*decodeXml(xml)));
    REQUIRE(back);
    CHECK(back->name == "Clue 1");
    CHECK(back->remarks == "boot print");
    CHECK(back->colorHex == "#ef4444");

    cot::TakObject hostile;
    hostile.uid = "SA.abc.obj.8";
    hostile.name = "R.15.064346";
    hostile.cotType = "a-h-G";
    hostile.points = {{47.10422, -104.75374}};
    const std::string hostileXml = cot::buildTakObjectCot(hostile, "SA.abc", "Condor-74", 1790000000000);
    CHECK(hostileXml.find("type=\"a-h-G\"") != std::string::npos);
    CHECK(hostileXml.find("COT_MAPPING_2525B/a-h/a-h-G") != std::string::npos);
    const auto hostileBack = cot::takObjectFrom(std::get<cot::Detection>(*decodeXml(hostileXml)));
    REQUIRE(hostileBack);
    CHECK(hostileBack->cotType == "a-h-G");
    CHECK(hostileBack->name == "R.15.064346");

    cot::TakObject area;
    area.uid = "SA.abc.obj.9";
    area.shape = cot::TakShape::Polygon;
    area.colorHex = "#3b82f6";
    area.fillOpacity = 0.3;
    area.points = {{34.0, -84.0}, {34.1, -84.1}, {34.2, -84.0}};
    const auto areaBack = cot::takObjectFrom(std::get<cot::Detection>(*decodeXml(cot::buildTakObjectCot(area, "SA.abc", "", 1790000000000))));
    REQUIRE(areaBack);
    CHECK(areaBack->shape == cot::TakShape::Polygon);
    CHECK(areaBack->points.size() == 3);

    cot::TakObject track;
    track.uid = "SA.abc.obj.11";
    track.shape = cot::TakShape::Line;
    for (int i = 0; i < 5000; ++i) {
        track.points.emplace_back(34.0 + i * 1e-5, -84.0);
    }
    const std::string trackXml = cot::buildTakObjectCot(track, "SA.abc", "", 1790000000000);
    std::size_t links = 0;
    for (std::size_t at = trackXml.find("<link point="); at != std::string::npos; at = trackXml.find("<link point=", at + 1)) {
        ++links;
    }
    CHECK(links == cot::kTakMaxShapePoints);
}

TEST_CASE("direct GeoChat addresses the TAK user and carries who sent it") {
    cot::GeoChat chat;
    chat.senderUid = "SA.abc";
    chat.callsign = "Condor-74";
    chat.text = "copy";
    chat.toUid = "S-1-5-21-1";
    chat.toCallsign = "TROPIC AIR";
    const std::string xml = cot::buildGeoChatCot(chat, 1790000000000, "0123456789abcdef");
    CHECK(xml.find("id=\"S-1-5-21-1\"") != std::string::npos);
    CHECK(xml.find("chatroom=\"TROPIC AIR\"") != std::string::npos);
    CHECK(xml.find("messageId=\"0123456789abcdef\"") != std::string::npos);
    const auto back = decodeXml(xml);
    REQUIRE(back);
    const auto& c = std::get<cot::Chat>(*back);
    CHECK(c.chatId == "S-1-5-21-1");
    CHECK(c.senderUid == "SA.abc");
}

TEST_CASE("colours convert between ATAK ARGB and hex") {
    CHECK(cot::argbToHex("-65536") == std::optional<std::string>("#ff0000"));
    CHECK(cot::hexToArgb("#ff0000") == std::optional<std::string>("-65536"));
    CHECK(cot::argbToHex(*cot::hexToArgb("#f97316")) == std::optional<std::string>("#f97316"));
}

TEST_CASE("A UAS goes out with its sensor, video and sensor point as TAK expects them") {
    cot::Uas u;
    u.uid = "UAS-1";
    u.callsign = "Drone <1>";
    u.lat = 43.741;
    u.lon = -110.8024;
    u.hae = 2250.4;
    u.courseDeg = 91.25;
    u.speedMps = 7.5;
    u.sensor = cot::UasSensor{180.0, -30.0, 0.0, 66.0, 41.0, 412.0, "Gimbal"};
    u.videoUrl = "rtsp://10.0.0.5:8554/live?a=1&b=2";
    u.battery = 64;
    const std::string xml = cot::buildUasCot(u, 1700000000000);
    CHECK(xml.find("type=\"a-f-A-M-H-Q\"") != std::string::npos);
    CHECK(xml.find("callsign=\"Drone &lt;1&gt;\"") != std::string::npos);
    CHECK(xml.find("<sensor azimuth=\"180.0\" elevation=\"-30.0\"") != std::string::npos);
    CHECK(xml.find("fov=\"66.0\" vfov=\"41.0\" range=\"412\"") != std::string::npos);
    CHECK(xml.find("<__video url=\"rtsp://10.0.0.5:8554/live?a=1&amp;b=2\"/>") != std::string::npos);
    CHECK(xml.find("<track course=\"91.3\" speed=\"7.50\"/>") != std::string::npos);
    CHECK(xml.find("stale=\"2023-11-14T22:13:30Z\"") != std::string::npos);
    const auto event = cot::decodeFrame(xml, 1700000000000);
    REQUIRE(event);
    const auto* d = std::get_if<cot::Detection>(&*event);
    REQUIRE(d);
    CHECK(d->uid == "UAS-1");
    CHECK_THAT(d->lat, WithinAbs(43.741, 1e-7));

    cot::Spi spi;
    spi.uid = "UAS-1.SPI1";
    spi.callsign = "Drone SPI";
    spi.parentUid = u.uid;
    spi.lat = 43.74;
    spi.lon = -110.8;
    spi.hae = 2050.0;
    const std::string sx = cot::buildSpiCot(spi, 1700000000000);
    CHECK(sx.find("type=\"b-m-p-s-p-i\"") != std::string::npos);
    CHECK(sx.find("<link uid=\"UAS-1\" type=\"a-f-A-M-H-Q\" relation=\"p-p\"/>") != std::string::npos);
    REQUIRE(cot::decodeFrame(sx, 1700000000000));
}

TEST_CASE("CoT a plugin builds for a mesh radio decodes as a team member, with or without takv") {
    const std::string head =
        R"(<?xml version="1.0" encoding="UTF-8" standalone="yes"?><event version="2.0" uid="MESHTASTIC-A1B2C3D4" type="a-f-G-U-C" how="m-g" time="2026-10-17T11:02:06.379Z" start="2026-10-17T11:02:06.379Z" stale="2026-10-17T11:12:06.379Z"><point lat="47.104" lon="-104.75" hae="61" ce="9999999" le="9999999"/><detail><contact callsign="Ridge Relay"/><__group name="Cyan" role="Team Member"/><track course="90" speed="3"/>)";
    for (const std::string& takv : {std::string(R"(<takv device="Meshtastic RR" platform="Meshtastic" os="" version=""/>)"), std::string()}) {
        const auto event = sa::cot::decodeFrame(head + takv + "<__meshtastic/></detail></event>", 1792234926379LL);
        REQUIRE(event.has_value());
        const auto* d = std::get_if<sa::cot::Detection>(&*event);
        REQUIRE(d != nullptr);
        CHECK(d->uid == "MESHTASTIC-A1B2C3D4");
        CHECK(d->callsign == "Ridge Relay");
        CHECK(d->lat == 47.104);
        CHECK(d->affiliation == "friend");
        CHECK(sa::cot::detectionStyle(d->score, d->cotType, d->thresholds).tier == "track");
    }
}

TEST_CASE("a TAK protobuf field key wider than 32 bits is refused rather than overflowing the field number") {
    std::string frame("\xbf\x01\xbf", 3);
    frame += std::string(9, '\xbf');
    frame += std::string("e\x01", 2);
    CHECK_FALSE(sa::cot::decodeFrame(frame, 1700000000000));
}

TEST_CASE("colours and times from the network convert without overflow, as JavaScript converts them") {
    CHECK(sa::cot::argbToHex("-16777216") == "#000000");
    CHECK(sa::cot::argbToHex("4294967301") == "#000005");
    CHECK(sa::cot::argbToHex("9223372036854786048") == "#002800");
    CHECK(sa::cot::argbToHex("1e30") == "#000000");
    CHECK(sa::cot::argbAlpha("-1") == 1.0);
    CHECK(sa::cot::argbAlpha("9223372036854786048") == 0.0);
    CHECK(sa::cot::isoFromMs(253402300799000.0) == "9999-12-31T23:59:59Z");
    CHECK(sa::cot::isoFromMs(253402300800000.0).empty());
    CHECK(sa::cot::isoFromMs(1e21).empty());
}
