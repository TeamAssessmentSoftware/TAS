#include "sa/tak/Proto.h"

#include <array>
#include <charconv>
#include <cmath>
#include <cstring>
#include <functional>
#include <map>
#include "sa/js/Number.h"

namespace sa::tak {
namespace {

enum Wire : unsigned { kVarint = 0, kFixed64 = 1, kBytes = 2, kFixed32 = 5 };

struct Field {
    std::uint32_t num = 0;
    unsigned wire = 0;
    std::uint64_t u = 0;
    std::string_view bytes;

    double asDouble() const {
        if (wire == kFixed64) {
            double d = 0.0;
            std::memcpy(&d, &u, sizeof d);
            return d;
        }
        if (wire == kFixed32) {
            const auto bits = static_cast<std::uint32_t>(u);
            float f = 0.0f;
            std::memcpy(&f, &bits, sizeof f);
            return static_cast<double>(f);
        }
        return 0.0;
    }
    std::string asString() const { return wire == kBytes ? std::string(bytes) : std::string(); }
    std::uint64_t asUint() const { return wire == kVarint || wire == kFixed64 || wire == kFixed32 ? u : 0; }
};

std::uint64_t readLe(std::string_view b, std::size_t n) {
    std::uint64_t v = 0;
    for (std::size_t i = 0; i < n; ++i) {
        v |= static_cast<std::uint64_t>(static_cast<unsigned char>(b[i])) << (8 * i);
    }
    return v;
}

bool eachField(std::string_view b, const std::function<bool(const Field&)>& fn) {
    while (!b.empty()) {
        const auto key = readVarint(b);
        if (!key) {
            return false;
        }
        b.remove_prefix(key->second);
        Field f;
        f.num = static_cast<std::uint32_t>(key->first >> 3);
        f.wire = static_cast<unsigned>(key->first & 7);
        if (f.num == 0) {
            return false;
        }
        switch (f.wire) {
            case kVarint: {
                const auto v = readVarint(b);
                if (!v) {
                    return false;
                }
                f.u = v->first;
                b.remove_prefix(v->second);
                break;
            }
            case kFixed64:
                if (b.size() < 8) {
                    return false;
                }
                f.u = readLe(b, 8);
                b.remove_prefix(8);
                break;
            case kFixed32:
                if (b.size() < 4) {
                    return false;
                }
                f.u = readLe(b, 4);
                b.remove_prefix(4);
                break;
            case kBytes: {
                const auto l = readVarint(b);
                if (!l) {
                    return false;
                }
                b.remove_prefix(l->second);
                if (l->first > b.size()) {
                    return false;
                }
                f.bytes = b.substr(0, static_cast<std::size_t>(l->first));
                b.remove_prefix(static_cast<std::size_t>(l->first));
                break;
            }
            default:
                return false;
        }
        if (!fn(f)) {
            return false;
        }
    }
    return true;
}

void appendTag(std::string& b, std::uint32_t field, unsigned wire) {
    b = appendVarint(std::move(b), (static_cast<std::uint64_t>(field) << 3) | wire);
}

void appendString(std::string& b, std::uint32_t field, std::string_view s) {
    if (s.empty()) {
        return;
    }
    appendTag(b, field, kBytes);
    b = appendVarint(std::move(b), s.size());
    b.append(s);
}

void appendBytes(std::string& b, std::uint32_t field, std::string_view v) {
    appendTag(b, field, kBytes);
    b = appendVarint(std::move(b), v.size());
    b.append(v);
}

void appendUint(std::string& b, std::uint32_t field, std::uint64_t v) {
    if (v == 0) {
        return;
    }
    appendTag(b, field, kVarint);
    b = appendVarint(std::move(b), v);
}

void appendDouble(std::string& b, std::uint32_t field, double d) {
    if (d == 0.0 && !std::signbit(d)) {
        return;
    }
    appendTag(b, field, kFixed64);
    std::uint64_t bits = 0;
    std::memcpy(&bits, &d, sizeof bits);
    for (int i = 0; i < 8; ++i) {
        b.push_back(static_cast<char>((bits >> (8 * i)) & 0xff));
    }
}

std::uint64_t millis(std::int64_t ms) { return ms <= 0 ? 0 : static_cast<std::uint64_t>(ms); }

std::int64_t fromMillis(std::uint64_t v) {
    if (v == 0 || v > (1ULL << 62)) {
        return 0;
    }
    return static_cast<std::int64_t>(v);
}

double finite(double v, double fallback) { return std::isfinite(v) ? v : fallback; }

bool onlyAttrs(const Node& n, std::initializer_list<std::string_view> required,
               std::initializer_list<std::string_view> optional = {}) {
    if (!n.children.empty() || !n.text.empty()) {
        return false;
    }
    for (std::string_view r : required) {
        if (!n.hasAttr(r)) {
            return false;
        }
    }
    for (std::size_t i = 0; i < n.attrs.size(); ++i) {
        const std::string& name = n.attrs[i].name;
        bool known = false;
        for (std::string_view r : required) known = known || name == r;
        for (std::string_view o : optional) known = known || name == o;
        if (!known) {
            return false;
        }
        for (std::size_t j = i + 1; j < n.attrs.size(); ++j) {
            if (n.attrs[j].name == name) {
                return false;
            }
        }
    }
    return true;
}

std::optional<double> strictDouble(const std::string& s) {
    double v = 0.0;
    const auto [ptr, ec] = sa::js::decimalFromChars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc() || ptr != s.data() + s.size() || !std::isfinite(v)) {
        return std::nullopt;
    }
    return v;
}

std::optional<std::uint32_t> strictUint32(const std::string& s) {
    std::uint64_t v = 0;
    const auto [ptr, ec] = std::from_chars(s.data(), s.data() + s.size(), v);
    if (ec != std::errc() || ptr != s.data() + s.size() || s.empty() || v > 0xffffffffULL) {
        return std::nullopt;
    }
    return static_cast<std::uint32_t>(v);
}

std::string encodeDetail(const Node& d) {
    std::map<std::string, int> counts;
    for (const Node& c : d.children) {
        ++counts[c.name];
    }
    std::string contact;
    std::string group;
    std::string ploc;
    std::string status;
    std::string takv;
    std::string track;
    bool hasContact = false;
    bool hasGroup = false;
    bool hasPloc = false;
    bool hasStatus = false;
    bool hasTakv = false;
    bool hasTrack = false;
    std::string rest;
    escapeXml(rest, d.text, false);
    for (const Node& c : d.children) {
        if (counts[c.name] == 1) {
            if (c.name == "contact" && onlyAttrs(c, {"callsign"}, {"endpoint"})) {
                appendString(contact, 1, c.attrOr("endpoint"));
                appendString(contact, 2, c.attrOr("callsign"));
                hasContact = true;
                continue;
            }
            if (c.name == "__group" && onlyAttrs(c, {"name", "role"})) {
                appendString(group, 1, c.attrOr("name"));
                appendString(group, 2, c.attrOr("role"));
                hasGroup = true;
                continue;
            }
            if (c.name == "precisionlocation" && onlyAttrs(c, {"geopointsrc", "altsrc"})) {
                appendString(ploc, 1, c.attrOr("geopointsrc"));
                appendString(ploc, 2, c.attrOr("altsrc"));
                hasPloc = true;
                continue;
            }
            if (c.name == "status" && onlyAttrs(c, {"battery"})) {
                if (const auto v = strictUint32(c.attrOr("battery"))) {
                    appendUint(status, 1, *v);
                    hasStatus = true;
                    continue;
                }
            }
            if (c.name == "takv" && onlyAttrs(c, {"device", "platform", "os", "version"})) {
                appendString(takv, 1, c.attrOr("device"));
                appendString(takv, 2, c.attrOr("platform"));
                appendString(takv, 3, c.attrOr("os"));
                appendString(takv, 4, c.attrOr("version"));
                hasTakv = true;
                continue;
            }
            if (c.name == "track" && onlyAttrs(c, {"speed", "course"})) {
                const auto sp = strictDouble(c.attrOr("speed"));
                const auto co = strictDouble(c.attrOr("course"));
                if (sp && co) {
                    appendDouble(track, 1, *sp);
                    appendDouble(track, 2, *co);
                    hasTrack = true;
                    continue;
                }
            }
        }
        c.appendXml(rest);
    }
    std::string b;
    if (!rest.empty()) appendBytes(b, 1, rest);
    if (hasContact) appendBytes(b, 2, contact);
    if (hasGroup) appendBytes(b, 3, group);
    if (hasPloc) appendBytes(b, 4, ploc);
    if (hasStatus) appendBytes(b, 5, status);
    if (hasTakv) appendBytes(b, 6, takv);
    if (hasTrack) appendBytes(b, 7, track);
    return b;
}

std::string encodeEventBody(const Event& e) {
    std::string b;
    b.reserve(256);
    appendString(b, 1, e.type);
    appendString(b, 2, e.access);
    appendString(b, 3, e.qos);
    appendString(b, 4, e.opex);
    appendString(b, 5, e.uid);
    appendUint(b, 6, millis(e.time));
    appendUint(b, 7, millis(e.start));
    appendUint(b, 8, millis(e.stale));
    appendString(b, 9, e.how);
    appendDouble(b, 10, e.point.lat);
    appendDouble(b, 11, e.point.lon);
    appendDouble(b, 12, e.point.hae);
    appendDouble(b, 13, e.point.ce);
    appendDouble(b, 14, e.point.le);
    appendBytes(b, 15, encodeDetail(e.detail));
    appendString(b, 16, e.caveat);
    appendString(b, 17, e.releasable);
    return b;
}

bool decodeStrings(std::string_view b, std::array<std::string, 4>& out) {
    return eachField(b, [&](const Field& g) {
        if (g.num >= 1 && g.num <= 4) {
            out[g.num - 1] = g.asString();
        }
        return true;
    });
}

bool decodeDetail(std::string_view b, Node& d) {
    std::string_view xmlDetail;
    std::map<std::string, Node> typed;
    const bool ok = eachField(b, [&](const Field& f) {
        if (f.num >= 1 && f.num <= 7 && f.wire != kBytes) {
            return false;
        }
        std::array<std::string, 4> s{};
        switch (f.num) {
            case 1:
                xmlDetail = f.bytes;
                break;
            case 2: {
                if (!decodeStrings(f.bytes, s)) return false;
                Node n("contact");
                n.setAttr("callsign", s[1]);
                if (!s[0].empty()) n.setAttr("endpoint", s[0]);
                typed["contact"] = std::move(n);
                break;
            }
            case 3:
                if (!decodeStrings(f.bytes, s)) return false;
                typed["__group"] = Node("__group", {{"name", s[0]}, {"role", s[1]}});
                break;
            case 4:
                if (!decodeStrings(f.bytes, s)) return false;
                typed["precisionlocation"] = Node("precisionlocation", {{"geopointsrc", s[0]}, {"altsrc", s[1]}});
                break;
            case 5: {
                std::uint64_t battery = 0;
                if (!eachField(f.bytes, [&](const Field& g) {
                        if (g.num == 1) battery = g.asUint();
                        return true;
                    })) {
                    return false;
                }
                typed["status"] = Node("status", {{"battery", std::to_string(static_cast<std::uint32_t>(battery))}});
                break;
            }
            case 6:
                if (!decodeStrings(f.bytes, s)) return false;
                typed["takv"] = Node("takv", {{"device", s[0]}, {"platform", s[1]}, {"os", s[2]}, {"version", s[3]}});
                break;
            case 7: {
                double speed = 0.0;
                double course = 0.0;
                if (!eachField(f.bytes, [&](const Field& g) {
                        if (g.num == 1) speed = finite(g.asDouble(), 0.0);
                        if (g.num == 2) course = finite(g.asDouble(), 0.0);
                        return true;
                    })) {
                    return false;
                }
                typed["track"] = Node("track", {{"speed", formatFloat(speed)}, {"course", formatFloat(course)}});
                break;
            }
            default:
                break;
        }
        return true;
    });
    if (!ok) {
        return false;
    }
    std::vector<Node> extra;
    std::string text;
    if (!xmlDetail.empty()) {
        std::string wrapped;
        wrapped.reserve(xmlDetail.size() + 17);
        wrapped += "<detail>";
        wrapped.append(xmlDetail);
        wrapped += "</detail>";
        if (auto parsed = parseXml(wrapped)) {
            extra = std::move(parsed->children);
            text = std::move(parsed->text);
        }
    }
    for (const char* name : {"contact", "__group", "precisionlocation", "status", "takv", "track"}) {
        const auto it = typed.find(name);
        if (it == typed.end()) {
            continue;
        }
        bool overridden = false;
        for (const Node& x : extra) {
            overridden = overridden || x.name == name;
        }
        if (!overridden) {
            d.add(it->second);
        }
    }
    for (Node& x : extra) {
        d.add(std::move(x));
    }
    d.text = std::move(text);
    return true;
}

std::optional<Event> decodeEventBody(std::string_view b, std::int64_t nowMs) {
    Event e;
    std::string_view detail;
    bool hasDetail = false;
    const bool ok = eachField(b, [&](const Field& f) {
        switch (f.num) {
            case 1: e.type = f.asString(); break;
            case 2: e.access = f.asString(); break;
            case 3: e.qos = f.asString(); break;
            case 4: e.opex = f.asString(); break;
            case 5: e.uid = f.asString(); break;
            case 6: e.time = fromMillis(f.asUint()); break;
            case 7: e.start = fromMillis(f.asUint()); break;
            case 8: e.stale = fromMillis(f.asUint()); break;
            case 9: e.how = f.asString(); break;
            case 10: e.point.lat = finite(f.asDouble(), 0.0); break;
            case 11: e.point.lon = finite(f.asDouble(), 0.0); break;
            case 12: e.point.hae = finite(f.asDouble(), kUnknown); break;
            case 13: e.point.ce = finite(f.asDouble(), kUnknown); break;
            case 14: e.point.le = finite(f.asDouble(), kUnknown); break;
            case 15:
                if (f.wire != kBytes) return false;
                detail = f.bytes;
                hasDetail = true;
                break;
            case 16: e.caveat = f.asString(); break;
            case 17: e.releasable = f.asString(); break;
            default: break;
        }
        return true;
    });
    if (!ok || e.uid.empty() || e.type.empty()) {
        return std::nullopt;
    }
    e.detail = Node("detail");
    if (hasDetail && !decodeDetail(detail, e.detail)) {
        return std::nullopt;
    }
    e.normalize(nowMs);
    return e;
}

std::optional<Control> decodeControl(std::string_view b) {
    Control c;
    const bool ok = eachField(b, [&](const Field& f) {
        if (f.num == 1) c.minVersion = static_cast<std::uint32_t>(f.asUint());
        if (f.num == 2) c.maxVersion = static_cast<std::uint32_t>(f.asUint());
        if (f.num == 3) c.contactUid = f.asString();
        return true;
    });
    if (!ok) {
        return std::nullopt;
    }
    return c;
}

bool startsWith(std::string_view s, std::string_view prefix) { return s.substr(0, prefix.size()) == prefix; }

bool ambiguous(std::string_view rest) {
    for (std::string_view m : {"<!--", "<![CDATA[", "<?", "<!", "</"}) {
        if (rest.size() < m.size() && startsWith(m, rest)) {
            return true;
        }
    }
    return false;
}

}

