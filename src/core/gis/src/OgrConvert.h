#pragma once

#include <ogr_geometry.h>

#include <memory>

#include "sa/gis/Feature.h"

namespace sa::gis::detail {

void ensureRegistered();

struct Parts {
    Geometry points{GeomType::Point, {}, {}};
    Geometry lines{GeomType::Line, {}, {}};
    Geometry polygons{GeomType::Polygon, {}, {}};
};

Coord coordOf(const OGRPoint& p);
void collect(const OGRGeometry* g, Parts& out);
std::unique_ptr<OGRGeometry> toOgr(const Geometry& g);
Geometry fromOgr(const OGRGeometry* g, GeomType want);

}
