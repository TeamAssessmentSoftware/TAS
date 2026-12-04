#include "sa/meshtastic/Meshtastic.h"

#include <zlib.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cctype>
#include <cstring>
#include <tuple>

namespace sa::meshtastic {
namespace {

struct Field {
    std::uint32_t number = 0;
    int wire = 0;
    std::uint64_t value = 0;
    const std::uint8_t* bytes = nullptr;
    std::size_t size = 0;
};

class Reader {
public:
    Reader(const std::uint8_t* data, std::size_t size) : p_(data), end_(data + size) {}

    bool next(Field& f) {
        if (p_ >= end_) {
            return false;
        }
        std::uint64_t key = 0;
        if (!varint(key)) {
            return fail();
        }
        f = Field{};
        f.number = static_cast<std::uint32_t>(key >> 3);
        f.wire = static_cast<int>(key & 7u);
        if (f.number == 0) {
            return fail();
        }
        switch (f.wire) {
            case 0:
                if (!varint(f.value)) {
                    return fail();
                }
                return true;
            case 1:
                if (end_ - p_ < 8) {
                    return fail();
                }
                for (int i = 7; i >= 0; --i) {
                    f.value = (f.value << 8) | p_[i];
                }
                p_ += 8;
                return true;
            case 2: {
                std::uint64_t len = 0;
                if (!varint(len) || len > static_cast<std::uint64_t>(end_ - p_)) {
                    return fail();
                }
                f.bytes = p_;
                f.size = static_cast<std::size_t>(len);
                p_ += len;
                return true;
            }
            case 5:
                if (end_ - p_ < 4) {
                    return fail();
                }
                f.value = static_cast<std::uint64_t>(p_[0]) | (static_cast<std::uint64_t>(p_[1]) << 8) |
                          (static_cast<std::uint64_t>(p_[2]) << 16) | (static_cast<std::uint64_t>(p_[3]) << 24);
                p_ += 4;
                return true;
            default:
                return fail();
        }
    }

    bool ok() const { return ok_; }

private:
    bool varint(std::uint64_t& out) {
        out = 0;
        for (int shift = 0; shift < 64 && p_ < end_; shift += 7) {
            const std::uint8_t b = *p_++;
            out |= static_cast<std::uint64_t>(b & 0x7Fu) << shift;
            if ((b & 0x80u) == 0) {
                return true;
            }
        }
        return false;
    }

    bool fail() {
        ok_ = false;
        p_ = end_;
        return false;
    }

    const std::uint8_t* p_;
    const std::uint8_t* end_;
    bool ok_ = true;
};

template <typename Fn>
bool each(const std::uint8_t* data, std::size_t size, Fn&& fn) {
    Reader r(data, size);
    Field f;
    while (r.next(f)) {
        fn(f);
    }
    return r.ok();
}

std::string text(const Field& f) {
    return f.wire == 2 ? std::string(reinterpret_cast<const char*>(f.bytes), f.size) : std::string();
}

std::int32_t asInt32(const Field& f) {
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(f.value & 0xFFFFFFFFu));
}

class Writer {
public:
    void varint(std::uint32_t number, std::uint64_t value) {
        key(number, 0);
        raw(value);
    }
    void int32(std::uint32_t number, std::int32_t value) {
        if (value != 0) {
            varint(number, static_cast<std::uint64_t>(static_cast<std::int64_t>(value)));
        }
    }
    void uint32(std::uint32_t number, std::uint32_t value) {
        if (value != 0) {
            varint(number, value);
        }
    }
    void fixed32(std::uint32_t number, std::uint32_t value) {
        if (value != 0) {
            key(number, 5);
            for (int i = 0; i < 4; ++i) {
                out.push_back(static_cast<std::uint8_t>((value >> (8 * i)) & 0xFFu));
            }
        }
    }
    void bytes(std::uint32_t number, const std::uint8_t* data, std::size_t size) {
        key(number, 2);
        raw(size);
        out.insert(out.end(), data, data + size);
    }
    void string(std::uint32_t number, std::string_view s) {
        if (!s.empty()) {
            bytes(number, reinterpret_cast<const std::uint8_t*>(s.data()), s.size());
        }
    }
    void message(std::uint32_t number, const Writer& sub) { bytes(number, sub.out.data(), sub.out.size()); }

