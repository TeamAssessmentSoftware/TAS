// Checks NMEA decoding against recorded results.

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <optional>
#include <string>
#include <variant>

#include <nlohmann/json.hpp>

#include "sa/nmea/Decoder.h"
#include "sa/nmea/Nmea.h"

using json = nlohmann::json;
using namespace sa::nmea;

namespace {

json loadVectors(const std::string& name) {
    const std::string path = std::string(SA_VECTORS_DIR) + "/" + name;
    std::ifstream in(path);
    REQUIRE_FALSE(in.fail());  // a missing fixture must fail loudly, not vacuously pass
    json j;
    in >> j;
    return j;
}

// A fixture string is text.
std::string bytesOf(const std::string& utf8) {
    std::string out;
    for (std::size_t i = 0; i < utf8.size();) {
        const auto c = static_cast<unsigned char>(utf8[i]);
        if (c < 0x80) {
            out += static_cast<char>(c);
            i += 1;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < utf8.size()) {
            const unsigned cp = ((c & 0x1Fu) << 6) | (static_cast<unsigned char>(utf8[i + 1]) & 0x3Fu);
            out += static_cast<char>(cp);
            i += 2;
        } else {
            FAIL("fixture string carries a code point above U+00FF, which is not one byte");
        }
    }
    return out;
}

json opt(const std::optional<double>& v) { return v ? json(*v) : json(nullptr); }
json opt(const std::optional<std::string>& v) { return v ? json(*v) : json(nullptr); }

json toJson(const std::optional<Date>& d) {
    if (!d) {
        return nullptr;
    }
    return {{"year", d->year}, {"month", d->month}, {"day", d->day}};
}

json toJson(const Split& s) {
    return {{"body", s.body}, {"checksumOk", s.checksumOk}, {"checksumPresent", s.checksumPresent}};
}

json toJson(const std::optional<Parsed>& p) {
    if (!p) {
        return nullptr;
    }
    return {{"talker", p->talker}, {"type", p->type}, {"fields", p->fields}, {"proprietary", p->proprietary}};
}

json toJson(const std::optional<Record>& rec) {
    if (!rec) {
        return nullptr;
    }
    json j;
    if (const auto* g = std::get_if<Gga>(&rec->sentence)) {
        j = {{"timeOfDay", opt(g->timeOfDay)}, {"latitude", opt(g->latitude)},
             {"longitude", opt(g->longitude)}, {"quality", qualityName(g->quality)},
             {"satellitesUsed", opt(g->satellitesUsed)}, {"hdop", opt(g->hdop)},
             {"mslAltitude", opt(g->mslAltitude)}, {"geoidSeparation", opt(g->geoidSeparation)},
             {"altitude", opt(g->altitude)}, {"dgpsAgeSeconds", opt(g->dgpsAgeSeconds)}};
    } else if (const auto* r = std::get_if<Rmc>(&rec->sentence)) {
        j = {{"timeOfDay", opt(r->timeOfDay)}, {"valid", r->valid}, {"latitude", opt(r->latitude)},
             {"longitude", opt(r->longitude)}, {"speedKnots", opt(r->speedKnots)},
             {"speed", opt(r->speed)}, {"course", opt(r->course)}, {"date", toJson(r->date)},
             {"magneticVariation", opt(r->magneticVariation)}};
    } else if (const auto* a = std::get_if<Gsa>(&rec->sentence)) {
        j = {{"auto", a->autoMode}, {"fixMode", fixModeName(a->fixMode)},
             {"satellitePrns", a->satellitePrns}, {"pdop", opt(a->pdop)}, {"hdop", opt(a->hdop)},
             {"vdop", opt(a->vdop)}};
    } else if (const auto* v = std::get_if<Gsv>(&rec->sentence)) {
        json sats = json::array();
        for (const auto& s : v->satellites) {
            sats.push_back({{"prn", s.prn}, {"elevation", opt(s.elevation)},
                            {"azimuth", opt(s.azimuth)}, {"snr", opt(s.snr)}});
        }
        j = {{"totalSentences", opt(v->totalSentences)}, {"sentenceNumber", opt(v->sentenceNumber)},
             {"satellitesInView", opt(v->satellitesInView)}, {"satellites", sats}};
    } else if (const auto* t = std::get_if<Vtg>(&rec->sentence)) {
        j = {{"courseTrue", opt(t->courseTrue)}, {"courseMagnetic", opt(t->courseMagnetic)},
             {"speedKnots", opt(t->speedKnots)}, {"speed", opt(t->speed)}};
    }
    j["type"] = rec->type();
    j["talker"] = rec->talker;
    return j;
}

// The position as recorded in the test data.
json toJson(const std::optional<Position>& p) {
    if (!p) {
        return nullptr;
    }
    return {
        {"coords",
         {{"latitude", p->latitude}, {"longitude", p->longitude}, {"accuracy", opt(p->accuracy)},
          {"altitude", opt(p->altitude)}, {"heading", opt(p->heading)}, {"speed", opt(p->speed)}}},
        {"timestamp", p->timestampMs},
        {"timestampSource", timestampSourceName(p->timestampSource)},
        {"nmea",
         {{"quality", qualityName(p->quality)}, {"fixMode", fixModeName(p->fixMode)},
          {"hdop", opt(p->hdop)}, {"pdop", opt(p->pdop)}, {"vdop", opt(p->vdop)},
          {"satellitesUsed", opt(p->satellitesUsed)}, {"satellitesInView", opt(p->satellitesInView)},
          {"talker", opt(p->talker)}, {"mslAltitude", opt(p->mslAltitude)}}},
    };
}

json withoutJsConstants(json expected) {
    if (expected.is_null()) {
        return expected;
    }
    CHECK(expected.at("provider") == "external");
    CHECK(expected.at("coords").at("altitudeAccuracy").is_null());
    CHECK_FALSE(expected.contains("mock"));
    expected.erase("provider");
    expected["coords"].erase("altitudeAccuracy");
    return expected;
}

// Compares two values exactly.
void expectSame(const json& actual, const json& expected, const std::string& path) {
    INFO("at " << path << ": expected " << expected.dump() << ", got " << actual.dump());
    if (expected.is_number()) {
        REQUIRE(actual.is_number());
        CHECK(actual.get<double>() == expected.get<double>());
        return;
    }
    if (expected.is_object()) {
        REQUIRE(actual.is_object());
        for (const auto& [key, value] : expected.items()) {
            INFO("missing key " << key);
            REQUIRE(actual.contains(key));
            expectSame(actual.at(key), value, path + "." + key);
        }
        for (const auto& [key, value] : actual.items()) {
            INFO("key not in the JS output: " << key);
            CHECK(expected.contains(key));
        }
        return;
    }
    if (expected.is_array()) {
        REQUIRE(actual.is_array());
        REQUIRE(actual.size() == expected.size());
        for (std::size_t i = 0; i < expected.size(); ++i) {
            expectSame(actual.at(i), expected.at(i), path + "[" + std::to_string(i) + "]");
        }
        return;
    }
    CHECK(actual == expected);
}

std::optional<double> optNumber(const json& v) {
    return v.is_null() ? std::nullopt : std::optional<double>(v.get<double>());
}

}  // namespace

