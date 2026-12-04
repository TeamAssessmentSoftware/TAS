#include <catch2/catch_test_macros.hpp>

#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <vector>

#include "sa/offline/PmTilesWriter.h"

namespace off = sa::offline;

namespace {

struct Reader {
    std::string bytes;

    std::uint64_t u64(std::size_t at) const {
        std::uint64_t v = 0;
        for (int i = 7; i >= 0; --i) {
            v = (v << 8) | static_cast<unsigned char>(bytes[at + static_cast<std::size_t>(i)]);
        }
        return v;
    }

    std::int32_t i32(std::size_t at) const {
        std::uint32_t v = 0;
        for (int i = 3; i >= 0; --i) {
            v = (v << 8) | static_cast<unsigned char>(bytes[at + static_cast<std::size_t>(i)]);
        }
        return static_cast<std::int32_t>(v);
    }

    static std::uint64_t varint(const std::string& s, std::size_t& p) {
        std::uint64_t v = 0;
        int shift = 0;
        for (;;) {
            const auto b = static_cast<unsigned char>(s[p++]);
            v |= static_cast<std::uint64_t>(b & 0x7Fu) << shift;
            if ((b & 0x80u) == 0) {
                return v;
            }
            shift += 7;
        }
    }

    static std::vector<off::DirectoryEntry> directory(const std::string& s) {
        std::size_t p = 0;
        const std::uint64_t n = varint(s, p);
        std::vector<off::DirectoryEntry> e(n);
        std::uint64_t last = 0;
        for (auto& d : e) {
            last += varint(s, p);
            d.tileId = last;
        }
        for (auto& d : e) {
            d.runLength = varint(s, p);
        }
        for (auto& d : e) {
            d.length = varint(s, p);
        }
        for (std::size_t i = 0; i < e.size(); ++i) {
            const std::uint64_t v = varint(s, p);
            e[i].offset = (v == 0 && i > 0) ? e[i - 1].offset + e[i - 1].length : v - 1;
        }
        return e;
    }

    std::optional<std::string> tile(int z, int x, int y) const {
        const std::uint64_t id = off::tileId(z, x, y);
        std::string dir = bytes.substr(u64(8), u64(16));
        for (int depth = 0; depth < 4; ++depth) {
            const auto entries = directory(dir);
            const off::DirectoryEntry* hit = nullptr;
            for (const auto& e : entries) {
                if (e.tileId <= id) {
                    hit = &e;
                }
            }
            if (hit == nullptr) {
                return std::nullopt;
            }
            if (hit->runLength == 0) {
                dir = bytes.substr(u64(40) + hit->offset, hit->length);
                continue;
            }
            if (id >= hit->tileId + hit->runLength) {
                return std::nullopt;
            }
            return bytes.substr(u64(56) + hit->offset, hit->length);
        }
        return std::nullopt;
    }
};

Reader readBack(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return Reader{std::string(std::istreambuf_iterator<char>(in), {})};
}

std::filesystem::path scratch(const char* name) {
    return std::filesystem::temp_directory_path() / name;
}

}  // namespace

TEST_CASE("a written archive reads back tile for tile, with its header and metadata") {
    const auto path = scratch("sa-writer-small.pmtiles");
    off::PmTilesWriter w;
    off::ArchiveSpec spec;
    spec.tileType = off::TileType::Png;
    spec.minZoom = 3;
    spec.maxZoom = 5;
    spec.bounds = off::Area{43.0, -112.0, 46.0, -109.0, {}};
    spec.name = "Tetons \"test\"";
    spec.attribution = "USGS";
    REQUIRE(w.open(path, spec));
    REQUIRE(w.add(5, 5, 11, "tile-a"));
    REQUIRE(w.add(3, 1, 2, "tile-b"));
    REQUIRE(w.add(4, 2, 5, "tile-a"));
    REQUIRE(w.add(4, 3, 5, ""));
    w.drop();
    const auto result = w.finish();
    REQUIRE(result.has_value());
    CHECK(result->written == 3);
    CHECK(result->dropped == 2);
    CHECK(result->unique == 2);
    CHECK(result->tileDataLength == 12);
    CHECK(result->totalSize == std::filesystem::file_size(path));

    const Reader r = readBack(path);
    REQUIRE(r.bytes.substr(0, 7) == "PMTiles");
    CHECK(r.bytes[7] == 3);
    CHECK(r.u64(72) == 3);
    CHECK(r.u64(88) == 2);
    CHECK(r.bytes[99] == 2);
    CHECK(r.bytes[100] == 3);
    CHECK(r.bytes[101] == 5);
    CHECK(r.i32(102) == -1120000000);
    CHECK(r.i32(114) == 460000000);
    CHECK(r.bytes[118] == 4);
    CHECK(r.bytes.substr(r.u64(24), r.u64(32)) ==
          "{\"name\":\"Tetons \\\"test\\\"\",\"attribution\":\"USGS\",\"format\":\"png\"}");
    CHECK(r.tile(5, 5, 11) == "tile-a");
    CHECK(r.tile(4, 2, 5) == "tile-a");
    CHECK(r.tile(3, 1, 2) == "tile-b");
    CHECK_FALSE(r.tile(4, 3, 5).has_value());
    CHECK_FALSE(r.tile(3, 0, 0).has_value());
    std::filesystem::remove(path);
}

