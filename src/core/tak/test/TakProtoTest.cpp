#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "sa/tak/Event.h"
#include "sa/tak/Proto.h"

using namespace sa::tak;

namespace {

constexpr std::int64_t kNow = 1790000000000;

const std::string kSa =
    R"(<event version="2.0" uid="ANDROID-abc" type="a-f-G-U-C" how="m-g" time="2026-01-02T03:04:05.123Z" start="2026-01-02T03:04:05.123Z" stale="2026-01-02T03:10:05.123Z" access="Undefined"><point lat="40.123456" lon="-105.654321" hae="1600.5" ce="9999999.0" le="9999999.0"/><detail><takv os="34" version="5.4.0.16" device="PIXEL" platform="ATAK-CIV"/><contact endpoint="*:-1:stcp" callsign="ALPHA"/><uid Droid="ALPHA"/><precisionlocation altsrc="GPS" geopointsrc="GPS"/><__group role="Team Member" name="Cyan"/><status battery="88"/><track course="123.4" speed="1.5"/></detail></event>)";

std::vector<Frame> readAll(const std::string& stream, std::size_t chunk, std::size_t max) {
    StreamReader reader(max);
    std::vector<Frame> frames;
    for (std::size_t at = 0; at < stream.size(); at += chunk) {
        reader.feed(std::string_view(stream).substr(at, chunk));
        while (auto f = reader.next()) {
            frames.push_back(std::move(*f));
        }
        REQUIRE(reader.error() == StreamReader::Error::None);
    }
    return frames;
}

}

TEST_CASE("an ATAK position survives XML to protobuf and back") {
    const auto e = parseEvent(kSa, kNow);
    REQUIRE(e);
    const std::string bytes = encodeEvent(*e);
    const auto m = decodeMessage(bytes, kNow);
    REQUIRE(m);
    REQUIRE(m->event);
    const Event& g = *m->event;
    CHECK(g.uid == "ANDROID-abc");
    CHECK(g.type == "a-f-G-U-C");
    CHECK(g.how == "m-g");
    CHECK(g.access == "Undefined");
    CHECK(g.time == e->time);
    CHECK(g.stale == e->stale);
    CHECK(g.point.lat == e->point.lat);
    CHECK(g.point.lon == e->point.lon);
    CHECK(g.point.hae == 1600.5);
    CHECK(g.callsign() == "ALPHA");
    CHECK(g.endpoint() == "*:-1:stcp");
    REQUIRE(g.d({"__group"}));
    CHECK(g.d({"__group"})->attrOr("name") == "Cyan");
    CHECK(g.d({"__group"})->attrOr("role") == "Team Member");
    CHECK(g.d({"status"})->attrOr("battery") == "88");
    CHECK(g.d({"track"})->attrOr("speed") == "1.5");
    CHECK(g.d({"track"})->attrOr("course") == "123.4");
    CHECK(g.d({"uid"})->attrOr("Droid") == "ALPHA");
    CHECK(g.d({"takv"})->attrOr("platform") == "ATAK-CIV");
    CHECK(g.d({"takv"})->attrOr("os") == "34");
    CHECK(g.d({"takv"})->attrOr("version") == "5.4.0.16");
    CHECK(bytes.find(R"(<uid Droid="ALPHA"/>)") != std::string::npos);
    CHECK(bytes.find("<contact") == std::string::npos);
}

TEST_CASE("detail that does not fit the typed fields stays as XML") {
    const auto e = parseEvent(
        R"(<event uid="u" type="a-f-G"><detail><contact callsign="A" phone="123"/><status battery="88" readiness="true"/><track speed="x" course="1"/><takv platform="WinTAK"/></detail></event>)",
        kNow);
    REQUIRE(e);
    const std::string bytes = encodeEvent(*e);
    for (const char* want : {R"(phone="123")", R"(readiness="true")", R"(speed="x")", R"(platform="WinTAK")"}) {
        CHECK(bytes.find(want) != std::string::npos);
    }
    const auto g = decodeEvent(bytes, kNow);
    REQUIRE(g);
    CHECK(g->d({"contact"})->attrOr("phone") == "123");
    CHECK(g->d({"takv"})->attrOr("platform") == "WinTAK");
}