TEST_CASE("the NMEA fixture is the one this port was written against", "[nmea][golden]") {
    // Checks that the test data is complete.
    const json v = loadVectors("nmea.json");
    CHECK(v.at("checksums").size() == 19);
    CHECK(v.at("split").size() == 11);
    CHECK(v.at("coordinates").size() == 15);
    CHECK(v.at("dates").size() == 15);
    CHECK(v.at("streams").size() == 15);
}

TEST_CASE("checksums match the JS", "[nmea][golden]") {
    const json v = loadVectors("nmea.json");
    for (const auto& c : v.at("checksums")) {
        INFO(c.at("name").get<std::string>());
        CHECK(checksumOf(c.at("body").get<std::string>()) == c.at("checksum").get<int>());
        const auto split = splitSentence(c.at("line").get<std::string>());
        REQUIRE(split.has_value());
        CHECK(split->checksumOk);
    }
}

TEST_CASE("sentence splitting matches the JS", "[nmea][golden]") {
    const json v = loadVectors("nmea.json");
    for (const auto& c : v.at("split")) {
        INFO(c.at("name").get<std::string>());
        const auto split = splitSentence(bytesOf(c.at("line").get<std::string>()));
        expectSame(split ? toJson(*split) : json(nullptr), c.at("result"), "result");
    }
}

