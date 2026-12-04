#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <algorithm>
#include <string>

#include <nlohmann/json.hpp>

#include "sa/style/VectorStyle.h"

using Catch::Matchers::WithinAbs;
namespace style = sa::style;

namespace {

style::Properties props(std::initializer_list<std::pair<const std::string, style::Value>> values) {
    return style::Properties(values.begin(), values.end());
}

style::Context contextFor(const style::Properties& properties, double zoom = 10.0,
                          style::Geometry geometry = style::Geometry::Line) {
    style::Context ctx;
    ctx.zoom = zoom;
    ctx.properties = &properties;
    ctx.geometry = geometry;
    return ctx;
}

style::ExpressionPtr expr(const std::string& json) {
    return style::Expression::parse(nlohmann::json::parse(json));
}

bool filter(const std::string& json, const style::Properties& properties,
            style::Geometry geometry = style::Geometry::Line) {
    const style::Context ctx = contextFor(properties, 10.0, geometry);
    return style::evalFilter(expr(json), ctx);
}

style::VectorStyle bundled(const std::string& file) {
    std::string why;
    auto parsed = style::loadStyle(std::string(SA_STYLES_DIR) + "/" + file, why);
    INFO("refused: " << why);
    REQUIRE(parsed.has_value());
    return *parsed;
}

const style::StyleLayer* layerNamed(const style::VectorStyle& s, const std::string& id) {
    for (const auto& layer : s.layers) {
        if (layer.id == id) return &layer;
    }
    return nullptr;
}

}

TEST_CASE("every colour spelling a style uses reads back as the same colour", "[style]") {
    const auto hex = style::parseColour("#ff8c00");
    REQUIRE(hex.has_value());
    CHECK_THAT(hex->r, WithinAbs(1.0, 1e-9));
    CHECK_THAT(hex->g, WithinAbs(0.549019, 1e-5));
    CHECK_THAT(hex->b, WithinAbs(0.0, 1e-9));

    const auto shortHex = style::parseColour("#f80");
    REQUIRE(shortHex.has_value());
    CHECK_THAT(shortHex->g, WithinAbs(0.533333, 1e-5));

    const auto withAlpha = style::parseColour("#ff8c0080");
    REQUIRE(withAlpha.has_value());
    CHECK_THAT(withAlpha->a, WithinAbs(0.501960, 1e-5));

    const auto rgb = style::parseColour("rgb(255, 140, 0)");
    REQUIRE(rgb.has_value());
    CHECK(*rgb == *hex);

    CHECK_THAT(style::parseColour("rgba(255,140,0,0.5)")->a, WithinAbs(0.5, 1e-9));
    CHECK_THAT(style::parseColour("hsl(0,0%,50%)")->r, WithinAbs(0.5, 1e-9));

    const auto blue = style::parseColour("hsl(205,69%,15%)");
    REQUIRE(blue.has_value());
    CHECK(blue->b > blue->g);
    CHECK(blue->g > blue->r);

    CHECK_FALSE(style::parseColour("not a colour").has_value());
    CHECK(style::parseColour("#ff88").has_value());
    CHECK_FALSE(style::parseColour("#ff888").has_value());
    CHECK_FALSE(style::parseColour("").has_value());
}