TEST_CASE("an element in the XML detail overrides the typed field of the same name") {
    std::string contactXml = "<contact callsign=\"FROMXML\"/>";
    std::string typedContact;
    typedContact += '\x12';
    typedContact += static_cast<char>(9);
    typedContact += "FROMPROTO";
    std::string detail;
    detail += '\x0a';
    detail += static_cast<char>(contactXml.size());
    detail += contactXml;
    detail += '\x12';
    detail += static_cast<char>(typedContact.size());
    detail += typedContact;
    std::string ev;
    ev += "\x0a\x05" "a-f-G";
    ev += "\x2a\x01" "x";
    ev += '\x7a';
    ev += static_cast<char>(detail.size());
    ev += detail;
    std::string msg;
    msg += '\x12';
    msg += static_cast<char>(ev.size());
    msg += ev;
    const auto g = decodeEvent(msg, kNow);
    REQUIRE(g);
    CHECK(g->detail.count("contact") == 1);
    CHECK(g->callsign() == "FROMXML");
    CHECK(g->time == kNow);
    CHECK(g->stale == kNow + 120000);
}

TEST_CASE("a control message carries versions and no event") {
    const auto m = decodeMessage(encodeControl(Control{1, 1, "x"}), kNow);
    REQUIRE(m);
    REQUIRE(m->control);
    CHECK(m->control->maxVersion == 1);
    CHECK(m->control->contactUid == "x");
    CHECK_FALSE(m->event);
    CHECK_FALSE(decodeEvent(encodeControl(Control{}), kNow));
}

TEST_CASE("malformed protobuf is refused") {
    const std::vector<std::string> bad = {
        std::string("\x12", 1),
        std::string("\x12\x05\x01", 3),
        std::string("\x12\xff\xff\xff\xff\xff\xff\xff\xff\xff\x7f", 11),
        std::string("\x0b", 1),
        std::string("\x00", 1),
    };
    for (const std::string& b : bad) {
        CHECK_FALSE(decodeMessage(b, kNow));
    }
}

TEST_CASE("mesh datagrams carry the 0xbf 0x01 0xbf header") {
    const auto e = parseEvent(kSa, kNow);
    REQUIRE(e);
    const std::string frame = meshFrame(encodeEvent(*e));
    CHECK(static_cast<unsigned char>(frame[0]) == 0xbf);
    CHECK(frame[1] == 0x01);
    CHECK(static_cast<unsigned char>(frame[2]) == 0xbf);
    const auto payload = parseMesh(frame);
    REQUIRE(payload);
    const auto g = decodeEvent(*payload, kNow);
    REQUIRE(g);
    CHECK(g->uid == "ANDROID-abc");
    CHECK_FALSE(parseMesh(std::string("\xbf\x01", 2)));
}

TEST_CASE("a stream mixing XML, junk, comments and protobuf frames splits into its messages") {
    const auto e = parseEvent(kSa, kNow);
    REQUIRE(e);
    std::string stream = "\n<?xml version=\"1.0\"?>\n";
    stream += R"(<event uid="a" type="t-x-c-t"><detail><x note="a > b"/><![CDATA[</event>]]></detail></event>)";
    stream += "  junk  ";
    stream += R"(<auth><cot username="u" password="p&gt;" uid="ANDROID-1"/></auth>)";
    stream += R"(<event uid="self" type="t-x-c-t"/>)";
    stream += streamFrame(encodeEvent(*e));
    stream += "<!-- trailing --><event uid=\"z\" type=\"a\"><detail/></event>";
    for (std::size_t chunk : {stream.size(), static_cast<std::size_t>(1), static_cast<std::size_t>(7)}) {
        const auto frames = readAll(stream, chunk, 1u << 20);
        REQUIRE(frames.size() == 5);
        CHECK(frames[0].data.find("<![CDATA[</event>]]></detail></event>") != std::string::npos);
        CHECK(frames[1].data.rfind("<auth>", 0) == 0);
        CHECK(frames[2].data == R"(<event uid="self" type="t-x-c-t"/>)");
        REQUIRE(frames[3].proto);
        const auto g = decodeEvent(frames[3].data, kNow);
        REQUIRE(g);
        CHECK(g->callsign() == "ALPHA");
        CHECK(parseEvent(frames[4].data, kNow));
    }
}