TEST_CASE("strict and lenient parsing match the JS", "[nmea][golden]") {
    const json v = loadVectors("nmea.json");
    for (const auto& c : v.at("parsed")) {
        INFO(c.at("name").get<std::string>());
        const std::string line = bytesOf(c.at("line").get<std::string>());
        expectSame(toJson(parseSentence(line, true)), c.at("strict"), "strict");
        expectSame(toJson(parseSentence(line, false)), c.at("lenient"), "lenient");
    }
}

TEST_CASE("decoded sentences match the JS, every field", "[nmea][golden]") {
    const json v = loadVectors("nmea.json");
    for (const auto& c : v.at("decoded")) {
        INFO(c.at("name").get<std::string>());
        expectSame(toJson(decodeLine(c.at("line").get<std::string>(), true)), c.at("record"), "record");
    }
}

TEST_CASE("coordinate fields match the JS", "[nmea][golden]") {
    const json v = loadVectors("nmea.json");
    for (const auto& c : v.at("coordinates")) {
        INFO(c.at("name").get<std::string>());
        const CoordKind kind = c.at("kind") == "lat" ? CoordKind::Lat : CoordKind::Lon;
        const auto got = parseCoordinate(c.at("value").get<std::string>(),
                                         c.at("hemisphere").get<std::string>(), kind);
        CHECK(got == optNumber(c.at("expected")));
    }
}

TEST_CASE("times, dates and epochs match the JS", "[nmea][golden]") {
    const json v = loadVectors("nmea.json");
    for (const auto& c : v.at("times")) {
        INFO("time " << c.at("value").dump());
        CHECK(parseTimeOfDay(c.at("value").get<std::string>()) == optNumber(c.at("expected")));
    }
    for (const auto& c : v.at("dates")) {
        INFO("date " << c.at("value").dump());
        expectSame(toJson(parseDate(c.at("value").get<std::string>())), c.at("expected"), "date");
    }
    REQUIRE_FALSE(v.at("epochs").empty());
    for (const auto& c : v.at("epochs")) {
        INFO("epoch " << c.at("date").dump());
        const auto date = parseDate(c.at("date").get<std::string>());
        const auto got = toEpochMs(date, c.at("secondsOfDay").get<double>());
        REQUIRE(got.has_value());
        CHECK(*got == c.at("expected").get<std::int64_t>());
    }
}

TEST_CASE("accuracy estimates match the JS", "[nmea][golden]") {
    const json v = loadVectors("nmea.json");
    for (const auto& c : v.at("accuracyEstimates")) {
        INFO("hdop " << c.at("hdop").dump());
        CHECK(estimateAccuracyMeters(optNumber(c.at("hdop"))) == optNumber(c.at("expected")));
    }
}

TEST_CASE("stream decoding matches the JS", "[nmea][golden]") {
    const json v = loadVectors("nmea.json");
    const auto frozen = v.at("frozenNowMs").get<std::int64_t>();

    for (const auto& c : v.at("streams")) {
        INFO(c.at("name").get<std::string>());
        Decoder dec(true, [frozen] { return frozen; });

        json counts = json::array();
        for (const auto& chunk : c.at("chunks")) {
            counts.push_back(dec.push(bytesOf(chunk.get<std::string>())).size());
        }
        expectSame(counts, c.at("recordCounts"), "recordCounts");
        expectSame(toJson(dec.position()), withoutJsConstants(c.at("position")), "position");
        CHECK(dec.droppedBytes() == c.at("droppedBytes").get<std::uint64_t>());
        CHECK(dec.pendingBytes() == c.at("pendingBytes").get<std::size_t>());
    }
}
