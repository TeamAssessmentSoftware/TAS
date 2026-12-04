#pragma once

#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace sa::offline {

struct GeoCoord {
    double lon = 0.0;
    double lat = 0.0;
};

enum class MvtGeometry { Unknown = 0, Point = 1, Line = 2, Polygon = 3 };

using MvtValue = std::variant<std::string, double, bool>;

struct MvtFeature {
    MvtGeometry type = MvtGeometry::Unknown;
    std::vector<std::vector<GeoCoord>> parts;
    std::map<std::string, MvtValue> properties;

    std::string text(const std::string& key) const;
};

using MvtLayers = std::map<std::string, std::vector<MvtFeature>>;

std::optional<MvtLayers> decodeMvt(std::string_view bytes, int z, int x, int y,
                                   const std::set<std::string>* only = nullptr);

GeoCoord tileToGeo(int z, int x, int y, double px, double py, double extent);

}  // namespace sa::offline
