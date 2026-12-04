#include "sa/offline/PmTilesWriter.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <system_error>

namespace sa::offline {
namespace {

void appendVarint(std::string& out, std::uint64_t value) {
    while (value >= 0x80u) {
        out.push_back(static_cast<char>((value & 0x7Fu) | 0x80u));
        value >>= 7;
    }
    out.push_back(static_cast<char>(value));
}

void putLe(std::array<char, 127>& h, std::size_t at, std::uint64_t value, int bytes) {
    for (int i = 0; i < bytes; ++i) {
        h[at + static_cast<std::size_t>(i)] = static_cast<char>((value >> (8 * i)) & 0xFFu);
    }
}

void putE7(std::array<char, 127>& h, std::size_t at, double degrees) {
    const auto e7 = static_cast<std::int32_t>(std::llround(degrees * 1e7));
    putLe(h, at, static_cast<std::uint32_t>(e7), 4);
}

std::uint64_t fnv1a(std::string_view bytes) {
    std::uint64_t h = 1469598103934665603ull;
    for (const char c : bytes) {
        h ^= static_cast<unsigned char>(c);
        h *= 1099511628211ull;
    }
    return h;
}

std::string jsonString(std::string_view s) {
    std::string out = "\"";
    for (const char c : s) {
        const auto u = static_cast<unsigned char>(c);
        if (c == '"') {
            out += "\\\"";
        } else if (c == '\\') {
            out += "\\\\";
        } else if (c == '\n') {
            out += "\\n";
        } else if (c == '\r') {
            out += "\\r";
        } else if (c == '\t') {
            out += "\\t";
        } else if (u < 0x20) {
            char buf[8];
            std::snprintf(buf, sizeof buf, "\\u%04x", static_cast<unsigned>(u));
            out += buf;
        } else {
            out.push_back(c);
        }
    }
    out.push_back('"');
    return out;
}

struct Directories {
    std::string root;
    std::string leaves;
};

Directories optimizeDirectories(const std::vector<DirectoryEntry>& entries, std::uint64_t targetRootLen) {
    std::string rootOnly = serializeDirectory(entries);
    if (entries.empty() || rootOnly.size() <= targetRootLen) {
        return Directories{std::move(rootOnly), {}};
    }
    std::size_t leafSize = std::max<std::size_t>(4096, (entries.size() + 3499) / 3500);
    for (;;) {
        std::vector<DirectoryEntry> rootEntries;
        std::string leaves;
        for (std::size_t i = 0; i < entries.size(); i += leafSize) {
            const auto end = std::min(entries.size(), i + leafSize);
            const std::vector<DirectoryEntry> chunk(entries.begin() + static_cast<std::ptrdiff_t>(i),
                                                    entries.begin() + static_cast<std::ptrdiff_t>(end));
            const std::string leaf = serializeDirectory(chunk);
            rootEntries.push_back(DirectoryEntry{chunk.front().tileId, 0, leaves.size(), leaf.size()});
            leaves += leaf;
        }
        std::string root = serializeDirectory(rootEntries);
        if (root.size() <= targetRootLen || leafSize >= entries.size()) {
            return Directories{std::move(root), std::move(leaves)};
        }
        leafSize *= 2;
    }
}

}  // namespace

const char* tileFormatName(TileType type) {
    switch (type) {
        case TileType::Mvt:
            return "mvt";
        case TileType::Png:
            return "png";
        case TileType::Jpeg:
            return "jpeg";
        case TileType::Webp:
            return "webp";
        case TileType::Avif:
            return "avif";
        case TileType::Unknown:
            break;
    }
    return "unknown";
}

TileType sniffTileType(std::string_view b) {
    const auto at = [&](std::size_t i) { return static_cast<unsigned char>(b[i]); };
    if (b.size() >= 8 && at(0) == 0x89 && b.substr(1, 3) == "PNG") {
        return TileType::Png;
    }
    if (b.size() >= 3 && at(0) == 0xFF && at(1) == 0xD8 && at(2) == 0xFF) {
        return TileType::Jpeg;
    }
    if (b.size() >= 12 && b.substr(0, 4) == "RIFF" && b.substr(8, 4) == "WEBP") {
        return TileType::Webp;
    }
    if (b.size() >= 12 && b.substr(4, 4) == "ftyp" && (b.substr(8, 4) == "avif" || b.substr(8, 4) == "avis")) {
        return TileType::Avif;
    }
    return TileType::Unknown;
}

std::string serializeDirectory(const std::vector<DirectoryEntry>& entries) {
    std::string out;
    appendVarint(out, entries.size());
    std::uint64_t last = 0;
    for (const DirectoryEntry& e : entries) {
        appendVarint(out, e.tileId - last);
        last = e.tileId;
    }
    for (const DirectoryEntry& e : entries) {
        appendVarint(out, e.runLength);
    }
    for (const DirectoryEntry& e : entries) {
        appendVarint(out, e.length);
    }
    for (std::size_t i = 0; i < entries.size(); ++i) {
        if (i > 0 && entries[i].offset == entries[i - 1].offset + entries[i - 1].length) {
            appendVarint(out, 0);
        } else {
            appendVarint(out, entries[i].offset + 1);
        }
    }
    return out;
}

std::string PmTilesWriter::metadata() const {
    return "{\"name\":" + jsonString(spec_.name) + ",\"attribution\":" + jsonString(spec_.attribution) +
           ",\"format\":" + jsonString(tileFormatName(spec_.tileType)) + "}";
}

PmTilesWriter::~PmTilesWriter() {
    if (file_.is_open()) {
        abort();
    }
}

bool PmTilesWriter::open(const std::filesystem::path& path, ArchiveSpec spec, std::string* error) {
    path_ = path;
    spec_ = std::move(spec);
    if (127 + kMaxRootDirBytes + metadata().size() > kFrontReserve) {
        if (error != nullptr) {
            *error = "the archive's name and attribution do not fit its header";
        }
        return false;
    }
    file_.open(path_, std::ios::binary | std::ios::in | std::ios::out | std::ios::trunc);
    if (!file_.is_open()) {
        if (error != nullptr) {
            *error = "cannot write " + path_.string();
        }
        return false;
    }
    file_.seekp(static_cast<std::streamoff>(kFrontReserve));
    return static_cast<bool>(file_);
}

bool PmTilesWriter::sameAsStored(const Stored& stored, std::string_view bytes) {
    if (stored.length != bytes.size()) {
        return false;
    }
    std::string existing(bytes.size(), '\0');
    file_.seekg(static_cast<std::streamoff>(kFrontReserve + stored.offset));
    file_.read(existing.data(), static_cast<std::streamsize>(existing.size()));
    const bool same = static_cast<bool>(file_) && existing == bytes;
    file_.clear();
    file_.seekp(static_cast<std::streamoff>(kFrontReserve + tileDataLength_));
    return same;
}

bool PmTilesWriter::add(int z, int x, int y, std::string_view bytes) {
    if (!file_.is_open()) {
        return false;
    }
    if (bytes.empty()) {
        ++dropped_;
        return true;
    }
    const std::uint64_t id = tileId(z, x, y);
    std::vector<Stored>& bucket = byHash_[fnv1a(bytes)];
    for (const Stored& stored : bucket) {
        if (sameAsStored(stored, bytes)) {
            tiles_.push_back(Placed{id, stored.offset, stored.length});
            return true;
        }
    }
    const Stored stored{tileDataLength_, bytes.size()};
    file_.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    if (!file_) {
        return false;
    }
    tileDataLength_ += bytes.size();
    bucket.push_back(stored);
    ++unique_;
    tiles_.push_back(Placed{id, stored.offset, stored.length});
    return true;
}

void PmTilesWriter::drop() { ++dropped_; }

std::optional<WriteResult> PmTilesWriter::finish(std::string* error) {
    if (!file_.is_open()) {
        return std::nullopt;
    }
    std::sort(tiles_.begin(), tiles_.end(), [](const Placed& a, const Placed& b) { return a.tileId < b.tileId; });
    bool clustered = true;
    for (std::size_t i = 1; i < tiles_.size(); ++i) {
        if (tiles_[i].offset < tiles_[i - 1].offset) {
            clustered = false;
            break;
        }
    }
    std::vector<DirectoryEntry> entries;
    for (const Placed& t : tiles_) {
        if (!entries.empty()) {
            DirectoryEntry& last = entries.back();
            if (last.offset == t.offset && last.length == t.length && last.tileId + last.runLength == t.tileId) {
                ++last.runLength;
                continue;
            }
        }
        entries.push_back(DirectoryEntry{t.tileId, 1, t.offset, t.length});
    }
    const Directories dirs = optimizeDirectories(entries, kMaxRootDirBytes);
    const std::string meta = metadata();
    const std::uint64_t leafOffset = kFrontReserve + tileDataLength_;
    file_.seekp(static_cast<std::streamoff>(leafOffset));
    file_.write(dirs.leaves.data(), static_cast<std::streamsize>(dirs.leaves.size()));

    std::array<char, 127> h{};
    const std::string_view magic = "PMTiles";
    std::copy(magic.begin(), magic.end(), h.begin());
    h[7] = 3;
    putLe(h, 8, 127, 8);
    putLe(h, 16, dirs.root.size(), 8);
    putLe(h, 24, 127 + kMaxRootDirBytes, 8);
    putLe(h, 32, meta.size(), 8);
    putLe(h, 40, leafOffset, 8);
    putLe(h, 48, dirs.leaves.size(), 8);
    putLe(h, 56, kFrontReserve, 8);
    putLe(h, 64, tileDataLength_, 8);
    putLe(h, 72, tiles_.size(), 8);
    putLe(h, 80, entries.size(), 8);
    putLe(h, 88, unique_, 8);
    h[96] = clustered ? 1 : 0;
    h[97] = 1;
    h[98] = static_cast<char>(spec_.tileCompression);
    h[99] = static_cast<char>(spec_.tileType);
    h[100] = static_cast<char>(spec_.minZoom);
    h[101] = static_cast<char>(spec_.maxZoom);
    putE7(h, 102, spec_.bounds.minLon);
    putE7(h, 106, spec_.bounds.minLat);
    putE7(h, 110, spec_.bounds.maxLon);
    putE7(h, 114, spec_.bounds.maxLat);
    h[118] = static_cast<char>((spec_.minZoom + spec_.maxZoom) / 2);
    putE7(h, 119, (spec_.bounds.minLon + spec_.bounds.maxLon) / 2.0);
    putE7(h, 123, (spec_.bounds.minLat + spec_.bounds.maxLat) / 2.0);
    file_.seekp(0);
    file_.write(h.data(), static_cast<std::streamsize>(h.size()));
    file_.write(dirs.root.data(), static_cast<std::streamsize>(dirs.root.size()));
    file_.seekp(static_cast<std::streamoff>(127 + kMaxRootDirBytes));
    file_.write(meta.data(), static_cast<std::streamsize>(meta.size()));
    const bool ok = static_cast<bool>(file_);
    file_.close();
    if (!ok) {
        if (error != nullptr) {
            *error = "could not finish " + path_.string();
        }
        std::error_code ec;
        std::filesystem::remove(path_, ec);
        return std::nullopt;
    }
    WriteResult result;
    result.entries = entries.size();
    result.written = tiles_.size();
    result.dropped = dropped_;
    result.unique = unique_;
    result.tileDataLength = tileDataLength_;
    result.totalSize = leafOffset + dirs.leaves.size();
    return result;
}

void PmTilesWriter::abort() {
    if (file_.is_open()) {
        file_.close();
    }
    std::error_code ec;
    std::filesystem::remove(path_, ec);
}

}  // namespace sa::offline