TEST_CASE("a large archive spills into leaf directories and keeps its root in the first 16 KiB") {
    const auto path = scratch("sa-writer-large.pmtiles");
    off::PmTilesWriter w;
    off::ArchiveSpec spec;
    spec.minZoom = 12;
    spec.maxZoom = 12;
    REQUIRE(w.open(path, spec));
    constexpr int kSide = 80;
    for (int x = 0; x < kSide; ++x) {
        for (int y = 0; y < kSide; ++y) {
            REQUIRE(w.add(12, 800 + x, 1500 + y, std::to_string(x * 1000 + y)));
        }
    }
    const auto result = w.finish();
    REQUIRE(result.has_value());
    CHECK(result->written == kSide * kSide);
    const Reader r = readBack(path);
    CHECK(r.u64(48) > 0);
    CHECK(127 + r.u64(16) <= 16384);
    for (const auto& [x, y] : std::vector<std::pair<int, int>>{{0, 0}, {79, 79}, {13, 61}, {40, 2}, {66, 33}}) {
        INFO(x << "," << y);
        CHECK(r.tile(12, 800 + x, 1500 + y) == std::to_string(x * 1000 + y));
    }
    std::filesystem::remove(path);
}

TEST_CASE("a run of identical tiles is one directory entry") {
    const auto path = scratch("sa-writer-run.pmtiles");
    off::PmTilesWriter w;
    off::ArchiveSpec spec;
    spec.minZoom = 0;
    spec.maxZoom = 2;
    REQUIRE(w.open(path, spec));
    for (int x = 0; x < 4; ++x) {
        for (int y = 0; y < 4; ++y) {
            REQUIRE(w.add(2, x, y, "ocean"));
        }
    }
    const auto result = w.finish();
    REQUIRE(result.has_value());
    CHECK(result->written == 16);
    CHECK(result->unique == 1);
    CHECK(result->entries == 1);
    const Reader r = readBack(path);
    CHECK(r.tile(2, 3, 1) == "ocean");
    std::filesystem::remove(path);
}

TEST_CASE("an abandoned archive leaves no file behind") {
    const auto path = scratch("sa-writer-abort.pmtiles");
    {
        off::PmTilesWriter w;
        REQUIRE(w.open(path, off::ArchiveSpec{}));
        REQUIRE(w.add(0, 0, 0, "x"));
        w.abort();
    }
    CHECK_FALSE(std::filesystem::exists(path));
    {
        off::PmTilesWriter w;
        REQUIRE(w.open(path, off::ArchiveSpec{}));
    }
    CHECK_FALSE(std::filesystem::exists(path));
}

TEST_CASE("a tile's format is read from its first bytes") {
    CHECK(off::sniffTileType(std::string("\x89PNG\r\n\x1a\n", 8)) == off::TileType::Png);
    CHECK(off::sniffTileType(std::string("\xFF\xD8\xFF\xE0", 4)) == off::TileType::Jpeg);
    CHECK(off::sniffTileType(std::string("RIFF\x10\x00\x00\x00WEBPVP8 ", 16)) == off::TileType::Webp);
    CHECK(off::sniffTileType(std::string("\0\0\0\x1C" "ftypavif", 12)) == off::TileType::Avif);
    CHECK(off::sniffTileType("<html>") == off::TileType::Unknown);
}
