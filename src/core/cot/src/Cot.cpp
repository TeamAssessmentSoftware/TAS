#include "sa/cot/Cot.h"

#include <tinyxml2.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <random>
#include <regex>
#include <vector>

#include "sa/js/Number.h"

namespace sa::cot {
namespace {

constexpr unsigned char kMagic = 0xbf;

bool startsWith(std::string_view s, std::string_view prefix) { return s.substr(0, prefix.size()) == prefix; }

std::string trim(std::string_view s) {
    const auto isSpace = [](char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v'; };
    std::size_t a = 0;
    std::size_t b = s.size();
    while (a < b && isSpace(s[a])) {
        ++a;
    }
    while (b > a && isSpace(s[b - 1])) {
        --b;
    }
    return std::string(s.substr(a, b - a));
}

std::optional<double> parseFloatJs(std::string_view raw) {
    std::size_t i = 0;
    while (i < raw.size() && (raw[i] == ' ' || raw[i] == '\t' || raw[i] == '\n' || raw[i] == '\r' || raw[i] == '\f' ||
                              raw[i] == '\v')) {
        ++i;
    }
    const std::size_t start = i;
    if (i < raw.size() && (raw[i] == '+' || raw[i] == '-')) {
        ++i;
    }
    const std::size_t digitsFrom = i;
    while (i < raw.size() && raw[i] >= '0' && raw[i] <= '9') {
        ++i;
    }
    bool any = i > digitsFrom;
    if (i < raw.size() && raw[i] == '.') {
        std::size_t j = i + 1;
        while (j < raw.size() && raw[j] >= '0' && raw[j] <= '9') {
            ++j;
        }
        any = any || j > i + 1;
        i = j;
    }
    if (!any) {
        return std::nullopt;
    }
    if (i < raw.size() && (raw[i] == 'e' || raw[i] == 'E')) {
        std::size_t j = i + 1;
        if (j < raw.size() && (raw[j] == '+' || raw[j] == '-')) {
            ++j;
        }
        const std::size_t expFrom = j;
        while (j < raw.size() && raw[j] >= '0' && raw[j] <= '9') {
            ++j;
        }
        if (j > expFrom) {
            i = j;
        }
    }
    std::string text(raw.substr(start, i - start));
    if (!text.empty() && text[0] == '+') {
        text.erase(0, 1);
    }
    double value = 0.0;
    const auto result = sa::js::decimalFromChars(text.data(), text.data() + text.size(), value);
    if (result.ec != std::errc() || !std::isfinite(value)) {
        return std::nullopt;
    }
    return value;
}

double numAttr(const tinyxml2::XMLElement* e, const char* name) {
    const char* raw = e != nullptr ? e->Attribute(name) : nullptr;
    return raw != nullptr ? parseFloatJs(raw).value_or(0.0) : 0.0;
}

std::string attr(const tinyxml2::XMLElement* e, const char* name) {
    const char* raw = e != nullptr ? e->Attribute(name) : nullptr;
    return raw != nullptr ? std::string(raw) : std::string();
}

std::optional<std::string> optAttr(const tinyxml2::XMLElement* e, const char* name) {
    const char* raw = e != nullptr ? e->Attribute(name) : nullptr;
    return raw != nullptr ? std::optional<std::string>(raw) : std::nullopt;
}

std::optional<double> numOpt(const tinyxml2::XMLElement* e, const char* name) {
    const char* raw = e != nullptr ? e->Attribute(name) : nullptr;
    return raw != nullptr ? parseFloatJs(raw) : std::nullopt;
}

std::string directText(const tinyxml2::XMLElement* e) {
    std::string out;
    for (const tinyxml2::XMLNode* n = e->FirstChild(); n != nullptr; n = n->NextSibling()) {
        if (const tinyxml2::XMLText* t = n->ToText()) {
            out += t->Value();
        }
    }
    return out;
}

bool truthyNode(const tinyxml2::XMLElement* e) {
    if (e == nullptr) {
        return false;
    }
    return e->FirstAttribute() != nullptr || e->FirstChildElement() != nullptr || !trim(directText(e)).empty();
}

std::string textOf(const tinyxml2::XMLElement* e) { return e == nullptr ? std::string() : trim(directText(e)); }

struct Sord {
    std::optional<double> schema;
    std::optional<double> thermal;
    std::optional<double> reid;
    std::optional<double> composite;
    std::optional<Thresholds> thresholds;
    std::optional<SordSource> source;
    std::optional<SordMission> mission;
    std::optional<std::string> tier;
    std::optional<SordMedia> media;
};

struct DetailParsed {
    std::string remarks;
    std::optional<std::string> colorArgb;
    std::string callsign;
    bool chat = false;
    std::string chatSender;
    std::string chatRoom;
    std::string chatId;
    std::string chatSenderUid;
    std::optional<Sord> sord;
    std::string endpoint;
    std::string takvPlatform;
    std::optional<double> courseDeg;
    std::vector<std::pair<double, double>> points;
    std::optional<std::string> strokeArgb;
    std::optional<std::string> fillArgb;
    std::optional<double> strokeWeight;
    std::optional<double> radius;
    std::string deleteTarget;
};

Sord parseSord(const tinyxml2::XMLElement* node) {
    Sord s;
    s.schema = numOpt(node, "schema");
    for (const tinyxml2::XMLElement* score = node->FirstChildElement("score"); score != nullptr;
         score = score->NextSiblingElement("score")) {
        std::string type = attr(score, "type");
        std::transform(type.begin(), type.end(), type.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (type == "thermal") {
            s.thermal = numOpt(score, "value");
        } else if (type == "reid") {
            s.reid = numOpt(score, "value");
        } else if (type == "composite") {
            s.composite = numOpt(score, "value");
        }
    }
    const auto child = [&](const char* name) {
        const tinyxml2::XMLElement* e = node->FirstChildElement(name);
        return truthyNode(e) ? e : nullptr;
    };
    if (const auto* t = child("thresholds")) {
        s.thresholds = Thresholds{numOpt(t, "autoalert"), numOpt(t, "review")};
    }
    if (const auto* src = child("source")) {
        s.source = SordSource{attr(src, "sensor"), attr(src, "mode"), numOpt(src, "altitude_agl_m")};
    }
    if (const auto* m = child("mission")) {
        s.mission = SordMission{attr(m, "id"), attr(m, "op")};
    }
    if (const auto* t = child("tier")) {
        s.tier = attr(t, "value");
    }
    if (const auto* m = child("media")) {
        s.media = SordMedia{attr(m, "type"), attr(m, "url"), numOpt(m, "bytes")};
    }
    return s;
}

DetailParsed parseDetail(const tinyxml2::XMLElement* detail) {
    DetailParsed d;
    if (detail == nullptr) {
        return d;
    }
    d.remarks = textOf(detail->FirstChildElement("remarks"));
    d.colorArgb = optAttr(detail->FirstChildElement("color"), "argb");
    if (!d.colorArgb) {
        d.colorArgb = optAttr(detail->FirstChildElement("color"), "value");
    }
    d.callsign = attr(detail->FirstChildElement("contact"), "callsign");
    d.endpoint = attr(detail->FirstChildElement("contact"), "endpoint");
    d.takvPlatform = attr(detail->FirstChildElement("takv"), "platform");
    d.courseDeg = numOpt(detail->FirstChildElement("track"), "course");
    std::string linkUid;
    for (const tinyxml2::XMLElement* link = detail->FirstChildElement("link"); link != nullptr;
         link = link->NextSiblingElement("link")) {
        const char* point = link->Attribute("point");
        if (point != nullptr) {
            const std::string_view p(point);
            const std::size_t comma = p.find(',');
            if (comma != std::string_view::npos) {
                const std::size_t next = p.find(',', comma + 1);
                const auto lat = parseFloatJs(trim(p.substr(0, comma)));
                const auto lon = parseFloatJs(trim(p.substr(comma + 1, next == std::string_view::npos ? std::string_view::npos : next - comma - 1)));
                if (lat && lon) {
                    d.points.emplace_back(*lat, *lon);
                }
            }
        } else if (attr(link, "relation") == "none") {
            d.deleteTarget = attr(link, "uid");
        } else if (linkUid.empty()) {
            linkUid = attr(link, "uid");
        }
    }
    d.strokeArgb = optAttr(detail->FirstChildElement("strokeColor"), "value");
    d.fillArgb = optAttr(detail->FirstChildElement("fillColor"), "value");
    d.strokeWeight = numOpt(detail->FirstChildElement("strokeWeight"), "value");
    if (const tinyxml2::XMLElement* shape = detail->FirstChildElement("shape"); shape != nullptr) {
        if (const tinyxml2::XMLElement* ellipse = shape->FirstChildElement("ellipse"); ellipse != nullptr) {
            const double r = std::max(numOpt(ellipse, "major").value_or(0.0), numOpt(ellipse, "minor").value_or(0.0));
            if (r > 0.0) {
                d.radius = r;
            }
        }
    }
    const tinyxml2::XMLElement* chat = detail->FirstChildElement("__chat");
    if (truthyNode(chat)) {
        d.chat = true;
        d.chatSender = attr(chat, "senderCallsign");
        d.chatRoom = optAttr(chat, "chatroom").value_or("All Chat Rooms");
        d.chatId = attr(chat, "id");
        d.chatSenderUid = attr(chat->FirstChildElement("chatgrp"), "uid0");
        if (d.chatSenderUid.empty()) {
            d.chatSenderUid = linkUid;
        }
    }
    const tinyxml2::XMLElement* sord = detail->FirstChildElement("sord");
    if (sord != nullptr && (sord->FirstAttribute() != nullptr || sord->FirstChildElement() != nullptr)) {
        d.sord = parseSord(sord);
    }
    return d;
}

DetailParsed parseDetailFragment(std::string_view xml) {
    if (trim(xml).empty()) {
        return {};
    }
    std::string wrapped = "<detail>";
    wrapped += xml;
    wrapped += "</detail>";
    tinyxml2::XMLDocument doc;
    if (doc.Parse(wrapped.c_str(), wrapped.size()) != tinyxml2::XML_SUCCESS) {
        return {};
    }
    return parseDetail(doc.FirstChildElement("detail"));
}

struct Parts {
    std::string type;
    std::string uid;
    double sendTimeMs = 0.0;
    double staleTimeMs = 0.0;
    std::string staleIso;
    std::string how;
    double lat = 0.0;
    double lon = 0.0;
    double hae = 0.0;
    std::string callsign;
    std::string endpoint;
    std::string takvPlatform;
    std::optional<double> courseDeg;
    DetailParsed detail;
};

std::optional<Parts> decodeCotXml(std::string_view xml) {
    if (trim(xml).empty()) {
        return std::nullopt;
    }
    tinyxml2::XMLDocument doc;
    if (doc.Parse(xml.data(), xml.size()) != tinyxml2::XML_SUCCESS) {
        return std::nullopt;
    }
    const tinyxml2::XMLElement* event = doc.FirstChildElement("event");
    if (event == nullptr || (event->FirstAttribute() == nullptr && event->FirstChildElement() == nullptr)) {
        return std::nullopt;
    }
    const tinyxml2::XMLElement* point = event->FirstChildElement("point");
    if (!truthyNode(point)) {
        return std::nullopt;
    }
    Parts p;
    p.type = attr(event, "type");
    p.uid = attr(event, "uid");
    p.sendTimeMs = static_cast<double>(msFromIso(attr(event, "time")).value_or(0));
    p.staleIso = attr(event, "stale");
    p.staleTimeMs = static_cast<double>(msFromIso(p.staleIso).value_or(0));
    p.how = attr(event, "how");
    p.lat = numAttr(point, "lat");
    p.lon = numAttr(point, "lon");
    p.hae = numAttr(point, "hae");
    const tinyxml2::XMLElement* detail = event->FirstChildElement("detail");
    if (detail != nullptr && detail->FirstChildElement() != nullptr) {
        p.detail = parseDetail(detail);
    }
    p.callsign = p.detail.callsign;
    return p;
}

struct Field {
    std::uint64_t number = 0;
    int wire = 0;
    double value = 0.0;
    std::string_view bytes;
};

std::optional<std::pair<double, std::size_t>> readVarint(std::string_view b, std::size_t pos) {
    double value = 0.0;
    int shift = 0;
    unsigned char byte = 0;
    do {
        if (pos >= b.size()) {
            return std::nullopt;
        }
        byte = static_cast<unsigned char>(b[pos++]);
        value += static_cast<double>(byte & 0x7F) * std::ldexp(1.0, shift);
        shift += 7;
        if (shift > 70) {
            return std::nullopt;
        }
    } while ((byte & 0x80) != 0);
    return std::make_pair(value, pos);
}

std::uint32_t toUint32(double n) {
    if (!std::isfinite(n)) {
        return 0;
    }
    const double wrapped = std::fmod(std::trunc(n), 4294967296.0);
    return static_cast<std::uint32_t>(wrapped < 0.0 ? wrapped + 4294967296.0 : wrapped);
}

std::optional<std::vector<Field>> readFields(std::string_view b) {
    std::vector<Field> out;
    std::size_t pos = 0;
    while (pos < b.size()) {
        const auto key = readVarint(b, pos);
        if (!key) {
            return std::nullopt;
        }
        pos = key->second;
        if (key->first >= 4294967296.0) {
            return std::nullopt;
        }
        Field f;
        f.number = static_cast<std::uint64_t>(std::floor(key->first / 8.0));
        f.wire = static_cast<int>(std::fmod(key->first, 8.0));
        if (f.wire == 0) {
            const auto v = readVarint(b, pos);
            if (!v) {
                return std::nullopt;
            }
            f.value = v->first;
            pos = v->second;
        } else if (f.wire == 1) {
            if (pos + 8 > b.size()) {
                return std::nullopt;
            }
            std::memcpy(&f.value, b.data() + pos, 8);
            pos += 8;
        } else if (f.wire == 2) {
            const auto len = readVarint(b, pos);
            if (!len) {
                return std::nullopt;
            }
            pos = len->second;
            if (static_cast<double>(pos) + len->first > static_cast<double>(b.size())) {
                return std::nullopt;
            }
            f.bytes = b.substr(pos, static_cast<std::size_t>(len->first));
            pos += static_cast<std::size_t>(len->first);
        } else if (f.wire == 5) {
            if (pos + 4 > b.size()) {
                return std::nullopt;
            }
            float v = 0.0f;
            std::memcpy(&v, b.data() + pos, 4);
            f.value = v;
            pos += 4;
        } else {
            return std::nullopt;
        }
        out.push_back(f);
    }
    return out;
}

const Field* lastField(const std::vector<Field>& fields, std::uint64_t number) {
    for (auto it = fields.rbegin(); it != fields.rend(); ++it) {
        if (it->number == number) {
            return &*it;
        }
    }
    return nullptr;
}

std::string pbString(const std::vector<Field>& fields, std::uint64_t number) {
    const Field* f = lastField(fields, number);
    return f != nullptr && f->wire == 2 ? std::string(f->bytes) : std::string();
}

double pbNumber(const std::vector<Field>& fields, std::uint64_t number) {
    const Field* f = lastField(fields, number);
    return f != nullptr && f->wire != 2 ? f->value : 0.0;
}

[[maybe_unused]] std::optional<std::vector<Field>> pbSub(const std::vector<Field>& fields, std::uint64_t number) {
    const Field* f = lastField(fields, number);
    if (f == nullptr || f->wire != 2) {
        return std::nullopt;
    }
    return readFields(f->bytes);
}

struct TakMessage {
    std::optional<Control> control;
    std::optional<Parts> event;
    bool failed = false;
};

TakMessage decodeTakMessage(std::string_view payload) {
    TakMessage out;
    if (payload.empty()) {
        return out;
    }
    const auto fields = readFields(payload);
    if (!fields) {
        out.failed = true;
        return out;
    }
    const Field* controlField = lastField(*fields, 1);
    if (controlField != nullptr && controlField->wire == 2) {
        const auto c = readFields(controlField->bytes);
        if (!c) {
            out.failed = true;
            return out;
        }
        out.control = Control{pbNumber(*c, 1), pbNumber(*c, 2), pbString(*c, 3), 0};
    }
    const Field* eventField = lastField(*fields, 2);
    if (eventField != nullptr && eventField->wire == 2) {
        const auto e = readFields(eventField->bytes);
        if (!e) {
            out.failed = true;
            return out;
        }
        Parts p;
        p.type = pbString(*e, 1);
        p.uid = pbString(*e, 5);
        p.sendTimeMs = pbNumber(*e, 6);
        p.staleTimeMs = pbNumber(*e, 8);
        p.how = pbString(*e, 9);
        p.lat = pbNumber(*e, 10);
        p.lon = pbNumber(*e, 11);
        p.hae = pbNumber(*e, 12);
        std::string xmlDetail;
        std::string contactCallsign;
        std::string contactEndpoint;
        std::string takvPlatform;
        std::optional<double> courseDeg;
        const Field* detailField = lastField(*e, 15);
        if (detailField != nullptr && detailField->wire == 2) {
            const auto d = readFields(detailField->bytes);
            if (!d) {
                out.failed = true;
                return out;
            }
            xmlDetail = pbString(*d, 1);
            const Field* contactField = lastField(*d, 2);
            if (contactField != nullptr && contactField->wire == 2) {
                const auto c = readFields(contactField->bytes);
                if (!c) {
                    out.failed = true;
                    return out;
                }
                contactCallsign = pbString(*c, 2);
                contactEndpoint = pbString(*c, 1);
            }
            const Field* takvField = lastField(*d, 6);
            if (takvField != nullptr && takvField->wire == 2) {
                const auto t = readFields(takvField->bytes);
                if (!t) {
                    out.failed = true;
                    return out;
                }
                takvPlatform = pbString(*t, 2);
            }
            const Field* trackField = lastField(*d, 7);
            if (trackField != nullptr && trackField->wire == 2) {
                if (const auto tr = readFields(trackField->bytes); tr && lastField(*tr, 2) != nullptr) {
                    courseDeg = pbNumber(*tr, 2);
                }
            }
            const Field* groupField = lastField(*d, 3);
            if (groupField != nullptr && groupField->wire == 2 && !readFields(groupField->bytes)) {
                out.failed = true;
                return out;
            }
        }
        p.staleIso = isoFromMs(p.staleTimeMs);
        p.detail = parseDetailFragment(xmlDetail);
        p.callsign = !contactCallsign.empty() ? contactCallsign : p.detail.callsign;
        p.endpoint = contactEndpoint;
        p.takvPlatform = takvPlatform;
        p.courseDeg = courseDeg;
        out.event = std::move(p);
    }
    return out;
}

std::string escapeXml(std::string_view s) {
    std::string out;
    out.reserve(s.size());
    for (const char c : s) {
        switch (c) {
            case '&':
                out += "&amp;";
                break;
            case '<':
                out += "&lt;";
                break;
            case '>':
                out += "&gt;";
                break;
            case '"':
                out += "&quot;";
                break;
            case '\'':
                out += "&apos;";
                break;
            default:
                out.push_back(c);
        }
    }
    return out;
}

double round4(double n) { return js::mathRound(n * 10000.0) / 10000.0; }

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

std::string isoSeconds(std::int64_t ms) {
    const std::int64_t seconds = ms >= 0 ? ms / 1000 : -((-ms + 999) / 1000);
    std::int64_t days = seconds >= 0 ? seconds / 86400 : -((-seconds + 86399) / 86400);
    const std::int64_t rem = seconds - days * 86400;
    std::int64_t y = 0;
    unsigned mo = 0;
    unsigned d = 0;
    civilFromDays(days, y, mo, d);
    char buf[64];
    std::snprintf(buf, sizeof buf, "%04lld-%02u-%02uT%02lld:%02lld:%02lldZ", static_cast<long long>(y), mo, d,
                  static_cast<long long>(rem / 3600), static_cast<long long>((rem % 3600) / 60),
                  static_cast<long long>(rem % 60));
    return buf;
}

}  // namespace

Frame classifyFrame(std::string_view bytes) {
    Frame none;
    if (bytes.empty()) {
        return none;
    }
    const auto at = [&](std::size_t i) { return static_cast<unsigned char>(bytes[i]); };
    if (at(0) == '<') {
        return Frame{FrameKind::Xml, 0, bytes};
    }
    if (at(0) != kMagic || bytes.size() < 2) {
        return none;
    }
    if (bytes.size() >= 3 && at(2) == kMagic) {
        const int version = at(1);
        return Frame{version == 0 ? FrameKind::Xml : FrameKind::Protobuf, version, bytes.substr(3)};
    }
    double len = 0.0;
    int shift = 0;
    std::size_t pos = 1;
    while (pos < bytes.size()) {
        const unsigned char b = at(pos++);
        len += static_cast<double>(b & 0x7F) * std::ldexp(1.0, shift);
        shift += 7;
        if ((b & 0x80) == 0) {
            if (static_cast<double>(pos) + len > static_cast<double>(bytes.size())) {
                return none;
            }
            return Frame{FrameKind::Protobuf, 1, bytes.substr(pos, static_cast<std::size_t>(len))};
        }
        if (shift > 35) {
            return none;
        }
    }
    return none;
}

std::string affiliationOf(std::string_view cotType) {
    std::vector<std::string_view> parts;
    std::size_t start = 0;
    for (;;) {
        const auto dash = cotType.find('-', start);
        parts.push_back(cotType.substr(start, dash == std::string_view::npos ? std::string_view::npos : dash - start));
        if (dash == std::string_view::npos) {
            break;
        }
        start = dash + 1;
    }
    if (parts[0] != "a" || parts.size() < 2) {
        return "unknown";
    }
    if (parts[1] == "f") {
        return "friend";
    }
    if (parts[1] == "h") {
        return "hostile";
    }
    if (parts[1] == "n") {
        return "neutral";
    }
    return "unknown";
}

std::string canonicalDetectionUid(std::string_view uid) {
    std::string s(uid);
    if (s.size() > 4 && (s[4] == '-' || s[4] == '.')) {
        std::string head = s.substr(0, 4);
        std::transform(head.begin(), head.end(), head.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (head == "sord") {
            s.replace(0, 4, "soRD");
        }
    }
    return s;
}

Scores extractScores(std::string_view remarks) {
    const std::string text(remarks);
    static const std::regex conf(R"(Conf[:\s]+([0-9]+)%)", std::regex::icase);
    static const std::regex arc(R"(ArcFace[:\s]+([0-9.]+))", std::regex::icase);
    static const std::regex thermal(R"(Thermal[:\s]+([0-9.]+))", std::regex::icase);
    static const std::regex trailing(R"(([0-9]+\.[0-9]+)\s*$)");
    Scores s;
    std::smatch m;
    std::optional<double> confValue;
    if (std::regex_search(text, m, conf)) {
        confValue = parseFloatJs(m[1].str());
    }
    if (std::regex_search(text, m, arc)) {
        if (const auto v = parseFloatJs(m[1].str())) {
            s.rgbScore = round4(*v);
        }
    }
    if (std::regex_search(text, m, thermal)) {
        if (const auto v = parseFloatJs(m[1].str())) {
            s.thermalScore = round4(*v);
        }
    }
    if (confValue) {
        s.score = round4(*confValue / 100.0);
    } else if (s.rgbScore) {
        s.score = *s.rgbScore;
    } else if (std::regex_search(text, m, trailing)) {
        if (const auto v = parseFloatJs(m[1].str())) {
            s.score = round4(*v);
        }
    }
    return s;
}

std::optional<std::int64_t> msFromIso(std::string_view iso) {
    static const std::regex re(
        R"(^([+-]\d{6}|\d{4})(?:-(\d{2})(?:-(\d{2}))?)?(?:T(\d{2}):(\d{2})(?::(\d{2})(?:\.(\d+))?)?)?(Z|[+-]\d{2}:\d{2})?$)");
    const std::string s(iso);
    std::smatch m;
    if (s.empty() || !std::regex_match(s, m, re)) {
        return std::nullopt;
    }
    const auto num = [&](std::size_t i, int fallback) { return m[i].matched ? std::stoi(m[i].str()) : fallback; };
    const std::int64_t year = std::stoll(m[1].str());
    const int month = num(2, 1);
    const int day = num(3, 1);
    const int hour = num(4, 0);
    const int minute = num(5, 0);
    const int second = num(6, 0);
    int millis = 0;
    if (m[7].matched) {
        std::string f = m[7].str().substr(0, 3);
        while (f.size() < 3) {
            f.push_back('0');
        }
        millis = std::stoi(f);
    }
    if (month < 1 || month > 12 || day < 1 || day > 31 || hour > 24 || minute > 59 || second > 59 ||
        (hour == 24 && (minute != 0 || second != 0 || millis != 0))) {
        return std::nullopt;
    }
    std::int64_t offsetMin = 0;
    if (m[8].matched && m[8].str() != "Z") {
        const std::string o = m[8].str();
        offsetMin = (std::stoi(o.substr(1, 2)) * 60 + std::stoi(o.substr(4, 2))) * (o[0] == '-' ? -1 : 1);
    }
    const std::int64_t days = daysFromCivil(year, static_cast<unsigned>(month), static_cast<unsigned>(day));
    return ((days * 24 + hour) * 60 + minute - offsetMin) * 60000 + second * 1000 + millis;
}

std::string isoFromMs(double ms) {
    if (!(ms > 0.0) || !(ms < 253402300800000.0)) {
        return {};
    }
    return isoSeconds(static_cast<std::int64_t>(std::trunc(ms)));
}

std::optional<Event> decodeFrame(std::string_view bytes, std::int64_t nowMs) {
    const Frame frame = classifyFrame(bytes);
    if (frame.kind == FrameKind::Unknown) {
        return std::nullopt;
    }
    std::optional<Parts> parts;
    if (frame.kind == FrameKind::Xml) {
        parts = decodeCotXml(frame.payload);
    } else {
        TakMessage msg = decodeTakMessage(frame.payload);
        if (msg.failed) {
            return std::nullopt;
        }
        if (msg.event) {
            parts = std::move(msg.event);
        } else if (msg.control) {
            msg.control->ts = nowMs;
            return Event{*msg.control};
        }
    }
    if (!parts) {
        return std::nullopt;
    }
    const DetailParsed& d = parts->detail;
    if (startsWith(parts->type, "b-t-f") || d.chat) {
        if (d.remarks.empty()) {
            return std::nullopt;
        }
        Chat chat;
        chat.uid = parts->uid;
        chat.from = d.chat && !d.chatSender.empty() ? d.chatSender : !parts->callsign.empty() ? parts->callsign : "ATAK";
        chat.room = d.chat && !d.chatRoom.empty() ? d.chatRoom : "All Chat Rooms";
        chat.text = d.remarks;
        chat.ts = nowMs;
        chat.chatId = d.chatId;
        chat.senderUid = d.chatSenderUid;
        return Event{chat};
    }
    if (startsWith(parts->type, "t-x-d-d")) {
        if (d.deleteTarget.empty()) {
            return std::nullopt;
        }
        return Event{Delete{d.deleteTarget, nowMs}};
    }
    const bool noFix = parts->lat == 0.0 && parts->lon == 0.0;
    if (noFix && (!startsWith(parts->type, "a-") || parts->callsign.empty())) {
        return std::nullopt;
    }
    Detection det;
    det.hasPosition = !noFix;
    det.uid = canonicalDetectionUid(parts->uid);
    det.lat = parts->lat;
    det.lon = parts->lon;
    det.hae = parts->hae;
    det.callsign = !parts->callsign.empty() ? parts->callsign : parts->uid;
    det.remarks = d.remarks;
    if (d.sord) {
        det.thresholds = d.sord->thresholds;
        det.tier = d.sord->tier;
        det.source = d.sord->source;
        det.mission = d.sord->mission;
        det.media = d.sord->media;
    }
    if (d.sord && d.sord->composite) {
        det.score = *d.sord->composite;
        det.thermalScore = d.sord->thermal;
        det.rgbScore = d.sord->reid;
        det.via = "sord";
    } else {
        const Scores s = extractScores(d.remarks);
        det.score = s.score;
        det.thermalScore = s.thermalScore;
        det.rgbScore = s.rgbScore;
        det.via = "remarks";
    }
    det.color = d.colorArgb;
    det.affiliation = affiliationOf(parts->type);
    det.ts = nowMs;
    det.cotType = parts->type;
    det.cotTime = isoFromMs(parts->sendTimeMs);
    det.stale = parts->staleIso;
    det.how = parts->how;
    det.endpoint = !parts->endpoint.empty() ? parts->endpoint : d.endpoint;
    det.takvPlatform = !parts->takvPlatform.empty() ? parts->takvPlatform : d.takvPlatform;
    det.courseDeg = parts->courseDeg ? parts->courseDeg : d.courseDeg;
    det.points = d.points;
    det.strokeArgb = d.strokeArgb;
    det.fillArgb = d.fillArgb;
    det.strokeWeight = d.strokeWeight;
    det.radius = d.radius;
    det.sord = d.sord.has_value();
    return Event{det};
}

std::string buildPliCot(const Pli& p, std::int64_t nowMs) {
    const std::string now = isoSeconds(nowMs);
    const std::string stale = isoSeconds(nowMs + static_cast<std::int64_t>(std::llround(p.staleSeconds * 1000.0)));
    const std::string name = escapeXml(p.callsign.empty() ? "UNIT" : p.callsign);
    std::string contact = "<contact callsign=\"" + name + "\"/>";
    if (!p.endpoint.empty()) {
        contact = "<contact callsign=\"" + name + "\" endpoint=\"" + escapeXml(p.endpoint) + "\"/><uid Droid=\"" + name +
                  "\"/>";
    }
    std::string extra;
    if (p.battery) {
        extra += "<status battery=\"" + std::to_string(*p.battery) + "\"/>";
    }
    if (p.takv) {
        extra += "<takv device=\"" + escapeXml(p.takv->device) + "\" platform=\"" + escapeXml(p.takv->platform) +
                 "\" os=\"" + escapeXml(p.takv->os) + "\" version=\"" + escapeXml(p.takv->version) + "\"/>";
    }
    if (p.courseDeg || p.speedMps) {
        extra += "<track course=\"" + js::toFixed(p.courseDeg.value_or(0.0), 1) + "\" speed=\"" +
                 js::toFixed(p.speedMps.value_or(0.0), 2) + "\"/>";
    }
    return "<event version=\"2.0\" uid=\"" + escapeXml(p.uid) + "\" type=\"a-f-G-U-C-I\" how=\"m-g\" time=\"" + now +
           "\" start=\"" + now + "\" stale=\"" + stale + "\"><point lat=\"" + js::toFixed(p.lat, 7) + "\" lon=\"" +
           js::toFixed(p.lon, 7) + "\" hae=\"" + js::toFixed(p.hae, 1) + "\" ce=\"9999999.0\" le=\"9999999.0\"/><detail>" +
           contact + "<__group name=\"" + escapeXml(p.team) + "\" role=\"" + escapeXml(p.role) + "\"/>" + extra +
           "<precisionlocation altsrc=\"GPS\" geopointsrc=\"GPS\"/><remarks/></detail></event>";
}

std::string buildMarkerCot(const Marker& m, std::int64_t nowMs) {
    const std::string now = isoSeconds(nowMs);
    const std::string stale = isoSeconds(nowMs + static_cast<std::int64_t>(std::llround(m.staleSeconds * 1000.0)));
    return "<event version=\"2.0\" uid=\"" + escapeXml(m.uid) + "\" type=\"" +
           escapeXml(m.cotType.empty() ? "a-f-G" : m.cotType) + "\" how=\"h-g-i-g-o\" time=\"" + now + "\" start=\"" +
           now + "\" stale=\"" + stale + "\"><point lat=\"" + js::toFixed(m.lat, 7) + "\" lon=\"" +
           js::toFixed(m.lon, 7) + "\" hae=\"0.0\" ce=\"9999999.0\" le=\"9999999.0\"/><detail><contact callsign=\"" +
           escapeXml(m.callsign.empty() ? "Marker" : m.callsign) + "\"/>" +
           (m.remarks.empty() ? std::string() : "<remarks>" + escapeXml(m.remarks) + "</remarks>") +
           "</detail></event>";
}

std::string buildUasCot(const Uas& u, std::int64_t nowMs) {
    const std::string now = isoSeconds(nowMs);
    const std::string stale = isoSeconds(nowMs + static_cast<std::int64_t>(std::llround(u.staleSeconds * 1000.0)));
    const std::string name = escapeXml(u.callsign.empty() ? "UAS" : u.callsign);
    std::string detail = "<contact callsign=\"" + name + "\"/>";
    if (u.courseDeg || u.speedMps) {
        detail += "<track course=\"" + js::toFixed(u.courseDeg.value_or(0.0), 1) + "\" speed=\"" +
                  js::toFixed(u.speedMps.value_or(0.0), 2) + "\"/>";
    }
    if (u.sensor) {
        const UasSensor& s = *u.sensor;
        detail += "<sensor azimuth=\"" + js::toFixed(s.azimuthDeg, 1) + "\" elevation=\"" + js::toFixed(s.elevationDeg, 1) +
                  "\" roll=\"" + js::toFixed(s.rollDeg, 1) + "\" fov=\"" + js::toFixed(s.fovDeg, 1) + "\" vfov=\"" +
                  js::toFixed(s.vfovDeg, 1) + "\" range=\"" + js::toFixed(s.rangeM, 0) + "\" north=\"0\" model=\"" +
                  escapeXml(s.model.empty() ? "Camera" : s.model) +
                  "\" type=\"r-e\" version=\"0.6\" displayMagneticReference=\"0\" hideFov=\"false\"/>";
    }
    if (!u.videoUrl.empty()) {
        detail += "<__video url=\"" + escapeXml(u.videoUrl) + "\"/>";
    }
    if (u.battery) {
        detail += "<status battery=\"" + std::to_string(*u.battery) + "\"/>";
    }
    detail += "<precisionlocation altsrc=\"GPS\" geopointsrc=\"GPS\"/>";
    if (!u.remarks.empty()) {
        detail += "<remarks>" + escapeXml(u.remarks) + "</remarks>";
    }
    return "<event version=\"2.0\" uid=\"" + escapeXml(u.uid) + "\" type=\"" + escapeXml(u.cotType) +
           "\" how=\"m-g\" time=\"" + now + "\" start=\"" + now + "\" stale=\"" + stale + "\"><point lat=\"" +
           js::toFixed(u.lat, 7) + "\" lon=\"" + js::toFixed(u.lon, 7) + "\" hae=\"" + js::toFixed(u.hae, 1) +
           "\" ce=\"9999999.0\" le=\"9999999.0\"/><detail>" + detail + "</detail></event>";
}

std::string buildSpiCot(const Spi& p, std::int64_t nowMs) {
    const std::string now = isoSeconds(nowMs);
    const std::string stale = isoSeconds(nowMs + static_cast<std::int64_t>(std::llround(p.staleSeconds * 1000.0)));
    return "<event version=\"2.0\" uid=\"" + escapeXml(p.uid) + "\" type=\"b-m-p-s-p-i\" how=\"m-g\" time=\"" + now +
           "\" start=\"" + now + "\" stale=\"" + stale + "\"><point lat=\"" + js::toFixed(p.lat, 7) + "\" lon=\"" +
           js::toFixed(p.lon, 7) + "\" hae=\"" + js::toFixed(p.hae, 1) +
           "\" ce=\"9999999.0\" le=\"9999999.0\"/><detail><contact callsign=\"" +
           escapeXml(p.callsign.empty() ? "SPI" : p.callsign) + "\"/><link uid=\"" + escapeXml(p.parentUid) +
           "\" type=\"" + escapeXml(p.parentType) +
           "\" relation=\"p-p\"/><precisionlocation altsrc=\"DTED0\" geopointsrc=\"Calc\"/></detail></event>";
}

std::string buildGeoChatCot(const GeoChat& c, std::int64_t nowMs, std::string_view messageId) {
    const std::string now = isoSeconds(nowMs);
    const std::string stale = isoSeconds(nowMs + static_cast<std::int64_t>(std::llround(c.staleSeconds * 1000.0)));
    const std::string uid = escapeXml(c.senderUid);
    const std::string room = escapeXml(c.toUid.empty() ? c.room : c.toUid);
    const std::string roomName = escapeXml(c.toUid.empty() ? c.room : c.toCallsign.empty() ? c.toUid : c.toCallsign);
    const std::string callsign = escapeXml(c.callsign.empty() ? "UNIT" : c.callsign);
    return "<event version=\"2.0\" uid=\"GeoChat." + uid + "." + room + "." + std::string(messageId) +
           "\" type=\"b-t-f\" how=\"h-g-i-g-o\" time=\"" + now + "\" start=\"" + now + "\" stale=\"" + stale +
           "\"><point lat=\"0.0\" lon=\"0.0\" hae=\"0.0\" ce=\"9999999.0\" le=\"9999999.0\"/><detail>"
           "<__chat parent=\"RootContactGroup\" groupOwner=\"false\" messageId=\"" + std::string(messageId) + "\" chatroom=\"" +
           roomName + "\" id=\"" + room + "\" senderCallsign=\"" + callsign + "\"><chatgrp uid0=\"" + uid + "\" uid1=\"" +
           room + "\" id=\"" + room + "\"/></__chat><link uid=\"" + uid +
           "\" type=\"a-f-G-U-C-I\" relation=\"p-p\"/><remarks source=\"BAO.F.SA." + uid + "\" to=\"" + room +
           "\" time=\"" + now + "\">" + escapeXml(c.text) +
           "</remarks><__serverdestination destinations=\"\"/><contact callsign=\"" + callsign +
           "\"/></detail></event>";
}

std::string randomMessageId() {
    static thread_local std::mt19937_64 rng{std::random_device{}()};
    static constexpr char kHex[] = "0123456789abcdef";
    std::string out(16, '0');
    for (char& c : out) {
        c = kHex[rng() & 0xF];
    }
    return out;
}

bool isOwnEcho(std::string_view bytes) {
    if (bytes.empty() || bytes.find("<event") == std::string_view::npos) {
        return false;
    }
    return bytes.find("uid=\"SA.") != std::string_view::npos || bytes.find("BAO.F.SA.") != std::string_view::npos;
}

bool isOwnEcho(std::string_view bytes, std::string_view selfUid) {
    if (bytes.empty() || selfUid.empty() || bytes.find("<event") == std::string_view::npos) {
        return false;
    }
    const std::string uid = "uid=\"" + std::string(selfUid) + "\"";
    const std::string objects = "uid=\"" + std::string(selfUid) + ".obj.";
    const std::string source = "BAO.F.SA." + std::string(selfUid);
    return bytes.find(uid) != std::string_view::npos || bytes.find(objects) != std::string_view::npos ||
           bytes.find(source) != std::string_view::npos;
}

DetectionStyle detectionStyle(double score, std::string_view cotType, const std::optional<Thresholds>& thresholds) {
    if (startsWith(cotType, "a-f")) {
        return {"#3b82f6", "#1d4ed8", "track"};
    }
    const auto usable = [](const std::optional<double>& v) { return v.has_value() && std::isfinite(*v); };
    const double autoalert = thresholds && usable(thresholds->autoalert) ? *thresholds->autoalert : 0.85;
    const double review = thresholds && usable(thresholds->review) ? *thresholds->review : 0.6;
    if (score >= autoalert) {
        return {"#ef4444", "#991b1b", "auto"};
    }
    if (score >= review) {
        return {"#f59e0b", "#92400e", "review"};
    }
    return {"#64748b", "#334155", "low"};
}

std::optional<std::string> argbToHex(std::string_view argb) {
    const auto n = parseFloatJs(trim(argb));
    if (!n || !std::isfinite(*n)) {
        return std::nullopt;
    }
    const auto bits = toUint32(*n);
    char buf[8];
    std::snprintf(buf, sizeof buf, "#%06x", static_cast<unsigned>(bits & 0xFFFFFFu));
    return std::string(buf);
}

std::optional<double> argbAlpha(std::string_view argb) {
    const auto n = parseFloatJs(trim(argb));
    if (!n || !std::isfinite(*n)) {
        return std::nullopt;
    }
    const auto bits = toUint32(*n);
    return static_cast<double>(bits >> 24) / 255.0;
}

std::optional<std::string> hexToArgb(std::string_view hex, double alpha) {
    std::string h(hex);
    if (!h.empty() && h.front() == '#') {
        h.erase(0, 1);
    }
    if (h.size() == 3) {
        h = std::string{h[0], h[0], h[1], h[1], h[2], h[2]};
    } else if (h.size() == 8) {
        h = h.substr(2);
    }
    if (h.size() != 6 || !std::all_of(h.begin(), h.end(), [](unsigned char c) { return std::isxdigit(c) != 0; })) {
        return std::nullopt;
    }
    const auto a = static_cast<std::uint32_t>(std::lround(std::clamp(alpha, 0.0, 1.0) * 255.0));
    const auto rgb = static_cast<std::uint32_t>(std::stoul(h, nullptr, 16));
    return std::to_string(static_cast<std::int32_t>((a << 24) | rgb));
}

bool isTakContact(const Detection& d) { return !d.endpoint.empty() || !d.takvPlatform.empty(); }

namespace {

bool looksLikeSensor(const Detection& d) {
    if (d.sord || d.via == "sord" || startsWith(d.uid, "soRD-") || startsWith(d.uid, "soRD.")) {
        return true;
    }
    std::string r = d.remarks;
    std::transform(r.begin(), r.end(), r.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    for (const char* key : {"conf:", "conf ", "thermal:", "thermal ", "arcface:", "arcface "}) {
        if (r.find(key) != std::string::npos) {
            return true;
        }
    }
    return false;
}

bool isShapeType(std::string_view type) {
    return startsWith(type, "u-d-") || startsWith(type, "u-r-b-c-c") || startsWith(type, "b-m-r");
}

std::string affiliationHex(std::string_view type) {
    if (startsWith(type, "a-f")) return "#00b7ff";
    if (startsWith(type, "a-h")) return "#ff3b30";
    if (startsWith(type, "a-n")) return "#00c85a";
    if (startsWith(type, "a-u")) return "#ffd400";
    return "#f97316";
}

std::vector<std::pair<double, double>> thin(const std::vector<std::pair<double, double>>& points, std::size_t maxPoints) {
    if (points.size() <= maxPoints) {
        return points;
    }
    std::vector<std::pair<double, double>> out;
    out.reserve(maxPoints);
    const double step = static_cast<double>(points.size() - 1) / static_cast<double>(maxPoints - 1);
    for (std::size_t i = 0; i < maxPoints; ++i) {
        out.push_back(points[static_cast<std::size_t>(std::llround(static_cast<double>(i) * step))]);
    }
    return out;
}

}  // namespace

bool isTakMapObject(const Detection& d) {
    if (isTakContact(d) || looksLikeSensor(d) || startsWith(d.uid, "SA.uas.")) {
        return false;
    }
    if (isShapeType(d.cotType) || startsWith(d.cotType, "b-m-p")) {
        return true;
    }
    return startsWith(d.cotType, "a-") && startsWith(d.how, "h-") && d.points.size() < 2;
}

std::optional<TakObject> takObjectFrom(const Detection& d) {
    if (!isTakMapObject(d)) {
        return std::nullopt;
    }
    TakObject o;
    o.uid = d.uid;
    o.cotType = d.cotType;
    o.name = d.callsign == d.uid ? std::string() : d.callsign;
    o.remarks = d.remarks;
    const auto stroke = d.strokeArgb ? argbToHex(*d.strokeArgb) : d.color ? argbToHex(*d.color) : std::nullopt;
    o.width = d.strokeWeight;
    if (d.radius && (startsWith(d.cotType, "u-d-c") || startsWith(d.cotType, "u-r-b-c-c"))) {
        o.shape = TakShape::Circle;
        o.points = {{d.lat, d.lon}};
        o.radius = *d.radius;
        o.colorHex = stroke.value_or("#f97316");
        return o;
    }
    if (d.points.size() >= 2) {
        auto pts = d.points;
        const bool repeated = pts.size() > 3 && pts.front() == pts.back();
        const auto fillAlpha = d.fillArgb ? argbAlpha(*d.fillArgb) : std::nullopt;
        const bool closed = repeated || startsWith(d.cotType, "u-d-r") || startsWith(d.cotType, "u-d-p") ||
                            (d.cotType == "u-d-f" && fillAlpha && *fillAlpha > 0.0);
        if (repeated) {
            pts.pop_back();
        }
        o.shape = closed ? TakShape::Polygon : TakShape::Line;
        o.points = std::move(pts);
        o.colorHex = stroke.value_or("#f97316");
        if (closed && fillAlpha) {
            o.fillOpacity = std::round(*fillAlpha * 100.0) / 100.0;
        }
        return o;
    }
    if (isShapeType(d.cotType)) {
        return std::nullopt;
    }
    o.shape = TakShape::Point;
    o.points = {{d.lat, d.lon}};
    const auto own = d.color ? argbToHex(*d.color) : std::nullopt;
    const bool affiliated = d.cotType.size() > 2 && startsWith(d.cotType, "a-") && std::string_view("fhnu").find(d.cotType[2]) != std::string_view::npos;
    o.colorHex = own && !(affiliated && *own == "#ffffff") ? *own : affiliationHex(d.cotType);
    return o;
}

std::string buildTakObjectCot(const TakObject& o, std::string_view selfUid, std::string_view callsign, std::int64_t nowMs) {
    if (o.points.empty()) {
        return {};
    }
    const std::string now = isoSeconds(nowMs);
    const std::string stale = isoSeconds(nowMs + static_cast<std::int64_t>(365) * 24 * 3600 * 1000);
    const std::string uid = escapeXml(o.uid);
    const std::string name = escapeXml(o.name);
    const std::string hex = o.colorHex.empty() ? "#f97316" : o.colorHex;
    const std::string color = hexToArgb(hex).value_or("-1");
    const std::string remarks = startsWith(o.remarks, "data:") ? std::string() : escapeXml(o.remarks.substr(0, 2000));
    const std::string parent = "<link uid=\"" + escapeXml(selfUid) + "\" production_time=\"" + now +
                               "\" type=\"a-f-G-U-C-I\" parent_callsign=\"" + escapeXml(callsign) + "\" relation=\"p-p\"/>";
    const auto head = [&](const char* type, double lat, double lon) {
        return "<event version=\"2.0\" uid=\"" + uid + "\" type=\"" + type + "\" how=\"h-g-i-g-o\" time=\"" + now +
               "\" start=\"" + now + "\" stale=\"" + stale + "\"><point lat=\"" + js::toFixed(lat, 7) + "\" lon=\"" +
               js::toFixed(lon, 7) + "\" hae=\"0.0\" ce=\"9999999.0\" le=\"9999999.0\"/><detail>";
    };
    const std::string tail = "<remarks>" + remarks + "</remarks>" + o.extra + "<archive/></detail></event>";
    const std::string weight = js::toFixed(o.width && *o.width > 0.0 ? *o.width : 3.0, 1);
    switch (o.shape) {
        case TakShape::Point:
            if (startsWith(o.cotType, "a-") && o.cotType.size() > 2) {
                const std::string type = escapeXml(o.cotType);
                return head(type.c_str(), o.points.front().first, o.points.front().second) +
                       "<status readiness=\"true\"/><contact callsign=\"" + (name.empty() ? std::string("Marker") : name) +
                       "\"/><color argb=\"-1\"/><usericon iconsetpath=\"COT_MAPPING_2525B/" + type.substr(0, 3) + "/" +
                       type + "\"/>" + parent + tail;
            }
            return head("b-m-p-s-m", o.points.front().first, o.points.front().second) + "<contact callsign=\"" +
                   (name.empty() ? std::string("Marker") : name) + "\"/><color argb=\"" + color +
                   "\"/><usericon iconsetpath=\"COT_MAPPING_SPOTMAP/b-m-p-s-m/" + color + "\"/>" + parent + tail;
        case TakShape::Circle:
            return head("u-d-c-c", o.points.front().first, o.points.front().second) + "<shape><ellipse major=\"" +
                   js::toFixed(o.radius, 1) + "\" minor=\"" + js::toFixed(o.radius, 1) +
                   "\" angle=\"360\"/></shape><strokeColor value=\"" + color + "\"/><strokeWeight value=\"" + weight +
                   "\"/><fillColor value=\"" + hexToArgb(hex, o.fillOpacity.value_or(0.0)).value_or("0") +
                   "\"/><contact callsign=\"" + name + "\"/><labels_on value=\"true\"/>" + parent + tail;
        case TakShape::Line:
        case TakShape::Polygon: {
            if (o.points.size() < 2) {
                return {};
            }
            const bool closed = o.shape == TakShape::Polygon;
            auto pts = thin(o.points, kTakMaxShapePoints);
            double lat = 0.0;
            double lon = 0.0;
            for (const auto& [a, b] : pts) {
                lat += a / static_cast<double>(pts.size());
                lon += b / static_cast<double>(pts.size());
            }
            if (closed) {
                pts.push_back(pts.front());
            }
            std::string links;
            for (const auto& [a, b] : pts) {
                links += "<link point=\"" + js::toFixed(a, 7) + "," + js::toFixed(b, 7) + "\"/>";
            }
            const std::string fill =
                closed ? "<fillColor value=\"" + hexToArgb(hex, o.fillOpacity.value_or(0.25)).value_or("0") + "\"/>" : std::string();
            return head("u-d-f", lat, lon) + links + "<strokeColor value=\"" + color + "\"/><strokeWeight value=\"" +
                   weight + "\"/>" + fill + "<contact callsign=\"" + name + "\"/><labels_on value=\"true\"/>" + parent +
                   tail;
        }
    }
    return {};
}

std::string buildTakDeleteCot(std::string_view uid, std::int64_t nowMs, std::string_view itemId) {
    const std::string now = isoSeconds(nowMs);
    const std::string stale = isoSeconds(nowMs + 20000);
    const std::string u = escapeXml(uid);
    return "<event version=\"2.0\" uid=\"" + u + ".delete\" type=\"t-x-d-d\" how=\"h-g-i-g-o\" time=\"" + now +
           "\" start=\"" + now + "\" stale=\"" + stale +
           "\"><point lat=\"0.0\" lon=\"0.0\" hae=\"0.0\" ce=\"9999999.0\" le=\"9999999.0\"/><detail><link uid=\"" + u +
           "\" relation=\"none\" type=\"none\"/><__forcedelete/>" +
           (itemId.empty() ? std::string() : "<__item v=\"1\" del=\"" + escapeXml(itemId) + "\"/>") + "</detail></event>";
}

}  // namespace sa::cot
