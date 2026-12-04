#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "sa/offline/PmTilesWriter.h"

namespace sa::offline {

struct ArchiveHeader {
    std::uint64_t rootOffset = 0;
    std::uint64_t rootLength = 0;
    std::uint64_t metadataOffset = 0;
    std::uint64_t metadataLength = 0;
    std::uint64_t leafOffset = 0;
    std::uint64_t leafLength = 0;
    std::uint64_t tileDataOffset = 0;
    std::uint64_t tileDataLength = 0;
    std::uint8_t internalCompression = 0;
    std::uint8_t tileCompression = 0;
    TileType tileType = TileType::Unknown;
    int minZoom = 0;
    int maxZoom = 0;
    double minLon = 0.0;
    double minLat = 0.0;
    double maxLon = 0.0;
    double maxLat = 0.0;
};

std::optional<ArchiveHeader> parseHeader(std::string_view bytes);

std::optional<std::string> decompress(std::string_view bytes, std::uint8_t compression);

std::optional<std::vector<DirectoryEntry>> parseDirectory(std::string_view bytes, std::uint8_t compression);

std::optional<DirectoryEntry> findEntry(const std::vector<DirectoryEntry>& entries, std::uint64_t tileId);

}  // namespace sa::offline
