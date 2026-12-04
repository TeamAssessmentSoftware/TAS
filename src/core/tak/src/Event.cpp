#include "sa/tak/Event.h"

#include <tinyxml2.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <random>
#include "sa/js/Number.h"

namespace sa::tak {
namespace {

bool isSpace(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

bool allSpace(std::string_view s) {
    return std::all_of(s.begin(), s.end(), isSpace);
}

Node fromElement(const tinyxml2::XMLElement& element) {
    Node node(element.Name());
    for (const tinyxml2::XMLAttribute* a = element.FirstAttribute(); a != nullptr; a = a->Next()) {
        node.attrs.push_back(Attr{a->Name(), a->Value()});
    }
    for (const tinyxml2::XMLNode* child = element.FirstChild(); child != nullptr; child = child->NextSibling()) {
        if (const tinyxml2::XMLElement* e = child->ToElement()) {
            node.children.push_back(fromElement(*e));
        } else if (const tinyxml2::XMLText* t = child->ToText()) {
            const char* value = t->Value();
            if (value != nullptr && !allSpace(value)) {
                node.text += value;
            }
        }
    }
    return node;
}

bool validUtf8At(std::string_view s, std::size_t i, std::size_t& width) {
    const auto c = static_cast<unsigned char>(s[i]);
    if (c < 0x80) {
        width = 1;
        return true;
    }
    std::size_t need = 0;
    if ((c & 0xe0) == 0xc0 && c >= 0xc2) {
        need = 1;
    } else if ((c & 0xf0) == 0xe0) {
        need = 2;
    } else if ((c & 0xf8) == 0xf0 && c <= 0xf4) {
        need = 3;
    } else {
        return false;
    }
    if (i + need >= s.size()) {
        return false;
    }
    for (std::size_t k = 1; k <= need; ++k) {
        if ((static_cast<unsigned char>(s[i + k]) & 0xc0) != 0x80) {
            return false;
        }
    }
    width = need + 1;
    return true;
}

std::int64_t daysFromCivil(std::int64_t y, unsigned m, unsigned d) {
    y -= m <= 2 ? 1 : 0;
    const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
    const auto yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<std::int64_t>(doe) - 719468;
}

void civilFromDays(std::int64_t z, std::int64_t& y, unsigned& m, unsigned& d) {
    z += 719468;
    const std::int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const auto doe = static_cast<unsigned>(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    y = static_cast<std::int64_t>(yoe) + era * 400;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    d = doy - (153 * mp + 2) / 5 + 1;
    m = mp < 10 ? mp + 3 : mp - 9;
    y += m <= 2 ? 1 : 0;
}

bool digits(std::string_view s, std::size_t at, std::size_t n, int& out) {
    if (at + n > s.size()) {
        return false;
    }
    int v = 0;
    for (std::size_t i = at; i < at + n; ++i) {
        if (s[i] < '0' || s[i] > '9') {
            return false;
        }
        v = v * 10 + (s[i] - '0');
    }
    out = v;
    return true;
}

double parseDouble(std::string_view s, double fallback) {
    while (!s.empty() && isSpace(s.front())) s.remove_prefix(1);
    while (!s.empty() && isSpace(s.back())) s.remove_suffix(1);
    if (!s.empty() && s.front() == '+') s.remove_prefix(1);
    double v = 0.0;
    const auto [ptr, ec] = sa::js::decimalFromChars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc() || ptr != s.data() + s.size() || !std::isfinite(v)) {
        return fallback;
    }
    return v;
}

}

Node::Node(std::string elementName, std::initializer_list<std::pair<std::string_view, std::string_view>> attributes)
    : name(std::move(elementName)) {
    for (const auto& [k, v] : attributes) {
        attrs.push_back(Attr{std::string(k), std::string(v)});
    }
}

const std::string* Node::attr(std::string_view key) const {
    for (const Attr& a : attrs) {
        if (a.name == key) {
            return &a.value;
        }
    }
    return nullptr;
}

std::string Node::attrOr(std::string_view key, std::string_view fallback) const {
    const std::string* v = attr(key);
    return v != nullptr ? *v : std::string(fallback);
}

bool Node::hasAttr(std::string_view key) const { return attr(key) != nullptr; }

void Node::setAttr(std::string_view key, std::string_view value) {
    for (Attr& a : attrs) {
        if (a.name == key) {
            a.value = value;
            return;
        }
    }
    attrs.push_back(Attr{std::string(key), std::string(value)});
}

bool Node::removeAttr(std::string_view key) {
    const auto it = std::find_if(attrs.begin(), attrs.end(), [&](const Attr& a) { return a.name == key; });
    if (it == attrs.end()) {
        return false;
    }
    attrs.erase(it);
    return true;
}

Node* Node::child(std::string_view childName) {
    for (Node& c : children) {
        if (c.name == childName) {
            return &c;
        }
    }
    return nullptr;
}

const Node* Node::child(std::string_view childName) const {
    for (const Node& c : children) {
        if (c.name == childName) {
            return &c;
        }
    }
    return nullptr;
}

const Node* Node::find(std::initializer_list<std::string_view> path) const {
    const Node* at = this;
    for (std::string_view step : path) {
        at = at->child(step);
        if (at == nullptr) {
            return nullptr;
        }
    }
    return at;
}

std::vector<const Node*> Node::all(std::string_view childName) const {
    std::vector<const Node*> out;
    for (const Node& c : children) {
        if (c.name == childName) {
            out.push_back(&c);
        }
    }
    return out;
}

std::size_t Node::count(std::string_view childName) const {
    return static_cast<std::size_t>(
        std::count_if(children.begin(), children.end(), [&](const Node& c) { return c.name == childName; }));
}

Node& Node::add(Node node) {
    children.push_back(std::move(node));
    return children.back();
}

Node& Node::addNew(std::string childName, std::initializer_list<std::pair<std::string_view, std::string_view>> attributes) {
    return add(Node(std::move(childName), attributes));
}

std::size_t Node::remove(std::string_view childName) {
    const auto before = children.size();
    children.erase(std::remove_if(children.begin(), children.end(), [&](const Node& c) { return c.name == childName; }),
                   children.end());
    return before - children.size();
}

void Node::appendXml(std::string& out) const {
    out += '<';
    out += name;
    for (const Attr& a : attrs) {
        out += ' ';
        out += a.name;
        out += "=\"";
        escapeXml(out, a.value, true);
        out += '"';
    }
    if (children.empty() && text.empty()) {
        out += "/>";
        return;
    }
    out += '>';
    escapeXml(out, text, false);
    for (const Node& c : children) {
        c.appendXml(out);
    }
    out += "</";
    out += name;
    out += '>';
}

std::string Node::xml() const {
    std::string out;
    appendXml(out);
    return out;
}

std::optional<Node> parseXml(std::string_view xml) {
    tinyxml2::XMLDocument doc(true, tinyxml2::PRESERVE_WHITESPACE);
    if (doc.Parse(xml.data(), xml.size()) != tinyxml2::XML_SUCCESS) {
        return std::nullopt;
    }
    const tinyxml2::XMLElement* root = doc.RootElement();
    if (root == nullptr) {
        return std::nullopt;
    }
    return fromElement(*root);
}

void escapeXml(std::string& out, std::string_view text, bool attribute) {
    for (std::size_t i = 0; i < text.size();) {
        const char c = text[i];
        std::size_t width = 1;
        if (!validUtf8At(text, i, width)) {
            out += "\xEF\xBF\xBD";
            ++i;
            continue;
        }
        if (width > 1) {
            out.append(text.substr(i, width));
            i += width;
            continue;
        }
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"':
                if (attribute) {
                    out += "&quot;";
                } else {
                    out += c;
                }
                break;
            case '\n':
                if (attribute) {
                    out += "&#10;";
                } else {
                    out += c;
                }
                break;
            case '\r': out += "&#13;"; break;
            case '\t':
                if (attribute) {
                    out += "&#9;";
                } else {
                    out += c;
                }
                break;
            default:
                if (static_cast<unsigned char>(c) < 0x20) {
                    out += "\xEF\xBF\xBD";
                } else {
                    out += c;
                }
                break;
        }
        ++i;
    }
}

std::string formatFloat(double value) {
    if (!std::isfinite(value)) {
        return "0.0";
    }
    std::array<char, 64> buffer{};
    if (value == std::trunc(value) && value < 1e15 && value > -1e15) {
        const auto [ptr, ec] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value, std::chars_format::fixed, 1);
        return ec == std::errc() ? std::string(buffer.data(), ptr) : std::string("0.0");
    }
    const auto [ptr, ec] = std::to_chars(buffer.data(), buffer.data() + buffer.size(), value, std::chars_format::fixed);
    return ec == std::errc() ? std::string(buffer.data(), ptr) : std::string("0.0");
}

