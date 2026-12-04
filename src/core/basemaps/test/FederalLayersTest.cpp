#include <catch2/catch_test_macros.hpp>
#include "Product.h"

#include <set>
#include <string>

#include "sa/basemaps/FederalLayers.h"

using namespace sa::basemaps;

TEST_CASE("every federal layer names a service, a group and a credit", "[federal]") {
    REQUIRE(federalLayers().size() >= 20);
    std::set<std::string_view> keys;
    for (const FederalLayer& layer : federalLayers()) {
        INFO("layer: " << layer.key);
        CHECK_FALSE(layer.key.empty());
        CHECK_FALSE(layer.label.empty());
        CHECK_FALSE(layer.group.empty());
        CHECK_FALSE(layer.tooltip.empty());
        CHECK(layer.serviceUrl.rfind("https://", 0) == 0);
        CHECK_FALSE(layer.attribution.empty());
        CHECK(layer.maxZoom > layer.minZoom);
        CHECK(layer.opacity > 0.0);
        CHECK(layer.opacity <= 1.0);
        CHECK(keys.insert(layer.key).second);
    }
}

TEST_CASE("the scale floors are the measured ones, not zero", "[federal]") {
    const auto floor = [](std::string_view key) {
        const FederalLayer* layer = federalLayer(key);
        REQUIRE(layer != nullptr);
        return layer->minZoom;
    };
    CHECK(floor("usfsTrails") == 11);
    CHECK(floor("usfsRoads") == 9);
    CHECK(floor("femaFlood") == 14);
    CHECK(floor("usgsWatersheds") == 6);
    CHECK(federalLayer("nonsense") == nullptr);
}

TEST_CASE("one toggle per dataset", "[federal]") {
    std::set<std::string> services;
    for (const FederalLayer& layer : federalLayers()) {
        INFO("layer: " << layer.key);
        CHECK(services.insert(std::string(layer.serviceUrl) + "|" + std::string(layer.layers)).second);
    }
    for (const MergedLayer& merged : mergedLayers()) {
        INFO("merged: " << merged.from);
        const std::string_view from = merged.from.substr(merged.from.find('/') + 1);
        CHECK(federalLayer(from) == nullptr);
        if (merged.to.rfind("federal/", 0) == 0) {
            CHECK(federalLayer(merged.to.substr(8)) != nullptr);
        }
    }
    CHECK(federalLayer("usgsHydroCached") != nullptr);
    CHECK(federalLayer("usgsShadedRelief") != nullptr);
}

TEST_CASE("land cover is the only WMS layer left, and the rest are not", "[federal]") {
    for (const FederalLayer& layer : federalLayers()) {
        INFO("layer: " << layer.key);
        const bool wms = layer.service == FederalService::Wms;
        CHECK(wms == (layer.key == "nlcdLandCover"));
    }
}

TEST_CASE("a WMS tile asks for the bounding box of that tile, in metres", "[federal]") {
    const std::string url = wmsTileUrl("https://example.org/geoserver/wms", "NLCD_2021_Land_Cover_L48", 0, 0, 0);
    CHECK(url.find("service=WMS") != std::string::npos);
    CHECK(url.find("request=GetMap") != std::string::npos);
    CHECK(url.find("srs=EPSG%3A3857") != std::string::npos);
    CHECK(url.find("layers=NLCD_2021_Land_Cover_L48") != std::string::npos);
    // z0 is the whole world, so the bbox is the Web Mercator square itself.
    CHECK(url.find("bbox=-20037508.342789244,-20037508.342789244,20037508.342789244,20037508.342789244") !=
          std::string::npos);

    // A service that already carries a query keeps it, which the CDL endpoint does.
    const std::string cgi = wmsTileUrl("https://example.org/cgi?x=1", "cdl_latest", 1, 1, 1);
    CHECK(cgi.find("?x=1&service=WMS") != std::string::npos);
    CHECK(cgi.find("layers=cdl_latest") != std::string::npos);
}

TEST_CASE("cropland comes from the endpoint that can reproject it", "[federal]") {
    const FederalLayer* cdl = federalLayer("cdlCropland");
    REQUIRE(cdl != nullptr);
    CHECK(cdl->service == FederalService::TileXyz);
    CHECK(cdl->serviceUrl == SA_API_URL "/v1/tiles/cdl");
    CHECK(cdl->layers.empty());
}

TEST_CASE("a layer list with a colon in it is escaped, since it rides in a query", "[federal]") {
    const std::string url = wmsTileUrl("https://example.org/wms", "a:b,c", 0, 0, 0);
    CHECK(url.find("layers=a%3Ab,c") != std::string::npos);
}
