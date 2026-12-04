#include "sa/gis/Feature.h"

#include <algorithm>
#include <cmath>

#include "sa/js/Number.h"

namespace sa::gis {

bool Geometry::empty() const {
    switch (type) {
        case GeomType::Point:
        case GeomType::Line:
            return std::none_of(paths.begin(), paths.end(), [](const Path& p) { return !p.empty(); });
        case GeomType::Polygon:
            return std::none_of(polygons.begin(), polygons.end(),
                                [](const Polygon& p) { return !p.empty() && p.front().size() >= 3; });
        case GeomType::None:
            return true;
    }
    return true;
}

std::size_t Geometry::vertexCount() const {
    std::size_t n = 0;
    for (const Path& p : paths) {
        n += p.size();
    }
    for (const Polygon& poly : polygons) {
        for (const Path& ring : poly) {
            n += ring.size();
        }
    }
    return n;
}

Geometry Geometry::point(double lon, double lat) {
    Geometry g;
    g.type = GeomType::Point;
    g.paths.push_back(Path{Coord{lon, lat}});
    return g;
}

Geometry Geometry::line(Path path) {
    Geometry g;
    g.type = GeomType::Line;
    g.paths.push_back(std::move(path));
    return g;
}

Geometry Geometry::polygon(Path outer) {
    Geometry g;
    g.type = GeomType::Polygon;
    g.polygons.push_back(Polygon{std::move(outer)});
    return g;
}

std::string toText(const Value& v, int decimals) {
    if (std::holds_alternative<std::monostate>(v)) {
        return {};
    }
    if (const auto* b = std::get_if<bool>(&v)) {
        return *b ? "true" : "false";
    }
    if (const auto* i = std::get_if<std::int64_t>(&v)) {
        return std::to_string(*i);
    }
    if (const auto* d = std::get_if<double>(&v)) {
        if (!std::isfinite(*d)) {
            return {};
        }
        return decimals >= 0 ? js::toFixed(*d, decimals) : js::numberToString(*d);
    }
    return std::get<std::string>(v);
}

std::optional<double> toNumber(const Value& v) {
    if (const auto* b = std::get_if<bool>(&v)) {
        return *b ? 1.0 : 0.0;
    }
    if (const auto* i = std::get_if<std::int64_t>(&v)) {
        return static_cast<double>(*i);
    }
    if (const auto* d = std::get_if<double>(&v)) {
        return std::isfinite(*d) ? std::optional<double>(*d) : std::nullopt;
    }
    if (const auto* s = std::get_if<std::string>(&v)) {
        const double n = js::numberFromString(*s);
        if (!s->empty() && std::isfinite(n)) {
            return n;
        }
    }
    return std::nullopt;
}

bool isNull(const Value& v) {
    if (std::holds_alternative<std::monostate>(v)) {
        return true;
    }
    if (const auto* d = std::get_if<double>(&v)) {
        return !std::isfinite(*d);
    }
    return false;
}

int compareValues(const Value& a, const Value& b) {
    const bool an = isNull(a);
    const bool bn = isNull(b);
    if (an || bn) {
        return an == bn ? 0 : (an ? 1 : -1);
    }
    const bool aText = std::holds_alternative<std::string>(a);
    const bool bText = std::holds_alternative<std::string>(b);
    if (!aText && !bText) {
        const double x = *toNumber(a);
        const double y = *toNumber(b);
        return x < y ? -1 : (x > y ? 1 : 0);
    }
    const std::string x = toText(a);
    const std::string y = toText(b);
    const int c = x.compare(y);
    return c < 0 ? -1 : (c > 0 ? 1 : 0);
}

void Bounds::include(double lon, double lat) {
    west = std::min(west, lon);
    east = std::max(east, lon);
    south = std::min(south, lat);
    north = std::max(north, lat);
}

void Bounds::include(const Bounds& other) {
    if (!other.valid()) {
        return;
    }
    include(other.west, other.south);
    include(other.east, other.north);
}

bool Bounds::intersects(const Bounds& other) const {
    return valid() && other.valid() && west <= other.east && other.west <= east && south <= other.north &&
           other.south <= north;
}

bool Bounds::contains(double lon, double lat) const {
    return valid() && lon >= west && lon <= east && lat >= south && lat <= north;
}

Bounds boundsOf(const Geometry& g) {
    Bounds b;
    for (const Path& p : g.paths) {
        for (const Coord& c : p) {
            b.include(c.lon, c.lat);
        }
    }
    for (const Polygon& poly : g.polygons) {
        if (!poly.empty()) {
            for (const Coord& c : poly.front()) {
                b.include(c.lon, c.lat);
            }
        }
    }
    return b;
}

int FeatureSet::fieldIndex(const std::string& fieldName) const {
    for (std::size_t i = 0; i < fields.size(); ++i) {
        if (fields[i].name == fieldName) {
            return static_cast<int>(i);
        }
    }
    for (std::size_t i = 0; i < fields.size(); ++i) {
        const std::string& n = fields[i].name;
        if (n.size() == fieldName.size() &&
            std::equal(n.begin(), n.end(), fieldName.begin(), [](char a, char b) {
                return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
            })) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

int FeatureSet::addField(const std::string& fieldName, FieldType type) {
    const int existing = fieldIndex(fieldName);
    if (existing >= 0) {
        return existing;
    }
    fields.push_back(Field{fieldName, type});
    for (Feature& f : features) {
        f.values.resize(fields.size());
    }
    return static_cast<int>(fields.size() - 1);
}

Bounds FeatureSet::bounds() const {
    Bounds b;
    for (const Feature& f : features) {
        b.include(boundsOf(f.geometry));
    }
    return b;
}

std::int64_t FeatureSet::nextId() const {
    std::int64_t id = 0;
    for (const Feature& f : features) {
        id = std::max(id, f.id);
    }
    return id + 1;
}

const char* geomTypeName(GeomType t) {
    switch (t) {
        case GeomType::Point:
            return "Point";
        case GeomType::Line:
            return "Line";
        case GeomType::Polygon:
            return "Polygon";
        case GeomType::None:
            return "Table";
    }
    return "Table";
}

const char* fieldTypeName(FieldType t) {
    switch (t) {
        case FieldType::String:
            return "Text";
        case FieldType::Integer:
            return "Integer";
        case FieldType::Real:
            return "Double";
        case FieldType::Boolean:
            return "Boolean";
        case FieldType::Date:
            return "Date";
    }
    return "Text";
}

}
