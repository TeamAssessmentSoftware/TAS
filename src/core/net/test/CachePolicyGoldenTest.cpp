// Checks the cache rules against recorded results.

#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <string>
#include <string_view>

#include <nlohmann/json.hpp>

#include "sa/basemaps/Basemap.h"
#include "sa/net/CachePolicy.h"

using json = nlohmann::json;

namespace {

json loadVectors(const std::string& name) {
    const std::string path = std::string(SA_VECTORS_DIR) + "/" + name;
    std::ifstream in(path);
    REQUIRE_FALSE(in.fail());  // a missing fixture must fail loudly, not vacuously pass
    json j;
    in >> j;
    return j;
}

template <typename Span>
void expectSameList(const Span& ours, const json& theirs, const char* what) {
    INFO(what);
    REQUIRE(ours.size() == theirs.size());
    for (std::size_t i = 0; i < ours.size(); ++i) {
        CHECK(std::string(ours[i]) == theirs.at(i).get<std::string>());
    }
}

}  // namespace

TEST_CASE("the three host lists are service-worker.js's, entry for entry", "[net][golden]") {
    const json v = loadVectors("cache-policy.json");
    expectSameList(sa::net::tileHosts(), v.at("tileHosts"), "TILE_HOSTS");
    expectSameList(sa::net::apiNoCacheHosts(), v.at("apiNoCacheHosts"), "API_NO_CACHE_HOSTS");
}

TEST_CASE("exactly the derived cacheable set may be cached", "[net][golden]") {
    const json v = loadVectors("cache-policy.json");
    for (const auto& h : v.at("cacheable")) {
        const std::string host = h.get<std::string>();
        INFO("cacheable host " << host);
        CHECK(sa::net::isCacheable("https://" + host + "/10/163/357.png"));
    }
    for (const auto& h : v.at("tileHosts")) {
        const std::string host = h.get<std::string>();
        INFO("tile host " << host);
        CHECK(sa::net::isCacheable("https://" + host + "/10/163/357.png"));
    }
    for (const auto& h : v.at("apiNoCacheHosts")) {
        INFO("no-cache API " << h.get<std::string>());
        CHECK_FALSE(sa::net::isCacheable("https://" + h.get<std::string>() + "/v1/forecast"));
    }
}

TEST_CASE("hostMatches matches the JS, including what it must refuse", "[net][golden]") {
    const json v = loadVectors("cache-policy.json");
    for (const auto& c : v.at("matchCases")) {
        const auto hostname = c.at("hostname").get<std::string>();
        const auto host = c.at("host").get<std::string>();
        INFO(hostname << " vs " << host);
        CHECK(sa::net::hostMatches(hostname, host) == c.at("matches").get<bool>());
    }
}

TEST_CASE("a URL is read the way a tile request is made", "[net]") {
    using sa::net::isCacheable;
    // Subdomains, case, a port and credentials do not change the host.
    CHECK(isCacheable("https://a.tiles.mapterhorn.com/11/330/715.webp"));
    CHECK(isCacheable("HTTPS://BASEMAP.NATIONALMAP.GOV/arcgis/rest/services/USGSTopo/MapServer/tile/9/1/2"));
    CHECK(isCacheable("https://user:pw@tiles.mapterhorn.com:443/1/0/0.webp"));
    CHECK(isCacheable("https://a.tile.opentopomap.org/12/800/1400.png"));
    CHECK_FALSE(isCacheable("https://tile.opentopomap.org.evil.example/1/0/0.png"));
    // An unsubstituted template must answer, not throw.
    CHECK(isCacheable("https://tiles.mapterhorn.com/{z}/{x}/{y}.webp"));
    // Unreadable input and unknown hosts fail towards "do not store".
    CHECK_FALSE(isCacheable(""));
    CHECK_FALSE(isCacheable("not a url"));
    CHECK_FALSE(isCacheable("https:///nohost"));
    CHECK_FALSE(isCacheable("https://tiles.example.com/1/0/0.png"));
    CHECK_FALSE(isCacheable("file:///C:/tiles/1/0/0.png"));
}

TEST_CASE("every basemap in the catalogue gets a deliberate answer", "[net]") {
    for (const auto& b : sa::basemaps::all()) {
        INFO(b.id << " at " << b.urlTemplate);
        if (sa::basemaps::isGoogle(b)) {
            CHECK_FALSE(b.offlineAllowed);
            CHECK_FALSE(sa::net::isCacheable(sa::basemaps::googleTileTemplate("S", "K")));
            continue;
        }
        if (!sa::basemaps::isUrlTemplate(b)) {
            CHECK(sa::basemaps::needsKey(b));
            CHECK_FALSE(b.offlineAllowed);
            continue;
        }
        const auto host = sa::net::hostOf(b.urlTemplate);
        REQUIRE(host.has_value());
        bool known = false;
        for (const std::string_view h : sa::net::tileHosts()) {
            known = known || sa::net::hostMatches(*host, h);
        }
        bool streamOnly = false;
        for (const std::string_view h : sa::net::streamOnlyHosts()) {
            streamOnly = streamOnly || sa::net::hostMatches(*host, h);
        }
        CHECK((known || streamOnly));
        CHECK(streamOnly == !b.offlineAllowed);
    }
}

TEST_CASE("google imagery streams but is never stored", "[net]") {
    CHECK_FALSE(sa::net::isCacheable("https://tile.googleapis.com/v1/2dtiles/3/1/2?session=S&key=K"));
    for (const char* id : {"googleSatellite", "googleHybrid"}) {
        const auto* b = sa::basemaps::byId(id);
        REQUIRE(b != nullptr);
        CHECK_FALSE(b->offlineAllowed);
        CHECK(b->category == sa::basemaps::Category::Imagery);
    }
}

TEST_CASE("imagery bought with a user's own key streams but is never stored", "[net]") {
    for (const auto& b : sa::basemaps::all()) {
        if (!sa::basemaps::needsKey(b)) {
            continue;
        }
        INFO(b.id);
        CHECK_FALSE(b.offlineAllowed);
        if (sa::basemaps::isUrlTemplate(b)) {
            CHECK_FALSE(sa::net::isCacheable(sa::basemaps::withKey(b.urlTemplate, "K")));
        }
    }
    for (const char* url : {"https://ecn.t0.tiles.virtualearth.net/tiles/a0.jpeg?g=1", "https://dev.virtualearth.net/REST/v1/Imagery/Metadata/Aerial",
                            "https://atlas.microsoft.com/map/tile?zoom=1", "https://api.cesium.com/v1/assets/2/endpoint"}) {
        CHECK_FALSE(sa::net::isCacheable(url));
    }
}
