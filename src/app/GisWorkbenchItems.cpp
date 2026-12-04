#include <QColor>
#include <QPolygonF>

#include <algorithm>
#include <cmath>

#include "GisDocument.h"
#include "GisInteractions.h"
#include "GisWorkbench.h"
#include "GlobeView.h"
#include "Hashtags.h"
#include "ItemPane.h"
#include "MapInteraction.h"
#include "MapItems.h"
#include "WorkbenchKit.h"
#include "sa/gis/Analysis.h"

namespace sa::app {
namespace {

constexpr double kPointTolerancePx = 20.0;
constexpr double kLineTolerancePx = 8.0;
constexpr std::size_t kMaxHitFeatures = 20000;

double segmentDistance(const QPointF& p, const QPointF& a, const QPointF& b) {
    const QPointF ab = b - a;
    const double len2 = ab.x() * ab.x() + ab.y() * ab.y();
    double t = len2 > 0.0 ? ((p.x() - a.x()) * ab.x() + (p.y() - a.y()) * ab.y()) / len2 : 0.0;
    t = std::clamp(t, 0.0, 1.0);
    const QPointF c = a + ab * t;
    return std::hypot(p.x() - c.x(), p.y() - c.y());
}

QString textOf(const GisLayer& layer, const gis::Feature& f, const char* field) {
    const int i = layer.data.fieldIndex(field);
    if (i < 0 || static_cast<std::size_t>(i) >= f.values.size()) {
        return {};
    }
    return QString::fromStdString(gis::toText(f.values[static_cast<std::size_t>(i)])).trimmed();
}

void setTextOf(GisLayer& layer, gis::Feature& f, const char* field, const QString& value) {
    const int i = layer.data.fieldIndex(field);
    if (i < 0) {
        return;
    }
    f.values.resize(layer.data.fields.size());
    f.values[static_cast<std::size_t>(i)] = value.toStdString();
}

class RangeBearingInteraction : public MapInteraction {
public:
    RangeBearingInteraction(GlobeView* globe, gis::Coord from, QString name, std::function<void(const gis::Coord&)> done)
        : globe_(globe), from_(from), name_(std::move(name)), done_(std::move(done)) {}
    ~RangeBearingInteraction() override { clear(); }

    QString prompt() const override {
        if (pointer_) {
            return QStringLiteral("Range & Bearing from %1   %2")
                .arg(name_, tactical::rangeBearing(from_.lat, from_.lon, pointer_->lat, pointer_->lon, globe_->metricUnits()));
        }
        return QStringLiteral("Click the map to measure range and bearing from %1").arg(name_);
    }

    void hover(const std::optional<map::GeoPoint>& at) override {
        if (!at) {
            return;
        }
        pointer_ = gis::Coord{at->lon, at->lat};
        map::Sketch sketch;
        sketch.type = map::GeometryType::Line;
        sketch.points = {map::GeoPoint{from_.lat, from_.lon, std::nullopt}, map::GeoPoint{at->lat, at->lon, std::nullopt}};
        sketch.colour = map::Rgba{255, 45, 45, 255};
        sketch.showVertices = false;
        globe_->engine().setSketch(sketch);
        globe_->update();
        notify();
    }

    void click(const map::GeoPoint& at, const QPointF&, Qt::KeyboardModifiers) override {
        clear();
        finished_ = true;
        if (done_) {
            done_(gis::Coord{at.lon, at.lat});
        }
        notify();
    }

    void cancel() override { clear(); }
    bool finished() const override { return finished_; }

private:
    void clear() {
        globe_->engine().setSketch(std::nullopt);
        globe_->update();
    }

