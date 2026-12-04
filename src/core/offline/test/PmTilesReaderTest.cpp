#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <zlib.h>

#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

#include "sa/offline/Mvt.h"
#include "sa/offline/PmTilesReader.h"
#include "sa/offline/PmTilesWriter.h"

namespace off = sa::offline;
using Catch::Matchers::WithinAbs;

namespace {

std::string slurp(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

std::string gzip(const std::string& raw) {
    z_stream zs{};
    REQUIRE(deflateInit2(&zs, Z_BEST_COMPRESSION, Z_DEFLATED, 16 + MAX_WBITS, 8, Z_DEFAULT_STRATEGY) == Z_OK);
    zs.next_in = reinterpret_cast<Bytef*>(const_cast<char*>(raw.data()));
    zs.avail_in = static_cast<uInt>(raw.size());
    std::string out(raw.size() + 256, '\0');
    zs.next_out = reinterpret_cast<Bytef*>(out.data());
    zs.avail_out = static_cast<uInt>(out.size());
    REQUIRE(deflate(&zs, Z_FINISH) == Z_STREAM_END);
    out.resize(zs.total_out);
    deflateEnd(&zs);
    return out;
}

std::optional<std::string> readTile(const std::string& archive, int z, int x, int y) {
    const auto h = off::parseHeader(archive);
    REQUIRE(h.has_value());
    auto dir = off::parseDirectory(std::string_view(archive).substr(h->rootOffset, h->rootLength), h->internalCompression);
    REQUIRE(dir.has_value());
    const std::uint64_t id = off::tileId(z, x, y);
    for (int depth = 0; depth < 4; ++depth) {
        const auto e = off::findEntry(*dir, id);
        if (!e) {
            return std::nullopt;
        }
        if (e->runLength > 0) {
            return archive.substr(h->tileDataOffset + e->offset, e->length);
        }
        dir = off::parseDirectory(std::string_view(archive).substr(h->leafOffset + e->offset, e->length),
                                  h->internalCompression);
        REQUIRE(dir.has_value());
    }
    return std::nullopt;
}

struct Pb {
    std::string out;
    void varint(std::uint64_t v) {
        while (v >= 0x80) {
            out.push_back(static_cast<char>((v & 0x7F) | 0x80));
            v >>= 7;
        }
        out.push_back(static_cast<char>(v));
    }
    void key(int field, int wire) { varint(static_cast<std::uint64_t>(field) * 8 + static_cast<std::uint64_t>(wire)); }
    void bytes(int field, const std::string& s) {
        key(field, 2);
        varint(s.size());
        out += s;
    }
    void number(int field, std::uint64_t v) {
        key(field, 0);
        varint(v);
    }
    void packed(int field, const std::vector<std::uint32_t>& vs) {
        Pb inner;
        for (const auto v : vs) {
            inner.varint(v);
        }
        bytes(field, inner.out);
    }
};

std::uint32_t zz(std::int32_t v) { return static_cast<std::uint32_t>((v << 1) ^ (v >> 31)); }
std::uint32_t cmd(std::uint32_t id, std::uint32_t count) { return (count << 3) | id; }

std::string value(int field, const std::string& s) {
    Pb v;
    v.bytes(field, s);
    return v.out;
}

}  // namespace

TEST_CASE("an archive the writer wrote reads back through its root and leaf directories") {
    const auto path = std::filesystem::temp_directory_path() / "sa-reader-large.pmtiles";
    off::PmTilesWriter w;
    off::ArchiveSpec spec;
    spec.minZoom = 12;
    spec.maxZoom = 12;
    spec.bounds = off::Area{43.0, -111.0, 44.0, -110.0, {}};
    REQUIRE(w.open(path, spec));
    for (int x = 0; x < 80; ++x) {
        for (int y = 0; y < 80; ++y) {
            REQUIRE(w.add(12, 800 + x, 1500 + y, std::to_string(x * 1000 + y)));
        }
    }
    REQUIRE(w.finish().has_value());
    const std::string archive = slurp(path);
    const auto h = off::parseHeader(archive);
    REQUIRE(h.has_value());
    CHECK(h->leafLength > 0);
    CHECK(h->minZoom == 12);
    CHECK_THAT(h->minLon, WithinAbs(-111.0, 1e-7));
    CHECK_THAT(h->maxLat, WithinAbs(44.0, 1e-7));
    for (const auto& [x, y] : std::vector<std::pair<int, int>>{{0, 0}, {79, 79}, {31, 7}, {55, 64}}) {
        INFO(x << "," << y);
        CHECK(readTile(archive, 12, 800 + x, 1500 + y) == std::to_string(x * 1000 + y));
    }
    CHECK_FALSE(readTile(archive, 12, 700, 1500).has_value());
    CHECK_FALSE(readTile(archive, 11, 400, 750).has_value());
    std::filesystem::remove(path);
}

TEST_CASE("a gzipped directory reads as the plain one does, and a broken one is refused") {
    std::vector<off::DirectoryEntry> entries{{5, 1, 0, 10}, {6, 3, 10, 4}, {20, 0, 0, 99}};
    const std::string plain = off::serializeDirectory(entries);
    const auto a = off::parseDirectory(plain, 1);
    const auto b = off::parseDirectory(gzip(plain), 2);
    REQUIRE(a.has_value());
    REQUIRE(b.has_value());
    REQUIRE(b->size() == 3);
    for (std::size_t i = 0; i < 3; ++i) {
        CHECK((*b)[i].tileId == entries[i].tileId);
        CHECK((*b)[i].runLength == entries[i].runLength);
        CHECK((*b)[i].offset == entries[i].offset);
        CHECK((*b)[i].length == entries[i].length);
    }
    CHECK(off::findEntry(*b, 7)->tileId == 6);
    CHECK_FALSE(off::findEntry(*b, 9).has_value());
    CHECK(off::findEntry(*b, 25)->runLength == 0);
    CHECK_FALSE(off::findEntry(*b, 4).has_value());
    CHECK_FALSE(off::parseDirectory(gzip(plain).substr(0, 10), 2).has_value());
    CHECK_FALSE(off::parseHeader("PMTiles").has_value());
}

TEST_CASE("a vector tile decodes its points, lines and polygons with their properties, in degrees") {
    Pb peaks;
    peaks.number(15, 2);
    peaks.bytes(1, "peaks");
    {
        Pb f;
        f.packed(2, {0, 0, 1, 1, 2, 2});
        f.number(3, 1);
        f.packed(4, {cmd(1, 1), zz(2048), zz(2048)});
        peaks.bytes(2, f.out);
    }
    peaks.bytes(3, "name");
    peaks.bytes(3, "kind");
    peaks.bytes(3, "color");
    peaks.bytes(4, value(1, "Grand Teton"));
    peaks.bytes(4, value(1, "peak"));
    peaks.bytes(4, value(1, "#7c2d12"));
    peaks.number(5, 4096);

    Pb power;
    power.bytes(1, "powerlines");
    {
        Pb f;
        f.packed(2, {0, 0});
        f.number(3, 2);
        f.packed(4, {cmd(1, 1), zz(0), zz(0), cmd(2, 2), zz(4096), zz(0), zz(0), zz(4096)});
        power.bytes(2, f.out);
    }
    power.bytes(3, "voltage");
    {
        Pb v;
        v.key(3, 1);
        const double d = 115000.5;
        char raw[8];
        std::memcpy(raw, &d, 8);
        v.out.append(raw, 8);
        power.bytes(4, v.out);
    }

    Pb parks;
    parks.bytes(1, "parks");
    {
        Pb f;
        f.packed(2, {0, 0, 1, 1});
        f.number(3, 3);
        f.packed(4, {cmd(1, 1), zz(0), zz(0), cmd(2, 3), zz(100), zz(0), zz(0), zz(100), zz(-100), zz(0), cmd(7, 1)});
        parks.bytes(2, f.out);
    }
    parks.bytes(3, "label");
    parks.bytes(3, "ranked");
    {
        Pb v;
        v.number(7, 1);
        parks.bytes(4, v.out);
    }
    {
        Pb v;
        v.number(6, zz(-3));
        parks.bytes(4, v.out);
    }

    Pb tile;
    tile.bytes(3, peaks.out);
    tile.bytes(3, power.out);
    tile.bytes(3, parks.out);

    const int z = 12;
    const int x = 787;
    const int y = 1482;
    const auto layers = off::decodeMvt(tile.out, z, x, y);
    REQUIRE(layers.has_value());
    REQUIRE(layers->size() == 3);

    const auto& peak = layers->at("peaks").at(0);
    CHECK(peak.type == off::MvtGeometry::Point);
    CHECK(peak.text("name") == "Grand Teton");
    CHECK(peak.text("color") == "#7c2d12");
    const off::GeoCoord centre = off::tileToGeo(z, x, y, 2048, 2048, 4096);
    REQUIRE(peak.parts.size() == 1);
    CHECK_THAT(peak.parts[0][0].lon, WithinAbs(centre.lon, 1e-12));
    CHECK_THAT(peak.parts[0][0].lat, WithinAbs(centre.lat, 1e-12));
    CHECK_THAT(centre.lon, WithinAbs(-110.786, 0.05));
    CHECK_THAT(centre.lat, WithinAbs(44.43, 0.05));

    const auto& line = layers->at("powerlines").at(0);
    CHECK(line.type == off::MvtGeometry::Line);
    REQUIRE(line.parts.size() == 1);
    REQUIRE(line.parts[0].size() == 3);
    CHECK_THAT(line.parts[0][1].lon, WithinAbs(off::tileToGeo(z, x + 1, y, 0, 0, 4096).lon, 1e-12));
    CHECK_THAT(line.parts[0][2].lat, WithinAbs(off::tileToGeo(z, x, y + 1, 0, 0, 4096).lat, 1e-12));
    CHECK(line.text("voltage") == "115000");

    const auto& park = layers->at("parks").at(0);
    CHECK(park.type == off::MvtGeometry::Polygon);
    REQUIRE(park.parts.size() == 1);
    CHECK(park.parts[0].size() == 5);
    CHECK_THAT(park.parts[0].front().lon, WithinAbs(park.parts[0].back().lon, 1e-15));
    CHECK(park.text("label") == "true");
    CHECK(park.text("ranked") == "-3");

    const std::set<std::string> only{"powerlines"};
    const auto some = off::decodeMvt(tile.out, z, x, y, &only);
    REQUIRE(some.has_value());
    CHECK(some->size() == 1);
    CHECK(some->count("powerlines") == 1);

    CHECK_FALSE(off::decodeMvt(std::string("\x1a\xff", 2), z, x, y).has_value());
}

