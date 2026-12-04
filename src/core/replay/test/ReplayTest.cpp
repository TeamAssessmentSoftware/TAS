#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_string.hpp>

#include <filesystem>
#include <string>

#include "sa/replay/Replay.h"
#include "sa/tak/Event.h"
#include "sa/tak/Proto.h"

using namespace sa::replay;

namespace {

const char* kWalnut =
    R"(<event version="2.0" uid="REPLAY-TEST-1" type="a-f-G-U-C" how="m-g" time="2026-10-16T05:01:33.816Z" start="2026-10-16T05:01:33.816Z" stale="2026-10-16T05:03:33.816Z"><point lat="47.115980" lon="-104.772760" hae="50" ce="10" le="10" /><detail><contact callsign="WALNUT" endpoint="10.0.0.99:4242:tcp" /><__group name="Cyan" role="Team Member" /><takv device="PC" platform="ATAK-CIV" os="34" version="5.2" /><track course="45" speed="2" /></detail></event>)";

const char* kMarker =
    R"(<event version="2.0" uid="REPLAY-MARK-1" type="a-h-G" how="h-g-i-g-o" time="2026-10-16T05:01:39.886Z" start="2026-10-16T05:01:39.886Z" stale="2026-10-17T05:01:39.886Z"><point lat="47.115580" lon="-104.773260" hae="0" ce="9999999" le="9999999" /><detail><contact callsign="H.16.050500" /><archive /><usericon iconsetpath="COT_MAPPING_2525B/a-h/a-h-G" /></detail></event>)";

const char* kWinTakChat =
    R"({"Content":"Moving to the gate","Id":"88ad5c20-7946-4ffe-bae7-535250a98b56","FromId":"All Chat Rooms","FromName":"WALNUT","ToId":"All Chat Rooms","ToName":"All Chat Rooms","Time":"2026-10-16T05:01:42.9351021Z"})";

const char* kGeoChat =
    R"(<event version="2.0" uid="GeoChat.REPLAY-TEST-1.All Chat Rooms.88ad5c20-7946-4ffe-bae7-535250a98b56" type="b-t-f" how="h-g-i-g-o" time="2026-10-16T05:01:42.900Z" start="2026-10-16T05:01:42.900Z" stale="2026-10-17T05:01:42.900Z"><point lat="47.11598" lon="-104.77276" hae="0" ce="9999999" le="9999999"/><detail><__chat parent="RootContactGroup" groupOwner="false" messageId="88ad5c20-7946-4ffe-bae7-535250a98b56" chatroom="All Chat Rooms" id="All Chat Rooms" senderCallsign="WALNUT"><chatgrp uid0="REPLAY-TEST-1" uid1="All Chat Rooms" id="All Chat Rooms"/></__chat><link uid="REPLAY-TEST-1" type="a-f-G-U-C" relation="p-p"/><remarks source="BAO.F.ATAK.REPLAY-TEST-1" to="All Chat Rooms" time="2026-10-16T05:01:42.900Z">Moving to the gate</remarks></detail></event>)";

std::string moved(int i, const char* time, const char* stale) {
    return std::string(R"(<event version="2.0" uid="U1" type="a-f-G-U-C" how="m-g" time=")") + time + R"(" start=")" + time +
           R"(" stale=")" + stale + R"("><point lat=")" + std::to_string(47.0 + i * 0.001) +
           R"(" lon="-104.0" hae="0" ce="10" le="10"/><detail><contact callsign="ONE"/></detail></event>)";
}

Event row(std::string uid, std::string message, std::int64_t time, std::string type = "cot") {
    Event e;
    e.uid = std::move(uid);
    e.type = std::move(type);
    e.message = std::move(message);
    e.source = "*:4242:tcp";
    e.time = time;
    return e;
}

}  // namespace

TEST_CASE("a recording is WinTAK's events table, written and read back") {
    const auto path = std::filesystem::temp_directory_path() / "sa_replay_test.cpr";
    std::filesystem::remove(path);
    {
        auto db = Database::open(path.string());
        REQUIRE(db);
        std::vector<Event> rows{row("REPLAY-TEST-1", kWalnut, 1792126893853), row("REPLAY-MARK-1", kMarker, 1792126899887)};
        REQUIRE(db->appendAll(rows));
        auto chat = chatEvent(*parseChat(kWinTakChat), 1792126903069);
        REQUIRE(db->append(chat));
        CHECK(chat.id == 3);
        CHECK(db->count() == 3);
    }
    auto db = Database::open(path.string());
    REQUIRE(db);
    const auto events = db->events();
    REQUIRE(events.size() == 3);
    CHECK(events[0].uid == "REPLAY-TEST-1");
    CHECK(events[0].type == "cot");
    CHECK(events[0].source == "*:4242:tcp");
    CHECK(events[0].time == 1792126893853);
    CHECK(events[2].type == "chat");
    CHECK(events[2].uid == "88ad5c20-7946-4ffe-bae7-535250a98b56");
    CHECK(events[2].source == "All Chat Rooms");
    const Summary s = summarize(events);
    CHECK(s.events == 3);
    CHECK(s.mapItems == 2);
    CHECK(s.chats == 1);
    CHECK(s.start == 1792126893853);
    CHECK(s.end == 1792126903069);
    db.reset();
    std::filesystem::remove(path);
}

