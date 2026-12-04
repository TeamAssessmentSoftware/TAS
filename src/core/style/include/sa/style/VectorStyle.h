#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

#include <nlohmann/json.hpp>

namespace sa::style {

struct Colour {
    double r = 0.0;
    double g = 0.0;
    double b = 0.0;
    double a = 1.0;

    bool operator==(const Colour& other) const = default;
};

std::optional<Colour> parseColour(std::string_view text);

enum class Geometry { Unknown, Point, Line, Polygon };

class Value;
using ValueList = std::vector<Value>;

class Value {
public:
    using Data = std::variant<std::monostate, bool, double, std::string, Colour, ValueList>;

    Value() = default;
    Value(bool v) : data_(v) {}
    Value(double v) : data_(v) {}
    Value(std::string v) : data_(std::move(v)) {}
    Value(Colour v) : data_(v) {}
    Value(ValueList v) : data_(std::move(v)) {}

    bool empty() const { return data_.index() == 0; }
    std::optional<double> number() const;
    std::optional<bool> boolean() const;
    std::optional<std::string> text() const;
    std::optional<Colour> colour() const;
    const ValueList* list() const { return std::get_if<ValueList>(&data_); }
    bool truthy() const;
    bool same(const Value& other) const;
    std::optional<int> order(const Value& other) const;

private:
    Data data_;
};

using Properties = std::map<std::string, Value>;

struct Context {
    double zoom = 0.0;
    const Properties* properties = nullptr;
    Geometry geometry = Geometry::Unknown;
};

class Expression {
public:
    static std::shared_ptr<const Expression> parse(const nlohmann::json& node);
    static std::shared_ptr<const Expression> constant(Value value);

    virtual ~Expression() = default;
    virtual Value eval(const Context& ctx) const = 0;
};

using ExpressionPtr = std::shared_ptr<const Expression>;

double evalNumber(const ExpressionPtr& expression, const Context& ctx, double fallback);
Colour evalColour(const ExpressionPtr& expression, const Context& ctx, Colour fallback);
std::vector<double> evalNumbers(const ExpressionPtr& expression, const Context& ctx);
bool evalFilter(const ExpressionPtr& expression, const Context& ctx);

enum class LayerType { Background, Fill, Line, Symbol };
enum class LineCap { Butt, Round, Square };
enum class LineJoin { Miter, Round, Bevel };

struct StyleLayer {
    std::string id;
    LayerType type = LayerType::Fill;
    std::string sourceLayer;
    int minZoom = 0;
    int maxZoom = 24;

    ExpressionPtr filter;
    ExpressionPtr colour;
    ExpressionPtr outline;
    ExpressionPtr opacity;
    ExpressionPtr width;
    ExpressionPtr gapWidth;
    ExpressionPtr dashes;
    LineCap cap = LineCap::Butt;
    LineJoin join = LineJoin::Miter;
    bool antialias = true;

    std::string textTemplate;
    ExpressionPtr textField;
    ExpressionPtr textSize;
    ExpressionPtr textColour;
    ExpressionPtr textOpacity;
    ExpressionPtr haloColour;
    ExpressionPtr haloWidth;
    bool linePlacement = false;

    bool drawnAt(double zoom) const { return zoom >= minZoom && zoom < maxZoom; }
    bool matches(const Context& ctx) const { return evalFilter(filter, ctx); }
    Colour colourAt(const Context& ctx) const;
    double opacityAt(const Context& ctx) const;
    double widthAt(const Context& ctx) const;
    double gapWidthAt(const Context& ctx) const;
    std::vector<double> dashesAt(const Context& ctx) const;
    std::string textAt(const Context& ctx) const;
    double textSizeAt(const Context& ctx) const;
    Colour textColourAt(const Context& ctx) const;
    double textOpacityAt(const Context& ctx) const;
    Colour haloColourAt(const Context& ctx) const;
    double haloWidthAt(const Context& ctx) const;
};

struct VectorStyle {
    std::string name;
    std::optional<Colour> background;
    std::vector<StyleLayer> layers;
    std::string sourceId;
    std::vector<std::string> tiles;
    std::string sourceUrl;
    int sourceMinZoom = 0;
    int sourceMaxZoom = 14;
    std::string attribution;

    bool empty() const { return layers.empty() && !background.has_value(); }
    std::vector<std::string> sourceLayers() const;
};

std::optional<VectorStyle> parseStyle(std::string_view json, std::string& why);

std::optional<VectorStyle> loadStyle(const std::string& path, std::string& why);

}
