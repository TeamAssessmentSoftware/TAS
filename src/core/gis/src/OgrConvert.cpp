#include "OgrConvert.h"

#include <gdal_priv.h>

#include <mutex>

namespace sa::gis::detail {
namespace {

std::once_flag gRegistered;

Path pathOf(const OGRSimpleCurve& curve) {
    Path path;
    path.reserve(static_cast<std::size_t>(curve.getNumPoints()));
    OGRPoint p;
    for (int i = 0; i < curve.getNumPoints(); ++i) {
        curve.getPoint(i, &p);
        path.push_back(coordOf(p));
    }
    return path;
}

void openRing(Path& ring) {
    if (ring.size() >= 2 && ring.front().lon == ring.back().lon && ring.front().lat == ring.back().lat) {
        ring.pop_back();
    }
}

}

void ensureRegistered() {
    std::call_once(gRegistered, [] {
        CPLSetConfigOption("GDAL_FILENAME_IS_UTF8", "YES");
        CPLSetConfigOption("SHAPE_RESTORE_SHX", "YES");
        CPLSetConfigOption("OGR_GEOJSON_MAX_OBJ_SIZE", "0");
        CPLSetConfigOption("CPL_LOG_ERRORS", "OFF");
        GDALAllRegister();
    });
}

Coord coordOf(const OGRPoint& p) {
    Coord c{p.getX(), p.getY()};
    if (p.Is3D()) {
        c.z = p.getZ();
    }
    return c;
}

void collect(const OGRGeometry* g, Parts& out) {
    if (g == nullptr || g->IsEmpty()) {
        return;
    }
    const OGRwkbGeometryType type = wkbFlatten(g->getGeometryType());
    switch (type) {
        case wkbPoint: {
            if (out.points.paths.empty()) {
                out.points.paths.emplace_back();
            }
            out.points.paths.front().push_back(coordOf(*g->toPoint()));
            return;
        }
        case wkbLineString:
        case wkbLinearRing:
            out.lines.paths.push_back(pathOf(*g->toSimpleCurve()));
            return;
        case wkbPolygon: {
            const OGRPolygon* poly = g->toPolygon();
            Polygon rings;
            if (const OGRLinearRing* ext = poly->getExteriorRing()) {
                rings.push_back(pathOf(*ext));
                openRing(rings.back());
            }
            for (int i = 0; i < poly->getNumInteriorRings(); ++i) {
                rings.push_back(pathOf(*poly->getInteriorRing(i)));
                openRing(rings.back());
            }
            if (!rings.empty() && rings.front().size() >= 3) {
                out.polygons.polygons.push_back(std::move(rings));
            }
            return;
        }
        case wkbMultiPoint:
        case wkbMultiLineString:
        case wkbMultiPolygon:
        case wkbGeometryCollection:
        case wkbMultiCurve:
        case wkbMultiSurface: {
            const OGRGeometryCollection* c = g->toGeometryCollection();
            for (int i = 0; i < c->getNumGeometries(); ++i) {
                collect(c->getGeometryRef(i), out);
            }
            return;
        }
        default: {
            std::unique_ptr<OGRGeometry> linear(g->getLinearGeometry());
            if (linear && wkbFlatten(linear->getGeometryType()) != type) {
                collect(linear.get(), out);
            }
            return;
        }
    }
}

std::unique_ptr<OGRGeometry> toOgr(const Geometry& g) {
    switch (g.type) {
        case GeomType::Point: {
            std::size_t count = 0;
            for (const Path& p : g.paths) {
                count += p.size();
            }
            if (count == 1) {
                for (const Path& p : g.paths) {
                    for (const Coord& c : p) {
                        return std::isnan(c.z) ? std::make_unique<OGRPoint>(c.lon, c.lat)
                                               : std::make_unique<OGRPoint>(c.lon, c.lat, c.z);
                    }
                }
            }
            auto multi = std::make_unique<OGRMultiPoint>();
            for (const Path& p : g.paths) {
                for (const Coord& c : p) {
                    OGRPoint pt(c.lon, c.lat);
                    multi->addGeometry(&pt);
                }
            }
            return multi;
        }
        case GeomType::Line: {
            auto multi = std::make_unique<OGRMultiLineString>();
            for (const Path& p : g.paths) {
                OGRLineString line;
                for (const Coord& c : p) {
                    line.addPoint(c.lon, c.lat);
                }
                multi->addGeometry(&line);
            }
            if (multi->getNumGeometries() == 1) {
                return std::unique_ptr<OGRGeometry>(multi->getGeometryRef(0)->clone());
            }
            return multi;
        }
        case GeomType::Polygon: {
            auto multi = std::make_unique<OGRMultiPolygon>();
            for (const Polygon& poly : g.polygons) {
                OGRPolygon out;
                for (const Path& ring : poly) {
                    if (ring.size() < 3) {
                        continue;
                    }
                    OGRLinearRing r;
                    for (const Coord& c : ring) {
                        r.addPoint(c.lon, c.lat);
                    }
                    r.closeRings();
                    out.addRing(&r);
                }
                if (!out.IsEmpty()) {
                    multi->addGeometry(&out);
                }
            }
            if (multi->getNumGeometries() == 1) {
                return std::unique_ptr<OGRGeometry>(multi->getGeometryRef(0)->clone());
            }
            return multi;
        }
        case GeomType::None:
            return nullptr;
    }
    return nullptr;
}


Geometry fromOgr(const OGRGeometry* g, GeomType want) {
    Parts parts;
    collect(g, parts);
    switch (want) {
        case GeomType::Point:
            return parts.points;
        case GeomType::Line:
            return parts.lines;
        case GeomType::Polygon:
            return parts.polygons;
        case GeomType::None:
            break;
    }
    return Geometry{};
}

}