TEST_CASE("chat rows are WinTAK's JSON") {
    const auto chat = parseChat(kWinTakChat);
    REQUIRE(chat);
    CHECK(chat->content == "Moving to the gate");
    CHECK(chat->fromName == "WALNUT");
    CHECK(chat->toName == "All Chat Rooms");
    CHECK(chat->timeMs == 1792126902935);
    CHECK(chatJson(*chat) ==
          R"({"Content":"Moving to the gate","Id":"88ad5c20-7946-4ffe-bae7-535250a98b56","FromId":"All Chat Rooms","FromName":"WALNUT","ToId":"All Chat Rooms","ToName":"All Chat Rooms","Time":"2026-10-16T05:01:42.9350000Z"})");

    ChatMessage quoted;
    quoted.content = "say \"hi\"\né";
    quoted.id = "x";
    const auto back = parseChat(chatJson(quoted));
    REQUIRE(back);
    CHECK(back->content == quoted.content);
    CHECK(parseChat(R"({"Content":"café 😀","Id":null})")->content == "caf\xc3\xa9 \xf0\x9f\x98\x80");

    const auto fromCot = chatFromCot(kGeoChat, 0);
    REQUIRE(fromCot);
    CHECK(fromCot->content == "Moving to the gate");
    CHECK(fromCot->id == "88ad5c20-7946-4ffe-bae7-535250a98b56");
    CHECK(fromCot->fromName == "WALNUT");
    CHECK(fromCot->fromId == "All Chat Rooms");
    CHECK(fromCot->toId == "All Chat Rooms");
}

TEST_CASE("what is recorded, and where it is") {
    CHECK(recordable("a-f-G-U-C"));
    CHECK(recordable("u-d-f"));
    CHECK(recordable("t-x-d-d"));
    CHECK_FALSE(recordable("b-t-f"));
    CHECK_FALSE(recordable("t-x-c-t"));
    CHECK_FALSE(recordable("t-x-takp-v"));
    CHECK_FALSE(recordable("b-f-t-r"));
    CHECK_FALSE(recordable("t-x-m-c"));
    CHECK(rootAttribute(kWalnut, "type") == "a-f-G-U-C");
    CHECK(rootAttribute(kWalnut, "uid") == "REPLAY-TEST-1");
    CHECK_FALSE(rootAttribute(kWalnut, "missing"));
    const auto at = pointOf(kWalnut);
    REQUIRE(at);
    CHECK(at->first == 47.11598);
    CHECK(at->second == -104.77276);
    const std::vector<LatLon> square{{47.0, -105.0}, {47.0, -104.0}, {48.0, -104.0}, {48.0, -105.0}};
    CHECK(inside(square, 47.5, -104.5));
    CHECK_FALSE(inside(square, 46.5, -104.5));
    CHECK(inside({}, 10.0, 10.0));
    const Box b = bounds(square);
    CHECK(b.west == -105.0);
    CHECK(b.north == 48.0);

    const std::string shifted = shiftTimes(kWalnut, 60000);
    CHECK(rootAttribute(shifted, "time") == "2026-10-16T05:02:33.816Z");
    CHECK(rootAttribute(shifted, "start") == "2026-10-16T05:02:33.816Z");
    CHECK(rootAttribute(shifted, "stale") == "2026-10-16T05:04:33.816Z");
    CHECK(shifted.find("<point lat=\"47.115980\"") != std::string::npos);

    CHECK(eventXml(std::string("\n") + kWalnut + "\n", 0) == std::string(kWalnut));
    sa::tak::Event e = sa::tak::makeEvent("P1", "a-f-G", "m-g", 1792126893853, 60000);
    e.point.lat = 1.5;
    e.point.lon = 2.5;
    const auto fromMesh = eventXml(sa::tak::meshFrame(sa::tak::encodeEvent(e)), 0);
    REQUIRE(fromMesh);
    CHECK(rootAttribute(*fromMesh, "uid") == "P1");
    CHECK(pointOf(*fromMesh)->first == 1.5);
}

