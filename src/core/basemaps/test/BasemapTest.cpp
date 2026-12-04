#include <catch2/catch_test_macros.hpp>

#include <set>
#include <string>

#include "sa/basemaps/Basemap.h"

using namespace sa::basemaps;

TEST_CASE("every basemap id is unique", "[basemaps]") {
    std::set<std::string> seen;
    for (const auto& b : all()) {
        INFO("duplicate id: " << b.id);
        CHECK(seen.insert(b.id).second);
    }
}

TEST_CASE("every basemap is well formed", "[basemaps]") {
    for (const auto& b : all()) {
        INFO("basemap: " << b.id);
        CHECK_FALSE(b.label.empty());
        // Attribution is not optional.
        CHECK_FALSE(b.attribution.empty());
        CHECK(b.nativeMaxZoom > 0);
        CHECK(b.nativeMaxZoom <= 22);
        if (!isGoogle(b) && !isUrlTemplate(b)) {
            CHECK(needsKey(b));
            continue;
        }
        const std::string fetched = isGoogle(b) ? googleTileTemplate("S", "K") : b.urlTemplate;
        CHECK(fetched.rfind("https://", 0) == 0);
        if (b.urlTemplate.find("{bbox-epsg-3857}") == std::string::npos) {
            CHECK(b.urlTemplate.find("{z}") != std::string::npos);
            CHECK(b.urlTemplate.find("{x}") != std::string::npos);
            CHECK(b.urlTemplate.find("{y}") != std::string::npos);
        }
    }
}

TEST_CASE("the tile axis order matches the URL template", "[basemaps][regression]") {
    // Esri and USGS ArcGIS MapServer endpoints address tiles {z}/{y}/{x}.
    for (const auto& b : all()) {
        INFO("basemap: " << b.id);
        const auto x = b.urlTemplate.find("{x}");
        const auto y = b.urlTemplate.find("{y}");
        if (x == std::string::npos && y == std::string::npos) {
            continue;  // a bbox service is addressed by extent, not by tile index
        }
        if (b.order == TileOrder::ZYX) {
            CHECK(y < x);
        } else {
            CHECK(x < y);
        }
    }
}

TEST_CASE("google bases resolve through the Map Tiles API", "[basemaps]") {
    const Basemap* sat = byId("googleSatellite");
    const Basemap* hyb = byId("googleHybrid");
    REQUIRE(sat != nullptr);
    REQUIRE(hyb != nullptr);
    CHECK(googleType(*sat) == "satellite");
    CHECK(googleType(*hyb) == "hybrid");
    CHECK_FALSE(isGoogle(*byId("satellite")));
    CHECK(googleTileTemplate("S1", "K1") == "https://tile.googleapis.com/v1/2dtiles/{z}/{x}/{y}?session=S1&key=K1");
    CHECK(googleSessionBody("hybrid", "en-US", "US") ==
          R"({"mapType":"satellite","layerTypes":["layerRoadmap"],"language":"en-US","region":"US"})");
    CHECK(googleSessionBody("satellite", "en-US", "US") == R"({"mapType":"satellite","language":"en-US","region":"US"})");
    CHECK(googleSessionBody("roadmap", "en-GB", "GB") == R"({"mapType":"roadmap","language":"en-GB","region":"GB"})");
    CHECK(googleSessionBody("terrain", "en-US", "US") ==
          R"({"mapType":"terrain","layerTypes":["layerRoadmap"],"language":"en-US","region":"US"})");
    CHECK(googleType(*byId("googleRoadmap")) == "roadmap");
    CHECK(googleType(*byId("googleTerrain")) == "terrain");
}

