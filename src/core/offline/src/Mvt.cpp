#include "sa/offline/Mvt.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <numbers>

namespace sa::offline {
namespace {

struct Reader {
    std::string_view b;
    std::size_t p = 0;

    bool done() const { return p >= b.size(); }

    bool varint(std::uint64_t& out) {
        out = 0;
        for (int shift = 0; shift < 64; shift += 7) {
            if (p >= b.size()) {
                return false;
            }
            const auto byte = static_cast<unsigned char>(b[p++]);
            out |= static_cast<std::uint64_t>(byte & 0x7Fu) << shift;
            if ((byte & 0x80u) == 0) {
                return true;
            }
        }
        return false;
    }

    bool bytes(std::string_view& out) {
        std::uint64_t n = 0;
        if (!varint(n) || n > b.size() - p) {
            return false;
        }
        out = b.substr(p, static_cast<std::size_t>(n));
        p += static_cast<std::size_t>(n);
        return true;
    }

    bool skip(int wire) {
        std::uint64_t v = 0;
        std::string_view s;
        switch (wire) {
            case 0:
                return varint(v);
            case 1:
                if (b.size() - p < 8) {
                    return false;
                }
                p += 8;
                return true;
            case 2:
                return bytes(s);
            case 5:
                if (b.size() - p < 4) {
                    return false;
                }
                p += 4;
                return true;
            default:
                return false;
        }
    }
};

bool packed(std::string_view s, std::vector<std::uint32_t>& out) {
    Reader r{s};
    while (!r.done()) {
        std::uint64_t v = 0;
        if (!r.varint(v)) {
            return false;
        }
        out.push_back(static_cast<std::uint32_t>(v));
    }
    return true;
}

std::int32_t zigzag(std::uint32_t v) { return static_cast<std::int32_t>((v >> 1) ^ (~(v & 1) + 1)); }

std::optional<MvtValue> decodeValue(std::string_view s) {
    Reader r{s};
    std::optional<MvtValue> out;
    while (!r.done()) {
        std::uint64_t key = 0;
        if (!r.varint(key)) {
            return std::nullopt;
        }
        const int field = static_cast<int>(key >> 3);
        const int wire = static_cast<int>(key & 7);
        std::uint64_t v = 0;
        std::string_view text;
        if (field == 1 && wire == 2 && r.bytes(text)) {
            out = std::string(text);
        } else if (field == 2 && wire == 5 && r.b.size() - r.p >= 4) {
            float f = 0.0f;
            std::memcpy(&f, r.b.data() + r.p, 4);
            r.p += 4;
            out = static_cast<double>(f);
        } else if (field == 3 && wire == 1 && r.b.size() - r.p >= 8) {
            double d = 0.0;
            std::memcpy(&d, r.b.data() + r.p, 8);
            r.p += 8;
            out = d;
        } else if ((field == 4 || field == 5) && wire == 0 && r.varint(v)) {
            out = field == 4 ? static_cast<double>(static_cast<std::int64_t>(v)) : static_cast<double>(v);
        } else if (field == 6 && wire == 0 && r.varint(v)) {
            out = static_cast<double>(static_cast<std::int64_t>((v >> 1) ^ (~(v & 1) + 1)));
        } else if (field == 7 && wire == 0 && r.varint(v)) {
            out = v != 0;
        } else if (!r.skip(wire)) {
            return std::nullopt;
        }
    }
    return out;
}

std::vector<std::vector<std::pair<double, double>>> decodeGeometry(const std::vector<std::uint32_t>& cmds) {
    std::vector<std::vector<std::pair<double, double>>> parts;
    std::int64_t x = 0;
    std::int64_t y = 0;
    std::size_t i = 0;
    while (i < cmds.size()) {
        const std::uint32_t header = cmds[i++];
        const std::uint32_t id = header & 7;
        const std::uint32_t count = header >> 3;
        if (id == 1 || id == 2) {
            for (std::uint32_t k = 0; k < count; ++k) {
                if (i + 2 > cmds.size()) {
                    return parts;
                }
                x += zigzag(cmds[i]);
                y += zigzag(cmds[i + 1]);
                i += 2;
                if (id == 1) {
                    parts.emplace_back();
                }
                if (parts.empty()) {
                    parts.emplace_back();
                }
                parts.back().emplace_back(static_cast<double>(x), static_cast<double>(y));
            }
        } else if (id == 7) {
            if (!parts.empty() && !parts.back().empty()) {
                parts.back().push_back(parts.back().front());
            }
        } else {
            return parts;
        }
    }
    return parts;
}

}  // namespace

std::string MvtFeature::text(const std::string& key) const {
    const auto it = properties.find(key);
    if (it == properties.end()) {
        return {};
    }
    if (const auto* s = std::get_if<std::string>(&it->second)) {
        return *s;
    }
    if (const auto* d = std::get_if<double>(&it->second)) {
        char buf[32];
        std::snprintf(buf, sizeof buf, "%g", *d);
        return buf;
    }
    return std::get<bool>(it->second) ? "true" : "false";
}

GeoCoord tileToGeo(int z, int x, int y, double px, double py, double extent) {
    const double n = std::ldexp(1.0, z);
    const double fx = (static_cast<double>(x) + px / extent) / n;
    const double fy = (static_cast<double>(y) + py / extent) / n;
    return GeoCoord{fx * 360.0 - 180.0, std::atan(std::sinh(std::numbers::pi * (1.0 - 2.0 * fy))) * 180.0 / std::numbers::pi};
}

std::optional<MvtLayers> decodeMvt(std::string_view bytes, int z, int x, int y, const std::set<std::string>* only) {
    MvtLayers out;
    Reader tile{bytes};
    while (!tile.done()) {
        std::uint64_t key = 0;
        if (!tile.varint(key)) {
            return std::nullopt;
        }
        if ((key >> 3) != 3 || (key & 7) != 2) {
            if (!tile.skip(static_cast<int>(key & 7))) {
                return std::nullopt;
            }
            continue;
        }
        std::string_view layerBytes;
        if (!tile.bytes(layerBytes)) {
            return std::nullopt;
        }
        Reader layer{layerBytes};
        std::string name;
        std::vector<std::string> keys;
        std::vector<MvtValue> values;
        std::vector<std::string_view> features;
        double extent = 4096.0;
        while (!layer.done()) {
            std::uint64_t lk = 0;
            if (!layer.varint(lk)) {
                return std::nullopt;
            }
            const int field = static_cast<int>(lk >> 3);
            const int wire = static_cast<int>(lk & 7);
            std::string_view s;
            std::uint64_t v = 0;
            if (field == 1 && wire == 2 && layer.bytes(s)) {
                name = std::string(s);
            } else if (field == 2 && wire == 2 && layer.bytes(s)) {
                features.push_back(s);
            } else if (field == 3 && wire == 2 && layer.bytes(s)) {
                keys.emplace_back(s);
            } else if (field == 4 && wire == 2 && layer.bytes(s)) {
                values.push_back(decodeValue(s).value_or(MvtValue{std::string()}));
            } else if (field == 5 && wire == 0 && layer.varint(v)) {
                extent = v > 0 ? static_cast<double>(v) : 4096.0;
            } else if (!layer.skip(wire)) {
                return std::nullopt;
            }
        }
        if (only != nullptr && only->find(name) == only->end()) {
            continue;
        }
        std::vector<MvtFeature>& target = out[name];
        for (const std::string_view fb : features) {
            Reader f{fb};
            MvtFeature feature;
            std::vector<std::uint32_t> tags;
            std::vector<std::uint32_t> geometry;
            while (!f.done()) {
                std::uint64_t fk = 0;
                if (!f.varint(fk)) {
                    return std::nullopt;
                }
                const int field = static_cast<int>(fk >> 3);
                const int wire = static_cast<int>(fk & 7);
                std::string_view s;
                std::uint64_t v = 0;
                if (field == 2 && wire == 2 && f.bytes(s)) {
                    packed(s, tags);
                } else if (field == 3 && wire == 0 && f.varint(v)) {
                    feature.type = v <= 3 ? static_cast<MvtGeometry>(v) : MvtGeometry::Unknown;
                } else if (field == 4 && wire == 2 && f.bytes(s)) {
                    packed(s, geometry);
                } else if (!f.skip(wire)) {
                    return std::nullopt;
                }
            }
            for (std::size_t t = 0; t + 1 < tags.size(); t += 2) {
                if (tags[t] < keys.size() && tags[t + 1] < values.size()) {
                    feature.properties[keys[tags[t]]] = values[tags[t + 1]];
                }
            }
            for (const auto& part : decodeGeometry(geometry)) {
                std::vector<GeoCoord> coords;
                coords.reserve(part.size());
                for (const auto& [px, py] : part) {
                    coords.push_back(tileToGeo(z, x, y, px, py, extent));
                }
                feature.parts.push_back(std::move(coords));
            }
            if (feature.type == MvtGeometry::Point && feature.parts.size() > 1) {
                std::vector<GeoCoord> merged;
                for (const auto& part : feature.parts) {
                    merged.insert(merged.end(), part.begin(), part.end());
                }
                feature.parts = {std::move(merged)};
            }
            target.push_back(std::move(feature));
        }
    }
    return out;
}

}  // namespace sa::offline