    Bytes out;

private:
    void key(std::uint32_t number, int wire) { raw((static_cast<std::uint64_t>(number) << 3) | static_cast<std::uint64_t>(wire)); }
    void raw(std::uint64_t v) {
        while (v >= 0x80u) {
            out.push_back(static_cast<std::uint8_t>((v & 0x7Fu) | 0x80u));
            v >>= 7;
        }
        out.push_back(static_cast<std::uint8_t>(v));
    }
};

struct TakParts {
    bool compressed = false;
    std::string callsign;
    std::string deviceCallsign;
    int role = 0;
    int team = 0;
    std::optional<std::uint32_t> battery;
    std::optional<TakPli> pli;
    std::optional<TakChat> chat;
};

std::optional<TakParts> decodeTak(const Bytes& payload) {
    TakParts t;
    const bool ok = each(payload.data(), payload.size(), [&](const Field& f) {
        switch (f.number) {
            case 1:
                t.compressed = f.value != 0;
                break;
            case 2:
                each(f.bytes, f.size, [&](const Field& c) {
                    if (c.number == 1) t.callsign = text(c);
                    if (c.number == 2) t.deviceCallsign = text(c);
                });
                break;
            case 3:
                each(f.bytes, f.size, [&](const Field& g) {
                    if (g.number == 1) t.role = static_cast<int>(g.value);
                    if (g.number == 2) t.team = static_cast<int>(g.value);
                });
                break;
            case 4:
                t.battery = 0;
                each(f.bytes, f.size, [&](const Field& s) {
                    if (s.number == 1) t.battery = static_cast<std::uint32_t>(s.value);
                });
                break;
            case 5: {
                TakPli p;
                each(f.bytes, f.size, [&](const Field& l) {
                    switch (l.number) {
                        case 1: p.latitudeI = asInt32(l); break;
                        case 2: p.longitudeI = asInt32(l); break;
                        case 3: p.altitude = asInt32(l); break;
                        case 4: p.speed = static_cast<std::uint32_t>(l.value); break;
                        case 5: p.course = static_cast<std::uint32_t>(l.value); break;
                        default: break;
                    }
                });
                t.pli = p;
                break;
            }
            case 6: {
                TakChat c;
                each(f.bytes, f.size, [&](const Field& g) {
                    if (g.number == 1) c.message = text(g);
                    if (g.number == 2) c.to = text(g);
                });
                t.chat = c;
                break;
            }
            default:
                break;
        }
    });
    if (!ok) {
        return std::nullopt;
    }
    return t;
}

std::pair<std::string, std::string> splitDevice(const std::string& combined) {
    const auto bar = combined.find('|');
    if (bar == std::string::npos) {
        return {combined, std::string()};
    }
    return {combined.substr(0, bar), combined.substr(bar + 1)};
}

std::optional<Bytes> inflateWith(const Bytes& in, int windowBits) {
    z_stream s{};
    if (inflateInit2(&s, windowBits) != Z_OK) {
        return std::nullopt;
    }
    Bytes out;
    std::array<std::uint8_t, 4096> chunk{};
    s.next_in = const_cast<Bytef*>(in.data());
    s.avail_in = static_cast<uInt>(in.size());
    int rc = Z_OK;
    while (rc == Z_OK) {
        s.next_out = chunk.data();
        s.avail_out = static_cast<uInt>(chunk.size());
        rc = inflate(&s, Z_NO_FLUSH);
        if (rc != Z_OK && rc != Z_STREAM_END) {
            inflateEnd(&s);
            return std::nullopt;
        }
        out.insert(out.end(), chunk.data(), chunk.data() + (chunk.size() - s.avail_out));
        if (out.size() > 65536) {
            inflateEnd(&s);
            return std::nullopt;
        }
        if (rc == Z_OK && s.avail_in == 0 && s.avail_out != 0) {
            break;
        }
    }
    inflateEnd(&s);
    if (rc != Z_STREAM_END) {
        return std::nullopt;
    }
    return out;
}

std::optional<PacketMeta> decodeMeshPacket(const Field& packet, std::uint32_t& port, Bytes& payload, bool& encrypted) {
    PacketMeta meta;
    bool decoded = false;
    const bool ok = each(packet.bytes, packet.size, [&](const Field& f) {
        switch (f.number) {
            case 1: meta.from = static_cast<std::uint32_t>(f.value); break;
            case 2: meta.to = static_cast<std::uint32_t>(f.value); break;
            case 3: meta.channel = static_cast<std::uint32_t>(f.value); break;
            case 4:
                decoded = true;
                each(f.bytes, f.size, [&](const Field& d) {
                    if (d.number == 1) port = static_cast<std::uint32_t>(d.value);
                    if (d.number == 2 && d.wire == 2) payload.assign(d.bytes, d.bytes + d.size);
                });
                break;
            case 5: encrypted = true; break;
            case 6: meta.id = static_cast<std::uint32_t>(f.value); break;
            default: break;
        }
    });
    if (!ok) {
        return std::nullopt;
    }
    if (!decoded) {
        encrypted = true;
    }
    return meta;
}

Event packetEvent(const PacketMeta& meta, std::uint32_t port, const Bytes& payload) {
    switch (static_cast<Port>(port)) {
        case Port::AtakPlugin: {
            const auto t = decodeTak(payload);
            if (!t) {
                return IgnoredEvent{meta, port, "undecodable TAKPacket"};
            }
            if (t->compressed) {
                return IgnoredEvent{meta, port, "compressed TAKPacket"};
            }
            const auto [uid, messageId] = splitDevice(t->deviceCallsign);
            if (t->pli) {
                TakPli p = *t->pli;
                p.callsign = t->callsign;
                p.uid = uid.empty() ? nodeId(meta.from) : uid;
                p.role = t->role;
                p.team = t->team;
                p.battery = t->battery;
                return TakPliEvent{meta, p};
            }
            if (t->chat) {
                TakChat c = *t->chat;
                c.callsign = t->callsign;
                c.uid = uid.empty() ? nodeId(meta.from) : uid;
                c.messageId = messageId;
                return TakChatEvent{meta, c};
            }
            return IgnoredEvent{meta, port, "TAKPacket without PLI or chat"};
        }
        case Port::Position:
            if (const auto p = decodePosition(payload); p && p->hasLatLon) {
                return PositionEvent{meta, *p};
            }
            return IgnoredEvent{meta, port, "position without a fix"};
        case Port::NodeInfo:
            if (const auto u = decodeUser(payload)) {
                return UserEvent{meta, *u};
            }
            return IgnoredEvent{meta, port, "undecodable user"};
        case Port::Text:
            return TextEvent{meta, std::string(payload.begin(), payload.end())};
        case Port::AtakForwarder:
            if (const auto xml = inflateCot(payload)) {
                return CotXmlEvent{meta, *xml};
            }
            return IgnoredEvent{meta, port, "ATAK forwarder payload that is not CoT"};
        case Port::AtakPluginV2:
            return IgnoredEvent{meta, port, "TAKPacketV2 is not decoded yet"};
    }
    return IgnoredEvent{meta, port, "unhandled port"};
}

}  // namespace