std::string appendVarint(std::string out, std::uint64_t value) {
    while (value >= 0x80) {
        out.push_back(static_cast<char>((value & 0x7f) | 0x80));
        value >>= 7;
    }
    out.push_back(static_cast<char>(value));
    return out;
}

std::optional<std::pair<std::uint64_t, std::size_t>> readVarint(std::string_view bytes) {
    std::uint64_t v = 0;
    for (std::size_t i = 0; i < bytes.size(); ++i) {
        if (i == 10) {
            return std::nullopt;
        }
        const auto c = static_cast<unsigned char>(bytes[i]);
        if (i == 9 && c > 1) {
            return std::nullopt;
        }
        v |= static_cast<std::uint64_t>(c & 0x7f) << (7 * i);
        if (c < 0x80) {
            return std::make_pair(v, i + 1);
        }
    }
    return std::nullopt;
}

std::string encodeEvent(const Event& event) {
    std::string out;
    appendBytes(out, 2, encodeEventBody(event));
    return out;
}

std::string encodeControl(const Control& control) {
    std::string c;
    appendUint(c, 1, control.minVersion);
    appendUint(c, 2, control.maxVersion);
    appendString(c, 3, control.contactUid);
    std::string out;
    appendBytes(out, 1, c);
    return out;
}