TEST_CASE("the legacy filters a style can be written in decide what is drawn", "[style]") {
    const auto road = props({{"kind", style::Value(std::string("motorway"))},
                             {"layer", style::Value(0.0)},
                             {"tunnel", style::Value(true)}});

    CHECK(filter(R"(["==","kind","motorway"])", road));
    CHECK_FALSE(filter(R"(["==","kind","track"])", road));
    CHECK(filter(R"(["!=","kind","track"])", road));
    CHECK(filter(R"(["in","kind","track","motorway"])", road));
    CHECK_FALSE(filter(R"(["!in","kind","motorway"])", road));
    CHECK(filter(R"(["has","tunnel"])", road));
    CHECK(filter(R"(["!has","bridge"])", road));
    CHECK(filter(R"([">=","layer",0])", road));
    CHECK_FALSE(filter(R"([">","layer",0])", road));
    CHECK(filter(R"(["all",["==","kind","motorway"],["!has","bridge"]])", road));
    CHECK_FALSE(filter(R"(["all",["==","kind","motorway"],["has","bridge"]])", road));
    CHECK(filter(R"(["any",["==","kind","track"],["==","kind","motorway"]])", road));
    CHECK(filter(R"(["none",["==","kind","track"]])", road));
    CHECK(filter(R"(["==","$type","LineString"])", road));
    CHECK_FALSE(filter(R"(["==","$type","Polygon"])", road));
}

TEST_CASE("the modern expression filters the newer styles are written in decide too", "[style]") {
    const auto road = props({{"class", style::Value(std::string("primary"))},
                             {"brunnel", style::Value(std::string("bridge"))},
                             {"ele", style::Value(1200.0)}});

    CHECK(filter(R"(["==",["get","class"],"primary"])", road));
    CHECK_FALSE(filter(R"(["==",["get","class"],"service"])", road));
    CHECK(filter(R"(["!=",["get","class"],"service"])", road));
    CHECK(filter(R"(["all",["==",["get","class"],"primary"],["==",["get","brunnel"],"bridge"]])", road));
    CHECK(filter(R"(["!",["==",["get","class"],"service"]])", road));
    CHECK(filter(R"(["any",["==",["get","class"],"service"],[">",["get","ele"],1000]])", road));
    CHECK(filter(R"(["in",["get","class"],["literal",["primary","secondary"]]])", road));
    CHECK_FALSE(filter(R"(["in",["get","class"],["literal",["service","track"]]])", road));
    CHECK(filter(R"(["==",["geometry-type"],"LineString"])", road));
    CHECK_FALSE(filter(R"(["==",["geometry-type"],"Polygon"])", road, style::Geometry::Line));
    CHECK(filter(R"(["match",["get","class"],["primary","trunk"],true,false])", road));
    CHECK_FALSE(filter(R"(["match",["get","class"],["service"],true,false])", road));
    CHECK(filter(R"(["case",["==",["get","class"],"primary"],true,false])", road));
    CHECK(filter(R"(["has","brunnel"])", road));
}

TEST_CASE("an operator this evaluator does not know draws nothing", "[style]") {
    const auto feature = props({{"class", style::Value(std::string("primary"))}});
    CHECK_FALSE(filter(R"(["within",["literal",{}]])", feature));
    CHECK_FALSE(filter(R"(["nonsense",["get","class"],"primary"])", feature));
}

TEST_CASE("equality is type-strict, as the spec says", "[style]") {
    const auto text = props({{"level", style::Value(std::string("2"))}});
    const auto number = props({{"level", style::Value(2.0)}});
    CHECK_FALSE(filter(R"(["==","level",2])", text));
    CHECK(filter(R"(["==","level","2"])", text));
    CHECK(filter(R"(["==","level",2])", number));
    CHECK_FALSE(filter(R"(["==","missing","x"])", text));
    CHECK(filter(R"(["!=","missing","x"])", text));
    CHECK_FALSE(filter(R"([">","missing",1])", text));
}

