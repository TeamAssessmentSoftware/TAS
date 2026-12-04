// The settings keys the shell's files share.

#pragma once

#include <QLatin1StringView>

namespace sa::app::keys {

// Each slope layer's opacity from 0 to 1.
inline constexpr QLatin1StringView kSlopeAngleOpacity("overlays/slopeAngleOpacity");
inline constexpr QLatin1StringView kSlopeAspectOpacity("overlays/slopeAspectOpacity");

inline constexpr QLatin1StringView kSunShade("overlays/sunShade");
inline constexpr QLatin1StringView kSunShadeTime("overlays/sunShadeTime");
inline constexpr QLatin1StringView kSunShadeOpacity("overlays/sunShadeOpacity");
inline constexpr QLatin1StringView kTerrainBands("overlays/terrainBands");
inline constexpr QLatin1StringView kTerrainBandsSpec("overlays/terrainBandsSpec");
inline constexpr QLatin1StringView kTerrainBandsOpacity("overlays/terrainBandsOpacity");

// The archives a session had open, reopened by the next.
inline constexpr QLatin1StringView kMapArchives("archives/maps");
inline constexpr QLatin1StringView kTerrainArchives("archives/terrain");
inline constexpr QLatin1StringView kArchiveDir("archives/lastDir");
inline constexpr QLatin1StringView kTilesets("archives/tilesets");
inline constexpr QLatin1StringView kTilesetTokens("archives/tilesetTokens");

}  // namespace sa::app::keys
