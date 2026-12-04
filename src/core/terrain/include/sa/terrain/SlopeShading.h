// Shades slope angle and aspect from an elevation tile.

#pragma once

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <string_view>
#include <vector>

namespace sa::terrain {

enum class SlopeMode {
    Angle,   // Slope angle
    Aspect,  // Slope direction
};

using Rgba = std::array<std::uint8_t, 4>;

// Output is always a 256x256 RGBA tile, whatever the source's resolution.
inline constexpr int kSlopeTileSize = 256;

// Below this nothing is drawn.
inline constexpr double kSlopeMinDeg = 27.0;

// Below this an aspect is noise.
inline constexpr double kAspectMinDeg = 10.0;

// Decodes a terrarium pixel to meters.
double decodeTerrarium(int r, int g, int b);

// Latitude at the center of a tile row.
double tileCentreLatitude(int y, int z);

// Ground meters per pixel of a `sourceSize` tile at row `y`, zoom `z`.
double slopeMetresPerPixel(int y, int z, int sourceSize);

// The ramp color for an angle, or empty when the ground is not steep enough.
std::optional<Rgba> slopeColour(double degrees, bool colourBlind);

// The rose color for an aspect, or empty on ground too flat to face anywhere.
std::optional<Rgba> aspectColour(double aspectDegrees, double slopeDegrees, bool colourBlind);

// Shade one terrarium tile of `sourceSize` square RGBA pixels at row `y`, zoom `z`.
std::vector<std::uint8_t> shadeSlopeTile(std::span<const std::uint8_t> source, int sourceSize, int z, int y,
                                         SlopeMode mode, bool colourBlind);

// One row of a slope layer's legend.
struct LegendEntry {
    std::string_view label;
    std::array<std::uint8_t, 3> rgb;
};

// The legend's bands from the shading palette.
std::array<LegendEntry, 6> slopeLegend(bool colourBlind);

// The eight compass points, north first.
std::array<LegendEntry, 8> aspectLegend(bool colourBlind);

}  // namespace sa::terrain