std::string formatTime(std::int64_t epochMs) {
    const std::int64_t days = (epochMs >= 0 ? epochMs : epochMs - 86399999) / 86400000;
    const std::int64_t msOfDay = epochMs - days * 86400000;
    std::int64_t y = 0;
    unsigned m = 0;
    unsigned d = 0;
    civilFromDays(days, y, m, d);
    const auto h = static_cast<int>(msOfDay / 3600000);
    const auto mi = static_cast<int>(msOfDay / 60000 % 60);
    const auto s = static_cast<int>(msOfDay / 1000 % 60);
    const auto ms = static_cast<int>(msOfDay % 1000);
    std::array<char, 40> buffer{};
    const int n = std::snprintf(buffer.data(), buffer.size(), "%04lld-%02u-%02uT%02d:%02d:%02d.%03dZ",
                                static_cast<long long>(y), m, d, h, mi, s, ms);
    return std::string(buffer.data(), static_cast<std::size_t>(n > 0 ? n : 0));
}

std::optional<std::int64_t> parseTime(std::string_view text) {
    while (!text.empty() && isSpace(text.front())) text.remove_prefix(1);
    while (!text.empty() && isSpace(text.back())) text.remove_suffix(1);
    int y = 0;
    int mo = 0;
    int d = 0;
    int h = 0;
    int mi = 0;
    int s = 0;
    if (!digits(text, 0, 4, y) || text.size() < 16 || text[4] != '-' || !digits(text, 5, 2, mo) || text[7] != '-' ||
        !digits(text, 8, 2, d) || (text[10] != 'T' && text[10] != ' ') || !digits(text, 11, 2, h) || text[13] != ':' ||
        !digits(text, 14, 2, mi)) {
        return std::nullopt;
    }
    std::size_t at = 16;
    if (at < text.size() && text[at] == ':') {
        if (!digits(text, at + 1, 2, s)) {
            return std::nullopt;
        }
        at += 3;
    }
    std::int64_t frac = 0;
    if (at < text.size() && (text[at] == '.' || text[at] == ',')) {
        ++at;
        std::int64_t scale = 100;
        bool any = false;
        while (at < text.size() && text[at] >= '0' && text[at] <= '9') {
            frac += (text[at] - '0') * scale;
            scale /= 10;
            ++at;
            any = true;
        }
        if (!any) {
            return std::nullopt;
        }
    }
    std::int64_t offsetMin = 0;
    if (at < text.size()) {
        const char z = text[at];
        if (z == 'Z' || z == 'z') {
            ++at;
        } else if (z == '+' || z == '-') {
            int oh = 0;
            int om = 0;
            if (!digits(text, at + 1, 2, oh)) {
                return std::nullopt;
            }
            std::size_t next = at + 3;
            if (next < text.size() && text[next] == ':') {
                ++next;
            }
            if (next < text.size()) {
                if (!digits(text, next, 2, om)) {
                    return std::nullopt;
                }
                next += 2;
            }
            offsetMin = (oh * 60 + om) * (z == '-' ? -1 : 1);
            at = next;
        }
    }
    if (at != text.size() || mo < 1 || mo > 12 || d < 1 || d > 31 || h > 23 || mi > 59 || s > 60) {
        return std::nullopt;
    }
    const std::int64_t days = daysFromCivil(y, static_cast<unsigned>(mo), static_cast<unsigned>(d));
    return ((days * 24 + h) * 60 + mi - offsetMin) * 60000 + static_cast<std::int64_t>(s) * 1000 + frac;
}

