#include "sa/datapkg/Zip.h"

#include <zlib-ng.h>

#include <algorithm>
#include <cstring>

namespace sa::datapkg {
namespace {

constexpr std::uint32_t kLocal = 0x04034b50;
constexpr std::uint32_t kCentral = 0x02014b50;
constexpr std::uint32_t kEnd = 0x06054b50;
constexpr std::uint16_t kStored = 0;
constexpr std::uint16_t kDeflate = 8;
constexpr std::uint16_t kUtf8 = 0x0800;
constexpr std::uint16_t kDosTime = 0;
constexpr std::uint16_t kDosDate = (46 << 9) | (1 << 5) | 1;

void put16(std::string& out, std::uint16_t v) {
    out.push_back(static_cast<char>(v & 0xff));
    out.push_back(static_cast<char>((v >> 8) & 0xff));
}

void put32(std::string& out, std::uint32_t v) {
    for (int i = 0; i < 4; ++i) {
        out.push_back(static_cast<char>((v >> (8 * i)) & 0xff));
    }
}

std::uint16_t get16(std::string_view b, std::size_t at) {
    return static_cast<std::uint16_t>(static_cast<unsigned char>(b[at]) | (static_cast<unsigned char>(b[at + 1]) << 8));
}

std::uint32_t get32(std::string_view b, std::size_t at) {
    return static_cast<std::uint32_t>(get16(b, at)) | (static_cast<std::uint32_t>(get16(b, at + 2)) << 16);
}

std::optional<std::string> deflateRaw(std::string_view data) {
    zng_stream zs{};
    if (zng_deflateInit2(&zs, Z_DEFAULT_COMPRESSION, Z_DEFLATED, -MAX_WBITS, 8, Z_DEFAULT_STRATEGY) != Z_OK) {
        return std::nullopt;
    }
    std::string out(zng_deflateBound(&zs, static_cast<unsigned long>(data.size())), '\0');
    zs.next_in = reinterpret_cast<const std::uint8_t*>(data.data());
    zs.avail_in = static_cast<std::uint32_t>(data.size());
    zs.next_out = reinterpret_cast<std::uint8_t*>(out.data());
    zs.avail_out = static_cast<std::uint32_t>(out.size());
    const int rc = zng_deflate(&zs, Z_FINISH);
    const std::size_t produced = out.size() - zs.avail_out;
    zng_deflateEnd(&zs);
    if (rc != Z_STREAM_END) {
        return std::nullopt;
    }
    out.resize(produced);
    return out;
}

std::optional<std::string> inflateRaw(std::string_view data, std::size_t expected, std::size_t limit) {
    if (expected > limit) {
        return std::nullopt;
    }
    zng_stream zs{};
    if (zng_inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
        return std::nullopt;
    }
    std::string out(std::max<std::size_t>(expected, 1), '\0');
    zs.next_in = reinterpret_cast<const std::uint8_t*>(data.data());
    zs.avail_in = static_cast<std::uint32_t>(data.size());
    zs.next_out = reinterpret_cast<std::uint8_t*>(out.data());
    zs.avail_out = static_cast<std::uint32_t>(out.size());
    const int rc = zng_inflate(&zs, Z_FINISH);
    const std::size_t produced = out.size() - zs.avail_out;
    zng_inflateEnd(&zs);
    if (rc != Z_STREAM_END || produced != expected) {
        return std::nullopt;
    }
    out.resize(produced);
    return out;
}

}  // namespace

std::uint32_t crc32(std::string_view data) {
    return static_cast<std::uint32_t>(zng_crc32(0, reinterpret_cast<const std::uint8_t*>(data.data()), static_cast<std::uint32_t>(data.size())));
}

std::string writeZip(const std::vector<ZipEntry>& entries) {
    std::string out;
    std::string central;
    std::uint16_t count = 0;
    for (const ZipEntry& e : entries) {
        const std::uint32_t crc = crc32(e.data);
        const auto packed = deflateRaw(e.data);
        const bool deflated = packed && packed->size() < e.data.size();
        const std::string_view body = deflated ? std::string_view(*packed) : std::string_view(e.data);
        const std::uint32_t offset = static_cast<std::uint32_t>(out.size());
        const std::uint16_t method = deflated ? kDeflate : kStored;
        put32(out, kLocal);
        put16(out, 20);
        put16(out, kUtf8);
        put16(out, method);
        put16(out, kDosTime);
        put16(out, kDosDate);
        put32(out, crc);
        put32(out, static_cast<std::uint32_t>(body.size()));
        put32(out, static_cast<std::uint32_t>(e.data.size()));
        put16(out, static_cast<std::uint16_t>(e.name.size()));
        put16(out, 0);
        out += e.name;
        out += body;

        put32(central, kCentral);
        put16(central, 20);
        put16(central, 20);
        put16(central, kUtf8);
        put16(central, method);
        put16(central, kDosTime);
        put16(central, kDosDate);
        put32(central, crc);
        put32(central, static_cast<std::uint32_t>(body.size()));
        put32(central, static_cast<std::uint32_t>(e.data.size()));
        put16(central, static_cast<std::uint16_t>(e.name.size()));
        put16(central, 0);
        put16(central, 0);
        put16(central, 0);
        put16(central, 0);
        put32(central, 0);
        put32(central, offset);
        central += e.name;
        ++count;
    }
    const std::uint32_t centralAt = static_cast<std::uint32_t>(out.size());
    out += central;
    put32(out, kEnd);
    put16(out, 0);
    put16(out, 0);
    put16(out, count);
    put16(out, count);
    put32(out, static_cast<std::uint32_t>(central.size()));
    put32(out, centralAt);
    put16(out, 0);
    return out;
}

std::optional<std::vector<ZipEntry>> readZip(std::string_view b, std::size_t maxTotal) {
    if (b.size() < 22) {
        return std::nullopt;
    }
    std::size_t end = std::string_view::npos;
    const std::size_t lowest = b.size() > 22 + 65535 ? b.size() - 22 - 65535 : 0;
    for (std::size_t at = b.size() - 22 + 1; at-- > lowest;) {
        if (get32(b, at) == kEnd) {
            end = at;
            break;
        }
    }
    if (end == std::string_view::npos) {
        return std::nullopt;
    }
    const std::uint16_t count = get16(b, end + 10);
    std::size_t at = get32(b, end + 16);
    std::vector<ZipEntry> out;
    std::size_t total = 0;
    for (std::uint16_t i = 0; i < count; ++i) {
        if (at + 46 > b.size() || get32(b, at) != kCentral) {
            return std::nullopt;
        }
        const std::uint16_t flags = get16(b, at + 8);
        const std::uint16_t method = get16(b, at + 10);
        const std::uint32_t crc = get32(b, at + 16);
        const std::uint32_t packed = get32(b, at + 20);
        const std::uint32_t size = get32(b, at + 24);
        const std::uint16_t nameLen = get16(b, at + 28);
        const std::uint16_t extraLen = get16(b, at + 30);
        const std::uint16_t commentLen = get16(b, at + 32);
        const std::uint32_t local = get32(b, at + 42);
        if (at + 46 + nameLen > b.size() || (flags & 1) != 0) {
            return std::nullopt;
        }
        std::string name(b.substr(at + 46, nameLen));
        at += 46 + static_cast<std::size_t>(nameLen) + extraLen + commentLen;
        const std::size_t localAt = local;
        if (localAt + 30 > b.size() || get32(b, localAt) != kLocal) {
            return std::nullopt;
        }
        const std::size_t data = localAt + 30 + get16(b, localAt + 26) + get16(b, localAt + 28);
        if (data + packed > b.size()) {
            return std::nullopt;
        }
        total += size;
        if (total > maxTotal) {
            return std::nullopt;
        }
        if (!name.empty() && name.back() == '/') {
            continue;
        }
        std::string body;
        if (method == kStored) {
            if (packed != size) {
                return std::nullopt;
            }
            body = std::string(b.substr(data, packed));
        } else if (method == kDeflate) {
            auto inflated = inflateRaw(b.substr(data, packed), size, maxTotal);
            if (!inflated) {
                return std::nullopt;
            }
            body = std::move(*inflated);
        } else {
            return std::nullopt;
        }
        if (crc32(body) != crc) {
            return std::nullopt;
        }
        std::replace(name.begin(), name.end(), '\\', '/');
        out.push_back(ZipEntry{std::move(name), std::move(body)});
    }
    return out;
}

}  // namespace sa::datapkg
