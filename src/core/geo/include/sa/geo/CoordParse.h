// Reads typed coordinates.

#pragma once

#include <cstddef>
#include <optional>
#include <string>

namespace sa::geo {

// Longer input than this is refused without being parsed.
inline constexpr std::size_t kMaxCoordinateInputBytes = 256;

enum class CoordKind { Decimal, Mgrs, Utm, Dms };

struct ParsedCoord {
    double lat = 0.0;
    double lon = 0.0;
    CoordKind kind = CoordKind::Decimal;
    // True when the parser transposed a lon,lat pair into lat,lon.
    bool swapped = false;
};

// The kind's name.
const char* kindName(CoordKind kind);

// Tidies text before parsing.
std::string normalizeCoordText(const std::string& q);

// Parses a typed coordinate.
std::optional<ParsedCoord> parseCoordinate(const std::string& q);

}  // namespace sa::geo