void Event::normalize(std::int64_t nowMs) {
    if (version.empty()) {
        version = "2.0";
    }
    if (detail.name.empty()) {
        detail.name = "detail";
    }
    if (time == 0) {
        time = start != 0 ? start : nowMs;
    }
    if (start == 0) {
        start = time;
    }
    if (stale == 0) {
        stale = start + 120000;
    }
}

std::string Event::callsign() const {
    const Node* contact = detail.child("contact");
    return contact != nullptr ? contact->attrOr("callsign") : std::string();
}

std::string Event::endpoint() const {
    const Node* contact = detail.child("contact");
    return contact != nullptr ? contact->attrOr("endpoint") : std::string();
}

std::string Event::xml() const {
    std::string out;
    out.reserve(512);
    const auto attr = [&out](std::string_view name, std::string_view value) {
        out += ' ';
        out += name;
        out += "=\"";
        escapeXml(out, value, true);
        out += '"';
    };
    out += "<event";
    attr("version", version.empty() ? std::string_view("2.0") : std::string_view(version));
    attr("uid", uid);
    attr("type", type);
    attr("how", how);
    attr("time", formatTime(time));
    attr("start", formatTime(start));
    attr("stale", formatTime(stale));
    if (!access.empty()) attr("access", access);
    if (!qos.empty()) attr("qos", qos);
    if (!opex.empty()) attr("opex", opex);
    if (!caveat.empty()) attr("caveat", caveat);
    if (!releasable.empty()) attr("releasableTo", releasable);
    for (const Attr& a : extra) {
        attr(a.name, a.value);
    }
    out += "><point";
    attr("lat", formatFloat(point.lat));
    attr("lon", formatFloat(point.lon));
    attr("hae", formatFloat(point.hae));
    attr("ce", formatFloat(point.ce));
    attr("le", formatFloat(point.le));
    out += "/>";
    if (!detail.children.empty() || !detail.text.empty() || !detail.attrs.empty()) {
        Node d = detail;
        d.name = "detail";
        d.appendXml(out);
    } else {
        out += "<detail/>";
    }
    out += "</event>";
    return out;
}

