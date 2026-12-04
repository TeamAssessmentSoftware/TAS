#include "sa/offline/PmTilesReader.h"

#include <zlib-ng.h>

#include <algorithm>

namespace sa::offline {
namespace {

std::uint64_t le(std::string_view b, std::size_t at, int bytes) {
    std::uint64_t v = 0;
    for (int i = bytes - 1; i >= 0; --i) {
        v = (v << 8) | static_cast<unsigned char>(b[at + static_cast<std::size_t>(i)]);
    }
    return v;
}

double e7(std::string_view b, std::size_t at) {
    return static_cast<double>(static_cast<std::int32_t>(static_cast<std::uint32_t>(le(b, at, 4)))) / 1e7;
}

bool varint(std::string_view b, std::size_t& p, std::uint64_t& out) {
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

}  // namespace

std::optional<ArchiveHeader> parseHeader(std::string_view b) {
    if (b.size() < 127 || b.substr(0, 7) != "PMTiles" || static_cast<unsigned char>(b[7]) != 3) {
        return std::nullopt;
    }
    ArchiveHeader h;
    h.rootOffset = le(b, 8, 8);
    h.rootLength = le(b, 16, 8);
    h.metadataOffset = le(b, 24, 8);
    h.metadataLength = le(b, 32, 8);
    h.leafOffset = le(b, 40, 8);
    h.leafLength = le(b, 48, 8);
    h.tileDataOffset = le(b, 56, 8);
    h.tileDataLength = le(b, 64, 8);
    h.internalCompression = static_cast<std::uint8_t>(b[97]);
    h.tileCompression = static_cast<std::uint8_t>(b[98]);
    h.tileType = static_cast<TileType>(static_cast<unsigned char>(b[99]));
    h.minZoom = static_cast<unsigned char>(b[100]);
    h.maxZoom = static_cast<unsigned char>(b[101]);
    h.minLon = e7(b, 102);
    h.minLat = e7(b, 106);
    h.maxLon = e7(b, 110);
    h.maxLat = e7(b, 114);
    return h;
}

std::optional<std::string> decompress(std::string_view bytes, std::uint8_t compression) {
    if (compression == 0 || compression == 1) {
        return std::string(bytes);
    }
    if (compression != 2) {
        return std::nullopt;
    }
    zng_stream zs{};
    if (zng_inflateInit2(&zs, 16 + MAX_WBITS) != Z_OK) {
        return std::nullopt;
    }
    zs.next_in = reinterpret_cast<const uint8_t*>(bytes.data());
    zs.avail_in = static_cast<uint32_t>(bytes.size());
    std::string out;
    char buffer[65536];
    int rc = Z_OK;
    while (rc == Z_OK) {
        zs.next_out = reinterpret_cast<uint8_t*>(buffer);
        zs.avail_out = sizeof buffer;
        rc = zng_inflate(&zs, Z_NO_FLUSH);
        if (rc != Z_OK && rc != Z_STREAM_END) {
            zng_inflateEnd(&zs);
            return std::nullopt;
        }
        out.append(buffer, sizeof buffer - zs.avail_out);
        if (rc == Z_OK && zs.avail_in == 0 && zs.avail_out != 0) {
            break;
        }
    }
    zng_inflateEnd(&zs);
    if (rc != Z_STREAM_END) {
        return std::nullopt;
    }
    return out;
}

std::optional<std::vector<DirectoryEntry>> parseDirectory(std::string_view bytes, std::uint8_t compression) {
    const auto raw = decompress(bytes, compression);
    if (!raw) {
        return std::nullopt;
    }
    const std::string_view b = *raw;
    std::size_t p = 0;
    std::uint64_t n = 0;
    if (!varint(b, p, n) || n > b.size()) {
        return std::nullopt;
    }
    std::vector<DirectoryEntry> entries(static_cast<std::size_t>(n));
    std::uint64_t last = 0;
    for (auto& e : entries) {
        std::uint64_t delta = 0;
        if (!varint(b, p, delta)) {
            return std::nullopt;
        }
        last += delta;
        e.tileId = last;
    }
    for (auto& e : entries) {
        if (!varint(b, p, e.runLength)) {
            return std::nullopt;
        }
    }
    for (auto& e : entries) {
        if (!varint(b, p, e.length)) {
            return std::nullopt;
        }
    }
    for (std::size_t i = 0; i < entries.size(); ++i) {
        std::uint64_t v = 0;
        if (!varint(b, p, v)) {
            return std::nullopt;
        }
        if (v == 0 && i > 0) {
            entries[i].offset = entries[i - 1].offset + entries[i - 1].length;
        } else if (v == 0) {
            return std::nullopt;
        } else {
            entries[i].offset = v - 1;
        }
    }
    return entries;
}

std::optional<DirectoryEntry> findEntry(const std::vector<DirectoryEntry>& entries, std::uint64_t tileId) {
    const auto it = std::upper_bound(entries.begin(), entries.end(), tileId,
                                     [](std::uint64_t id, const DirectoryEntry& e) { return id < e.tileId; });
    if (it == entries.begin()) {
        return std::nullopt;
    }
    const DirectoryEntry& e = *std::prev(it);
    if (e.runLength == 0) {
        return e;
    }
    if (tileId < e.tileId + e.runLength) {
        return e;
    }
    return std::nullopt;
}

}  // namespace sa::offline
