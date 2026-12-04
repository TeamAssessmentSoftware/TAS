#include "sa/basemaps/RasterDpi.h"

#include <cmath>

#include "sa/js/Number.h"

namespace sa::basemaps {

int rasterZoomShift(int tileSize) {
    const double shift =
        std::log2(static_cast<double>(kTransformTileSize) / static_cast<double>(tileSize));
    return static_cast<int>(sa::js::mathRound(shift));
}

int chooseRasterTileSize(double devicePixelRatio, bool metered, bool constrained) {
    // Treats zero and NaN as 1.
    double dpr = devicePixelRatio;
    if (std::isnan(dpr) || dpr == 0.0) dpr = 1.0;
    return (dpr >= 2.0 && !metered && !constrained) ? kRasterTileSizeHiDpi : kRasterTileSizeStd;
}

}  // namespace sa::basemaps
