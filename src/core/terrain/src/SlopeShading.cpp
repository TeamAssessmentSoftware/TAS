#include "sa/terrain/SlopeShading.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <stdexcept>

#include "sa/js/Number.h"

namespace sa::terrain {
namespace {

constexpr double kPi = std::numbers::pi;  // Math.PI, bit for bit

// Ground resolution at the equator at zoom 0.
constexpr double kEquatorMetresPerPixel = 156543.03392;

constexpr std::array<Rgba, 6> kSlopeStandard{{
    {255, 255, 0, 110},
    {255, 165, 0, 140},
    {255, 40, 40, 160},
    {200, 0, 200, 160},
    {90, 130, 255, 160},
    {150, 150, 150, 170},
}};

// The same bands for red-green color blindness.
constexpr std::array<Rgba, 6> kSlopeColourBlind{{
    {240, 228, 66, 120},
    {230, 159, 0, 150},
    {213, 94, 0, 165},
    {204, 121, 167, 160},
    {0, 114, 178, 160},
    {153, 153, 153, 170},
}};

// The rose's one alpha.
constexpr std::uint8_t kAspectAlpha = 150;

constexpr std::array<std::array<std::uint8_t, 3>, 8> kAspectStandard{{
    {70, 120, 235},
    {40, 180, 200},
    {60, 195, 85},
    {170, 205, 55},
    {235, 70, 60},
    {240, 140, 40},
    {180, 90, 215},
    {110, 95, 225},
}};

constexpr std::array<std::array<std::uint8_t, 3>, 8> kAspectColourBlind{{
    {0, 114, 178},
    {86, 180, 233},
    {0, 158, 115},
    {240, 228, 66},
    {213, 94, 0},
    {230, 159, 0},
    {204, 121, 167},
    {153, 153, 153},
}};

double spanOr(double span, double mpp) { return (span == 0.0 || std::isnan(span)) ? mpp : span; }

}  // namespace

double decodeTerrarium(int r, int g, int b) { return r * 256.0 + g + b / 256.0 - 32768.0; }

double tileCentreLatitude(int y, int z) {
    const double n = kPi - (2 * kPi * (y + 0.5)) / static_cast<double>(1 << z);
    return (std::atan(std::sinh(n)) * 180) / kPi;
}

double slopeMetresPerPixel(int y, int z, int sourceSize) {
    const double lat = tileCentreLatitude(y, z);
    return ((kEquatorMetresPerPixel * std::cos((lat * kPi) / 180)) / static_cast<double>(1 << z)) *
           (static_cast<double>(kSlopeTileSize) / sourceSize);
}

std::optional<Rgba> slopeColour(double degrees, bool colourBlind) {
    if (degrees < kSlopeMinDeg) {
        return std::nullopt;
    }
    const auto& ramp = colourBlind ? kSlopeColourBlind : kSlopeStandard;
    if (degrees < 30) return ramp[0];  // 27-29
    if (degrees < 35) return ramp[1];  // 30-34, slab release begins
    if (degrees < 46) return ramp[2];  // 35-45, most avalanches
    if (degrees < 51) return ramp[3];  // 46-50
    if (degrees < 60) return ramp[4];  // 51-59
    return ramp[5];                    // 60 and up, cliffs
}

std::optional<Rgba> aspectColour(double aspectDegrees, double slopeDegrees, bool colourBlind) {
    if (slopeDegrees < kAspectMinDeg) {
        return std::nullopt;
    }
    const auto& rose = colourBlind ? kAspectColourBlind : kAspectStandard;
    // Math.round's tie rule, so 22.5 degrees rounds UP into the next sector.
    const auto sector = static_cast<std::size_t>(static_cast<long long>(js::mathRound(aspectDegrees / 45)) % 8);
    const auto& c = rose[sector];
    return Rgba{c[0], c[1], c[2], kAspectAlpha};
}

std::vector<std::uint8_t> shadeSlopeTile(std::span<const std::uint8_t> source, int sourceSize, int z, int y,
                                         SlopeMode mode, bool colourBlind) {
    const auto n = static_cast<std::size_t>(sourceSize);
    if (sourceSize <= 0 || source.size() < n * n * 4) {
        throw std::invalid_argument("shadeSlopeTile: source is too small for its stated size");
    }
    const double mpp = slopeMetresPerPixel(y, z, sourceSize);
    std::vector<std::uint8_t> out(static_cast<std::size_t>(kSlopeTileSize) * kSlopeTileSize * 4, 0);

    auto elevationAt = [&](int px, int py) {
        const std::size_t i = (static_cast<std::size_t>(py) * n + static_cast<std::size_t>(px)) * 4;
        return decodeTerrarium(source[i], source[i + 1], source[i + 2]);
    };

    for (int oy = 0; oy < kSlopeTileSize; ++oy) {
        // Takes the nearest sample.
        const int sy = std::min(sourceSize - 1, (oy * sourceSize) / kSlopeTileSize);
        const int y0 = std::max(0, sy - 1);
        const int y1 = std::min(sourceSize - 1, sy + 1);
        for (int ox = 0; ox < kSlopeTileSize; ++ox) {
            const int sx = std::min(sourceSize - 1, (ox * sourceSize) / kSlopeTileSize);
            const int x0 = std::max(0, sx - 1);
            const int x1 = std::min(sourceSize - 1, sx + 1);

            const double dzdx = (elevationAt(x1, sy) - elevationAt(x0, sy)) / spanOr((x1 - x0) * mpp, mpp);
            const double dzdy = (elevationAt(sx, y1) - elevationAt(sx, y0)) / spanOr((y1 - y0) * mpp, mpp);
            const double degrees = (std::atan(std::sqrt(dzdx * dzdx + dzdy * dzdy)) * 180) / kPi;

            std::optional<Rgba> colour;
            if (mode == SlopeMode::Aspect) {
                // Downhill as a compass bearing.
                const double aspect = std::fmod((std::atan2(-dzdx, dzdy) * 180) / kPi + 360, 360);
                colour = aspectColour(aspect, degrees, colourBlind);
            } else {
                colour = slopeColour(degrees, colourBlind);
            }
            if (colour) {
                const std::size_t o =
                    (static_cast<std::size_t>(oy) * kSlopeTileSize + static_cast<std::size_t>(ox)) * 4;
                std::copy(colour->begin(), colour->end(), out.begin() + static_cast<std::ptrdiff_t>(o));
            }
        }
    }
    return out;
}

std::array<LegendEntry, 6> slopeLegend(bool colourBlind) {
    // The bands and their labels.
    static constexpr std::array<std::string_view, 6> kBands{
        "27–29°", "30–34°", "35–45°", "46–50°", "51–59°", "60°+",
    };
    const auto& ramp = colourBlind ? kSlopeColourBlind : kSlopeStandard;
    std::array<LegendEntry, 6> out{};
    for (std::size_t i = 0; i < out.size(); ++i) {
        out[i] = LegendEntry{kBands[i], {ramp[i][0], ramp[i][1], ramp[i][2]}};
    }
    return out;
}

std::array<LegendEntry, 8> aspectLegend(bool colourBlind) {
    static constexpr std::array<std::string_view, 8> kPoints{"N", "NE", "E", "SE", "S", "SW", "W", "NW"};
    const auto& rose = colourBlind ? kAspectColourBlind : kAspectStandard;
    std::array<LegendEntry, 8> out{};
    for (std::size_t i = 0; i < out.size(); ++i) {
        out[i] = LegendEntry{kPoints[i], rose[i]};
    }
    return out;
}

}  // namespace sa::terrain