std::optional<TakPli> decodeTakPli(const Bytes& payload) {
    const auto t = decodeTak(payload);
    if (!t || t->compressed || !t->pli) {
        return std::nullopt;
    }
    TakPli p = *t->pli;
    p.callsign = t->callsign;
    p.uid = splitDevice(t->deviceCallsign).first;
    p.role = t->role;
    p.team = t->team;
    p.battery = t->battery;
    return p;
}

std::optional<TakChat> decodeTakChat(const Bytes& payload) {
    const auto t = decodeTak(payload);
    if (!t || t->compressed || !t->chat) {
        return std::nullopt;
    }
    TakChat c = *t->chat;
    c.callsign = t->callsign;
    std::tie(c.uid, c.messageId) = splitDevice(t->deviceCallsign);
    return c;
}

bool takPacketCompressed(const Bytes& payload) {
    const auto t = decodeTak(payload);
    return t && t->compressed;
}

std::optional<Position> decodePosition(const Bytes& payload) {
    Position p;
    bool lat = false;
    bool lon = false;
    const bool ok = each(payload.data(), payload.size(), [&](const Field& f) {
        switch (f.number) {
            case 1: p.latitudeI = asInt32(f); lat = true; break;
            case 2: p.longitudeI = asInt32(f); lon = true; break;
            case 3: p.altitude = asInt32(f); break;
            case 4: p.time = static_cast<std::uint32_t>(f.value); break;
            case 15: p.groundSpeed = static_cast<std::uint32_t>(f.value); break;
            case 16: p.groundTrack = static_cast<std::uint32_t>(f.value); break;
            default: break;
        }
    });
    if (!ok) {
        return std::nullopt;
    }
    p.hasLatLon = lat && lon && !(p.latitudeI == 0 && p.longitudeI == 0);
    return p;
}

