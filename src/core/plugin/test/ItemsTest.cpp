#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <fstream>
#include <string>

#include "sa/plugin/Items.h"

namespace zp = sa::plugin;
using nlohmann::json;

namespace {

const json& vectors() {
    static const json v = [] {
        std::ifstream in(std::string(SA_VECTORS_DIR) + "/plugin-items.json");
        return json::parse(in);
    }();
    return v;
}

}

TEST_CASE("Plugin items read every kind of map object as the web app does") {
    for (const json& c : vectors()["toItem"]) {
        INFO(c["object"].dump());
        CHECK(zp::itemFromObject(c["object"]) == c["item"]);
    }
}

TEST_CASE("Plugin items become map objects, or are refused with the web app's reason") {
    const std::int64_t now = vectors()["now"].get<std::int64_t>();
    for (const json& c : vectors()["creates"]) {
        INFO(c["item"].dump());
        std::string error;
        const auto object = zp::objectFromItem(c["item"], nullptr, "new-1", now, &error);
        if (c["result"].contains("error")) {
            CHECK_FALSE(object.has_value());
            CHECK(error == c["result"]["error"].get<std::string>());
        } else {
            REQUIRE(object.has_value());
            CHECK(*object == c["result"]["object"]);
        }
    }
}

TEST_CASE("Patching a plugin item keeps what the patch does not mention") {
    const std::int64_t now = vectors()["now"].get<std::int64_t>();
    for (const json& c : vectors()["updates"]) {
        INFO(c["patch"].dump());
        std::string error;
        const json existing = c["existing"];
        const auto object = zp::objectFromItem(c["patch"], &existing, c["id"].get<std::string>(), now, &error);
        if (c["result"].contains("error")) {
            CHECK_FALSE(object.has_value());
            CHECK(error == c["result"]["error"].get<std::string>());
        } else {
            REQUIRE(object.has_value());
            CHECK(*object == c["result"]["object"]);
        }
    }
}
