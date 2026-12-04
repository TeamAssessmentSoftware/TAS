#include "sa/plugin/Items.h"

#include <cmath>
#include <regex>
#include <set>

namespace sa::plugin {

namespace {

using json = nlohmann::json;

const std::set<std::string>& lineTypes() {
    static const std::set<std::string> t{"line", "polyline", "track", "route", "path", "bearing", "measure", "assignment-line"};
    return t;
}

const std::set<std::string>& areaTypes() {
    static const std::set<std::string> t{"polygon", "rectangle", "area", "highlight", "assignment", "assignment-area", "freehand-area"};
    return t;
}

std::string text(const json& o, const char* key) {
    const auto it = o.find(key);
    return it != o.end() && it->is_string() ? it->get<std::string>() : std::string();
}

std::optional<std::pair<double, double>> latLng(const json& v) {
    if (v.is_object() && v.contains("lat") && v.contains("lng") && v["lat"].is_number() && v["lng"].is_number()) {
        return std::make_pair(v["lat"].get<double>(), v["lng"].get<double>());
    }
    if (v.is_array() && v.size() >= 2 && v[0].is_number() && v[1].is_number()) {
        return std::make_pair(v[0].get<double>(), v[1].get<double>());
    }
    if (v.is_object() && v.contains("lat") && v.contains("lon") && v["lat"].is_number() && v["lon"].is_number()) {
        return std::make_pair(v["lat"].get<double>(), v["lon"].get<double>());
    }
    return std::nullopt;
}

bool validLatLon(double lat, double lon) {
    return std::isfinite(lat) && std::isfinite(lon) && lat >= -90.0 && lat <= 90.0 && lon >= -180.0 && lon <= 180.0;
}

std::string kindOf(const json& object) {
    const std::string type = text(object, "type");
    if (type == "circle") {
        return "circle";
    }
    if (object.contains("latlngs") && object["latlngs"].is_array()) {
        if (lineTypes().count(type) > 0) {
            return "line";
        }
        if (areaTypes().count(type) > 0) {
            return "area";
        }
        return object["latlngs"].size() >= 3 && type != "line" ? "area" : "line";
    }
    return "point";
}

std::string defaultType(const std::string& kind) {
    if (kind == "line") {
        return "line";
    }
    if (kind == "area") {
        return "polygon";
    }
    if (kind == "circle") {
        return "circle";
    }
    return "marker";
}

std::string idText(const json& v) {
    if (v.is_string()) {
        return v.get<std::string>();
    }
    if (v.is_number_integer()) {
        return std::to_string(v.get<std::int64_t>());
    }
    if (v.is_number()) {
        return v.dump();
    }
    return {};
}

}

json itemFromObject(const json& object) {
    json item = json::object();
    item["id"] = object.contains("id") ? idText(object["id"]) : std::string();
    const std::string kind = kindOf(object);
    item["kind"] = kind;
    item["type"] = text(object, "type").empty() ? defaultType(kind) : text(object, "type");
    item["name"] = text(object, "name");
    item["notes"] = text(object, "desc");
    item["colour"] = text(object, "color").empty() ? std::string("#EF4444") : text(object, "color");
    if (!text(object, "pinIcon").empty()) {
        item["symbol"] = text(object, "pinIcon");
    }
    if (kind == "point" || kind == "circle") {
        if (const auto at = object.contains("latlng") ? latLng(object["latlng"]) : std::nullopt) {
            item["lat"] = at->first;
            item["lon"] = at->second;
        }
        if (kind == "circle" && object.contains("radius") && object["radius"].is_number()) {
            item["radius"] = object["radius"].get<double>();
        }
    } else {
        json points = json::array();
        for (const auto& p : object["latlngs"]) {
            if (const auto at = latLng(p)) {
                points.push_back(json::array({at->first, at->second}));
            }
        }
        item["points"] = std::move(points);
    }
    if (object.contains("updatedAt") && object["updatedAt"].is_number()) {
        item["updatedAt"] = object["updatedAt"];
    }
    return item;
}

std::optional<json> objectFromItem(const json& item, const json* existing, const std::string& id, std::int64_t nowMs,
                                   std::string* error) {
    const auto failWith = [&](const std::string& why) -> std::optional<json> {
        if (error != nullptr) {
            *error = why;
        }
        return std::nullopt;
    };
    if (!item.is_object()) {
        return failWith("an item must be an object");
    }
    json object = existing != nullptr && existing->is_object() ? *existing : json::object();
    const std::string previousKind = existing != nullptr ? kindOf(*existing) : std::string();
    std::string kind = text(item, "kind");
    if (kind.empty()) {
        kind = previousKind.empty() ? (item.contains("points") ? "line" : "point") : previousKind;
    }
    if (kind != "point" && kind != "line" && kind != "area" && kind != "circle") {
        return failWith("kind must be point, line, area or circle");
    }
    object["id"] = id;
    if (kind != previousKind || !object.contains("type") || !object["type"].is_string()) {
        object["type"] = defaultType(kind);
    }
    if (item.contains("name")) {
        if (!item["name"].is_string() || item["name"].get<std::string>().size() > 200) {
            return failWith("name must be text of at most 200 characters");
        }
        object["name"] = item["name"];
    }
    if (item.contains("notes")) {
        if (!item["notes"].is_string() || item["notes"].get<std::string>().size() > 20000) {
            return failWith("notes must be text of at most 20000 characters");
        }
        object["desc"] = item["notes"];
    }
    if (item.contains("colour")) {
        static const std::regex colour("^#[0-9a-fA-F]{6}$");
        if (!item["colour"].is_string() || !std::regex_match(item["colour"].get<std::string>(), colour)) {
            return failWith("colour must look like #RRGGBB");
        }
        object["color"] = item["colour"];
    }
    if (item.contains("symbol")) {
        if (!item["symbol"].is_string() || item["symbol"].get<std::string>().size() > 64) {
            return failWith("symbol must be a symbol name");
        }
        object["pinIcon"] = item["symbol"];
    }
    if (kind == "point" || kind == "circle") {
        const bool hasLat = item.contains("lat");
        const bool hasLon = item.contains("lon");
        if (hasLat || hasLon || !object.contains("latlng")) {
            if (!hasLat || !hasLon || !item["lat"].is_number() || !item["lon"].is_number() ||
                !validLatLon(item["lat"].get<double>(), item["lon"].get<double>())) {
                return failWith("a point needs lat and lon in range");
            }
            object["latlng"] = {{"lat", item["lat"].get<double>()}, {"lng", item["lon"].get<double>()}};
        }
        object.erase("latlngs");
        if (kind == "circle") {
            if (item.contains("radius")) {
                if (!item["radius"].is_number() || item["radius"].get<double>() <= 0.0) {
                    return failWith("radius must be a number of metres above 0");
                }
                object["radius"] = item["radius"].get<double>();
            }
            if (!object.contains("radius")) {
                return failWith("a circle needs a radius in metres");
            }
        } else {
            object.erase("radius");
        }
    } else {
        if (item.contains("points") || !object.contains("latlngs")) {
            if (!item.contains("points") || !item["points"].is_array()) {
                return failWith("a line or area needs points: [[lat, lon], ...]");
            }
            json latlngs = json::array();
            for (const auto& p : item["points"]) {
                const auto at = latLng(p);
                if (!at || !validLatLon(at->first, at->second)) {
                    return failWith("every point must be [lat, lon] in range");
                }
                latlngs.push_back({{"lat", at->first}, {"lng", at->second}});
            }
            const std::size_t need = kind == "area" ? 3 : 2;
            if (latlngs.size() < need || latlngs.size() > 100000) {
                return failWith(kind == "area" ? "an area needs at least 3 points" : "a line needs at least 2 points");
            }
            object["latlngs"] = std::move(latlngs);
        }
        object.erase("latlng");
        object.erase("radius");
    }
    if (!object.contains("name") || !object["name"].is_string()) {
        object["name"] = std::string();
    }
    if (!object.contains("color") || !object["color"].is_string()) {
        object["color"] = "#EF4444";
    }
    if (kind == "point" && (!object.contains("pinIcon") || !object["pinIcon"].is_string())) {
        object["pinIcon"] = "pt_dot";
    }
    if (!object.contains("createdAt")) {
        object["createdAt"] = nowMs;
    }
    object["updatedAt"] = nowMs;
    return std::optional<json>(std::in_place, std::move(object));
}

}
