#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <fstream>
#include <string>

#include "sa/tak/Event.h"
#include "sa/tak/Proto.h"

using namespace sa::tak;

namespace {

constexpr std::int64_t kNow = 1790000000000;

nlohmann::json load() {
    std::ifstream in(SA_VECTORS_DIR "/takproto.json");
    REQUIRE(in);
    return nlohmann::json::parse(in);
}

std::string hex(std::string_view bytes) {
    static constexpr char kDigits[] = "0123456789abcdef";
    std::string out;
    out.reserve(bytes.size() * 2);
    for (char c : bytes) {
        const auto b = static_cast<unsigned char>(c);
        out += kDigits[b >> 4];
        out += kDigits[b & 15];
    }
    return out;
}

std::string unhex(std::string_view text) {
    std::string out;
    for (std::size_t i = 0; i + 1 < text.size(); i += 2) {
        out += static_cast<char>(std::stoi(std::string(text.substr(i, 2)), nullptr, 16));
    }
    return out;
}

}

TEST_CASE("encoding matches the server's encoder byte for byte") {
    const nlohmann::json vectors = load();
    for (const auto& c : vectors.at("cases")) {
        INFO(c["name"].get<std::string>());
        const std::string xml = c.contains("normalized_xml") ? c["normalized_xml"].get<std::string>() : c["xml"].get<std::string>();
        const auto e = parseEvent(xml, kNow);
        REQUIRE(e);
        CHECK(hex(encodeEvent(*e)) == c["message_hex"].get<std::string>());
        if (c.contains("mesh_hex")) {
            CHECK(hex(meshFrame(encodeEvent(*e))) == c["mesh_hex"].get<std::string>());
        }
    }
}

TEST_CASE("what the server encodes decodes and re-encodes to the same bytes") {
    const nlohmann::json vectors = load();
    for (const auto& c : vectors.at("cases")) {
        INFO(c["name"].get<std::string>());
        const std::string bytes = unhex(c["message_hex"].get<std::string>());
        const auto e = decodeEvent(bytes, kNow);
        REQUIRE(e);
        CHECK(hex(encodeEvent(*e)) == c["message_hex"].get<std::string>());
    }
}
