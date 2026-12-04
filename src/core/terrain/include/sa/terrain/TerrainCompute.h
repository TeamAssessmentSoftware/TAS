#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace sa::terrain {

struct SunPosition {
    double altitudeDeg = 0.0;
    double azimuthDeg = 0.0;
};

SunPosition sunPosition(double whenMs, double lat, double lon);

struct TileCentre {
    double lat = 0.0;
    double lon = 0.0;
};

TileCentre tileCentre(int z, int x, int y);

double metresPerDemPixel(int z, double lat, int size);

inline constexpr std::array<std::uint8_t, 4> kSunColour{255, 205, 40, 130};
inline constexpr std::array<std::uint8_t, 4> kShadeColour{40, 80, 190, 150};
inline constexpr std::array<std::uint8_t, 4> kNightColour{20, 30, 70, 170};

std::vector<std::uint8_t> sunShadeTile(std::span<const std::uint8_t> source, int size, double mpp, SunPosition sun);

enum class BandVariable { Elevation, Slope, Aspect };

std::string_view bandVariableName(BandVariable v);

std::optional<BandVariable> bandVariableFromName(std::string_view name);

struct TerrainBand {
    double min = 0.0;
    double max = 0.0;
    std::string colour;

    bool operator==(const TerrainBand&) const = default;
};

struct TerrainBands {
    BandVariable variable = BandVariable::Elevation;
    std::vector<TerrainBand> bands;

    bool operator==(const TerrainBands&) const = default;
};

TerrainBands normaliseBands(const TerrainBands& raw);

TerrainBands bandPreset(BandVariable v);

std::string bandsKey(const TerrainBands& cfg);

std::vector<std::uint8_t> bandsTile(std::span<const std::uint8_t> source, int size, double mpp,
                                    const TerrainBands& cfg, int alpha = 150);

std::string formatBands(const TerrainBands& cfg, bool feet);

std::optional<TerrainBands> parseBands(std::string_view text, BandVariable variable, bool feet);

std::string bandUnit(BandVariable variable, bool feet);

std::string encodeBands(const TerrainBands& cfg);

std::optional<TerrainBands> decodeBands(std::string_view text);

}