std::optional<Message> decodeMessage(std::string_view bytes, std::int64_t nowMs) {
    Message m;
    const bool ok = eachField(bytes, [&](const Field& f) {
        switch (f.num) {
            case 1: {
                if (f.wire != kBytes) return false;
                auto c = decodeControl(f.bytes);
                if (!c) return false;
                m.control = std::move(c);
                break;
            }
            case 2: {
                if (f.wire != kBytes) return false;
                auto e = decodeEventBody(f.bytes, nowMs);
                if (!e) return false;
                m.event = std::move(e);
                break;
            }
            case 3: m.submissionTime = f.asUint(); break;
            case 4: m.creationTime = f.asUint(); break;
            default: break;
        }
        return true;
    });
    if (!ok) {
        return std::nullopt;
    }
    return m;
}

std::optional<Event> decodeEvent(std::string_view bytes, std::int64_t nowMs) {
    auto m = decodeMessage(bytes, nowMs);
    if (!m || !m->event) {
        return std::nullopt;
    }
    return std::move(m->event);
}

std::string meshFrame(std::string_view payload) {
    std::string out;
    out.reserve(payload.size() + 3);
    out.push_back(static_cast<char>(kMagic));
    out.push_back(static_cast<char>(kProtocolVersion));
    out.push_back(static_cast<char>(kMagic));
    out.append(payload);
    return out;
}