TEST_CASE("every keyed basemap names a provider, and every provider has maps", "[basemaps]") {
    for (const auto& b : all()) {
        INFO("basemap: " << b.id);
        const bool keyed = b.urlTemplate.find("{key}") != std::string::npos;
        if (needsKey(b)) {
            REQUIRE(keyProvider(b.provider) != nullptr);
            CHECK_FALSE(b.offlineAllowed);
            if (isUrlTemplate(b)) {
                CHECK(keyed);
            }
        } else {
            CHECK_FALSE(keyed);
            CHECK(isUrlTemplate(b));
        }
    }
    for (const auto& p : keyProviders()) {
        INFO("provider: " << p.id);
        CHECK_FALSE(p.name.empty());
        CHECK_FALSE(p.keyName.empty());
        CHECK(p.signupUrl.rfind("https://", 0) == 0);
        CHECK_FALSE(byProvider(p.id).empty());
    }
    CHECK(keyProvider("nobody") == nullptr);
}

TEST_CASE("a key goes only where the template asks for it", "[basemaps]") {
    const Basemap* mapbox = byId("mapboxStreets");
    REQUIRE(mapbox != nullptr);
    CHECK(withKey(tileUrl(*mapbox, 3, 1, 2), "pk.abc") ==
          "https://api.mapbox.com/styles/v1/mapbox/streets-v12/tiles/256/3/1/2@2x?access_token=pk.abc");
    CHECK(withKey("https://example.com/{z}/{x}/{y}.png", "K") == "https://example.com/{z}/{x}/{y}.png");
    CHECK(byId("bingAerial")->urlTemplate == "bing:Aerial");
    CHECK(byId("azureImagery")->urlTemplate == "azure:microsoft.imagery");
    CHECK(byId("ionBingAerial")->urlTemplate == "ion:2");
}

TEST_CASE("ArcGIS tile services are asked not to send blank tiles", "[basemaps]") {
    CHECK(tileUrl(*byId("satellite"), 3, 1, 2).ends_with("/MapServer/tile/3/2/1?blankTile=false"));
    CHECK(withoutBlankTiles("https://a/ImageServer/tile/{z}/{y}/{x}?token=k") ==
          "https://a/ImageServer/tile/{z}/{y}/{x}?token=k&blankTile=false");
    CHECK(withoutBlankTiles("https://a/{z}/{x}/{y}.png") == "https://a/{z}/{x}/{y}.png");
}

TEST_CASE("tileUrl substitutes every placeholder", "[basemaps]") {
    for (const auto& b : all()) {
        INFO("basemap: " << b.id);
        if (!isGoogle(b) && !isUrlTemplate(b)) {
            continue;
        }
        const std::string u = withKey(tileUrl(b, 12, 685, 1478), "K");
        CHECK(u.find('{') == std::string::npos);
        if (b.urlTemplate.find("z={z}") != std::string::npos) {
            CHECK(u.find("z=12") != std::string::npos);
            CHECK(u.find("x=685") != std::string::npos);
            CHECK(u.find("y=1478") != std::string::npos);
        } else if (b.urlTemplate.find("{bbox-epsg-3857}") == std::string::npos) {
            CHECK(u.find("/12/") != std::string::npos);
        } else {
            CHECK(u.find("bbox=") != std::string::npos);
        }
    }
}

TEST_CASE("a bbox service is asked for the extent of the tile it stands in", "[basemaps]") {
    // The whole-world tile at z0 is the whole Web Mercator square.
    const Basemap* enc = byId("noaaEnc");
    REQUIRE(enc != nullptr);
    CHECK(tileUrl(*enc, 0, 0, 0).find("bbox=-20037508.342789244,-20037508.342789244,20037508.342789244,"
                                      "20037508.342789244") != std::string::npos);
    CHECK(tileUrl(*enc, 1, 0, 0).find("bbox=-20037508.342789244,0,0,20037508.342789244") != std::string::npos);
}

TEST_CASE("the default basemap exists", "[basemaps]") {
    REQUIRE(byId(defaultId()) != nullptr);
    CHECK(byId("no-such-basemap") == nullptr);
}

