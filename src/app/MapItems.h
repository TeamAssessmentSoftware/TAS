#pragma once

#include <QByteArray>
#include <QString>

#include <cstdint>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

namespace sa::app {

class GisDocument;
struct GisLayer;

struct MapItem {
    std::string id;
    std::uint64_t layerId = 0;
    nlohmann::json json;
    std::int64_t updatedAt = 0;
};

namespace mapitems {

constexpr const char* kSyncField = "sync_id";
constexpr std::size_t kMulticastMax = 24 * 1024;
constexpr std::int64_t kTombstoneKeepMs = 120LL * 24 * 3600 * 1000;

bool isItemsLayer(const GisLayer& layer);
bool ensureIds(GisDocument* document);
bool ensureIdsFor(GisLayer& layer);
std::optional<std::string> syncIdOf(const GisLayer& layer, std::size_t index);
std::vector<MapItem> list(const GisDocument* document);
std::vector<nlohmann::json> shareable(const GisDocument* document);
std::optional<nlohmann::json> objectFor(const GisDocument* document, std::uint64_t layer, std::size_t index);
nlohmann::json withStamp(const MapItem& item);
bool apply(GisDocument* document, const nlohmann::json& object);
bool remove(GisDocument* document, const std::string& id, std::int64_t at = 0);
int collapseDuplicates(GisDocument* document);

bool blocks(const std::string& id, std::int64_t updatedAt);
void bury(const std::string& id, std::int64_t at = 0);
void unbury(const std::string& id);
std::vector<std::pair<std::string, std::int64_t>> tombstones();

std::string copyKey(const std::string& id);
std::string cotSafe(const std::string& id);
std::string signature(const nlohmann::json& object);

std::string detail(const nlohmann::json& object);
std::string refDetail(const std::string& id);

struct Payload {
    enum class Kind { Data, Delete, Ref } kind = Kind::Data;
    nlohmann::json data;
    std::string id;
};
std::optional<Payload> parse(const QByteArray& bytes);
std::string senderPeer(const QByteArray& bytes);

}  // namespace mapitems
}  // namespace sa::app
