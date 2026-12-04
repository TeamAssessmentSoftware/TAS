// Checks the receiver feed against recorded results.

#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <fstream>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

#include "sa/gnss/BaudSweep.h"
#include "sa/gnss/ExternalFeed.h"

using json = nlohmann::json;
using namespace sa;

namespace {

json loadVectors(const std::string& name) {
    const std::string path = std::string(SA_VECTORS_DIR) + "/" + name;
    std::ifstream in(path);
    REQUIRE_FALSE(in.fail());  // a missing fixture must fail loudly, not vacuously pass
    json j;
    in >> j;
    return j;
}

// Each code point stands for one byte.
std::string bytesOf(const std::string& utf8) {
    std::string out;
    for (std::size_t i = 0; i < utf8.size();) {
        const auto c = static_cast<unsigned char>(utf8[i]);
        if (c < 0x80) {
            out += static_cast<char>(c);
            i += 1;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < utf8.size()) {
            out += static_cast<char>(((c & 0x1Fu) << 6) | (static_cast<unsigned char>(utf8[i + 1]) & 0x3Fu));
            i += 2;
        } else {
            FAIL("fixture string carries a code point above U+00FF, which is not one byte");
        }
    }
    return out;
}

json opt(const std::optional<double>& v) { return v ? json(*v) : json(nullptr); }

// The fixture's summary of a position, in the same keys.
json summarise(const std::optional<nmea::Position>& p) {
    if (!p) {
        return nullptr;
    }
    return {{"timestamp", p->timestampMs},
            {"timestampSource", nmea::timestampSourceName(p->timestampSource)},
            {"latitude", p->latitude},
            {"longitude", p->longitude},
            {"altitude", opt(p->altitude)},
            {"speed", opt(p->speed)},
            {"heading", opt(p->heading)},
            {"quality", nmea::qualityName(p->quality)},
            {"hdop", opt(p->hdop)}};
}

json alertJson(const gnss::Alert& a) {
    const auto code = gnss::alertCode(a.kind);
    return {{"code", code ? json(*code) : json(nullptr)},
            {"sinceMs", a.sinceMs ? json(*a.sinceMs) : json(nullptr)}};
}

// Numbers exactly, whether stored as integers or doubles.
bool same(const json& a, const json& b) {
    if (a.is_number() && b.is_number()) {
        return a.get<double>() == b.get<double>();
    }
    if (a.is_object() && b.is_object()) {
        if (a.size() != b.size()) {
            return false;
        }
        for (const auto& [k, v] : b.items()) {
            if (!a.contains(k) || !same(a.at(k), v)) {
                return false;
            }
        }
        return true;
    }
    if (a.is_array() && b.is_array()) {
        if (a.size() != b.size()) {
            return false;
        }
        for (std::size_t i = 0; i < a.size(); ++i) {
            if (!same(a.at(i), b.at(i))) {
                return false;
            }
        }
        return true;
    }
    return a == b;
}

}  // namespace

TEST_CASE("the external-GNSS constants match the JS", "[gnss][golden]") {
    const json v = loadVectors("external-gnss.json");
    const json& c = v.at("constants");
    CHECK(gnss::kFixTimeoutMs == c.at("fixTimeoutMs").get<std::int64_t>());
    CHECK(gnss::kFirstFixTimeoutMs == c.at("firstFixTimeoutMs").get<std::int64_t>());
    CHECK(gnss::kBaudProbeMs == c.at("baudProbeMs").get<std::int64_t>());
    REQUIRE(c.at("commonBaudRates").size() == gnss::kCommonBaudRates.size());
    for (std::size_t i = 0; i < gnss::kCommonBaudRates.size(); ++i) {
        CHECK(gnss::kCommonBaudRates[i] == c.at("commonBaudRates").at(i).get<int>());
    }
}

