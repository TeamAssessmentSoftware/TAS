#include <sa/style/VectorStyle.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <fstream>
#include <set>
#include <sstream>
#include "sa/js/Number.h"

namespace sa::style {
namespace {

using nlohmann::json;

std::string lower(std::string text) {
    std::transform(text.begin(), text.end(), text.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return text;
}

std::string_view trim(std::string_view text) {
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.front()))) text.remove_prefix(1);
    while (!text.empty() && std::isspace(static_cast<unsigned char>(text.back()))) text.remove_suffix(1);
    return text;
}

std::optional<double> numberOf(std::string_view text) {
    text = trim(text);
    if (text.empty()) return std::nullopt;
    const bool percent = text.back() == '%';
    if (percent) text.remove_suffix(1);
    double value = 0.0;
    const auto* begin = text.data();
    const auto* end = begin + text.size();
    const auto result = sa::js::decimalFromChars(begin, end, value);
    if (result.ec != std::errc() || result.ptr != end) return std::nullopt;
    return percent ? value / 100.0 : value;
}

std::vector<std::string_view> split(std::string_view text, char separator) {
    std::vector<std::string_view> parts;
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t at = text.find(separator, start);
        if (at == std::string_view::npos) {
            parts.push_back(text.substr(start));
            break;
        }
        parts.push_back(text.substr(start, at - start));
        start = at + 1;
    }
    return parts;
}