TEST_CASE("a zoom curve is interpolated the way the style spells it", "[style]") {
    const auto legacy = expr(R"({"stops":[[9,0],[10,3],[15,5],[17,9]]})");
    const auto empty = style::Properties{};
    const auto at = [&](double zoom) { return style::evalNumber(legacy, contextFor(empty, zoom), -1.0); };
    CHECK_THAT(at(8.0), WithinAbs(0.0, 1e-9));
    CHECK_THAT(at(9.5), WithinAbs(1.5, 1e-9));
    CHECK_THAT(at(12.5), WithinAbs(4.0, 1e-9));
    CHECK_THAT(at(22.0), WithinAbs(9.0, 1e-9));

    const auto modern = expr(R"(["interpolate",["linear"],["zoom"],10,1,14,5])");
    CHECK_THAT(style::evalNumber(modern, contextFor(empty, 12.0), -1.0), WithinAbs(3.0, 1e-9));
    CHECK_THAT(style::evalNumber(modern, contextFor(empty, 9.0), -1.0), WithinAbs(1.0, 1e-9));

    // An exponential base bends the curve toward the upper stop.
    const auto curved = expr(R"(["interpolate",["exponential",2],["zoom"],0,0,2,3])");
    CHECK_THAT(style::evalNumber(curved, contextFor(empty, 1.0), -1.0), WithinAbs(1.0, 1e-9));

    const auto stepped = expr(R"(["step",["zoom"],0,10,2,14,6])");
    CHECK_THAT(style::evalNumber(stepped, contextFor(empty, 9.0), -1.0), WithinAbs(0.0, 1e-9));
    CHECK_THAT(style::evalNumber(stepped, contextFor(empty, 10.0), -1.0), WithinAbs(2.0, 1e-9));
    CHECK_THAT(style::evalNumber(stepped, contextFor(empty, 99.0), -1.0), WithinAbs(6.0, 1e-9));
}