    GlobeView* globe_;
    gis::Coord from_;
    QString name_;
    std::function<void(const gis::Coord&)> done_;
    std::optional<gis::Coord> pointer_;
    bool finished_ = false;
};

class PickScreenInteraction : public MapInteraction {
public:
    PickScreenInteraction(QString prompt, std::function<void(const QPointF&)> done)
        : prompt_(std::move(prompt)), done_(std::move(done)) {}
    QString prompt() const override { return prompt_; }
    void click(const map::GeoPoint&, const QPointF& screen, Qt::KeyboardModifiers) override {
        finished_ = true;
        done_(screen);
        notify();
    }
    bool finished() const override { return finished_; }

private:
    QString prompt_;
    std::function<void(const QPointF&)> done_;
    bool finished_ = false;
};

bool inside(const gis::Path& ring, const gis::Coord& p) {
    bool in = false;
    for (std::size_t i = 0, j = ring.size() - 1; i < ring.size(); j = i++) {
        const gis::Coord& a = ring[i];
        const gis::Coord& b = ring[j];
        if ((a.lat > p.lat) != (b.lat > p.lat) && p.lon < (b.lon - a.lon) * (p.lat - a.lat) / (b.lat - a.lat) + a.lon) {
            in = !in;
        }
    }
    return in;
}

}  // namespace

std::vector<MapHit> GisWorkbench::hitTest(const QPointF& screen) const {
    std::vector<MapHit> hits;
    const auto project = [this](const gis::Coord& c) -> std::optional<QPointF> {
        const auto s = globe_->engine().groundToScreen(map::GeoPoint{c.lat, c.lon, std::nullopt});
        if (!s) {
            return std::nullopt;
        }
        return QPointF(s->x, s->y);
    };
    for (const GisLayer* layer : document_->topFirst()) {
        if (layer == nullptr || !layer->shown() || layer->isRaster() || layer->data.features.size() > kMaxHitFeatures ||
            (layer->live && inert_.count(layer->name) != 0)) {
            continue;
        }
        const bool items = layer->editable || layer->live;
        for (std::size_t index = 0; index < layer->data.features.size(); ++index) {
            const gis::Feature& f = layer->data.features[index];
            const gis::Geometry& g = f.geometry;
            std::optional<double> distance;
            MapHit::Kind kind = MapHit::Kind::Marker;
            if (g.type == gis::GeomType::Point) {
                for (const gis::Path& path : g.paths) {
                    for (const gis::Coord& c : path) {
                        if (const auto at = project(c)) {
                            const double d = std::hypot(at->x() - screen.x(), at->y() - screen.y());
                            if (d <= kPointTolerancePx && (!distance || d < *distance)) {
                                distance = d;
                            }
                        }
                    }
                }
            } else if (g.type == gis::GeomType::Line) {
                kind = MapHit::Kind::Line;
                for (const gis::Path& path : g.paths) {
                    for (std::size_t i = 1; i < path.size(); ++i) {
                        const auto a = project(path[i - 1]);
                        const auto b = project(path[i]);
                        if (a && b) {
                            const double d = segmentDistance(screen, *a, *b);
                            if (d <= kLineTolerancePx && (!distance || d < *distance)) {
                                distance = d;
                            }
                        }
                    }
                }
            } else if (g.type == gis::GeomType::Polygon) {
                kind = MapHit::Kind::Area;
                for (const gis::Polygon& polygon : g.polygons) {
                    if (polygon.empty()) {
                        continue;
                    }
                    QPolygonF ring;
                    bool whole = true;
                    for (const gis::Coord& c : polygon.front()) {
                        if (const auto at = project(c)) {
                            ring << *at;
                        } else {
                            whole = false;
                        }
                    }
                    for (int i = 1; i < ring.size(); ++i) {
                        const double d = segmentDistance(screen, ring[i - 1], ring[i]);
                        if (d <= kLineTolerancePx && (!distance || d < *distance)) {
                            distance = d;
                        }
                    }
                    if (!distance && items && whole && ring.size() >= 3 && ring.containsPoint(screen, Qt::OddEvenFill)) {
                        distance = kLineTolerancePx;
                    }
                }
            }
            if (!distance) {
                continue;
            }
            MapHit hit;
            hit.kind = kind;
            hit.layer = layer->id;
            hit.index = index;
            hit.layerName = layer->name;
            hit.name = textOf(*layer, f, "name");
            if (hit.name.isEmpty() && !layer->style.labelField.isEmpty()) {
                hit.name = textOf(*layer, f, layer->style.labelField.toStdString().c_str());
            }
            if (hit.name.isEmpty()) {
                hit.name = QStringLiteral("%1 %2").arg(layer->name).arg(index + 1);
            }
            hit.symbol = textOf(*layer, f, "symbol");
            if (layer->live && hit.symbol.isEmpty() && !layer->style.iconField.isEmpty()) {
                hit.symbol = textOf(*layer, f, layer->style.iconField.toStdString().c_str());
            }
            const QColor colour(textOf(*layer, f, "colour"));
            hit.colour = colour.isValid() ? colour : layer->style.symbol.stroke;
            if (const auto label = gis::labelPoint(g)) {
                hit.at = *label;
            }
            hit.distancePx = *distance;
            hit.editable = layer->editable && !layer->live;
            hit.live = layer->live;
            hits.push_back(std::move(hit));
        }
    }
    std::stable_sort(hits.begin(), hits.end(), [](const MapHit& a, const MapHit& b) {
        if (a.kind != b.kind) {
            return static_cast<int>(a.kind) < static_cast<int>(b.kind);
        }
        return a.distancePx < b.distancePx;
    });
    return hits;
}

std::optional<MapHit> GisWorkbench::hitFor(std::uint64_t layerId, std::size_t index) const {
    const GisLayer* layer = document_->layer(layerId);
    if (layer == nullptr || index >= layer->data.features.size()) {
        return std::nullopt;
    }
    const gis::Feature& f = layer->data.features[index];
    MapHit hit;
    hit.kind = f.geometry.type == gis::GeomType::Point  ? MapHit::Kind::Marker
               : f.geometry.type == gis::GeomType::Line ? MapHit::Kind::Line
                                                        : MapHit::Kind::Area;
    hit.layer = layerId;
    hit.index = index;
    hit.layerName = layer->name;
    hit.name = textOf(*layer, f, "name");
    hit.symbol = textOf(*layer, f, "symbol");
    const QColor colour(textOf(*layer, f, "colour"));
    hit.colour = colour.isValid() ? colour : layer->style.symbol.stroke;
    if (const auto label = gis::labelPoint(f.geometry)) {
        hit.at = *label;
    }
    hit.editable = layer->editable && !layer->live;
    hit.live = layer->live;
    return hit;
}

std::optional<std::pair<std::uint64_t, std::size_t>> GisWorkbench::dropMarker(double lat, double lon,
                                                                              tactical::Affiliation affiliation,
                                                                              const QString& name) {
    GisLayer* layer = document_->itemsLayer(gis::GeomType::Point, true);
    if (layer == nullptr) {
        return std::nullopt;
    }
    mapitems::ensureIdsFor(*layer);
    if (layer->data.fieldIndex("symbol") < 0) {
        layer->data.addField("symbol", gis::FieldType::String);
    }
    gis::Feature f;
    f.id = layer->data.nextId();
    f.geometry = gis::Geometry::point(lon, lat);
    f.values.resize(layer->data.fields.size());
    setTextOf(*layer, f, "name", name);
    setTextOf(*layer, f, "colour", tactical::colour(affiliation).name(QColor::HexRgb));
    setTextOf(*layer, f, "created", nowIso());
    setTextOf(*layer, f, "symbol", tactical::symbolId(affiliation));
    setTextOf(*layer, f, "description", hashtags::withSticky(QString()));
    layer->data.features.push_back(std::move(f));
    const std::size_t index = layer->data.features.size() - 1;
    mapitems::ensureIdsFor(*layer);
    document_->touch(layer->id);
    host_.log(QStringLiteral("Dropped %1 marker %2 at %3, %4")
                  .arg(tactical::label(affiliation), name)
                  .arg(lat, 0, 'f', 6)
                  .arg(lon, 0, 'f', 6));
    return std::make_pair(layer->id, index);
}

void GisWorkbench::pickItem(const QString& prompt, std::function<void(std::optional<MapHit>)> done) {
    globe_->setInteraction(std::make_shared<PickScreenInteraction>(prompt, [this, done](const QPointF& screen) {
        for (const MapHit& hit : hitTest(screen)) {
            if (!hit.live) {
                done(hit);
                return;
            }
        }
        done(std::nullopt);
    }));
}

void GisWorkbench::lassoItems(std::function<void(std::vector<MapHit>)> done) {
    globe_->setInteraction(std::make_shared<DrawInteraction>(globe_, DrawKind::FreehandArea,
                                                             [this, done](DrawKind, gis::Geometry area, double) {
        std::vector<MapHit> out;
        if (area.polygons.empty() || area.polygons.front().empty() || area.polygons.front().front().size() < 3) {
            done(out);
            return;
        }
        const gis::Path& ring = area.polygons.front().front();
        for (const MapHit& hit : allItems()) {
            if (inside(ring, hit.at)) {
                out.push_back(hit);
            }
        }
        done(out);
    }));
}

std::vector<MapHit> GisWorkbench::allItems() const {
    std::vector<MapHit> out;
    for (const GisLayer* layer : document_->topFirst()) {
        if (layer == nullptr || layer->live || layer->isRaster() || !layer->editable) {
            continue;
        }
        for (std::size_t i = 0; i < layer->data.features.size() && out.size() < kMaxHitFeatures; ++i) {
            if (auto hit = hitFor(layer->id, i)) {
                out.push_back(std::move(*hit));
            }
        }
    }
    return out;
}

bool GisWorkbench::moveFeature(std::uint64_t layerId, std::size_t index, double lat, double lon) {
    GisLayer* layer = document_->layer(layerId);
    if (layer == nullptr || !layer->editable || layer->live || index >= layer->data.features.size()) {
        return false;
    }
    gis::Geometry& g = layer->data.features[index].geometry;
    if (g.type == gis::GeomType::Point) {
        g = gis::Geometry::point(lon, lat);
    } else {
        const auto anchor = gis::labelPoint(g);
        if (!anchor) {
            return false;
        }
        const double dLat = lat - anchor->lat;
        const double dLon = lon - anchor->lon;
        for (gis::Path& path : g.paths) {
            for (gis::Coord& c : path) {
                c.lat += dLat;
                c.lon += dLon;
            }
        }
        for (gis::Polygon& polygon : g.polygons) {
            for (gis::Path& ring : polygon) {
                for (gis::Coord& c : ring) {
                    c.lat += dLat;
                    c.lon += dLon;
                }
            }
        }
    }
    document_->touch(layerId);
    return true;
}

bool GisWorkbench::removeFeature(std::uint64_t layerId, std::size_t index) {
    GisLayer* layer = document_->layer(layerId);
    if (layer == nullptr || !layer->editable || layer->live || index >= layer->data.features.size()) {
        return false;
    }
    layer->data.features.erase(layer->data.features.begin() + static_cast<std::ptrdiff_t>(index));
    layer->selection.clear();
    document_->touch(layerId);
    emit document_->selectionChanged(layerId);
    return true;
}

bool GisWorkbench::setAffiliation(std::uint64_t layerId, std::size_t index, tactical::Affiliation affiliation) {
    GisLayer* layer = document_->layer(layerId);
    if (layer == nullptr || !layer->editable || index >= layer->data.features.size() ||
        layer->data.fieldIndex("symbol") < 0) {
        return false;
    }
    gis::Feature& f = layer->data.features[index];
    setTextOf(*layer, f, "symbol", tactical::symbolId(affiliation));
    setTextOf(*layer, f, "colour", tactical::colour(affiliation).name(QColor::HexRgb));
    document_->touch(layerId);
    return true;
}

void GisWorkbench::showDetails(std::uint64_t layerId, std::size_t index) {
    for (GisLayer* other : document_->topFirst()) {
        if (other->id != layerId && !other->selection.empty()) {
            document_->setSelection(other->id, {});
        }
    }
    document_->setSelection(layerId, {index});
    items_->metric = globe_->metricUnits();
    items_->showFeature(layerId, index);
    host_.openTask(items_);
}

void GisWorkbench::editShape(std::uint64_t layerId, std::size_t index) {
    document_->setSelection(layerId, {index});
    actEditVertices->setChecked(false);
    actEditVertices->trigger();
}

void GisWorkbench::pickOnMap(const QString& prompt, std::function<void(const gis::Coord&)> done) {
    pickPoint(prompt, std::move(done));
}

void GisWorkbench::sketch(DrawKind kind, std::function<void(std::vector<gis::Coord>)> done) {
    globe_->setInteraction(std::make_shared<DrawInteraction>(globe_, kind, [done](DrawKind, gis::Geometry g, double) {
        std::vector<gis::Coord> out;
        if (!g.polygons.empty() && !g.polygons.front().empty()) {
            out = g.polygons.front().front();
        } else if (!g.paths.empty()) {
            out = g.paths.front();
        }
        done(std::move(out));
    }));
}

void GisWorkbench::rangeBearingFrom(const gis::Coord& from, const QString& name) {
    globe_->setInteraction(std::make_shared<RangeBearingInteraction>(globe_, from, name, [this, from](const gis::Coord& to) {
        addRangeBearing(from, to);
    }));
}

void GisWorkbench::addRangeBearing(const gis::Coord& from, const gis::Coord& to) {
    GisLayer* layer = specialLayer(QStringLiteral("Range & Bearing"), gis::GeomType::Line, QStringLiteral("#FF2D2D"),
                                   PointShape::Circle);
    if (layer == nullptr) {
        return;
    }
    if (layer->style.labelField != QLatin1String("description") || layer->style.symbol.width < 5.0) {
        layer->style.labelField = QStringLiteral("description");
        layer->style.symbol.width = 5.0;
        layer->style.labelSize = 16;
        document_->touchStyle(layer->id);
    }
    gis::Feature f;
    f.id = layer->data.nextId();
    f.geometry = gis::Geometry::line(gis::Path{from, to});
    f.values.resize(layer->data.fields.size());
    const QString reading = tactical::rangeBearing(from.lat, from.lon, to.lat, to.lon, globe_->metricUnits());
    setTextOf(*layer, f, "name", QStringLiteral("Range & Bearing %1").arg(layer->data.features.size() + 1));
    setTextOf(*layer, f, "description", reading);
    setTextOf(*layer, f, "colour", QStringLiteral("#FF2D2D"));
    setTextOf(*layer, f, "created", nowIso());
    layer->data.features.push_back(std::move(f));
    document_->touch(layer->id);
    host_.log(QStringLiteral("Range & Bearing: %1").arg(reading));
}

}  // namespace sa::app