TEST_CASE("frames over the limit stop the reader") {
    const std::string big = "<event uid=\"a\" type=\"b\"><detail>" + std::string(5000, 'x') + "</detail></event>";
    StreamReader small(1000);
    small.feed(big);
    CHECK_FALSE(small.next());
    CHECK(small.error() == StreamReader::Error::TooLarge);
    StreamReader proto(1000);
    proto.feed(streamFrame(std::string(2000, '\0')));
    CHECK_FALSE(proto.next());
    CHECK(proto.error() == StreamReader::Error::TooLarge);
    StreamReader ok(6000);
    ok.feed(big);
    const auto f = ok.next();
    REQUIRE(f);
    CHECK(f->data.size() == big.size());
}

TEST_CASE("the protocol upgrade: announcement, request and response") {
    Event announce = makeEvent("srv", "t-x-takp-v", "m-g", kNow, 60000);
    Node& control = announce.detail.addNew("TakControl");
    control.addNew("TakProtocolSupport", {{"version", "1"}});
    control.addNew("TakServerVersionInfo", {{"serverVersion", "GolangTAKServer test"}, {"apiVersion", "3"}});
    const auto parsed = parseEvent(announce.xml(), kNow);
    REQUIRE(parsed);
    CHECK(offersProtocol(*parsed));
    CHECK_FALSE(offersProtocol(*parsed, 2));

    const Event request = protocolRequest(1, kNow);
    CHECK(request.type == "t-x-takp-q");
    const auto back = parseEvent(request.xml(), kNow);
    REQUIRE(back);
    REQUIRE(back->d({"TakControl", "TakRequest"}));
    CHECK(back->d({"TakControl", "TakRequest"})->attrOr("version") == "1");

    Event response = makeEvent(request.uid, "t-x-takp-r", "m-g", kNow, 60000);
    response.detail.addNew("TakControl").addNew("TakResponse", {{"status", "true"}});
    CHECK(protocolAccepted(response) == std::optional<bool>(true));
    response.detail.children[0].children[0].setAttr("status", "false");
    CHECK(protocolAccepted(response) == std::optional<bool>(false));
    CHECK_FALSE(protocolAccepted(*parsed));
}

TEST_CASE("CoT times are written with milliseconds in UTC and read in every common form") {
    CHECK(formatTime(1767323045123) == "2026-01-02T03:04:05.123Z");
    CHECK(parseTime("2026-01-02T03:04:05.123Z") == std::optional<std::int64_t>(1767323045123));
    CHECK(parseTime("2026-01-02T03:04:05Z") == std::optional<std::int64_t>(1767323045000));
    CHECK(parseTime("2026-01-02T05:04:05.123+02:00") == std::optional<std::int64_t>(1767323045123));
    CHECK(parseTime("2026-01-02 03:04:05.123") == std::optional<std::int64_t>(1767323045123));
    CHECK(parseTime("2026-01-02T03:04Z") == std::optional<std::int64_t>(1767323040000));
    CHECK_FALSE(parseTime("yesterday"));
}

TEST_CASE("numbers are written the way TAK clients write them") {
    CHECK(formatFloat(9999999.0) == "9999999.0");
    CHECK(formatFloat(0.0) == "0.0");
    CHECK(formatFloat(40.123456) == "40.123456");
    CHECK(formatFloat(-105.654321) == "-105.654321");
    CHECK(formatFloat(1e-7) == "0.0000001");
}

TEST_CASE("an event round-trips through XML unchanged") {
    const auto e = parseEvent(kSa, kNow);
    REQUIRE(e);
    const auto again = parseEvent(e->xml(), kNow);
    REQUIRE(again);
    CHECK(again->xml() == e->xml());
    CHECK(e->xml().find(R"(<point lat="40.123456" lon="-105.654321" hae="1600.5" ce="9999999.0" le="9999999.0"/>)") !=
          std::string::npos);
}