TEST_CASE("a colour can be a curve as well as a constant", "[style]") {
    const auto empty = style::Properties{};
    const auto ramp = expr(R"(["interpolate",["linear"],["zoom"],0,"#000000",10,"#ffffff"])");
    const style::Colour mid = style::evalColour(ramp, contextFor(empty, 5.0), style::Colour{});
    CHECK_THAT(mid.r, WithinAbs(0.5, 1e-9));
    CHECK_THAT(mid.a, WithinAbs(1.0, 1e-9));

    const auto byClass = expr(R"(["match",["get","class"],["water"],"#0000ff","#00ff00"])");
    const auto water = props({{"class", style::Value(std::string("water"))}});
    const auto land = props({{"class", style::Value(std::string("grass"))}});
    CHECK(style::evalColour(byClass, contextFor(water), style::Colour{}).b > 0.9);
    CHECK(style::evalColour(byClass, contextFor(land), style::Colour{}).g > 0.9);
}

TEST_CASE("a dash pattern comes back as numbers", "[style]") {
    const auto empty = style::Properties{};
    const auto dashes = style::evalNumbers(expr(R"([1,0.3])"), contextFor(empty));
    REQUIRE(dashes.size() == 2);
    CHECK_THAT(dashes[0], WithinAbs(1.0, 1e-9));
    CHECK_THAT(dashes[1], WithinAbs(0.3, 1e-9));
}

TEST_CASE("the bundled styles all parse into layers this renderer can paint", "[style]") {
    for (const char* file : {"versatiles-eclipse.json", "osm-bright.json", "positron.json"}) {
        INFO("style: " << file);
        const auto parsed = bundled(file);
        CHECK(parsed.layers.size() > 20);
        CHECK(parsed.background.has_value());
        REQUIRE_FALSE(parsed.sourceId.empty());
        CHECK((!parsed.tiles.empty() || !parsed.sourceUrl.empty()));
        for (const auto& layer : parsed.layers) {
            INFO("layer: " << layer.id);
            CHECK_FALSE(layer.sourceLayer.empty());
        }
    }
}

TEST_CASE("the eclipse style still carries what the renderer reads it for", "[style]") {
    const auto eclipse = bundled("versatiles-eclipse.json");
    CHECK(eclipse.sourceId == "versatiles-shortbread");
    REQUIRE_FALSE(eclipse.tiles.empty());
    CHECK(eclipse.tiles.front().find("{z}") != std::string::npos);
    CHECK(eclipse.sourceMaxZoom == 14);
    CHECK(eclipse.attribution.find("OpenStreetMap") != std::string::npos);
    CHECK(eclipse.layers.size() > 200);

    const auto sourceLayers = eclipse.sourceLayers();
    CHECK(std::find(sourceLayers.begin(), sourceLayers.end(), "water_polygons") != sourceLayers.end());
    CHECK(std::find(sourceLayers.begin(), sourceLayers.end(), "streets") != sourceLayers.end());
}

TEST_CASE("a style whose source is a TileJSON says so rather than being refused", "[style]") {
    const auto bright = bundled("osm-bright.json");
    CHECK(bright.tiles.empty());
    CHECK(bright.sourceUrl.find("tiles.openfreemap.org") != std::string::npos);

    const auto positron = bundled("positron.json");
    CHECK(positron.tiles.empty());
    CHECK(positron.sourceUrl.find("tiles.openfreemap.org") != std::string::npos);
}

TEST_CASE("a modern style has its roads drawn, which the legacy-only reader could not do", "[style]") {
    const auto bright = bundled("osm-bright.json");
    const style::StyleLayer* motorway = nullptr;
    for (const auto& layer : bright.layers) {
        if (layer.id == "highway-motorway" && layer.type == style::LayerType::Line) {
            motorway = &layer;
            break;
        }
    }
    REQUIRE(motorway != nullptr);

    const auto road = props({{"class", style::Value(std::string("motorway"))},
                             {"brunnel", style::Value(std::string("no"))},
                             {"ramp", style::Value(0.0)}});
    style::Context ctx = contextFor(road, 12.0);
    CHECK(motorway->matches(ctx));
    CHECK(motorway->widthAt(ctx) > 0.0);

    const auto footpath = props({{"class", style::Value(std::string("path"))}});
    style::Context other = contextFor(footpath, 12.0);
    CHECK_FALSE(motorway->matches(other));
}

TEST_CASE("a style that draws nothing this renderer paints is refused rather than blank", "[style]") {
    std::string why;
    CHECK_FALSE(style::parseStyle("not json", why).has_value());
    CHECK_FALSE(why.empty());
    CHECK_FALSE(style::parseStyle(R"({"layers":[]})", why).has_value());
    CHECK_FALSE(style::parseStyle(R"({"sources":{"s":{"type":"raster"}},"layers":[{"id":"a","type":"raster"}]})", why)
                    .has_value());
    CHECK_FALSE(style::parseStyle(
                    R"({"sources":{"s":{"type":"vector","tiles":["x"]}},"layers":[{"id":"a","type":"symbol"}]})", why)
                    .has_value());
}

TEST_CASE("a layer switched off in the style is not drawn", "[style]") {
    std::string why;
    const auto parsed = style::parseStyle(
        R"({"sources":{"s":{"type":"vector","tiles":["x"]}},"layers":[
             {"id":"on","type":"fill","source-layer":"water","paint":{"fill-color":"#00f"}},
             {"id":"off","type":"fill","source-layer":"water","layout":{"visibility":"none"},"paint":{"fill-color":"#f00"}}]})",
        why);
    REQUIRE(parsed.has_value());
    CHECK(parsed->layers.size() == 1);
    CHECK(parsed->layers.front().id == "on");
}

TEST_CASE("a layer is drawn only between the zooms it names", "[style]") {
    std::string why;
    const auto parsed = style::parseStyle(
        R"({"sources":{"s":{"type":"vector","tiles":["x"]}},"layers":[
             {"id":"l","type":"line","source-layer":"road","minzoom":8,"maxzoom":14,"paint":{"line-color":"#fff"}}]})",
        why);
    REQUIRE(parsed.has_value());
    const style::StyleLayer& layer = parsed->layers.front();
    CHECK_FALSE(layer.drawnAt(7.9));
    CHECK(layer.drawnAt(8.0));
    CHECK(layer.drawnAt(13.99));
    CHECK_FALSE(layer.drawnAt(14.0));
    CHECK(layerNamed(*parsed, "l") == &layer);
}
