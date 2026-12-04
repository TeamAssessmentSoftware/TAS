#pragma once

#include <cstdint>
#include <optional>
#include <string>

#include <nlohmann/json.hpp>

namespace sa::plugin {

nlohmann::json itemFromObject(const nlohmann::json& object);

std::optional<nlohmann::json> objectFromItem(const nlohmann::json& item, const nlohmann::json* existing, const std::string& id,
                                             std::int64_t nowMs, std::string* error);

}