std::optional<std::string_view> parseMesh(std::string_view datagram) {
    if (datagram.size() < 3 || static_cast<unsigned char>(datagram[0]) != kMagic) {
        return std::nullopt;
    }
    const auto v = readVarint(datagram.substr(1));
    if (!v || v->first == 0 || 1 + v->second >= datagram.size() ||
        static_cast<unsigned char>(datagram[1 + v->second]) != kMagic) {
        return std::nullopt;
    }
    return datagram.substr(2 + v->second);
}

std::string streamFrame(std::string_view payload) {
    std::string out(1, static_cast<char>(kMagic));
    out = appendVarint(std::move(out), payload.size());
    out.append(payload);
    return out;
}

void StreamReader::feed(std::string_view bytes) {
    compact();
    buffer_.append(bytes);
}

void StreamReader::compact() {
    if (start_ > 0 && (start_ == buffer_.size() || start_ > buffer_.size() / 2)) {
        buffer_.erase(0, start_);
        start_ = 0;
    }
}

std::optional<Frame> StreamReader::protoFrame(bool& needMore) {
    needMore = false;
    const std::string_view b = std::string_view(buffer_).substr(start_ + 1);
    std::uint64_t length = 0;
    std::size_t width = 0;
    {
        std::uint64_t v = 0;
        bool done = false;
        for (std::size_t i = 0; i < b.size(); ++i) {
            if (i == 10) {
                error_ = Error::Malformed;
                return std::nullopt;
            }
            const auto c = static_cast<unsigned char>(b[i]);
            if (i == 9 && c > 1) {
                error_ = Error::Malformed;
                return std::nullopt;
            }
            v |= static_cast<std::uint64_t>(c & 0x7f) << (7 * i);
            if (c < 0x80) {
                length = v;
                width = i + 1;
                done = true;
                break;
            }
        }
        if (!done) {
            needMore = true;
            return std::nullopt;
        }
    }
    if (length > max_) {
        error_ = Error::TooLarge;
        return std::nullopt;
    }
    if (b.size() - width < length) {
        needMore = true;
        return std::nullopt;
    }
    Frame f;
    f.proto = true;
    f.data.assign(b.substr(width, static_cast<std::size_t>(length)));
    start_ += 1 + width + static_cast<std::size_t>(length);
    return f;
}

