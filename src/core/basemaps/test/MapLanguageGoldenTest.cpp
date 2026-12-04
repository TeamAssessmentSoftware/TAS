// Checks label languages against recorded results.

#include <catch2/catch_test_macros.hpp>

#include <fstream>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "sa/basemaps/MapLanguage.h"

using json = nlohmann::json;
namespace ml = sa::maplang;

namespace {

json loadVectors(const std::string& name) {
    const std::string path = std::string(SA_VECTORS_DIR) + "/" + name;
    std::ifstream in(path);
    REQUIRE_FALSE(in.fail());  // a missing fixture must fail loudly, not vacuously pass
    json j;
    in >> j;
    return j;
}

// Parses a JSON style expression.
ml::Expr parseExpr(const json& j) {
    if (j.is_string()) return ml::Expr::string(j.get<std::string>());
    REQUIRE(j.is_array());
    std::vector<ml::Expr> items;
    for (const auto& e : j) items.push_back(parseExpr(e));
    return ml::Expr::array(std::move(items));
}

}  // namespace

TEST_CASE("the offered languages match the JS table exactly", "[basemaps][golden]") {
    const json v = loadVectors("map-language.json");
    CHECK(v.at("defaultLang").get<std::string>() == std::string(ml::kDefaultLang));

    const auto& langs = ml::languages();
    const auto& fx = v.at("languages");
    REQUIRE(langs.size() == fx.size());
    for (std::size_t i = 0; i < langs.size(); ++i) {
        INFO("language index " << i);
        CHECK(std::string(langs[i].code) == fx[i].at("code").get<std::string>());
        CHECK(std::string(langs[i].label) == fx[i].at("label").get<std::string>());
        CHECK(langs[i].shortbread == fx[i].at("shortbread").get<bool>());
        // Every offered code must be recognised as supported.
        CHECK(ml::isSupportedLang(langs[i].code));
    }
}

TEST_CASE("the text-field expression matches the JS for each language", "[basemaps][golden]") {
    const json v = loadVectors("map-language.json");
    for (const auto& c : v.at("textField")) {
        // Null means no language.
        const std::string code = c.at("code").is_null() ? std::string() : c.at("code").get<std::string>();
        INFO("code: " << (c.at("code").is_null() ? "null" : code));
        const ml::Expr got = ml::localizedTextField(code);
        const ml::Expr want = parseExpr(c.at("expression"));
        CHECK(got == want);
    }
}

TEST_CASE("autoLang resolves the device locale list the way the JS does", "[basemaps][golden]") {
    const json v = loadVectors("map-language.json");
    for (const auto& c : v.at("autoLang")) {
        std::vector<std::string> preferred;
        for (const auto& tag : c.at("preferred")) preferred.push_back(tag.get<std::string>());
        INFO("preferred size " << preferred.size());
        CHECK(ml::autoLang(preferred) == c.at("expected").get<std::string>());
    }
}

TEST_CASE("referencesName distinguishes a label field from a shield or elevation", "[basemaps][golden]") {
    const json v = loadVectors("map-language.json");
    for (const auto& c : v.at("referencesName")) {
        const ml::Expr expr = parseExpr(c.at("expression"));
        INFO("expression: " << c.at("expression").dump());
        CHECK(ml::referencesName(expr) == c.at("referencesName").get<bool>());
    }
}
