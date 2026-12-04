#pragma once

#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <variant>
#include <vector>

namespace sa::gis {

struct Coord {
    double lon = 0.0;
    double lat = 0.0;
    double z = std::numeric_limits<double>::quiet_NaN();
};

using Path = std::vector<Coord>;
using Polygon = std::vector<Path>;

#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wshadow"
#endif
enum class GeomType { None, Point, Line, Polygon };
#if defined(__GNUC__) && !defined(__clang__)
#pragma GCC diagnostic pop
#endif

struct Geometry {
    GeomType type = GeomType::None;
    std::vector<Path> paths;
    std::vector<Polygon> polygons;

    bool empty() const;
    std::size_t vertexCount() const;

    static Geometry point(double lon, double lat);
    static Geometry line(Path path);
    static Geometry polygon(Path outer);
};

enum class FieldType { String, Integer, Real, Boolean, Date };

struct Field {
    std::string name;
    FieldType type = FieldType::String;
};

using Value = std::variant<std::monostate, bool, std::int64_t, double, std::string>;

std::string toText(const Value& v, int decimals = -1);
std::optional<double> toNumber(const Value& v);
bool isNull(const Value& v);
int compareValues(const Value& a, const Value& b);

struct Feature {
    std::int64_t id = 0;
    Geometry geometry;
    std::vector<Value> values;
};

struct Bounds {
    double west = std::numeric_limits<double>::max();
    double south = std::numeric_limits<double>::max();
    double east = std::numeric_limits<double>::lowest();
    double north = std::numeric_limits<double>::lowest();

    bool valid() const { return west <= east && south <= north; }
    void include(double lon, double lat);
    void include(const Bounds& other);
    bool intersects(const Bounds& other) const;
    bool contains(double lon, double lat) const;
};

Bounds boundsOf(const Geometry& g);

struct FeatureSet {
    std::string name;
    GeomType geomType = GeomType::None;
    std::vector<Field> fields;
    std::vector<Feature> features;

    int fieldIndex(const std::string& name) const;
    int addField(const std::string& name, FieldType type);
    Bounds bounds() const;
    std::int64_t nextId() const;
};

const char* geomTypeName(GeomType t);
const char* fieldTypeName(FieldType t);

}
