#include "sa/gis/Geoprocess.h"

#include <cpl_string.h>
#include <gdal_priv.h>
#include <geos_c.h>
#include <ogr_spatialref.h>
#include <ogrsf_frmts.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <map>
#include <memory>

#include "OgrConvert.h"
#include "sa/gis/Analysis.h"

namespace sa::gis {
namespace {

using detail::fromOgr;
using detail::toOgr;

using GeomPtr = std::unique_ptr<OGRGeometry>;

std::unique_ptr<OGRSpatialReference> wgs84() {
    auto srs = std::make_unique<OGRSpatialReference>();
    srs->importFromEPSG(4326);
    srs->SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
    return srs;
}

struct LocalFrame {
    std::unique_ptr<OGRSpatialReference> geo = wgs84();
    OGRSpatialReference local;
    std::unique_ptr<OGRCoordinateTransformation> forward;
    std::unique_ptr<OGRCoordinateTransformation> back;

    LocalFrame(double lon, double lat) {
        char proj[256];
        std::snprintf(proj, sizeof proj, "+proj=aeqd +lat_0=%.10f +lon_0=%.10f +datum=WGS84 +units=m +no_defs", lat,
                      lon);
        local.importFromProj4(proj);
        local.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
        forward.reset(OGRCreateCoordinateTransformation(geo.get(), &local));
        back.reset(OGRCreateCoordinateTransformation(&local, geo.get()));
    }