TEST_CASE("seeking rebuilds the picture at that moment") {
    std::vector<Event> events{
        row("U1", moved(0, "2026-10-16T05:00:00Z", "2026-10-16T05:02:00Z"), 1000),
        row("M1", kMarker, 2000),
        row("U1", moved(1, "2026-10-16T05:00:05Z", "2026-10-16T05:02:05Z"), 6000),
        row("c1", chatJson(*parseChat(kWinTakChat)), 7000, "chat"),
        row("D1", R"(<event version="2.0" uid="D1" type="t-x-d-d" time="2026-10-16T05:00:09Z" start="2026-10-16T05:00:09Z" stale="2026-10-16T05:01:09Z"><point lat="0" lon="0" hae="0" ce="0" le="0"/><detail><link uid="M1" relation="none" type="none"/></detail></event>)",
            10000),
    };
    sortByTime(events);
    CHECK(stateAt(events, 500).empty());
    CHECK(stateAt(events, 2000) == std::vector<std::size_t>{0, 1});
    CHECK(stateAt(events, 6500) == std::vector<std::size_t>{1, 2});
    CHECK(stateAt(events, 10000) == std::vector<std::size_t>{2});
    CHECK(stateAt(events, 6000 + 120001).empty());
    CHECK(chatsUntil(events, 6999).empty());
    CHECK(chatsUntil(events, 7000) == std::vector<std::size_t>{3});
    CHECK(firstAfter(events, 2000) == 2);
    CHECK(firstAfter(events, 0) == 0);
    CHECK(firstAfter(events, 99999) == 5);
    CHECK(histogram(events, 1000, 10000, 3) == std::vector<int>{2, 1, 2});
    CHECK(summarize(events).mapItems == 2);
}

TEST_CASE("player speeds step as WinTAK's do") {
    CHECK(faster(1.0) == 2.0);
    CHECK(faster(32.0) == 64.0);
    CHECK(faster(64.0) == 64.0);
    CHECK(faster(-1.0) == 1.0);
    CHECK(faster(-4.0) == -2.0);
    CHECK(slower(2.0) == 1.0);
    CHECK(slower(1.0) == -1.0);
    CHECK(slower(-1.0) == -2.0);
    CHECK(slower(-64.0) == -64.0);
}

TEST_CASE("names, history requests and the server's answer") {
    CHECK(defaultTitle(1792126862000) == "replay_2026-10-16_05-01-02");
    CHECK(fileName("replay_2026-10-16_05-01-02") == "replay_2026-10-16_05-01-02.cpr");
    CHECK(fileName("a/b:c.cpr") == "a_b_c.cpr");
    CHECK(fileName("  ") == "replay.cpr");
    CHECK(validTitle("Patrol 3"));
    CHECK_FALSE(validTitle("   "));
    CHECK_FALSE(validTitle("a?b"));
    CHECK(historyTime(1792126862000) == "2026-10-16T05:01:02Z");
    CHECK(historyTime(1792126862120) == "2026-10-16T05:01:02.12Z");
    CHECK(historyQuery(1792126862000, 1792126863500, Box{-104.5, 47.0, -104.0, 47.5}) ==
          "start=2026-10-16T05:01:02Z&end=2026-10-16T05:01:03.5Z&left=-104.5&bottom=47&right=-104&top=47.5");
    CHECK(historyQuery(0, 1000, std::nullopt) == "start=1970-01-01T00:00:00Z&end=1970-01-01T00:00:01Z");
    const std::int64_t now = 1792126862000;
    CHECK(rangeError(now, now - 1, now) == "Download Start Time must be before End Time");
    CHECK(rangeError(now - kMaxDownloadMs - 1, now, now) == "Can only download TAK Server history over a range of 24 hours or less");
    CHECK(rangeError(now - kHistoryWindowMs - 3600000, now - kHistoryWindowMs, now) ==
          "Can only download TAK Server history over the last 30 days");
    CHECK_FALSE(rangeError(now - 7200000, now, now));

    const std::string answer = std::string(R"(<?xml version="1.0" encoding="UTF-8"?><events>)") + kMarker + kGeoChat + kWalnut +
                               R"(<event version="2.0" uid="ping" type="t-x-c-t" time="2026-10-16T05:01:00Z" start="2026-10-16T05:01:00Z" stale="2026-10-16T05:01:20Z"><point lat="0" lon="0" hae="0" ce="0" le="0"/></event></events>)";
    const auto rows = parseHistory(answer, "http://10.0.0.14:8080", now);
    REQUIRE(rows.size() == 3);
    CHECK(rows[0].uid == "REPLAY-TEST-1");
    CHECK(rows[0].time == 1792126893816);
    CHECK(rows[0].source == "http://10.0.0.14:8080");
    CHECK(rows[1].uid == "REPLAY-MARK-1");
    CHECK(rows[2].type == "chat");
    CHECK(parseChat(rows[2].message)->content == "Moving to the gate");
    CHECK(rootAttribute(rows[1].message, "type") == "a-h-G");
}
