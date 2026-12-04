#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <fstream>
#include <string>
#include <vector>

#include "sa/plugin/Manifest.h"

namespace zp = sa::plugin;

namespace {

const nlohmann::json& manifestVectors() {
    static const nlohmann::json v = [] {
        std::ifstream in(std::string(SA_VECTORS_DIR) + "/plugin-manifest.json");
        return nlohmann::json::parse(in);
    }();
    return v;
}

std::vector<std::string> strings(const nlohmann::json& a) {
    std::vector<std::string> out;
    for (const auto& s : a) {
        out.push_back(s.get<std::string>());
    }
    return out;
}

}

TEST_CASE("Plugin manifests are read, refused and explained exactly as the web app does") {
    const auto& v = manifestVectors();
    CHECK(v["apiLevel"].get<int>() == zp::kApiLevel);
    for (const auto& p : v["permissions"]) {
        const auto perm = zp::permissionFromName(p["name"].get<std::string>());
        REQUIRE(perm.has_value());
        CHECK(zp::permissionDescription(*perm) == p["description"].get<std::string>());
    }
    for (const auto& c : v["cases"]) {
        const std::string text = c["text"].get<std::string>();
        INFO(text);
        const auto r = zp::parseManifest(text);
        CHECK(r.ok() == c["ok"].get<bool>());
        CHECK(r.errors == strings(c["errors"]));
        CHECK(r.warnings == strings(c["warnings"]));
        if (!r.ok() || !c["ok"].get<bool>()) {
            continue;
        }
        const zp::Manifest& m = *r.manifest;
        const auto& e = c["manifest"];
        CHECK(m.id == e["id"].get<std::string>());
        CHECK(m.name == e["name"].get<std::string>());
        CHECK(m.version == e["version"].get<std::string>());
        CHECK(m.author == e["author"].get<std::string>());
        CHECK(m.description == e["description"].get<std::string>());
        CHECK(m.homepage == e["homepage"].get<std::string>());
        CHECK(m.icon == e["icon"].get<std::string>());
        CHECK(m.main == e["main"].get<std::string>());
        CHECK(m.apiLevel == e["apiLevel"].get<int>());
        std::vector<std::string> perms;
        for (const zp::Permission p : m.permissions) {
            perms.push_back(zp::permissionName(p));
        }
        CHECK(perms == strings(e["permissions"]));
        CHECK(m.hosts == strings(e["hosts"]));
        CHECK(zp::consentKey(m) == c["consentKey"].get<std::string>());
    }
    for (const auto& h : v["hostChecks"]) {
        INFO(h["manifest"].get<std::string>() + " " + h["host"].get<std::string>());
        const auto r = zp::parseManifest(h["manifest"].get<std::string>());
        REQUIRE(r.ok());
        CHECK(zp::hostAllowed(*r.manifest, h["host"].get<std::string>()) == h["allowed"].get<bool>());
    }
    for (const auto& x : v["versions"]) {
        INFO(x["a"].get<std::string>() + " vs " + x["b"].get<std::string>());
        CHECK(zp::compareVersions(x["a"].get<std::string>(), x["b"].get<std::string>()) == x["result"].get<int>());
    }
}

TEST_CASE("A complete plugin manifest parses") {
    const auto r = zp::parseManifest(R"({
        "id": "com.example.weather", "name": "Weather", "version": "1.2.0", "author": "Ex",
        "description": "Wind at a point", "main": "src/main.js", "icon": "icon.svg", "apiLevel": 1,
        "permissions": ["network", "cot", "teleport"], "hosts": ["api.open-meteo.com", "*.example.org"]
    })");
    REQUIRE(r.ok());
    const zp::Manifest& m = *r.manifest;
    CHECK(m.id == "com.example.weather");
    CHECK(m.main == "src/main.js");
    CHECK(m.permissions.count(zp::Permission::Network) == 1);
    CHECK(m.permissions.count(zp::Permission::Cot) == 1);
    CHECK(r.warnings.size() == 1);
    CHECK(zp::hostAllowed(m, "api.open-meteo.com"));
    CHECK(zp::hostAllowed(m, "API.Open-Meteo.com"));
    CHECK(zp::hostAllowed(m, "tiles.example.org"));
    CHECK(zp::hostAllowed(m, "example.org"));
    CHECK_FALSE(zp::hostAllowed(m, "badexample.org"));
    CHECK_FALSE(zp::hostAllowed(m, "evil.com"));
}