std::optional<User> decodeUser(const Bytes& payload) {
    User u;
    const bool ok = each(payload.data(), payload.size(), [&](const Field& f) {
        if (f.number == 1) u.id = text(f);
        if (f.number == 2) u.longName = text(f);
        if (f.number == 3) u.shortName = text(f);
    });
    if (!ok) {
        return std::nullopt;
    }
    return u;
}

std::optional<std::string> inflateCot(const Bytes& payload) {
    const auto looksLikeCot = [](const std::string& s) {
        return s.find("<event") != std::string::npos;
    };
    for (const int bits : {15, -15}) {
        if (const auto out = inflateWith(payload, bits)) {
            std::string s(out->begin(), out->end());
            if (looksLikeCot(s)) {
                return s;
            }
        }
    }
    std::string raw(payload.begin(), payload.end());
    if (!raw.empty() && raw.front() == '<' && looksLikeCot(raw)) {
        return raw;
    }
    return std::nullopt;
}

std::optional<Event> decodeFromRadio(const Bytes& message) {
    std::optional<Event> event;
    const bool ok = each(message.data(), message.size(), [&](const Field& f) {
        switch (f.number) {
            case 2: {
                std::uint32_t port = 0;
                Bytes payload;
                bool encrypted = false;
                if (const auto meta = decodeMeshPacket(f, port, payload, encrypted)) {
                    event = encrypted ? Event{IgnoredEvent{*meta, 0, "encrypted for another channel"}}
                                      : packetEvent(*meta, port, payload);
                }
                break;
            }
            case 3: {
                MyInfo m;
                each(f.bytes, f.size, [&](const Field& g) {
                    if (g.number == 1) m.nodeNum = static_cast<std::uint32_t>(g.value);
                });
                event = m;
                break;
            }
            case 4: {
                NodeInfo n;
                each(f.bytes, f.size, [&](const Field& g) {
                    if (g.number == 1) n.nodeNum = static_cast<std::uint32_t>(g.value);
                    if (g.number == 2) n.user = decodeUser(Bytes(g.bytes, g.bytes + g.size));
                    if (g.number == 3) {
                        const auto p = decodePosition(Bytes(g.bytes, g.bytes + g.size));
                        if (p && p->hasLatLon) n.position = p;
                    }
                });
                event = n;
                break;
            }
            case 7:
                event = ConfigComplete{static_cast<std::uint32_t>(f.value)};
                break;
            default:
                break;
        }
    });
    if (!ok) {
        return std::nullopt;
    }
    return event;
}

void StreamDecoder::feed(const std::uint8_t* data, std::size_t size) {
    buffer_.insert(buffer_.end(), data, data + size);
    std::size_t i = 0;
    while (true) {
        while (i < buffer_.size() && buffer_[i] != 0x94) {
            ++i;
            ++skipped_;
        }
        if (buffer_.size() - i < 2) {
            break;
        }
        if (buffer_[i + 1] != 0xC3) {
            ++i;
            ++skipped_;
            continue;
        }
        if (buffer_.size() - i < 4) {
            break;
        }
        const std::size_t len = (static_cast<std::size_t>(buffer_[i + 2]) << 8) | buffer_[i + 3];
        if (len > kMaxFrame) {
            ++i;
            ++skipped_;
            continue;
        }
        if (buffer_.size() - i < 4 + len) {
            break;
        }
        const Bytes message(buffer_.begin() + static_cast<std::ptrdiff_t>(i + 4),
                            buffer_.begin() + static_cast<std::ptrdiff_t>(i + 4 + len));
        if (auto e = decodeFromRadio(message)) {
            events_.push_back(std::move(*e));
        }
        i += 4 + len;
    }
    buffer_.erase(buffer_.begin(), buffer_.begin() + static_cast<std::ptrdiff_t>(i));
}

std::vector<Event> StreamDecoder::take() {
    std::vector<Event> out;
    out.swap(events_);
    return out;
}