Event makeEvent(std::string uid, std::string type, std::string how, std::int64_t nowMs, std::int64_t staleAfterMs) {
    Event e;
    e.uid = std::move(uid);
    e.type = std::move(type);
    e.how = std::move(how);
    e.time = nowMs;
    e.start = nowMs;
    e.stale = nowMs + staleAfterMs;
    return e;
}

std::optional<Event> eventFromNode(const Node& node, std::int64_t nowMs) {
    if (node.name != "event") {
        return std::nullopt;
    }
    Event e;
    for (const Attr& a : node.attrs) {
        if (a.name == "version") e.version = a.value;
        else if (a.name == "uid") e.uid = a.value;
        else if (a.name == "type") e.type = a.value;
        else if (a.name == "how") e.how = a.value;
        else if (a.name == "access") e.access = a.value;
        else if (a.name == "qos") e.qos = a.value;
        else if (a.name == "opex") e.opex = a.value;
        else if (a.name == "caveat") e.caveat = a.value;
        else if (a.name == "releasableTo") e.releasable = a.value;
        else if (a.name == "time") e.time = parseTime(a.value).value_or(0);
        else if (a.name == "start") e.start = parseTime(a.value).value_or(0);
        else if (a.name == "stale") e.stale = parseTime(a.value).value_or(0);
        else e.extra.push_back(a);
    }
    if (e.uid.empty() || e.type.empty()) {
        return std::nullopt;
    }
    for (const Node& c : node.children) {
        if (c.name == "point") {
            e.point.lat = parseDouble(c.attrOr("lat"), 0.0);
            e.point.lon = parseDouble(c.attrOr("lon"), 0.0);
            e.point.hae = parseDouble(c.attrOr("hae"), kUnknown);
            e.point.ce = parseDouble(c.attrOr("ce"), kUnknown);
            e.point.le = parseDouble(c.attrOr("le"), kUnknown);
        } else if (c.name == "detail") {
            e.detail = c;
        }
    }
    e.normalize(nowMs);
    return e;
}

std::optional<Event> parseEvent(std::string_view xml, std::int64_t nowMs) {
    const std::optional<Node> node = parseXml(xml);
    if (!node) {
        return std::nullopt;
    }
    return eventFromNode(*node, nowMs);
}

std::string newUid() {
    static thread_local std::mt19937_64 rng{std::random_device{}()};
    std::uniform_int_distribution<std::uint64_t> dist;
    const std::uint64_t a = dist(rng);
    const std::uint64_t b = dist(rng);
    std::array<char, 40> buffer{};
    const int n = std::snprintf(buffer.data(), buffer.size(), "%08x-%04x-4%03x-%04x-%012llx",
                                static_cast<unsigned>(a >> 32), static_cast<unsigned>((a >> 16) & 0xffff),
                                static_cast<unsigned>(a & 0x0fff), static_cast<unsigned>(((b >> 48) & 0x3fff) | 0x8000),
                                static_cast<unsigned long long>(b & 0xffffffffffffULL));
    return std::string(buffer.data(), static_cast<std::size_t>(n > 0 ? n : 0));
}

}