    bool ok() const { return forward && back; }
};

FeatureSet emptyLike(const FeatureSet& input, GeomType type, const std::string& name) {
    FeatureSet out;
    out.name = name;
    out.geomType = type;
    out.fields = input.fields;
    return out;
}

GeomType dimensionOf(GeomType a, GeomType b) {
    const auto rank = [](GeomType t) {
        switch (t) {
            case GeomType::Point:
                return 0;
            case GeomType::Line:
                return 1;
            case GeomType::Polygon:
                return 2;
            case GeomType::None:
                return 3;
        }
        return 3;
    };
    return rank(a) <= rank(b) ? a : b;
}

GeomPtr unionOf(const FeatureSet& set) {
    auto collection = std::make_unique<OGRGeometryCollection>();
    for (const Feature& f : set.features) {
        if (auto g = toOgr(f.geometry)) {
            if (!g->IsValid()) {
                g.reset(g->MakeValid());
            }
            if (g) {
                collection->addGeometryDirectly(g.release());
            }
        }
    }
    if (collection->IsEmpty()) {
        return nullptr;
    }
    return GeomPtr(collection->UnaryUnion());
}

bool validPolygonLayer(const FeatureSet& set, ToolResult& result, const char* role) {
    if (set.geomType != GeomType::Polygon) {
        result.error = std::string("the ") + role + " layer must hold polygons";
        return false;
    }
    return true;
}

GeomPtr repaired(const Geometry& g) {
    GeomPtr out = toOgr(g);
    if (out && !out->IsValid()) {
        out.reset(out->MakeValid());
    }
    return out;
}

std::vector<Field> joinedFields(const std::vector<Field>& a, const std::vector<Field>& b) {
    std::vector<Field> out = a;
    for (const Field& f : b) {
        Field copy = f;
        const auto clash = [&](const std::string& n) {
            return std::any_of(out.begin(), out.end(), [&](const Field& e) { return e.name == n; });
        };
        int suffix = 2;
        while (clash(copy.name)) {
            copy.name = f.name + "_" + std::to_string(suffix++);
        }
        out.push_back(copy);
    }
    return out;
}

}

ToolResult buffer(const FeatureSet& input, double distanceM, int segmentsPerQuarter, bool dissolveAll) {
    detail::ensureRegistered();
    ToolResult result;
    if (!(distanceM > 0.0)) {
        result.error = "the buffer distance must be more than zero";
        return result;
    }
    FeatureSet out = emptyLike(input, GeomType::Polygon, input.name + " buffer");
    const int distanceField = out.addField("buffer_m", FieldType::Real);
    const int quads = std::clamp(segmentsPerQuarter, 2, 64);
    for (const Feature& f : input.features) {
        const auto c = centroid(f.geometry);
        GeomPtr g = toOgr(f.geometry);
        if (!c || !g) {
            continue;
        }
        LocalFrame frame(c->lon, c->lat);
        if (!frame.ok() || g->transform(frame.forward.get()) != OGRERR_NONE) {
            continue;
        }
        GeomPtr buffered(g->Buffer(distanceM, quads));
        if (!buffered || buffered->transform(frame.back.get()) != OGRERR_NONE) {
            continue;
        }
        Feature copy = f;
        copy.geometry = fromOgr(buffered.get(), GeomType::Polygon);
        copy.values.resize(out.fields.size());
        copy.values[static_cast<std::size_t>(distanceField)] = distanceM;
        if (!copy.geometry.empty()) {
            out.features.push_back(std::move(copy));
        }
    }
    if (dissolveAll && !out.features.empty()) {
        GeomPtr merged = unionOf(out);
        FeatureSet single = emptyLike(FeatureSet{}, GeomType::Polygon, out.name);
        single.fields = {Field{"buffer_m", FieldType::Real}};
        if (merged) {
            Feature f;
            f.id = 1;
            f.geometry = fromOgr(merged.get(), GeomType::Polygon);
            f.values = {distanceM};
            single.features.push_back(std::move(f));
        }
        out = std::move(single);
    }
    result.output = std::move(out);
    return result;
}

ToolResult dissolve(const FeatureSet& input, int field) {
    detail::ensureRegistered();
    ToolResult result;
    if (input.geomType == GeomType::None) {
        result.error = "the layer has no geometry to dissolve";
        return result;
    }
    std::map<std::string, std::vector<const Feature*>> groups;
    std::map<std::string, Value> keys;
    for (const Feature& f : input.features) {
        std::string key;
        if (field >= 0 && static_cast<std::size_t>(field) < f.values.size()) {
            key = toText(f.values[static_cast<std::size_t>(field)]);
            keys[key] = f.values[static_cast<std::size_t>(field)];
        }
        groups[key].push_back(&f);
    }
    FeatureSet out;
    out.name = input.name + " dissolved";
    out.geomType = input.geomType;
    if (field >= 0 && static_cast<std::size_t>(field) < input.fields.size()) {
        out.fields.push_back(input.fields[static_cast<std::size_t>(field)]);
    }
    out.fields.push_back(Field{"count", FieldType::Integer});
    std::int64_t id = 1;
    for (const auto& [key, members] : groups) {
        FeatureSet part;
        part.geomType = input.geomType;
        for (const Feature* f : members) {
            part.features.push_back(*f);
        }
        GeomPtr merged = unionOf(part);
        if (!merged) {
            continue;
        }
        Feature f;
        f.id = id++;
        f.geometry = fromOgr(merged.get(), input.geomType);
        if (field >= 0) {
            f.values.push_back(keys[key]);
        }
        f.values.push_back(static_cast<std::int64_t>(members.size()));
        if (!f.geometry.empty()) {
            out.features.push_back(std::move(f));
        }
    }
    result.output = std::move(out);
    return result;
}

ToolResult clip(const FeatureSet& input, const FeatureSet& clipper) {
    detail::ensureRegistered();
    ToolResult result;
    if (!validPolygonLayer(clipper, result, "clip")) {
        return result;
    }
    GeomPtr area = unionOf(clipper);
    if (!area) {
        result.error = "the clip layer has no area";
        return result;
    }
    const Bounds box = clipper.bounds();
    FeatureSet out = emptyLike(input, input.geomType, input.name + " clipped");
    for (const Feature& f : input.features) {
        if (!boundsOf(f.geometry).intersects(box)) {
            continue;
        }
        GeomPtr g = repaired(f.geometry);
        if (!g || !g->Intersects(area.get())) {
            continue;
        }
        GeomPtr cut(g->Intersection(area.get()));
        if (!cut || cut->IsEmpty()) {
            continue;
        }
        Feature copy = f;
        copy.geometry = fromOgr(cut.get(), input.geomType);
        if (!copy.geometry.empty()) {
            out.features.push_back(std::move(copy));
        }
    }
    result.output = std::move(out);
    return result;
}

ToolResult erase(const FeatureSet& input, const FeatureSet& eraser) {
    detail::ensureRegistered();
    ToolResult result;
    if (!validPolygonLayer(eraser, result, "erase")) {
        return result;
    }
    GeomPtr area = unionOf(eraser);
    FeatureSet out = emptyLike(input, input.geomType, input.name + " erased");
    const Bounds box = eraser.bounds();
    for (const Feature& f : input.features) {
        if (!area || !boundsOf(f.geometry).intersects(box)) {
            out.features.push_back(f);
            continue;
        }
        GeomPtr g = repaired(f.geometry);
        if (!g) {
            continue;
        }
        GeomPtr rest(g->Difference(area.get()));
        if (!rest || rest->IsEmpty()) {
            continue;
        }
        Feature copy = f;
        copy.geometry = fromOgr(rest.get(), input.geomType);
        if (!copy.geometry.empty()) {
            out.features.push_back(std::move(copy));
        }
    }
    result.output = std::move(out);
    return result;
}

ToolResult intersect(const FeatureSet& a, const FeatureSet& b) {
    detail::ensureRegistered();
    ToolResult result;
    if (a.geomType == GeomType::None || b.geomType == GeomType::None) {
        result.error = "both layers need geometry";
        return result;
    }
    const GeomType type = dimensionOf(a.geomType, b.geomType);
    FeatureSet out;
    out.name = a.name + " ∩ " + b.name;
    out.geomType = type;
    out.fields = joinedFields(a.fields, b.fields);
    std::vector<std::pair<Bounds, GeomPtr>> right;
    right.reserve(b.features.size());
    for (const Feature& f : b.features) {
        right.emplace_back(boundsOf(f.geometry), repaired(f.geometry));
    }
    std::int64_t id = 1;
    for (const Feature& fa : a.features) {
        const Bounds ba = boundsOf(fa.geometry);
        GeomPtr ga;
        for (std::size_t j = 0; j < b.features.size(); ++j) {
            if (!ba.intersects(right[j].first) || !right[j].second) {
                continue;
            }
            if (!ga) {
                ga = repaired(fa.geometry);
                if (!ga) {
                    break;
                }
            }
            if (!ga->Intersects(right[j].second.get())) {
                continue;
            }
            GeomPtr cut(ga->Intersection(right[j].second.get()));
            if (!cut || cut->IsEmpty()) {
                continue;
            }
            Feature f;
            f.id = id++;
            f.geometry = fromOgr(cut.get(), type);
            if (f.geometry.empty()) {
                continue;
            }
            f.values = fa.values;
            f.values.resize(a.fields.size());
            const Feature& fb = b.features[j];
            for (std::size_t k = 0; k < b.fields.size(); ++k) {
                f.values.push_back(k < fb.values.size() ? fb.values[k] : Value{});
            }
            out.features.push_back(std::move(f));
        }
    }
    result.output = std::move(out);
    return result;
}

ToolResult unionOverlay(const FeatureSet& a, const FeatureSet& b) {
    detail::ensureRegistered();
    ToolResult result;
    if (!validPolygonLayer(a, result, "first") || !validPolygonLayer(b, result, "second")) {
        return result;
    }
    ToolResult both = intersect(a, b);
    if (!both.output) {
        return both;
    }
    FeatureSet out = std::move(*both.output);
    out.name = a.name + " ∪ " + b.name;
    ToolResult onlyA = erase(a, b);
    ToolResult onlyB = erase(b, a);
    std::int64_t id = out.nextId();
    if (onlyA.output) {
        for (Feature f : onlyA.output->features) {
            f.id = id++;
            f.values.resize(out.fields.size());
            out.features.push_back(std::move(f));
        }
    }
    if (onlyB.output) {
        for (const Feature& fb : onlyB.output->features) {
            Feature f;
            f.id = id++;
            f.geometry = fb.geometry;
            f.values.assign(a.fields.size(), Value{});
            for (std::size_t k = 0; k < b.fields.size(); ++k) {
                f.values.push_back(k < fb.values.size() ? fb.values[k] : Value{});
            }
            out.features.push_back(std::move(f));
        }
    }
    result.output = std::move(out);
    return result;
}

ToolResult merge(const std::vector<const FeatureSet*>& inputs, const std::string& name) {
    ToolResult result;
    if (inputs.empty()) {
        result.error = "choose layers to merge";
        return result;
    }
    FeatureSet out;
    out.name = name;
    out.geomType = inputs.front()->geomType;
    for (const FeatureSet* in : inputs) {
        if (in->geomType != out.geomType) {
            result.error = "the layers must hold the same kind of geometry";
            return result;
        }
        for (const Field& f : in->fields) {
            if (out.fieldIndex(f.name) < 0) {
                out.fields.push_back(f);
            }
        }
    }
    const int source = out.addField("source", FieldType::String);
    std::int64_t id = 1;
    for (const FeatureSet* in : inputs) {
        std::vector<int> map;
        for (const Field& f : in->fields) {
            map.push_back(out.fieldIndex(f.name));
        }
        for (const Feature& f : in->features) {
            Feature copy;
            copy.id = id++;
            copy.geometry = f.geometry;
            copy.values.assign(out.fields.size(), Value{});
            for (std::size_t k = 0; k < map.size() && k < f.values.size(); ++k) {
                if (map[k] >= 0) {
                    copy.values[static_cast<std::size_t>(map[k])] = f.values[k];
                }
            }
            copy.values[static_cast<std::size_t>(source)] = in->name;
            out.features.push_back(std::move(copy));
        }
    }
    result.output = std::move(out);
    return result;
}

ToolResult convexHull(const FeatureSet& input, bool perFeature) {
    detail::ensureRegistered();
    ToolResult result;
    FeatureSet out;
    out.name = input.name + " hull";
    out.geomType = GeomType::Polygon;
    if (perFeature) {
        out.fields = input.fields;
        for (const Feature& f : input.features) {
            GeomPtr g = toOgr(f.geometry);
            if (!g) {
                continue;
            }
            GeomPtr hull(g->ConvexHull());
            Feature copy = f;
            copy.geometry = hull ? fromOgr(hull.get(), GeomType::Polygon) : Geometry{};
            if (!copy.geometry.empty()) {
                out.features.push_back(std::move(copy));
            }
        }
    } else {
        out.fields = {Field{"count", FieldType::Integer}};
        auto all = std::make_unique<OGRGeometryCollection>();
        for (const Feature& f : input.features) {
            if (auto g = toOgr(f.geometry)) {
                all->addGeometryDirectly(g.release());
            }
        }
        GeomPtr hull(all->ConvexHull());
        if (hull) {
            Feature f;
            f.id = 1;
            f.geometry = fromOgr(hull.get(), GeomType::Polygon);
            f.values = {static_cast<std::int64_t>(input.features.size())};
            if (!f.geometry.empty()) {
                out.features.push_back(std::move(f));
            }
        }
    }
    if (out.features.empty()) {
        result.error = "the hull encloses no area; it needs at least three points not in a line";
        return result;
    }
    result.output = std::move(out);
    return result;
}

ToolResult concaveHull(const FeatureSet& input, double ratio) {
    detail::ensureRegistered();
    ToolResult result;
    auto all = std::make_unique<OGRMultiPoint>();
    for (const Feature& f : input.features) {
        for (const Path& p : f.geometry.paths) {
            for (const Coord& c : p) {
                OGRPoint pt(c.lon, c.lat);
                all->addGeometry(&pt);
            }
        }
        for (const Polygon& poly : f.geometry.polygons) {
            for (const Path& ring : poly) {
                for (const Coord& c : ring) {
                    OGRPoint pt(c.lon, c.lat);
                    all->addGeometry(&pt);
                }
            }
        }
    }
    GeomPtr hull(all->ConcaveHull(std::clamp(ratio, 0.0, 1.0), false));
    FeatureSet out;
    out.name = input.name + " concave hull";
    out.geomType = GeomType::Polygon;
    out.fields = {Field{"points", FieldType::Integer}};
    if (hull) {
        Feature f;
        f.id = 1;
        f.geometry = fromOgr(hull.get(), GeomType::Polygon);
        f.values = {static_cast<std::int64_t>(all->getNumGeometries())};
        if (!f.geometry.empty()) {
            out.features.push_back(std::move(f));
        }
    }
    if (out.features.empty()) {
        result.error = "no hull could be drawn around these features";
        return result;
    }
    result.output = std::move(out);
    return result;
}

ToolResult delaunay(const FeatureSet& points) {
    detail::ensureRegistered();
    ToolResult result;
    if (points.geomType != GeomType::Point) {
        result.error = "triangulation needs a point layer";
        return result;
    }
    auto all = std::make_unique<OGRMultiPoint>();
    for (const Feature& f : points.features) {
        for (const Path& p : f.geometry.paths) {
            for (const Coord& c : p) {
                OGRPoint pt(c.lon, c.lat);
                all->addGeometry(&pt);
            }
        }
    }
    GeomPtr triangles(all->DelaunayTriangulation(0.0, FALSE));
    FeatureSet out;
    out.name = points.name + " triangles";
    out.geomType = GeomType::Polygon;
    out.fields = {Field{"triangle", FieldType::Integer}};
    if (triangles) {
        const Geometry g = fromOgr(triangles.get(), GeomType::Polygon);
        std::int64_t id = 1;
        for (const Polygon& poly : g.polygons) {
            Feature f;
            f.id = id;
            f.geometry.type = GeomType::Polygon;
            f.geometry.polygons.push_back(poly);
            f.values = {id};
            ++id;
            out.features.push_back(std::move(f));
        }
    }
    if (out.features.empty()) {
        result.error = "triangulation needs at least three points not in a line";
        return result;
    }
    result.output = std::move(out);
    return result;
}

ToolResult voronoi(const FeatureSet& points) {
    detail::ensureRegistered();
    ToolResult result;
    if (points.geomType != GeomType::Point) {
        result.error = "Thiessen polygons need a point layer";
        return result;
    }
    GEOSContextHandle_t ctx = GEOS_init_r();
    std::vector<GEOSGeometry*> sites;
    std::vector<const Feature*> owners;
    for (const Feature& f : points.features) {
        for (const Path& p : f.geometry.paths) {
            for (const Coord& c : p) {
                sites.push_back(GEOSGeom_createPointFromXY_r(ctx, c.lon, c.lat));
                owners.push_back(&f);
            }
        }
    }
    FeatureSet out = emptyLike(points, GeomType::Polygon, points.name + " Thiessen");
    if (sites.size() >= 2) {
        std::vector<GEOSGeometry*> copies;
        copies.reserve(sites.size());
        for (GEOSGeometry* s : sites) {
            copies.push_back(GEOSGeom_clone_r(ctx, s));
        }
        GEOSGeometry* multi =
            GEOSGeom_createCollection_r(ctx, GEOS_MULTIPOINT, copies.data(), static_cast<unsigned>(copies.size()));
        const Bounds b = points.bounds();
        const double padX = std::max((b.east - b.west) * 0.1, 0.001);
        const double padY = std::max((b.north - b.south) * 0.1, 0.001);
        GEOSGeometry* envelope = GEOSGeom_createRectangle_r(ctx, b.west - padX, b.south - padY, b.east + padX, b.north + padY);
        GEOSGeometry* cells = GEOSVoronoiDiagram_r(ctx, multi, envelope, 0.0, 0);
        if (cells != nullptr) {
            const int n = GEOSGetNumGeometries_r(ctx, cells);
            std::int64_t id = 1;
            for (int i = 0; i < n; ++i) {
                const GEOSGeometry* cell = GEOSGetGeometryN_r(ctx, cells, i);
                GEOSGeometry* clipped = GEOSIntersection_r(ctx, cell, envelope);
                if (clipped == nullptr) {
                    continue;
                }
                GEOSWKBWriter* writer = GEOSWKBWriter_create_r(ctx);
                std::size_t size = 0;
                unsigned char* wkb = GEOSWKBWriter_write_r(ctx, writer, clipped, &size);
                OGRGeometry* ogr = nullptr;
                if (wkb != nullptr) {
                    OGRGeometryFactory::createFromWkb(wkb, nullptr, &ogr, size);
                    GEOSFree_r(ctx, wkb);
                }
                GEOSWKBWriter_destroy_r(ctx, writer);
                const Feature* owner = nullptr;
                for (std::size_t s = 0; s < sites.size(); ++s) {
                    if (GEOSIntersects_r(ctx, clipped, sites[s]) == 1) {
                        owner = owners[s];
                        break;
                    }
                }
                GEOSGeom_destroy_r(ctx, clipped);
                if (ogr == nullptr) {
                    continue;
                }
                GeomPtr owned(ogr);
                Feature f;
                f.id = id++;
                f.geometry = fromOgr(owned.get(), GeomType::Polygon);
                f.values = owner != nullptr ? owner->values : std::vector<Value>(out.fields.size());
                f.values.resize(out.fields.size());
                if (!f.geometry.empty()) {
                    out.features.push_back(std::move(f));
                }
            }
            GEOSGeom_destroy_r(ctx, cells);
        }
        GEOSGeom_destroy_r(ctx, envelope);
        GEOSGeom_destroy_r(ctx, multi);
    }
    for (GEOSGeometry* s : sites) {
        GEOSGeom_destroy_r(ctx, s);
    }
    GEOS_finish_r(ctx);
    if (out.features.empty()) {
        result.error = "Thiessen polygons need at least two points";
        return result;
    }
    result.output = std::move(out);
    return result;
}

ToolResult spatialJoin(const FeatureSet& target, const FeatureSet& join, bool keepAll) {
    detail::ensureRegistered();
    ToolResult result;
    FeatureSet out;
    out.name = target.name + " joined";
    out.geomType = target.geomType;
    out.fields = joinedFields(target.fields, join.fields);
    const int count = out.addField("join_count", FieldType::Integer);
    std::vector<std::pair<Bounds, GeomPtr>> right;
    right.reserve(join.features.size());
    for (const Feature& f : join.features) {
        right.emplace_back(boundsOf(f.geometry), repaired(f.geometry));
    }
    for (const Feature& t : target.features) {
        GeomPtr g = repaired(t.geometry);
        const Bounds bt = boundsOf(t.geometry);
        std::int64_t matches = 0;
        const Feature* first = nullptr;
        if (g) {
            for (std::size_t j = 0; j < join.features.size(); ++j) {
                if (!right[j].second || !bt.intersects(right[j].first)) {
                    continue;
                }
                if (g->Intersects(right[j].second.get())) {
                    ++matches;
                    if (first == nullptr) {
                        first = &join.features[j];
                    }
                }
            }
        }
        if (matches == 0 && !keepAll) {
            continue;
        }
        Feature f = t;
        f.values.resize(target.fields.size());
        for (std::size_t k = 0; k < join.fields.size(); ++k) {
            f.values.push_back(first != nullptr && k < first->values.size() ? first->values[k] : Value{});
        }
        f.values.resize(out.fields.size());
        f.values[static_cast<std::size_t>(count)] = matches;
        out.features.push_back(std::move(f));
    }
    result.output = std::move(out);
    return result;
}

ToolResult makeValid(const FeatureSet& input) {
    detail::ensureRegistered();
    ToolResult result;
    FeatureSet out = emptyLike(input, input.geomType, input.name + " repaired");
    std::size_t fixed = 0;
    for (const Feature& f : input.features) {
        GeomPtr g = toOgr(f.geometry);
        Feature copy = f;
        if (g && !g->IsValid()) {
            GeomPtr valid(g->MakeValid());
            if (valid) {
                copy.geometry = fromOgr(valid.get(), input.geomType);
                ++fixed;
            }
        }
        if (!copy.geometry.empty()) {
            out.features.push_back(std::move(copy));
        }
    }
    result.notes.push_back(std::to_string(fixed) + " geometries repaired");
    result.output = std::move(out);
    return result;
}

ToolResult explode(const FeatureSet& input) {
    ToolResult result;
    FeatureSet out = emptyLike(input, input.geomType, input.name + " single part");
    std::int64_t id = 1;
    for (const Feature& f : input.features) {
        if (input.geomType == GeomType::Polygon) {
            for (const Polygon& poly : f.geometry.polygons) {
                Feature copy = f;
                copy.id = id++;
                copy.geometry = Geometry{};
                copy.geometry.type = GeomType::Polygon;
                copy.geometry.polygons.push_back(poly);
                out.features.push_back(std::move(copy));
            }
        } else if (input.geomType == GeomType::Line) {
            for (const Path& p : f.geometry.paths) {
                Feature copy = f;
                copy.id = id++;
                copy.geometry = Geometry::line(p);
                out.features.push_back(std::move(copy));
            }
        } else if (input.geomType == GeomType::Point) {
            for (const Path& p : f.geometry.paths) {
                for (const Coord& c : p) {
                    Feature copy = f;
                    copy.id = id++;
                    copy.geometry = Geometry::point(c.lon, c.lat);
                    out.features.push_back(std::move(copy));
                }
            }
        }
    }
    result.output = std::move(out);
    return result;
}

std::unique_ptr<GDALDataset> tableOf(const FeatureSet& input, OGRLayer*& layer, std::string& error) {
    detail::ensureRegistered();
    layer = nullptr;
    GDALDriver* driver = GetGDALDriverManager()->GetDriverByName("MEM");
    if (driver == nullptr) {
        driver = GetGDALDriverManager()->GetDriverByName("Memory");
    }
    if (driver == nullptr) {
        error = "the in-memory driver is not available";
        return nullptr;
    }
    std::unique_ptr<GDALDataset> ds(driver->Create("", 0, 0, 0, GDT_Unknown, nullptr));
    if (!ds) {
        error = "the query could not be prepared";
        return nullptr;
    }
    layer = ds->CreateLayer("q", nullptr, wkbNone, nullptr);
    if (layer == nullptr) {
        error = "the query could not be prepared";
        return nullptr;
    }
    for (const Field& f : input.fields) {
        OGRFieldType t = OFTString;
        if (f.type == FieldType::Integer || f.type == FieldType::Boolean) {
            t = OFTInteger64;
        } else if (f.type == FieldType::Real) {
            t = OFTReal;
        }
        OGRFieldDefn defn(f.name.c_str(), t);
        if (layer->CreateField(&defn) != OGRERR_NONE) {
            error = "the query could not be prepared";
            return nullptr;
        }
    }
    for (std::size_t i = 0; i < input.features.size(); ++i) {
        OGRFeature* row = OGRFeature::CreateFeature(layer->GetLayerDefn());
        row->SetFID(static_cast<GIntBig>(i));
        const Feature& f = input.features[i];
        for (std::size_t k = 0; k < input.fields.size() && k < f.values.size(); ++k) {
            const Value& v = f.values[k];
            const int at = static_cast<int>(k);
            if (isNull(v)) {
                row->SetFieldNull(at);
            } else if (const auto* b = std::get_if<bool>(&v)) {
                row->SetField(at, static_cast<GIntBig>(*b ? 1 : 0));
            } else if (const auto* n = std::get_if<std::int64_t>(&v)) {
                row->SetField(at, static_cast<GIntBig>(*n));
            } else if (const auto* d = std::get_if<double>(&v)) {
                row->SetField(at, *d);
            } else {
                row->SetField(at, std::get<std::string>(v).c_str());
            }
        }
        const OGRErr err = layer->CreateFeature(row);
        OGRFeature::DestroyFeature(row);
        if (err != OGRERR_NONE) {
            error = "the query could not be prepared";
            return nullptr;
        }
    }
    return ds;
}

ToolResult selectByAttribute(const FeatureSet& input, const std::string& where, std::vector<std::size_t>& matches) {
    ToolResult result;
    matches.clear();
    OGRLayer* layer = nullptr;
    std::unique_ptr<GDALDataset> ds = tableOf(input, layer, result.error);
    if (!ds) {
        return result;
    }
    CPLPushErrorHandler(CPLQuietErrorHandler);
    CPLErrorReset();
    const OGRErr filtered = layer->SetAttributeFilter(where.c_str());
    CPLPopErrorHandler();
    if (filtered != OGRERR_NONE) {
        const char* why = CPLGetLastErrorMsg();
        result.error = why != nullptr && *why != '\0' ? why : "the expression could not be read";
        return result;
    }
    layer->ResetReading();
    for (OGRFeature* row = layer->GetNextFeature(); row != nullptr; row = layer->GetNextFeature()) {
        matches.push_back(static_cast<std::size_t>(row->GetFID()));
        OGRFeature::DestroyFeature(row);
    }
    return result;
}

bool evaluateExpression(const FeatureSet& input, const std::string& expression, std::vector<Value>& out,
                        std::string& error) {
    out.assign(input.features.size(), Value{});
    OGRLayer* layer = nullptr;
    std::unique_ptr<GDALDataset> ds = tableOf(input, layer, error);
    if (!ds) {
        return false;
    }
    CPLPushErrorHandler(CPLQuietErrorHandler);
    CPLErrorReset();
    const std::string sql = "SELECT ROWID AS sa_row, (" + expression + ") AS sa_value FROM q";
    OGRLayer* rows = ds->ExecuteSQL(sql.c_str(), nullptr, "SQLITE");
    CPLPopErrorHandler();
    if (rows == nullptr) {
        const char* why = CPLGetLastErrorMsg();
        error = why != nullptr && *why != '\0' ? why : "the expression could not be read";
        return false;
    }
    rows->ResetReading();
    for (OGRFeature* row = rows->GetNextFeature(); row != nullptr; row = rows->GetNextFeature()) {
        const GIntBig index = row->GetFieldAsInteger64(0);
        if (index >= 0 && static_cast<std::size_t>(index) < out.size() && row->IsFieldSetAndNotNull(1)) {
            const OGRFieldType type = row->GetFieldDefnRef(1)->GetType();
            Value v;
            if (type == OFTInteger || type == OFTInteger64) {
                v = static_cast<std::int64_t>(row->GetFieldAsInteger64(1));
            } else if (type == OFTReal) {
                v = row->GetFieldAsDouble(1);
            } else {
                v = std::string(row->GetFieldAsString(1));
            }
            out[static_cast<std::size_t>(index)] = std::move(v);
        }
        OGRFeature::DestroyFeature(row);
    }
    ds->ReleaseResultSet(rows);
    return true;
}

std::optional<Projected> projectPoint(double lon, double lat, const std::string& crs, std::string& error) {
    detail::ensureRegistered();
    OGRSpatialReference target;
    if (target.SetFromUserInput(crs.c_str()) != OGRERR_NONE) {
        error = "\"" + crs + "\" is not a coordinate system PROJ knows";
        return std::nullopt;
    }
    target.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
    auto geo = wgs84();
    std::unique_ptr<OGRCoordinateTransformation> ct(OGRCreateCoordinateTransformation(geo.get(), &target));
    if (!ct) {
        error = "no conversion from WGS84 to " + crs;
        return std::nullopt;
    }
    double x = lon;
    double y = lat;
    if (!ct->Transform(1, &x, &y)) {
        error = "the point is outside the area " + crs + " covers";
        return std::nullopt;
    }
    return Projected{x, y};
}

std::optional<Coord> unprojectPoint(double x, double y, const std::string& crs, std::string& error) {
    detail::ensureRegistered();
    OGRSpatialReference source;
    if (source.SetFromUserInput(crs.c_str()) != OGRERR_NONE) {
        error = "\"" + crs + "\" is not a coordinate system PROJ knows";
        return std::nullopt;
    }
    source.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
    auto geo = wgs84();
    std::unique_ptr<OGRCoordinateTransformation> ct(OGRCreateCoordinateTransformation(&source, geo.get()));
    if (!ct) {
        error = "no conversion from " + crs + " to WGS84";
        return std::nullopt;
    }
    double px = x;
    double py = y;
    if (!ct->Transform(1, &px, &py)) {
        error = "the point cannot be placed in WGS84";
        return std::nullopt;
    }
    return Coord{px, py};
}

std::string crsName(const std::string& crs) {
    detail::ensureRegistered();
    OGRSpatialReference srs;
    if (srs.SetFromUserInput(crs.c_str()) != OGRERR_NONE) {
        return {};
    }
    const char* name = srs.GetName();
    return name != nullptr ? name : std::string();
}

}