TEST_CASE("Manifests that would be unsafe or unloadable are refused with a reason") {
    CHECK_FALSE(zp::parseManifest("not json").ok());
    CHECK_FALSE(zp::parseManifest(R"([1,2])").ok());
    CHECK_FALSE(zp::parseManifest(R"({"id":"Bad Id","name":"x"})").ok());
    CHECK_FALSE(zp::parseManifest(R"({"id":"ok.id"})").ok());
    CHECK_FALSE(zp::parseManifest(R"({"id":"ok.id","name":"x","main":"../outside.js"})").ok());
    CHECK_FALSE(zp::parseManifest(R"({"id":"ok.id","name":"x","main":"C:/x.js"})").ok());
    CHECK_FALSE(zp::parseManifest(R"({"id":"ok.id","name":"x","apiLevel":99})").ok());
    CHECK_FALSE(zp::parseManifest(R"({"id":"ok.id","name":"x","hosts":["http://x.com"]})").ok());
    const auto minimal = zp::parseManifest(R"({"id":"ok.id","name":"x"})");
    REQUIRE(minimal.ok());
    CHECK(minimal.manifest->main == "main.js");
    CHECK(minimal.manifest->version == "0.0.0");
    CHECK(minimal.manifest->permissions.empty());
    CHECK_FALSE(zp::hostAllowed(*minimal.manifest, "example.com"));
}

TEST_CASE("Hosts imply the network permission, and any host is allowed when none are listed") {
    const auto withHosts = zp::parseManifest(R"({"id":"a.b","name":"x","hosts":["a.com"]})");
    REQUIRE(withHosts.ok());
    CHECK(withHosts.manifest->permissions.count(zp::Permission::Network) == 1);
    const auto open = zp::parseManifest(R"({"id":"a.b","name":"x","permissions":["network"]})");
    REQUIRE(open.ok());
    CHECK(zp::hostAllowed(*open.manifest, "anything.net"));
}

TEST_CASE("Consent is asked again only when what a plugin may do changes") {
    const auto a = zp::parseManifest(R"({"id":"a.b","name":"x","version":"1","permissions":["cot"]})");
    const auto b = zp::parseManifest(R"({"id":"a.b","name":"x","version":"2","permissions":["cot"]})");
    const auto c = zp::parseManifest(R"({"id":"a.b","name":"x","version":"2","permissions":["cot","network"]})");
    CHECK(zp::consentKey(*a.manifest) == zp::consentKey(*b.manifest));
    CHECK(zp::consentKey(*b.manifest) != zp::consentKey(*c.manifest));
}

TEST_CASE("Paths and ids and versions") {
    CHECK(zp::safeRelativePath("main.js"));
    CHECK(zp::safeRelativePath("lib/a/b.mjs"));
    CHECK_FALSE(zp::safeRelativePath("../x"));
    CHECK_FALSE(zp::safeRelativePath("a/../../x"));
    CHECK_FALSE(zp::safeRelativePath("/etc/passwd"));
    CHECK_FALSE(zp::safeRelativePath("a//b"));
    CHECK(zp::validId("com.example.x"));
    CHECK_FALSE(zp::validId("-x"));
    CHECK_FALSE(zp::validId("a..b"));
    CHECK(zp::compareVersions("1.10.0", "1.9.9") > 0);
    CHECK(zp::compareVersions("v2", "2.0.0") == 0);
    CHECK(zp::compareVersions("1.0", "1.0.1") < 0);
}