Bytes encodeTakPli(const OurPli& pli) {
    Writer contact;
    contact.string(1, pli.callsign);
    contact.string(2, pli.uid);
    Writer group;
    group.uint32(1, static_cast<std::uint32_t>(pli.role));
    group.uint32(2, static_cast<std::uint32_t>(pli.team));
    Writer body;
    body.fixed32(1, static_cast<std::uint32_t>(static_cast<std::int32_t>(std::llround(pli.lat * 1e7))));
    body.fixed32(2, static_cast<std::uint32_t>(static_cast<std::int32_t>(std::llround(pli.lon * 1e7))));
    body.int32(3, static_cast<std::int32_t>(std::llround(pli.altitude)));
    body.uint32(4, static_cast<std::uint32_t>(std::max(0.0, std::round(pli.speedMps))));
    if (pli.courseDeg) {
        body.uint32(5, static_cast<std::uint32_t>(std::llround(std::fmod(std::fmod(*pli.courseDeg, 360.0) + 360.0, 360.0))) % 360u);
    }
    Writer t;
    t.message(2, contact);
    if (!group.out.empty()) {
        t.message(3, group);
    }
    if (pli.battery) {
        Writer status;
        status.uint32(1, *pli.battery);
        t.message(4, status);
    }
    t.message(5, body);
    return t.out;
}

Bytes encodeTakChat(const OurChat& chat) {
    Writer contact;
    contact.string(1, chat.callsign);
    contact.string(2, chat.messageId.empty() ? chat.uid : chat.uid + "|" + chat.messageId);
    Writer body;
    body.string(1, chat.message);
    body.string(2, kAllChatRooms);
    Writer t;
    t.message(2, contact);
    t.message(6, body);
    return t.out;
}

Bytes frame(const Bytes& message) {
    Bytes out{0x94, 0xC3, static_cast<std::uint8_t>((message.size() >> 8) & 0xFFu), static_cast<std::uint8_t>(message.size() & 0xFFu)};
    out.insert(out.end(), message.begin(), message.end());
    return out;
}

Bytes wantConfigFrame(std::uint32_t id) {
    Writer w;
    w.varint(3, id);
    return frame(w.out);
}

Bytes heartbeatFrame() {
    Writer hb;
    Writer w;
    w.message(7, hb);
    return frame(w.out);
}

Bytes toRadioFrame(Port port, const Bytes& payload, std::uint32_t channel, std::uint32_t to) {
    Writer data;
    data.varint(1, static_cast<std::uint32_t>(port));
    data.bytes(2, payload.data(), payload.size());
    Writer packet;
    packet.fixed32(2, to);
    packet.uint32(3, channel);
    packet.message(4, data);
    Writer w;
    w.message(1, packet);
    return frame(w.out);
}

namespace {

constexpr std::array<const char*, 15> kTeams = {"Cyan", "White", "Yellow", "Orange", "Magenta", "Red", "Maroon", "Purple",
                                                "Dark Blue", "Blue", "Cyan", "Teal", "Green", "Dark Green", "Brown"};
constexpr std::array<const char*, 9> kRoles = {"Team Member", "Team Member", "Team Lead", "HQ", "Sniper", "Medic",
                                               "Forward Observer", "RTO", "K9"};

std::string squash(std::string_view s) {
    std::string out;
    for (const char c : s) {
        if (c != ' ' && c != '_' && c != '-') {
            out.push_back(static_cast<char>(std::tolower(static_cast<unsigned char>(c))));
        }
    }
    return out;
}

}  // namespace

std::string teamName(int team) {
    return team >= 0 && team < static_cast<int>(kTeams.size()) ? kTeams[static_cast<std::size_t>(team)] : "Cyan";
}

int teamFromName(std::string_view name) {
    const std::string want = squash(name);
    for (std::size_t i = 1; i < kTeams.size(); ++i) {
        if (squash(kTeams[i]) == want) {
            return static_cast<int>(i);
        }
    }
    return 10;
}

std::string roleName(int role) {
    return role >= 0 && role < static_cast<int>(kRoles.size()) ? kRoles[static_cast<std::size_t>(role)] : "Team Member";
}

int roleFromName(std::string_view name) {
    const std::string want = squash(name);
    for (std::size_t i = 1; i < kRoles.size(); ++i) {
        if (squash(kRoles[i]) == want) {
            return static_cast<int>(i);
        }
    }
    return 1;
}

std::string nodeId(std::uint32_t nodeNum) {
    static constexpr char kHex[] = "0123456789abcdef";
    std::string s = "!";
    for (int shift = 28; shift >= 0; shift -= 4) {
        s.push_back(kHex[(nodeNum >> shift) & 0xFu]);
    }
    return s;
}

}  // namespace sa::meshtastic
