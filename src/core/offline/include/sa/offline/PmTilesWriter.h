#pragma once

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <optional>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "sa/offline/TilePlan.h"

namespace sa::offline {

enum class TileType : std::uint8_t { Unknown = 0, Mvt = 1, Png = 2, Jpeg = 3, Webp = 4, Avif = 5 };

const char* tileFormatName(TileType type);

TileType sniffTileType(std::string_view bytes);

struct ArchiveSpec {
    TileType tileType = TileType::Png;
    std::uint8_t tileCompression = 1;
    int minZoom = 0;
    int maxZoom = 0;
    Area bounds;
    std::string name = "Custom area";
    std::string attribution;
};

struct WriteResult {
    std::uint64_t entries = 0;
    std::uint64_t written = 0;
    std::uint64_t dropped = 0;
    std::uint64_t unique = 0;
    std::uint64_t tileDataLength = 0;
    std::uint64_t totalSize = 0;
};

struct DirectoryEntry {
    std::uint64_t tileId = 0;
    std::uint64_t runLength = 0;
    std::uint64_t offset = 0;
    std::uint64_t length = 0;
};

std::string serializeDirectory(const std::vector<DirectoryEntry>& entries);

class PmTilesWriter {
public:
    static constexpr std::uint64_t kMaxRootDirBytes = 16384 - 127;
    static constexpr std::uint64_t kFrontReserve = 80 * 1024;

    PmTilesWriter() = default;
    PmTilesWriter(const PmTilesWriter&) = delete;
    PmTilesWriter& operator=(const PmTilesWriter&) = delete;
    ~PmTilesWriter();

    bool open(const std::filesystem::path& path, ArchiveSpec spec, std::string* error = nullptr);
    bool add(int z, int x, int y, std::string_view bytes);
    void drop();
    void setTileType(TileType type) { spec_.tileType = type; }
    TileType tileType() const { return spec_.tileType; }
    std::optional<WriteResult> finish(std::string* error = nullptr);
    void abort();

    std::uint64_t written() const { return static_cast<std::uint64_t>(tiles_.size()); }
    std::uint64_t dropped() const { return dropped_; }
    std::uint64_t bytes() const { return tileDataLength_; }

private:
    struct Stored {
        std::uint64_t offset = 0;
        std::uint64_t length = 0;
    };
    struct Placed {
        std::uint64_t tileId = 0;
        std::uint64_t offset = 0;
        std::uint64_t length = 0;
    };

    bool sameAsStored(const Stored& stored, std::string_view bytes);
    std::string metadata() const;

    std::filesystem::path path_;
    ArchiveSpec spec_;
    std::fstream file_;
    std::unordered_map<std::uint64_t, std::vector<Stored>> byHash_;
    std::uint64_t unique_ = 0;
    std::vector<Placed> tiles_;
    std::uint64_t tileDataLength_ = 0;
    std::uint64_t dropped_ = 0;
};

}  // namespace sa::offline