std::optional<Frame> StreamReader::next() {
    if (error_ != Error::None) {
        return std::nullopt;
    }
    while (start_ < buffer_.size()) {
        const auto c = static_cast<unsigned char>(buffer_[start_]);
        if (c == kMagic) {
            bool needMore = false;
            auto f = protoFrame(needMore);
            if (f || error_ != Error::None || needMore) {
                return f;
            }
            return std::nullopt;
        }
        if (c != '<') {
            std::size_t j = start_ + 1;
            while (j < buffer_.size() && buffer_[j] != '<' && static_cast<unsigned char>(buffer_[j]) != kMagic) {
                ++j;
            }
            start_ = j;
            continue;
        }
        const std::string_view rest = std::string_view(buffer_).substr(start_);
        if (rest.size() < 2) {
            return std::nullopt;
        }
        if (rest[1] == '?' || rest[1] == '!') {
            if (ambiguous(rest)) {
                return std::nullopt;
            }
            std::string_view term = ">";
            if (startsWith(rest, "<?")) {
                term = "?>";
            } else if (startsWith(rest, "<!--")) {
                term = "-->";
            }
            const std::size_t j = rest.find(term, 2);
            if (j == std::string_view::npos) {
                if (rest.size() > max_) {
                    error_ = Error::TooLarge;
                }
                return std::nullopt;
            }
            start_ += j + term.size();
            continue;
        }
        if (rest[1] == '/') {
            const std::size_t j = rest.find('>');
            if (j == std::string_view::npos) {
                return std::nullopt;
            }
            start_ += j + 1;
            continue;
        }
        Scan& st = scan_;
        bool complete = false;
        std::size_t end = 0;
        while (st.pos < rest.size()) {
            if (rest[st.pos] != '<') {
                const std::size_t j = rest.find('<', st.pos);
                if (j == std::string_view::npos) {
                    st.pos = rest.size();
                    break;
                }
                st.pos = j;
                continue;
            }
            const std::string_view at = rest.substr(st.pos);
            if (ambiguous(at)) {
                break;
            }
            if (startsWith(at, "<!--")) {
                const std::size_t j = at.find("-->", 4);
                if (j == std::string_view::npos) break;
                st.pos += j + 3;
            } else if (startsWith(at, "<![CDATA[")) {
                const std::size_t j = at.find("]]>", 9);
                if (j == std::string_view::npos) break;
                st.pos += j + 3;
            } else if (startsWith(at, "<?")) {
                const std::size_t j = at.find("?>", 2);
                if (j == std::string_view::npos) break;
                st.pos += j + 2;
            } else if (startsWith(at, "<!")) {
                const std::size_t j = at.find('>');
                if (j == std::string_view::npos) break;
                st.pos += j + 1;
            } else if (startsWith(at, "</")) {
                const std::size_t j = at.find('>');
                if (j == std::string_view::npos) break;
                st.pos += j + 1;
                --st.depth;
                if (st.depth <= 0) {
                    complete = true;
                    end = st.pos;
                    break;
                }
            } else {
                char quote = 0;
                std::size_t j = std::string_view::npos;
                for (std::size_t k = 1; k < at.size(); ++k) {
                    const char ch = at[k];
                    if (quote != 0) {
                        if (ch == quote) quote = 0;
                        continue;
                    }
                    if (ch == '"' || ch == '\'') {
                        quote = ch;
                        continue;
                    }
                    if (ch == '>') {
                        j = k;
                        break;
                    }
                }
                if (j == std::string_view::npos) break;
                const bool self = at[j - 1] == '/';
                st.pos += j + 1;
                if (!self) {
                    ++st.depth;
                } else if (st.depth == 0) {
                    complete = true;
                    end = st.pos;
                    break;
                }
            }
        }
        if (!complete) {
            if (st.pos > max_ || rest.size() > max_) {
                error_ = Error::TooLarge;
            }
            return std::nullopt;
        }
        if (end > max_) {
            error_ = Error::TooLarge;
            return std::nullopt;
        }
        Frame f;
        f.data.assign(rest.substr(0, end));
        start_ += end;
        scan_ = Scan{};
        return f;
    }
    return std::nullopt;
}

