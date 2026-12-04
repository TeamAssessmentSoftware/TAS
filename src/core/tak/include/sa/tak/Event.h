#pragma once

#include <cstdint>
#include <initializer_list>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sa::tak {

inline constexpr double kUnknown = 9999999.0;

struct Attr {
    std::string name;
    std::string value;
};

struct Node {
    std::string name;
    std::vector<Attr> attrs;
    std::vector<Node> children;
    std::string text;

    Node() = default;
    explicit Node(std::string elementName) : name(std::move(elementName)) {}
    Node(std::string elementName, std::initializer_list<std::pair<std::string_view, std::string_view>> attributes);

    const std::string* attr(std::string_view key) const;
    std::string attrOr(std::string_view key, std::string_view fallback = {}) const;
    bool hasAttr(std::string_view key) const;
    void setAttr(std::string_view key, std::string_view value);
    bool removeAttr(std::string_view key);

    Node* child(std::string_view childName);
    const Node* child(std::string_view childName) const;
    const Node* find(std::initializer_list<std::string_view> path) const;
    std::vector<const Node*> all(std::string_view childName) const;
    std::size_t count(std::string_view childName) const;
    Node& add(Node node);
    Node& addNew(std::string childName, std::initializer_list<std::pair<std::string_view, std::string_view>> attributes = {});
    std::size_t remove(std::string_view childName);

    void appendXml(std::string& out) const;
    std::string xml() const;
};

std::optional<Node> parseXml(std::string_view xml);

void escapeXml(std::string& out, std::string_view text, bool attribute);

std::string formatFloat(double value);
std::string formatTime(std::int64_t epochMs);
std::optional<std::int64_t> parseTime(std::string_view text);

struct Point {
    double lat = 0.0;
    double lon = 0.0;
    double hae = kUnknown;
    double ce = kUnknown;
    double le = kUnknown;
};

struct Event {
    std::string version = "2.0";
    std::string uid;
    std::string type;
    std::string how;
    std::string access;
    std::string qos;
    std::string opex;
    std::string caveat;
    std::string releasable;
    std::int64_t time = 0;
    std::int64_t start = 0;
    std::int64_t stale = 0;
    Point point;
    std::vector<Attr> extra;
    Node detail{"detail"};

    void normalize(std::int64_t nowMs);

    const Node* d(std::initializer_list<std::string_view> path) const { return detail.find(path); }
    std::string callsign() const;
    std::string endpoint() const;

    std::string xml() const;
};

Event makeEvent(std::string uid, std::string type, std::string how, std::int64_t nowMs, std::int64_t staleAfterMs);

std::optional<Event> eventFromNode(const Node& node, std::int64_t nowMs);
std::optional<Event> parseEvent(std::string_view xml, std::int64_t nowMs);

std::string newUid();

}