TEST_CASE("the external-GNSS feed replays every JS scenario step for step", "[gnss][golden]") {
    const json v = loadVectors("external-gnss.json");
    REQUIRE(v.at("feeds").size() == 11);

    for (const auto& scenario : v.at("feeds")) {
        INFO("scenario: " << scenario.at("name").get<std::string>());
        gnss::ExternalFeed feed(true);

        for (const auto& step : scenario.at("steps")) {
            const auto at = step.at("at").get<std::int64_t>();
            const auto what = step.at("do").get<std::string>();
            INFO("step at " << at << ": " << what);

            json emitted = json::array();
            json alerts = json::array();
            std::optional<json> handed;

            if (what == "connect") {
                feed.beginConnect(at);
                feed.opened(at);
            } else if (what == "data") {
                if (auto pos = feed.onBytes(bytesOf(step.at("chunk").get<std::string>()), at)) {
                    emitted.push_back(summarise(pos));
                }
            } else if (what == "tick") {
                if (auto alert = feed.onTick(at)) {
                    alerts.push_back(alertJson(*alert));
                }
            } else if (what == "error") {
                alerts.push_back(alertJson(feed.onTransportError(step.at("message").get<std::string>())));
            } else if (what == "disconnect") {
                feed.disconnect();
            } else if (what == "subscribe") {
                handed = summarise(feed.current(at));
            } else {
                FAIL("unknown step " << what);
            }

            INFO("emitted " << emitted.dump() << " vs " << step.at("emitted").dump());
            CHECK(same(emitted, step.at("emitted")));
            INFO("alerts " << alerts.dump() << " vs " << step.at("alerts").dump());
            CHECK(same(alerts, step.at("alerts")));
            if (step.contains("handedOnSubscribe")) {
                REQUIRE(handed.has_value());
                CHECK(same(*handed, step.at("handedOnSubscribe")));
            }
            CHECK(std::string(gnss::feedStateName(feed.state())) == step.at("state").get<std::string>());
            const json lastFix = feed.lastFixAt() ? json(*feed.lastFixAt()) : json(nullptr);
            CHECK(same(lastFix, step.at("lastFixAt")));
        }
    }
}

TEST_CASE("the baud sweep reaches the JS's verdict on every script", "[gnss][golden]") {
    const json v = loadVectors("external-gnss.json");
    REQUIRE(v.at("sweeps").size() == 7);

    for (const auto& sw : v.at("sweeps")) {
        INFO("sweep: " << sw.at("name").get<std::string>());
        gnss::BaudSweep sweep;
        while (const auto rate = sweep.nextRate()) {
            const json* entry = nullptr;
            for (const auto& s : sw.at("script")) {
                if (s.at("rate").get<int>() == *rate) {
                    entry = &s;
                }
            }
            REQUIRE(entry != nullptr);
            if (entry->value("throws", false)) {
                sweep.recordFailure();
            } else {
                sweep.record(entry->at("sentences").get<int>(), entry->at("bytes").get<std::uint64_t>());
            }
        }

        const auto r = sweep.result();
        CHECK(std::string(gnss::baudOutcomeName(r.outcome)) == sw.at("outcome").get<std::string>());
        const json rate = r.rate ? json(*r.rate) : json(nullptr);
        CHECK(same(rate, sw.at("rate")));
        REQUIRE(r.tried.size() == sw.at("tried").size());
        for (std::size_t i = 0; i < r.tried.size(); ++i) {
            const auto& t = sw.at("tried").at(i);
            CHECK(r.tried[i].rate == t.at("rate").get<int>());
            CHECK(r.tried[i].sentences == t.at("sentences").get<int>());
            CHECK(r.tried[i].bytes == t.at("bytes").get<std::uint64_t>());
            CHECK(r.tried[i].failed == t.at("failed").get<bool>());
        }
    }
}

TEST_CASE("a probe counts sentences only when their checksum holds", "[gnss]") {
    // Line noise must not count as a receiver.
    const std::string good = "$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*47\r\n";
    const std::string corrupt = "$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*00\r\n";
    const std::string noise(40, '\xC3');
    gnss::ProbeCounter counter;
    counter.onBytes(good);
    counter.onBytes(corrupt);
    counter.onBytes(noise);
    CHECK(counter.sentences() == 1);
    CHECK(counter.bytes() == good.size() + corrupt.size() + noise.size());
}