bool offersProtocol(const Event& event, std::uint32_t version) {
    if (event.type != kProtocolSupport) {
        return false;
    }
    const Node* control = event.detail.child("TakControl");
    if (control == nullptr) {
        return false;
    }
    for (const Node* support : control->all("TakProtocolSupport")) {
        if (support->attrOr("version") == std::to_string(version)) {
            return true;
        }
    }
    return false;
}

Event protocolRequest(std::uint32_t version, std::int64_t nowMs) {
    Event e = makeEvent(newUid(), std::string(kProtocolRequest), "m-g", nowMs, 60000);
    e.point.hae = 0.0;
    e.point.ce = 999999.0;
    e.point.le = 999999.0;
    e.detail.addNew("TakControl").addNew("TakRequest", {{"version", std::to_string(version)}});
    return e;
}

std::optional<bool> protocolAccepted(const Event& event) {
    if (event.type != kProtocolResponse) {
        return std::nullopt;
    }
    const Node* response = event.detail.find({"TakControl", "TakResponse"});
    if (response == nullptr) {
        return false;
    }
    return response->attrOr("status") == "true";
}

Event ping(std::string_view selfUid, std::int64_t nowMs) {
    Event e = makeEvent(std::string(selfUid) + "-ping", std::string(kPing), "h-g-i-g-o", nowMs, 20000);
    e.point.hae = 0.0;
    return e;
}

}