int hexDigit(char c) {
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

double hueToChannel(double p, double q, double t) {
    if (t < 0.0) t += 1.0;
    if (t > 1.0) t -= 1.0;
    if (t < 1.0 / 6.0) return p + (q - p) * 6.0 * t;
    if (t < 0.5) return q;
    if (t < 2.0 / 3.0) return p + (q - p) * (2.0 / 3.0 - t) * 6.0;
    return p;
}

Value valueOf(const json& node) {
    if (node.is_boolean()) return Value(node.get<bool>());
    if (node.is_number()) return Value(node.get<double>());
    if (node.is_string()) return Value(node.get<std::string>());
    if (node.is_array()) {
        ValueList out;
        out.reserve(node.size());
        for (const auto& item : node) out.push_back(valueOf(item));
        return Value(std::move(out));
    }
    return Value();
}

std::string geometryName(Geometry geometry) {
    switch (geometry) {
        case Geometry::Point: return "Point";
        case Geometry::Line: return "LineString";
        case Geometry::Polygon: return "Polygon";
        case Geometry::Unknown: break;
    }
    return {};
}

Colour mixColour(const Colour& a, const Colour& b, double t) {
    return Colour{a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t};
}

class Constant final : public Expression {
public:
    explicit Constant(Value value) : value_(std::move(value)) {}
    Value eval(const Context&) const override { return value_; }

private:
    Value value_;
};

class Get final : public Expression {
public:
    explicit Get(std::string key) : key_(std::move(key)) {}
    Value eval(const Context& ctx) const override {
        if (ctx.properties == nullptr) return Value();
        const auto it = ctx.properties->find(key_);
        return it == ctx.properties->end() ? Value() : it->second;
    }

private:
    std::string key_;
};

class Has final : public Expression {
public:
    Has(std::string key, bool want) : key_(std::move(key)), want_(want) {}
    Value eval(const Context& ctx) const override {
        const bool present = ctx.properties != nullptr && ctx.properties->count(key_) > 0;
        return Value(present == want_);
    }

private:
    std::string key_;
    bool want_;
};

class Zoom final : public Expression {
public:
    Value eval(const Context& ctx) const override { return Value(ctx.zoom); }
};

class GeometryType final : public Expression {
public:
    Value eval(const Context& ctx) const override { return Value(geometryName(ctx.geometry)); }
};

class Compare final : public Expression {
public:
    enum class Op { Equal, NotEqual, Less, LessEqual, Greater, GreaterEqual };

    Compare(Op op, ExpressionPtr left, ExpressionPtr right)
        : op_(op), left_(std::move(left)), right_(std::move(right)) {}

    Value eval(const Context& ctx) const override {
        const Value a = left_ ? left_->eval(ctx) : Value();
        const Value b = right_ ? right_->eval(ctx) : Value();
        if (op_ == Op::Equal) return Value(a.same(b));
        if (op_ == Op::NotEqual) return Value(!a.same(b));
        const auto order = a.order(b);
        if (!order) return Value(false);
        switch (op_) {
            case Op::Less: return Value(*order < 0);
            case Op::LessEqual: return Value(*order <= 0);
            case Op::Greater: return Value(*order > 0);
            case Op::GreaterEqual: return Value(*order >= 0);
            default: break;
        }
        return Value(false);
    }

private:
    Op op_;
    ExpressionPtr left_;
    ExpressionPtr right_;
};

class Logic final : public Expression {
public:
    enum class Op { All, Any, None, Not };

    Logic(Op op, std::vector<ExpressionPtr> parts) : op_(op), parts_(std::move(parts)) {}

    Value eval(const Context& ctx) const override {
        switch (op_) {
            case Op::All:
                for (const auto& part : parts_) {
                    if (!part || !part->eval(ctx).truthy()) return Value(false);
                }
                return Value(true);
            case Op::Any:
                for (const auto& part : parts_) {
                    if (part && part->eval(ctx).truthy()) return Value(true);
                }
                return Value(false);
            case Op::None:
                for (const auto& part : parts_) {
                    if (part && part->eval(ctx).truthy()) return Value(false);
                }
                return Value(true);
            case Op::Not: {
                const bool inner = !parts_.empty() && parts_.front() && parts_.front()->eval(ctx).truthy();
                return Value(!inner);
            }
        }
        return Value(true);
    }

private:
    Op op_;
    std::vector<ExpressionPtr> parts_;
};

class In final : public Expression {
public:
    In(ExpressionPtr needle, std::vector<ExpressionPtr> haystack, bool want)
        : needle_(std::move(needle)), haystack_(std::move(haystack)), want_(want) {}

    Value eval(const Context& ctx) const override {
        const Value value = needle_ ? needle_->eval(ctx) : Value();
        bool found = false;
        for (const auto& candidate : haystack_) {
            if (!candidate) continue;
            const Value other = candidate->eval(ctx);
            if (const ValueList* items = other.list()) {
                for (const Value& item : *items) {
                    if (value.same(item)) {
                        found = true;
                        break;
                    }
                }
            } else if (value.same(other)) {
                found = true;
            }
            if (found) break;
        }
        return Value(found == want_);
    }

private:
    ExpressionPtr needle_;
    std::vector<ExpressionPtr> haystack_;
    bool want_;
};

class Match final : public Expression {
public:
    Match(ExpressionPtr input, std::vector<std::pair<ValueList, ExpressionPtr>> cases, ExpressionPtr fallback)
        : input_(std::move(input)), cases_(std::move(cases)), fallback_(std::move(fallback)) {}

    Value eval(const Context& ctx) const override {
        const Value value = input_ ? input_->eval(ctx) : Value();
        for (const auto& [labels, result] : cases_) {
            for (const Value& label : labels) {
                if (value.same(label)) return result ? result->eval(ctx) : Value();
            }
        }
        return fallback_ ? fallback_->eval(ctx) : Value();
    }

private:
    ExpressionPtr input_;
    std::vector<std::pair<ValueList, ExpressionPtr>> cases_;
    ExpressionPtr fallback_;
};

class Case final : public Expression {
public:
    Case(std::vector<std::pair<ExpressionPtr, ExpressionPtr>> branches, ExpressionPtr fallback)
        : branches_(std::move(branches)), fallback_(std::move(fallback)) {}

    Value eval(const Context& ctx) const override {
        for (const auto& [when, then] : branches_) {
            if (when && when->eval(ctx).truthy()) return then ? then->eval(ctx) : Value();
        }
        return fallback_ ? fallback_->eval(ctx) : Value();
    }

private:
    std::vector<std::pair<ExpressionPtr, ExpressionPtr>> branches_;
    ExpressionPtr fallback_;
};

class Coalesce final : public Expression {
public:
    explicit Coalesce(std::vector<ExpressionPtr> parts) : parts_(std::move(parts)) {}

    Value eval(const Context& ctx) const override {
        for (const auto& part : parts_) {
            if (!part) continue;
            Value value = part->eval(ctx);
            if (!value.empty()) return value;
        }
        return Value();
    }

private:
    std::vector<ExpressionPtr> parts_;
};

class Step final : public Expression {
public:
    Step(ExpressionPtr input, ExpressionPtr first, std::vector<std::pair<double, ExpressionPtr>> stops)
        : input_(std::move(input)), first_(std::move(first)), stops_(std::move(stops)) {}

    Value eval(const Context& ctx) const override {
        const double at = input_ ? input_->eval(ctx).number().value_or(0.0) : 0.0;
        const Expression* chosen = first_.get();
        for (const auto& [threshold, result] : stops_) {
            if (at < threshold) break;
            chosen = result.get();
        }
        return chosen != nullptr ? chosen->eval(ctx) : Value();
    }

private:
    ExpressionPtr input_;
    ExpressionPtr first_;
    std::vector<std::pair<double, ExpressionPtr>> stops_;
};

class Interpolate final : public Expression {
public:
    Interpolate(double base, ExpressionPtr input, std::vector<std::pair<double, ExpressionPtr>> stops)
        : base_(base), input_(std::move(input)), stops_(std::move(stops)) {}

    Value eval(const Context& ctx) const override {
        if (stops_.empty()) return Value();
        const double at = input_ ? input_->eval(ctx).number().value_or(0.0) : 0.0;
        if (at <= stops_.front().first) return stops_.front().second->eval(ctx);
        if (at >= stops_.back().first) return stops_.back().second->eval(ctx);

        for (std::size_t i = 1; i < stops_.size(); ++i) {
            if (at > stops_[i].first) continue;
            const auto& [z0, e0] = stops_[i - 1];
            const auto& [z1, e1] = stops_[i];
            double t = z1 > z0 ? (at - z0) / (z1 - z0) : 0.0;
            if (base_ != 1.0 && base_ > 0.0) {
                t = (std::pow(base_, at - z0) - 1.0) / (std::pow(base_, z1 - z0) - 1.0);
            }
            const Value a = e0 ? e0->eval(ctx) : Value();
            const Value b = e1 ? e1->eval(ctx) : Value();
            const auto ca = a.colour();
            const auto cb = b.colour();
            if (ca && cb) return Value(mixColour(*ca, *cb, t));
            const auto na = a.number();
            const auto nb = b.number();
            if (na && nb) return Value(*na + (*nb - *na) * t);
            return a;
        }
        return stops_.back().second->eval(ctx);
    }

private:
    double base_;
    ExpressionPtr input_;
    std::vector<std::pair<double, ExpressionPtr>> stops_;
};

class ListOf final : public Expression {
public:
    explicit ListOf(std::vector<ExpressionPtr> parts) : parts_(std::move(parts)) {}

    Value eval(const Context& ctx) const override {
        ValueList out;
        out.reserve(parts_.size());
        for (const auto& part : parts_) out.push_back(part ? part->eval(ctx) : Value());
        return Value(std::move(out));
    }

private:
    std::vector<ExpressionPtr> parts_;
};

ExpressionPtr parseNode(const json& node) {
    if (!node.is_array()) {
        if (node.is_string()) {
            const std::string text = node.get<std::string>();
            if (const auto colour = parseColour(text)) return Expression::constant(Value(*colour));
            return Expression::constant(Value(text));
        }
        if (node.is_object() && node.contains("stops") && node.at("stops").is_array()) {
            double base = 1.0;
            if (node.contains("base") && node.at("base").is_number()) base = node.at("base").get<double>();
            std::vector<std::pair<double, ExpressionPtr>> stops;
            for (const auto& stop : node.at("stops")) {
                if (!stop.is_array() || stop.size() != 2 || !stop[0].is_number()) continue;
                stops.emplace_back(stop[0].get<double>(), parseNode(stop[1]));
            }
            std::sort(stops.begin(), stops.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
            return std::make_shared<Interpolate>(base, std::make_shared<Zoom>(), std::move(stops));
        }
        return Expression::constant(valueOf(node));
    }
    if (node.empty() || !node.front().is_string()) {
        std::vector<ExpressionPtr> parts;
        for (const auto& item : node) parts.push_back(parseNode(item));
        return std::make_shared<ListOf>(std::move(parts));
    }

    const std::string op = node.front().get<std::string>();
    const auto arg = [&](std::size_t i) -> ExpressionPtr { return i < node.size() ? parseNode(node[i]) : nullptr; };
    const auto rest = [&](std::size_t from) {
        std::vector<ExpressionPtr> parts;
        for (std::size_t i = from; i < node.size(); ++i) parts.push_back(parseNode(node[i]));
        return parts;
    };

    if (op == "literal") {
        return node.size() > 1 ? Expression::constant(valueOf(node[1])) : Expression::constant(Value());
    }
    if (op == "get") {
        if (node.size() > 1 && node[1].is_string()) return std::make_shared<Get>(node[1].get<std::string>());
        return Expression::constant(Value());
    }
    if (op == "has" || op == "!has") {
        if (node.size() > 1 && node[1].is_string()) {
            return std::make_shared<Has>(node[1].get<std::string>(), op == "has");
        }
        return Expression::constant(Value(false));
    }
    if (op == "zoom") return std::make_shared<Zoom>();
    if (op == "geometry-type") return std::make_shared<GeometryType>();
    if (op == "==" || op == "!=" || op == "<" || op == "<=" || op == ">" || op == ">=") {
        const bool legacy = node.size() > 1 && node[1].is_string();
        ExpressionPtr left;
        if (legacy) {
            const std::string key = node[1].get<std::string>();
            left = key == "$type" ? std::static_pointer_cast<const Expression>(std::make_shared<GeometryType>())
                                  : std::static_pointer_cast<const Expression>(std::make_shared<Get>(key));
        } else {
            left = arg(1);
        }
        const Compare::Op which = op == "==" ? Compare::Op::Equal
                                  : op == "!=" ? Compare::Op::NotEqual
                                  : op == "<" ? Compare::Op::Less
                                  : op == "<=" ? Compare::Op::LessEqual
                                  : op == ">" ? Compare::Op::Greater
                                              : Compare::Op::GreaterEqual;
        return std::make_shared<Compare>(which, std::move(left), arg(2));
    }
    if (op == "all") return std::make_shared<Logic>(Logic::Op::All, rest(1));
    if (op == "any") return std::make_shared<Logic>(Logic::Op::Any, rest(1));
    if (op == "none") return std::make_shared<Logic>(Logic::Op::None, rest(1));
    if (op == "!") return std::make_shared<Logic>(Logic::Op::Not, rest(1));
    if (op == "in" || op == "!in") {
        const bool legacy = node.size() > 2 && node[1].is_string() && !node[1].empty() &&
                            node[1].get<std::string>().front() != '[' && !node[2].is_array();
        ExpressionPtr needle;
        if (legacy) {
            const std::string key = node[1].get<std::string>();
            needle = key == "$type" ? std::static_pointer_cast<const Expression>(std::make_shared<GeometryType>())
                                    : std::static_pointer_cast<const Expression>(std::make_shared<Get>(key));
        } else {
            needle = arg(1);
        }
        return std::make_shared<In>(std::move(needle), rest(2), op == "in");
    }
    if (op == "match") {
        std::vector<std::pair<ValueList, ExpressionPtr>> cases;
        std::size_t i = 2;
        for (; i + 1 < node.size(); i += 2) {
            ValueList labels;
            if (node[i].is_array()) {
                for (const auto& label : node[i]) labels.push_back(valueOf(label));
            } else {
                labels.push_back(valueOf(node[i]));
            }
            cases.emplace_back(std::move(labels), parseNode(node[i + 1]));
        }
        ExpressionPtr fallback = i < node.size() ? parseNode(node[i]) : nullptr;
        return std::make_shared<Match>(arg(1), std::move(cases), std::move(fallback));
    }
    if (op == "case") {
        std::vector<std::pair<ExpressionPtr, ExpressionPtr>> branches;
        std::size_t i = 1;
        for (; i + 1 < node.size(); i += 2) branches.emplace_back(parseNode(node[i]), parseNode(node[i + 1]));
        ExpressionPtr fallback = i < node.size() ? parseNode(node[i]) : nullptr;
        return std::make_shared<Case>(std::move(branches), std::move(fallback));
    }
    if (op == "coalesce") return std::make_shared<Coalesce>(rest(1));
    if (op == "step") {
        std::vector<std::pair<double, ExpressionPtr>> stops;
        for (std::size_t i = 3; i + 1 < node.size(); i += 2) {
            if (!node[i].is_number()) continue;
            stops.emplace_back(node[i].get<double>(), parseNode(node[i + 1]));
        }
        return std::make_shared<Step>(arg(1), arg(2), std::move(stops));
    }
    if (op == "interpolate" || op == "interpolate-hcl" || op == "interpolate-lab") {
        double base = 1.0;
        if (node.size() > 1 && node[1].is_array() && !node[1].empty() && node[1].front().is_string() &&
            node[1].front().get<std::string>() == "exponential" && node[1].size() > 1 && node[1][1].is_number()) {
            base = node[1][1].get<double>();
        }
        std::vector<std::pair<double, ExpressionPtr>> stops;
        for (std::size_t i = 3; i + 1 < node.size(); i += 2) {
            if (!node[i].is_number()) continue;
            stops.emplace_back(node[i].get<double>(), parseNode(node[i + 1]));
        }
        std::sort(stops.begin(), stops.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        return std::make_shared<Interpolate>(base, arg(2), std::move(stops));
    }
    if (op == "to-number" || op == "to-string" || op == "to-color" || op == "to-boolean") return arg(1);
    if (op == "rgb" || op == "rgba") {
        std::vector<ExpressionPtr> parts = rest(1);
        if (parts.size() >= 3) {
            const Context none{};
            const double r = evalNumber(parts[0], none, 0.0);
            const double g = evalNumber(parts[1], none, 0.0);
            const double b = evalNumber(parts[2], none, 0.0);
            const double a = parts.size() > 3 ? evalNumber(parts[3], none, 1.0) : 1.0;
            return Expression::constant(Value(Colour{std::clamp(r / 255.0, 0.0, 1.0), std::clamp(g / 255.0, 0.0, 1.0),
                                                     std::clamp(b / 255.0, 0.0, 1.0), std::clamp(a, 0.0, 1.0)}));
        }
        return Expression::constant(Value());
    }

    return Expression::constant(Value());
}

}

std::optional<double> Value::number() const {
    if (const auto* d = std::get_if<double>(&data_)) return *d;
    if (const auto* b = std::get_if<bool>(&data_)) return *b ? 1.0 : 0.0;
    if (const auto* s = std::get_if<std::string>(&data_)) return numberOf(*s);
    return std::nullopt;
}

std::optional<bool> Value::boolean() const {
    if (const auto* b = std::get_if<bool>(&data_)) return *b;
    return std::nullopt;
}

std::optional<std::string> Value::text() const {
    if (const auto* s = std::get_if<std::string>(&data_)) return *s;
    return std::nullopt;
}

std::optional<Colour> Value::colour() const {
    if (const auto* c = std::get_if<Colour>(&data_)) return *c;
    if (const auto* s = std::get_if<std::string>(&data_)) return parseColour(*s);
    return std::nullopt;
}

bool Value::truthy() const {
    if (const auto* b = std::get_if<bool>(&data_)) return *b;
    if (const auto* d = std::get_if<double>(&data_)) return *d != 0.0 && !std::isnan(*d);
    if (const auto* s = std::get_if<std::string>(&data_)) return !s->empty();
    if (const auto* l = std::get_if<ValueList>(&data_)) return !l->empty();
    if (std::get_if<Colour>(&data_) != nullptr) return true;
    return false;
}

bool Value::same(const Value& other) const {
    if (const auto* as = std::get_if<std::string>(&data_)) {
        const auto* bs = std::get_if<std::string>(&other.data_);
        return bs != nullptr && *as == *bs;
    }
    if (const auto* ab = std::get_if<bool>(&data_)) {
        const auto* bb = std::get_if<bool>(&other.data_);
        return bb != nullptr && *ab == *bb;
    }
    if (const auto* ad = std::get_if<double>(&data_)) {
        const auto* bd = std::get_if<double>(&other.data_);
        return bd != nullptr && *ad == *bd;
    }
    return data_.index() == 0 && other.data_.index() == 0;
}

std::optional<int> Value::order(const Value& other) const {
    const auto a = number();
    const auto b = other.number();
    if (a && b) return *a < *b ? -1 : (*a > *b ? 1 : 0);
    const auto as = text();
    const auto bs = other.text();
    if (as && bs) return as->compare(*bs) < 0 ? -1 : (*as == *bs ? 0 : 1);
    return std::nullopt;
}

ExpressionPtr Expression::parse(const json& node) { return parseNode(node); }

ExpressionPtr Expression::constant(Value value) { return std::make_shared<Constant>(std::move(value)); }

double evalNumber(const ExpressionPtr& expression, const Context& ctx, double fallback) {
    if (!expression) return fallback;
    const auto value = expression->eval(ctx).number();
    return value && std::isfinite(*value) ? *value : fallback;
}

Colour evalColour(const ExpressionPtr& expression, const Context& ctx, Colour fallback) {
    if (!expression) return fallback;
    const auto value = expression->eval(ctx).colour();
    return value ? *value : fallback;
}

std::vector<double> evalNumbers(const ExpressionPtr& expression, const Context& ctx) {
    std::vector<double> out;
    if (!expression) return out;
    const Value value = expression->eval(ctx);
    if (const ValueList* items = value.list()) {
        for (const Value& item : *items) {
            if (const auto number = item.number()) out.push_back(*number);
        }
    }
    return out;
}

bool evalFilter(const ExpressionPtr& expression, const Context& ctx) {
    if (!expression) return true;
    return expression->eval(ctx).truthy();
}

std::optional<Colour> parseColour(std::string_view text) {
    text = trim(text);
    if (text.empty()) return std::nullopt;

    if (text.front() == '#') {
        const std::string_view digits = text.substr(1);
        const auto nibble = [&](std::size_t i) { return hexDigit(digits[i]); };
        if (digits.size() == 3 || digits.size() == 4) {
            for (std::size_t i = 0; i < digits.size(); ++i) {
                if (nibble(i) < 0) return std::nullopt;
            }
            Colour out;
            out.r = nibble(0) * 17 / 255.0;
            out.g = nibble(1) * 17 / 255.0;
            out.b = nibble(2) * 17 / 255.0;
            out.a = digits.size() == 4 ? nibble(3) * 17 / 255.0 : 1.0;
            return out;
        }
        if (digits.size() == 6 || digits.size() == 8) {
            for (char c : digits) {
                if (hexDigit(c) < 0) return std::nullopt;
            }
            const auto byteAt = [&](std::size_t i) { return (nibble(i) * 16 + nibble(i + 1)) / 255.0; };
            Colour out;
            out.r = byteAt(0);
            out.g = byteAt(2);
            out.b = byteAt(4);
            out.a = digits.size() == 8 ? byteAt(6) : 1.0;
            return out;
        }
        return std::nullopt;
    }

    const std::size_t open = text.find('(');
    if (open == std::string_view::npos || text.back() != ')') return std::nullopt;
    const std::string function = lower(std::string(trim(text.substr(0, open))));
    const std::string_view body = text.substr(open + 1, text.size() - open - 2);
    const auto parts = split(body, ',');

    if (function == "rgb" || function == "rgba") {
        if (parts.size() < 3) return std::nullopt;
        const auto r = numberOf(parts[0]);
        const auto g = numberOf(parts[1]);
        const auto b = numberOf(parts[2]);
        if (!r || !g || !b) return std::nullopt;
        Colour out;
        out.r = std::clamp(parts[0].find('%') != std::string_view::npos ? *r : *r / 255.0, 0.0, 1.0);
        out.g = std::clamp(parts[1].find('%') != std::string_view::npos ? *g : *g / 255.0, 0.0, 1.0);
        out.b = std::clamp(parts[2].find('%') != std::string_view::npos ? *b : *b / 255.0, 0.0, 1.0);
        out.a = parts.size() > 3 ? std::clamp(numberOf(parts[3]).value_or(1.0), 0.0, 1.0) : 1.0;
        return out;
    }

    if (function == "hsl" || function == "hsla") {
        if (parts.size() < 3) return std::nullopt;
        const auto h = numberOf(parts[0]);
        const auto s = numberOf(parts[1]);
        const auto l = numberOf(parts[2]);
        if (!h || !s || !l) return std::nullopt;
        const double hue = std::fmod(std::fmod(*h, 360.0) + 360.0, 360.0) / 360.0;
        const double sat = std::clamp(*s, 0.0, 1.0);
        const double light = std::clamp(*l, 0.0, 1.0);
        Colour out;
        if (sat <= 0.0) {
            out.r = out.g = out.b = light;
        } else {
            const double q = light < 0.5 ? light * (1.0 + sat) : light + sat - light * sat;
            const double p = 2.0 * light - q;
            out.r = hueToChannel(p, q, hue + 1.0 / 3.0);
            out.g = hueToChannel(p, q, hue);
            out.b = hueToChannel(p, q, hue - 1.0 / 3.0);
        }
        out.a = parts.size() > 3 ? std::clamp(numberOf(parts[3]).value_or(1.0), 0.0, 1.0) : 1.0;
        return out;
    }

    return std::nullopt;
}

Colour StyleLayer::colourAt(const Context& ctx) const { return evalColour(colour, ctx, Colour{0, 0, 0, 1}); }

double StyleLayer::opacityAt(const Context& ctx) const { return std::clamp(evalNumber(opacity, ctx, 1.0), 0.0, 1.0); }

double StyleLayer::widthAt(const Context& ctx) const { return evalNumber(width, ctx, 1.0); }

double StyleLayer::gapWidthAt(const Context& ctx) const { return evalNumber(gapWidth, ctx, 0.0); }

std::vector<double> StyleLayer::dashesAt(const Context& ctx) const { return evalNumbers(dashes, ctx); }

namespace {

std::string trimmed(const std::string& text) {
    std::string out;
    bool space = false;
    for (const char c : text) {
        if (c == ' ' || c == '\t' || c == '\r') {
            space = !out.empty();
            continue;
        }
        if (space) out += ' ';
        space = false;
        out += c;
    }
    return out;
}

std::string propertyText(const Context& ctx, const std::string& key) {
    if (ctx.properties == nullptr) return {};
    const auto it = ctx.properties->find(key);
    if (it == ctx.properties->end()) return {};
    if (const auto text = it->second.text()) return *text;
    if (const auto number = it->second.number()) {
        const double n = *number;
        if (std::floor(n) == n && std::fabs(n) < 1e15) return std::to_string(static_cast<long long>(n));
        return std::to_string(n);
    }
    return {};
}

std::string fillTemplate(const std::string& pattern, const Context& ctx) {
    std::string out;
    for (std::size_t i = 0; i < pattern.size(); ++i) {
        if (pattern[i] == '{') {
            const std::size_t end = pattern.find('}', i + 1);
            if (end != std::string::npos) {
                out += propertyText(ctx, pattern.substr(i + 1, end - i - 1));
                i = end;
                continue;
            }
        }
        out += pattern[i];
    }
    return out;
}

}

std::string StyleLayer::textAt(const Context& ctx) const {
    std::string raw;
    if (!textTemplate.empty()) {
        raw = fillTemplate(textTemplate, ctx);
    } else if (textField) {
        const Value v = textField->eval(ctx);
        if (const auto text = v.text()) {
            raw = *text;
        } else if (const auto number = v.number()) {
            raw = std::to_string(static_cast<long long>(*number));
        }
    }
    std::string first;
    std::size_t start = 0;
    while (start <= raw.size()) {
        const std::size_t nl = raw.find('\n', start);
        const std::string line = trimmed(raw.substr(start, nl == std::string::npos ? std::string::npos : nl - start));
        if (!line.empty()) {
            first = line;
            break;
        }
        if (nl == std::string::npos) break;
        start = nl + 1;
    }
    return first;
}

double StyleLayer::textSizeAt(const Context& ctx) const { return evalNumber(textSize, ctx, 16.0); }

Colour StyleLayer::textColourAt(const Context& ctx) const { return evalColour(textColour, ctx, Colour{0, 0, 0, 1}); }

double StyleLayer::textOpacityAt(const Context& ctx) const {
    return std::clamp(evalNumber(textOpacity, ctx, 1.0), 0.0, 1.0);
}

Colour StyleLayer::haloColourAt(const Context& ctx) const { return evalColour(haloColour, ctx, Colour{0, 0, 0, 0}); }

double StyleLayer::haloWidthAt(const Context& ctx) const { return std::max(0.0, evalNumber(haloWidth, ctx, 0.0)); }

std::vector<std::string> VectorStyle::sourceLayers() const {
    std::set<std::string> seen;
    for (const auto& layer : layers) {
        if (!layer.sourceLayer.empty()) seen.insert(layer.sourceLayer);
    }
    return {seen.begin(), seen.end()};
}

std::optional<VectorStyle> parseStyle(std::string_view text, std::string& why) {
    const json root = json::parse(text, nullptr, false);
    if (root.is_discarded() || !root.is_object()) {
        why = "the style is not JSON";
        return std::nullopt;
    }
    if (!root.contains("layers") || !root.at("layers").is_array()) {
        why = "the style names no layers";
        return std::nullopt;
    }

    VectorStyle out;
    if (root.contains("name") && root.at("name").is_string()) out.name = root.at("name").get<std::string>();

    if (root.contains("sources") && root.at("sources").is_object()) {
        for (const auto& [id, source] : root.at("sources").items()) {
            if (!source.is_object()) continue;
            const auto type = source.find("type");
            if (type == source.end() || !type->is_string() || type->get<std::string>() != "vector") continue;
            out.sourceId = id;
            if (source.contains("tiles") && source.at("tiles").is_array()) {
                for (const auto& url : source.at("tiles")) {
                    if (url.is_string()) out.tiles.push_back(url.get<std::string>());
                }
            }
            if (source.contains("url") && source.at("url").is_string()) {
                out.sourceUrl = source.at("url").get<std::string>();
            }
            if (source.contains("minzoom") && source.at("minzoom").is_number()) {
                out.sourceMinZoom = source.at("minzoom").get<int>();
            }
            if (source.contains("maxzoom") && source.at("maxzoom").is_number()) {
                out.sourceMaxZoom = source.at("maxzoom").get<int>();
            }
            if (source.contains("attribution") && source.at("attribution").is_string()) {
                out.attribution = source.at("attribution").get<std::string>();
            }
            break;
        }
    }
    if (out.sourceId.empty()) {
        why = "the style has no vector source";
        return std::nullopt;
    }

    const json empty = json::object();
    for (const auto& node : root.at("layers")) {
        if (!node.is_object()) continue;
        const auto typeIt = node.find("type");
        if (typeIt == node.end() || !typeIt->is_string()) continue;
        const std::string type = typeIt->get<std::string>();

        const json& paint = node.contains("paint") ? node.at("paint") : empty;
        const json& layout = node.contains("layout") ? node.at("layout") : empty;
        if (layout.is_object() && layout.contains("visibility") && layout.at("visibility").is_string() &&
            layout.at("visibility").get<std::string>() == "none") {
            continue;
        }

        const auto find = [](const json& where, const char* key) -> const json* {
            if (!where.is_object()) return nullptr;
            const auto it = where.find(key);
            return it == where.end() ? nullptr : &*it;
        };

        if (type == "background") {
            if (const json* value = find(paint, "background-color")) {
                const Context none{};
                out.background = evalColour(parseNode(*value), none, Colour{0, 0, 0, 1});
            }
            continue;
        }
        if (type != "fill" && type != "line" && type != "symbol") continue;
        if (type == "symbol") {
            const json* placement = find(layout, "symbol-placement");
            const bool onLine = placement != nullptr && placement->is_string() &&
                                (placement->get<std::string>() == "line" || placement->get<std::string>() == "line-center");
            const json* field = find(layout, "text-field");
            if (!onLine || field == nullptr) continue;
        }

        StyleLayer layer;
        layer.type = type == "line" ? LayerType::Line : type == "symbol" ? LayerType::Symbol : LayerType::Fill;
        if (node.contains("id") && node.at("id").is_string()) layer.id = node.at("id").get<std::string>();
        if (node.contains("source-layer") && node.at("source-layer").is_string()) {
            layer.sourceLayer = node.at("source-layer").get<std::string>();
        }
        if (node.contains("minzoom") && node.at("minzoom").is_number()) layer.minZoom = node.at("minzoom").get<int>();
        if (node.contains("maxzoom") && node.at("maxzoom").is_number()) layer.maxZoom = node.at("maxzoom").get<int>();
        if (node.contains("filter")) layer.filter = parseNode(node.at("filter"));

        if (layer.type == LayerType::Symbol) {
            layer.linePlacement = true;
            const json* field = find(layout, "text-field");
            if (field->is_string()) {
                layer.textTemplate = field->get<std::string>();
                if (layer.textTemplate.find('{') == std::string::npos) {
                    layer.textField = Expression::constant(Value(layer.textTemplate));
                    layer.textTemplate.clear();
                }
            } else {
                layer.textField = parseNode(*field);
            }
            if (const json* value = find(layout, "text-size")) layer.textSize = parseNode(*value);
            if (const json* value = find(paint, "text-color")) layer.textColour = parseNode(*value);
            if (const json* value = find(paint, "text-opacity")) layer.textOpacity = parseNode(*value);
            if (const json* value = find(paint, "text-halo-color")) layer.haloColour = parseNode(*value);
            if (const json* value = find(paint, "text-halo-width")) layer.haloWidth = parseNode(*value);
            out.layers.push_back(std::move(layer));
            continue;
        }

        const char* colourKey = layer.type == LayerType::Line ? "line-color" : "fill-color";
        if (const json* value = find(paint, colourKey)) layer.colour = parseNode(*value);
        const char* opacityKey = layer.type == LayerType::Line ? "line-opacity" : "fill-opacity";
        if (const json* value = find(paint, opacityKey)) layer.opacity = parseNode(*value);

        if (layer.type == LayerType::Line) {
            if (const json* value = find(paint, "line-width")) layer.width = parseNode(*value);
            if (const json* value = find(paint, "line-gap-width")) layer.gapWidth = parseNode(*value);
            if (const json* value = find(paint, "line-dasharray")) layer.dashes = parseNode(*value);
            if (const json* value = find(layout, "line-cap"); value != nullptr && value->is_string()) {
                const std::string text2 = value->get<std::string>();
                layer.cap = text2 == "round" ? LineCap::Round : text2 == "square" ? LineCap::Square : LineCap::Butt;
            }
            if (const json* value = find(layout, "line-join"); value != nullptr && value->is_string()) {
                const std::string text2 = value->get<std::string>();
                layer.join = text2 == "round" ? LineJoin::Round : text2 == "bevel" ? LineJoin::Bevel : LineJoin::Miter;
            }
        } else {
            if (const json* value = find(paint, "fill-outline-color")) layer.outline = parseNode(*value);
            if (const json* value = find(paint, "fill-antialias"); value != nullptr && value->is_boolean()) {
                layer.antialias = value->get<bool>();
            }
        }

        out.layers.push_back(std::move(layer));
    }

    if (out.layers.empty() && !out.background) {
        why = "the style draws nothing this renderer can paint";
        return std::nullopt;
    }
    return out;
}

std::optional<VectorStyle> loadStyle(const std::string& path, std::string& why) {
    std::ifstream in(path, std::ios::binary);
    if (!in) {
        why = "\"" + path + "\" cannot be read";
        return std::nullopt;
    }
    std::ostringstream text;
    text << in.rdbuf();
    return parseStyle(text.str(), why);
}

}
