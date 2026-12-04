#include "GisInteractions.h"

#include <QAction>
#include <QCursor>
#include <QMenu>

#include <algorithm>
#include <cmath>

#include "GisDocument.h"
#include "GlobeView.h"
#include "sa/geo/Measure.h"
#include "sa/gis/Analysis.h"

namespace sa::app {
namespace {

constexpr double kFallbackMetresPerPixel = 10.0;

double metresPerPixel(GlobeView* globe) {
    const double m = globe->metresPerPixel();
    return m > 0.0 ? m : kFallbackMetresPerPixel;
}

gis::Coord coord(const map::GeoPoint& p) { return gis::Coord{p.lon, p.lat}; }

std::vector<map::GeoPoint> geo(const std::vector<gis::Coord>& coords) {
    std::vector<map::GeoPoint> out;
    out.reserve(coords.size());
    for (const gis::Coord& c : coords) {
        out.push_back(map::GeoPoint{c.lat, c.lon, std::nullopt});
    }
    return out;
}

double bearing(const gis::Coord& a, const gis::Coord& b) {
    return geo::initialBearingDeg(geo::LatLng{a.lat, a.lon}, geo::LatLng{b.lat, b.lon});
}

double distance(const gis::Coord& a, const gis::Coord& b) {
    return gis::lengthM(gis::Geometry::line(gis::Path{a, b}));
}

bool lineLike(DrawKind k) { return k == DrawKind::Line || k == DrawKind::Buffer || k == DrawKind::AssignmentLine; }

bool areaLike(DrawKind k) {
    return k == DrawKind::Polygon || k == DrawKind::Highlight || k == DrawKind::AssignmentArea;
}

gis::Path rectangle(const gis::Coord& a, const gis::Coord& b) {
    return gis::Path{gis::Coord{a.lon, a.lat}, gis::Coord{b.lon, a.lat}, gis::Coord{b.lon, b.lat}, gis::Coord{a.lon, b.lat}};
}

}

constexpr std::size_t kPickMaxChoices = 8;

std::vector<Hit> hitTest(GisDocument* document, GlobeView* globe, const map::GeoPoint& at, double tolerancePx,
                         bool firstOnly) {
    std::vector<Hit> hits;
    const double mpp = metresPerPixel(globe);
    for (const GisLayer* l : document->topFirst()) {
        if (!l->visible || l->isRaster() || l->data.geomType == gis::GeomType::None) {
            continue;
        }
        double px = tolerancePx;
        if (l->data.geomType == gis::GeomType::Point) {
            px = std::max(px, l->style.symbol.size / 2.0 + 3.0);
        }
        const double tolerance = px * mpp;
        const double padLat = tolerance / 111320.0;
        const double padLon = padLat / std::max(std::cos(at.lat * 3.14159265358979 / 180.0), 1e-6);
        struct Candidate {
            std::size_t index;
            double distance;
        };
        std::vector<Candidate> found;
        for (std::size_t i = 0; i < l->data.features.size(); ++i) {
            const gis::Geometry& g = l->data.features[i].geometry;
            const gis::Bounds b = gis::boundsOf(g);
            if (!b.valid() || at.lon < b.west - padLon || at.lon > b.east + padLon || at.lat < b.south - padLat ||
                at.lat > b.north + padLat) {
                continue;
            }
            const double d = gis::distanceToGeometryM(g, at.lon, at.lat);
            if (d <= tolerance) {
                found.push_back(Candidate{i, d});
            }
        }
        std::sort(found.begin(), found.end(), [](const Candidate& a, const Candidate& b) { return a.distance < b.distance; });
        for (const Candidate& c : found) {
            hits.push_back(Hit{l->id, c.index});
            if (firstOnly) {
                return hits;
            }
        }
    }
    return hits;
}

SelectInteraction::SelectInteraction(GisDocument* document, GlobeView* globe) : document_(document), globe_(globe) {}

QString SelectInteraction::prompt() const {
    return QStringLiteral("Select: click a feature or drag a box  ·  Shift adds, Ctrl toggles  ·  Esc to stop");
}

static QString hitLabel(GisDocument* document, const Hit& hit) {
    const GisLayer* layer = document->layer(hit.layer);
    if (!layer || hit.feature >= layer->data.features.size()) {
        return QString();
    }
    QString name;
    for (const char* key : {"name", "Name", "NAME", "title", "label"}) {
        const int field = layer->data.fieldIndex(key);
        const auto& values = layer->data.features[hit.feature].values;
        if (field >= 0 && static_cast<std::size_t>(field) < values.size() &&
            !gis::isNull(values[static_cast<std::size_t>(field)])) {
            name = QString::fromStdString(gis::toText(values[static_cast<std::size_t>(field)])).trimmed();
            if (!name.isEmpty()) {
                break;
            }
        }
    }
    if (name.isEmpty()) {
        name = QStringLiteral("Feature %1").arg(hit.feature + 1);
    }
    return QStringLiteral("%1 · %2").arg(name, layer->name);
}

void SelectInteraction::click(const map::GeoPoint& at, const QPointF&, Qt::KeyboardModifiers modifiers) {
    std::vector<Hit> hits = hitTest(document_, globe_, at, 6.0, false);
    const bool add = modifiers.testFlag(Qt::ShiftModifier);
    const bool toggle = modifiers.testFlag(Qt::ControlModifier);
    if (hits.size() > 1 && !add && !toggle) {
        QMenu menu;
        menu.setToolTipsVisible(true);
        menu.addSection(QStringLiteral("%1 features here").arg(hits.size()));
        const std::size_t shown = std::min<std::size_t>(hits.size(), kPickMaxChoices);
        for (std::size_t i = 0; i < shown; ++i) {
            menu.addAction(hitLabel(document_, hits[i]))->setData(static_cast<qulonglong>(i));
        }
        const QAction* chosen = menu.exec(QCursor::pos());
        if (!chosen) {
            return;
        }
        const Hit picked = hits[chosen->data().toULongLong()];
        hits = {picked};
    } else if (hits.size() > 1) {
        hits.resize(1);
    }
    if (!add && !toggle) {
        for (GisLayer* l : document_->topFirst()) {
            if (hits.empty() || l->id != hits.front().layer) {
                document_->setSelection(l->id, {});
            }
        }
    }
    if (hits.empty()) {
        return;
    }
    const Hit& h = hits.front();
    GisLayer* l = document_->layer(h.layer);
    std::vector<std::size_t> sel = (add || toggle) ? l->selection : std::vector<std::size_t>{};
    const auto it = std::find(sel.begin(), sel.end(), h.feature);
    if (toggle && it != sel.end()) {
        sel.erase(it);
    } else if (it == sel.end()) {
        sel.push_back(h.feature);
    }
    document_->setSelection(h.layer, sel);
    document_->setActive(h.layer);
}

void SelectInteraction::drag(const QPointF& from, const QPointF& to, bool released, Qt::KeyboardModifiers modifiers) {
    if (!released) {
        return;
    }
    const QPointF corners[4] = {from, QPointF(to.x(), from.y()), to, QPointF(from.x(), to.y())};
    gis::Path ring;
    for (const QPointF& c : corners) {
        if (const auto g = globe_->engine().screenToGround(c.x(), c.y())) {
            ring.push_back(gis::Coord{g->lon, g->lat});
        }
    }
    if (ring.size() < 3) {
        return;
    }
    const gis::Geometry area = gis::Geometry::polygon(ring);
    const bool add = modifiers.testFlag(Qt::ShiftModifier);
    for (GisLayer* l : document_->topFirst()) {
        if (!l->visible || l->isRaster()) {
            continue;
        }
        std::vector<std::size_t> hits = gis::selectWithin(l->data, area);
        if (add) {
            hits.insert(hits.end(), l->selection.begin(), l->selection.end());
        }
        document_->setSelection(l->id, hits);
    }
}

IdentifyInteraction::IdentifyInteraction(GisDocument* document, GlobeView* globe,
                                         std::function<void(const map::GeoPoint&, std::vector<Hit>)> done)
    : document_(document), globe_(globe), done_(std::move(done)) {}

QString IdentifyInteraction::prompt() const {
    return QStringLiteral("Identify: click a feature to read its attributes  ·  Esc to stop");
}

void IdentifyInteraction::click(const map::GeoPoint& at, const QPointF&, Qt::KeyboardModifiers) {
    std::vector<Hit> hits = hitTest(document_, globe_, at, 6.0, false);
    for (GisLayer* l : document_->topFirst()) {
        document_->setSelection(l->id, {});
    }
    if (!hits.empty()) {
        document_->setSelection(hits.front().layer, {hits.front().feature});
    }
    done_(at, std::move(hits));
}

QString drawKindName(DrawKind kind) {
    switch (kind) {
        case DrawKind::Point:
            return QStringLiteral("Point");
        case DrawKind::Line:
            return QStringLiteral("Line");
        case DrawKind::Polygon:
            return QStringLiteral("Polygon");
        case DrawKind::Rectangle:
            return QStringLiteral("Rectangle");
        case DrawKind::Circle:
            return QStringLiteral("Circle");
        case DrawKind::Freehand:
            return QStringLiteral("Freehand Line");
        case DrawKind::FreehandArea:
            return QStringLiteral("Freehand Area");
        case DrawKind::RangeRings:
            return QStringLiteral("Range Rings");
        case DrawKind::BearingLine:
            return QStringLiteral("Bearing Line");
        case DrawKind::Sector:
            return QStringLiteral("Sector");
        case DrawKind::Highlight:
            return QStringLiteral("Highlight");
        case DrawKind::Buffer:
            return QStringLiteral("Buffer");
        case DrawKind::AssignmentLine:
            return QStringLiteral("Assignment Line");
        case DrawKind::AssignmentArea:
            return QStringLiteral("Assignment Area");
        case DrawKind::Clue:
            return QStringLiteral("Clue");
        case DrawKind::ScentCone:
            return QStringLiteral("Scent Cone");
    }
    return QString();
}

DrawInteraction::DrawInteraction(GlobeView* globe, DrawKind kind, std::function<void(DrawKind, gis::Geometry, double)> done)
    : globe_(globe), kind_(kind), done_(std::move(done)) {}

DrawInteraction::~DrawInteraction() { globe_->engine().setSketch(std::nullopt); }

QString DrawInteraction::prompt() const {
    const QString name = drawKindName(kind_);
    if (lineLike(kind_) && kind_ != DrawKind::Line) {
        return points_.empty() ? QStringLiteral("%1: click to start").arg(name)
                               : QStringLiteral("%1: click to add, double-click or Enter to finish").arg(name);
    }
    if (areaLike(kind_) && kind_ != DrawKind::Polygon) {
        return points_.size() < 3 ? QStringLiteral("%1: click the corners").arg(name)
                                  : QStringLiteral("%1: double-click or Enter to close it").arg(name);
    }
    switch (kind_) {
        case DrawKind::Clue:
            return QStringLiteral("Clue: click where it was found  ·  Esc to stop");
        case DrawKind::ScentCone:
            return QStringLiteral("Scent Cone: click where the scent starts");
        default:
            break;
    }
    switch (kind_) {
        case DrawKind::Point:
            return QStringLiteral("Point: click to place  ·  Esc to stop");
        case DrawKind::Line:
            return points_.empty() ? QStringLiteral("Line: click to start")
                                   : QStringLiteral("Line: click to add, double-click or Enter to finish");
        case DrawKind::Polygon:
            return points_.size() < 3 ? QStringLiteral("Polygon: click the corners")
                                      : QStringLiteral("Polygon: double-click or Enter to close it");
        case DrawKind::Rectangle:
            return points_.empty() ? QStringLiteral("Rectangle: click one corner")
                                   : QStringLiteral("Rectangle: click the opposite corner");
        case DrawKind::Circle:
            if (points_.empty()) {
                return QStringLiteral("Circle: click the center");
            }
            if (pointer_) {
                return QStringLiteral("Circle: radius %1 — click to set it")
                    .arg(QString::fromStdString(geo::formatDistance(distance(points_.front(), *pointer_), globe_->metricUnits())));
            }
            return QStringLiteral("Circle: click the edge");
        case DrawKind::Freehand:
        case DrawKind::FreehandArea:
            return QStringLiteral("%1: drag on the map to draw  ·  Esc to stop").arg(name);
        case DrawKind::RangeRings:
            return QStringLiteral("Range Rings: click the center");
        case DrawKind::BearingLine:
            if (points_.empty()) {
                return QStringLiteral("Bearing Line: click the start");
            }
            if (pointer_) {
                return QStringLiteral("Bearing Line: %1° true, %2 — click to end it")
                    .arg(std::lround(bearing(points_.front(), *pointer_)) % 360, 3, 10, QLatin1Char('0'))
                    .arg(QString::fromStdString(geo::formatDistance(distance(points_.front(), *pointer_), globe_->metricUnits())));
            }
            return QStringLiteral("Bearing Line: click the end");
        case DrawKind::Sector:
            if (points_.empty()) {
                return QStringLiteral("Sector: click the center");
            }
            if (points_.size() == 1) {
                return QStringLiteral("Sector: click where the arc starts");
            }
            return QStringLiteral("Sector: click where the arc ends");
        case DrawKind::Clue:
        case DrawKind::ScentCone:
        case DrawKind::Highlight:
        case DrawKind::Buffer:
        case DrawKind::AssignmentArea:
        case DrawKind::AssignmentLine:
            break;
    }
    return name;
}

std::vector<gis::Coord> DrawInteraction::shape() const {
    std::vector<gis::Coord> pts = points_;
    switch (kind_) {
        case DrawKind::Rectangle:
            if (points_.size() == 1 && pointer_) {
                return rectangle(points_.front(), *pointer_);
            }
            return pts;
        case DrawKind::Circle:
            if (points_.size() == 1 && pointer_) {
                return gis::circle(points_.front().lon, points_.front().lat, distance(points_.front(), *pointer_), 72);
            }
            return pts;
        case DrawKind::Sector:
            if (points_.size() >= 1 && pointer_) {
                const gis::Coord& c = points_.front();
                if (points_.size() == 1) {
                    return {c, *pointer_};
                }
                const double r = distance(c, points_[1]);
                return gis::sector(c.lon, c.lat, r, bearing(c, points_[1]), bearing(c, *pointer_), 48);
            }
            return pts;
        default:
            if (pointer_ && !points_.empty() && kind_ != DrawKind::Freehand && kind_ != DrawKind::FreehandArea) {
                pts.push_back(*pointer_);
            }
            return pts;
    }
}

void DrawInteraction::refreshSketch() {
    const std::vector<gis::Coord> pts = shape();
    if (pts.empty()) {
        globe_->engine().setSketch(std::nullopt);
        globe_->update();
        return;
    }
    map::Sketch sketch;
    const bool area = areaLike(kind_) || kind_ == DrawKind::Rectangle || kind_ == DrawKind::Circle ||
                      kind_ == DrawKind::FreehandArea || (kind_ == DrawKind::Sector && points_.size() >= 2);
    sketch.type = area ? map::GeometryType::Polygon : map::GeometryType::Line;
    sketch.points = geo(pts);
    sketch.showVertices = lineLike(kind_) || areaLike(kind_) || kind_ == DrawKind::BearingLine;
    if (colour_) {
        sketch.colour = *colour_;
    }
    globe_->engine().setSketch(sketch);
    globe_->update();
}

void DrawInteraction::complete(gis::Geometry g, double measure) {
    points_.clear();
    pointer_.reset();
    refreshSketch();
    ended_ = true;
    done_(kind_, std::move(g), measure);
    notify();
}

void DrawInteraction::click(const map::GeoPoint& at, const QPointF&, Qt::KeyboardModifiers) {
    const gis::Coord c = coord(at);
    switch (kind_) {
        case DrawKind::Point:
        case DrawKind::Clue:
        case DrawKind::ScentCone:
            complete(gis::Geometry::point(c.lon, c.lat), 0.0);
            break;
        case DrawKind::RangeRings:
            complete(gis::Geometry::point(c.lon, c.lat), 0.0);
            break;
        case DrawKind::Line:
        case DrawKind::Polygon:
        case DrawKind::Highlight:
        case DrawKind::Buffer:
        case DrawKind::AssignmentLine:
        case DrawKind::AssignmentArea:
            points_.push_back(c);
            break;
        case DrawKind::Rectangle:
            if (points_.empty()) {
                points_.push_back(c);
            } else {
                complete(gis::Geometry::polygon(rectangle(points_.front(), c)), 0.0);
            }
            break;
        case DrawKind::Circle:
            if (points_.empty()) {
                points_.push_back(c);
            } else {
                const double r = distance(points_.front(), c);
                complete(gis::Geometry::polygon(gis::circle(points_.front().lon, points_.front().lat, r, 72)), r);
            }
            break;
        case DrawKind::BearingLine:
            if (points_.empty()) {
                points_.push_back(c);
            } else {
                const double b = bearing(points_.front(), c);
                complete(gis::Geometry::line(gis::Path{points_.front(), c}), b);
            }
            break;
        case DrawKind::Sector:
            if (points_.size() < 2) {
                points_.push_back(c);
            } else {
                const gis::Coord centre = points_.front();
                const double r = distance(centre, points_[1]);
                complete(gis::Geometry::polygon(gis::sector(centre.lon, centre.lat, r, bearing(centre, points_[1]),
                                                            bearing(centre, c), 48)),
                         r);
            }
            break;
        case DrawKind::Freehand:
        case DrawKind::FreehandArea:
            break;
    }
    refreshSketch();
    notify();
}

void DrawInteraction::hover(const std::optional<map::GeoPoint>& at) {
    pointer_ = at ? std::optional<gis::Coord>(coord(*at)) : std::nullopt;
    if (!points_.empty()) {
        refreshSketch();
        if (kind_ == DrawKind::Circle || kind_ == DrawKind::BearingLine) {
            notify();
        }
    }
}

bool DrawInteraction::canUndo() const {
    return !points_.empty() && kind_ != DrawKind::Freehand && kind_ != DrawKind::FreehandArea;
}

void DrawInteraction::undo() {
    if (!points_.empty()) {
        points_.pop_back();
        refreshSketch();
    }
}

bool DrawInteraction::showsFinish() const { return lineLike(kind_) || areaLike(kind_); }

bool DrawInteraction::canFinish() const {
    return (lineLike(kind_) && points_.size() >= 2) || (areaLike(kind_) && points_.size() >= 3);
}

void DrawInteraction::finish() {
    if (!canFinish()) {
        return;
    }
    if (lineLike(kind_)) {

        const gis::Geometry g = gis::Geometry::line(points_);
        complete(g, gis::lengthM(g));
    } else {
        const gis::Geometry g = gis::Geometry::polygon(points_);
        complete(g, gis::areaSqM(g));
    }
    notify();
}

void DrawInteraction::cancel() {
    points_.clear();
    pointer_.reset();
    globe_->engine().setSketch(std::nullopt);
    globe_->update();
}

bool DrawInteraction::capturesDrag() const { return kind_ == DrawKind::Freehand || kind_ == DrawKind::FreehandArea; }

void DrawInteraction::drag(const QPointF& from, const QPointF& to, bool released, Qt::KeyboardModifiers) {
    if (points_.empty()) {
        if (const auto g = globe_->engine().screenToGround(from.x(), from.y())) {
            points_.push_back(coord(*g));
        }
    }
    if (const auto g = globe_->engine().screenToGround(to.x(), to.y())) {
        const gis::Coord c = coord(*g);
        if (points_.empty() || distance(points_.back(), c) > metresPerPixel(globe_) * 2.0) {
            points_.push_back(c);
        }
    }
    refreshSketch();
    if (!released) {
        return;
    }
    const double tolerance = metresPerPixel(globe_) * 1.5;
    if (kind_ == DrawKind::Freehand && points_.size() >= 2) {
        const gis::Geometry g = gis::simplify(gis::Geometry::line(points_), tolerance);
        complete(g, gis::lengthM(g));
    } else if (kind_ == DrawKind::FreehandArea && points_.size() >= 3) {
        const gis::Geometry g = gis::simplify(gis::Geometry::polygon(points_), tolerance);
        complete(g, gis::areaSqM(g));
    } else {
        points_.clear();
        refreshSketch();
    }
}

RouteInteraction::RouteInteraction(GlobeView* globe, Router router, std::function<void(RoutedPath)> done)
    : globe_(globe), router_(std::move(router)), done_(std::move(done)), metric_(globe->metricUnits()) {}

RouteInteraction::~RouteInteraction() {
    *alive_ = false;
    globe_->engine().setSketch(std::nullopt);
}

QString RouteInteraction::prompt() const {
    if (waypoints_.empty()) {
        return QStringLiteral("Route: click waypoints to plan a route that follows trails");
    }
    if (waypoints_.size() == 1) {
        return QStringLiteral("Route: 1 waypoint — click another to route between them");
    }
    const double metres = routed_.distanceM.value_or(gis::lengthM(gis::Geometry::line(routed_.path)));
    QString text = QStringLiteral("Route: %1 waypoints, %2").arg(waypoints_.size()).arg(
        QString::fromStdString(geo::formatDistance(metres, metric_)));
    if (routed_.ascentM) {
        text += QStringLiteral(" · ↑ %1 m").arg(std::lround(*routed_.ascentM));
    }
    if (!routed_.snapped && routed_.path.size() >= 2) {
        text += QStringLiteral(" (straight — no path found)");
    }
    return text + QStringLiteral("  ·  Enter to save");
}

void RouteInteraction::click(const map::GeoPoint& at, const QPointF&, Qt::KeyboardModifiers) {
    waypoints_.push_back(coord(at));
    reroute();
}

void RouteInteraction::undo() {
    if (!waypoints_.empty()) {
        waypoints_.pop_back();
        reroute();
    }
}

void RouteInteraction::reroute() {
    routed_ = RoutedPath{};
    routed_.path = waypoints_;
    refresh();
    notify();
    if (waypoints_.size() < 2) {
        return;
    }
    const int request = ++request_;
    std::weak_ptr<bool> alive = alive_;
    router_(waypoints_, [this, request, alive](RoutedPath result) {
        const auto live = alive.lock();
        if (!live || !*live || request != request_) {
            return;
        }
        routed_ = std::move(result);
        refresh();
        notify();
    });
}

void RouteInteraction::refresh() {
    map::Sketch sketch;
    sketch.type = map::GeometryType::Line;
    sketch.colour = map::Rgba{37, 99, 235, 255};
    sketch.points = geo(routed_.path.size() >= 2 ? routed_.path : waypoints_);
    sketch.showVertices = routed_.path.size() < 2 || waypoints_.size() == routed_.path.size();
    if (sketch.points.size() < 2 && !waypoints_.empty()) {
        sketch.type = map::GeometryType::Point;
        sketch.showVertices = true;
    }
    globe_->engine().setSketch(sketch.points.empty() ? std::nullopt : std::optional<map::Sketch>(sketch));
    globe_->update();
}

void RouteInteraction::finish() {
    if (!canFinish()) {
        return;
    }
    RoutedPath out = routed_;
    waypoints_.clear();
    routed_ = RoutedPath{};
    globe_->engine().setSketch(std::nullopt);
    done_(std::move(out));
    notify();
}

void RouteInteraction::cancel() {
    *alive_ = false;
    globe_->engine().setSketch(std::nullopt);
}

EditVerticesInteraction::EditVerticesInteraction(GisDocument* document, GlobeView* globe, std::uint64_t layer,

                                                 std::size_t feature)
    : document_(document), globe_(globe), layer_(layer), feature_(feature) {
    if (GisLayer* l = document_->layer(layer_); l != nullptr && feature_ < l->data.features.size()) {
        geometry_ = l->data.features[feature_].geometry;
    }
    refresh();
}

EditVerticesInteraction::~EditVerticesInteraction() { globe_->engine().setSketch(std::nullopt); }

QString EditVerticesInteraction::prompt() const {
    return QStringLiteral("Edit Vertices: drag a vertex  ·  click an edge to add one  ·  Shift+click removes one  ·  Esc when done");
}

gis::Path* EditVerticesInteraction::pathOf(const Ref& r) {
    if (r.polygon) {
        if (r.path < geometry_.polygons.size() && r.ring < geometry_.polygons[r.path].size()) {
            return &geometry_.polygons[r.path][r.ring];
        }
        return nullptr;
    }
    return r.path < geometry_.paths.size() ? &geometry_.paths[r.path] : nullptr;
}

std::vector<EditVerticesInteraction::Ref> EditVerticesInteraction::refs() {
    std::vector<Ref> out;
    for (std::size_t p = 0; p < geometry_.paths.size(); ++p) {
        for (std::size_t i = 0; i < geometry_.paths[p].size(); ++i) {
            out.push_back(Ref{p, 0, i, false});
        }
    }
    for (std::size_t p = 0; p < geometry_.polygons.size(); ++p) {
        for (std::size_t r = 0; r < geometry_.polygons[p].size(); ++r) {
            for (std::size_t i = 0; i < geometry_.polygons[p][r].size(); ++i) {
                out.push_back(Ref{p, r, i, true});
            }
        }
    }
    return out;
}

std::optional<EditVerticesInteraction::Ref> EditVerticesInteraction::nearestVertex(const QPointF& screen, double maxPx) {
    std::optional<Ref> best;
    double bestD = maxPx;
    for (const Ref& r : refs()) {
        const gis::Coord& c = (*pathOf(r))[r.index];
        const auto s = globe_->engine().groundToScreen(map::GeoPoint{c.lat, c.lon, std::nullopt});
        if (!s) {
            continue;
        }
        const double d = std::hypot(s->x - screen.x(), s->y - screen.y());
        if (d <= bestD) {
            bestD = d;
            best = r;
        }
    }
    return best;
}

void EditVerticesInteraction::refresh() {
    map::Sketch sketch;
    sketch.colour = map::Rgba{250, 204, 21, 255};
    sketch.type = map::GeometryType::Point;
    for (const Ref& r : refs()) {
        const gis::Coord& c = (*pathOf(r))[r.index];
        sketch.points.push_back(map::GeoPoint{c.lat, c.lon, std::nullopt});
    }
    globe_->engine().setSketch(sketch);
    globe_->update();
}

void EditVerticesInteraction::commit() {
    GisLayer* l = document_->layer(layer_);
    if (l == nullptr || feature_ >= l->data.features.size()) {
        return;
    }
    l->data.features[feature_].geometry = geometry_;
    document_->touch(layer_);
    refresh();
}

void EditVerticesInteraction::click(const map::GeoPoint& at, const QPointF& screen, Qt::KeyboardModifiers modifiers) {
    if (const auto v = nearestVertex(screen, 10.0)) {
        if (!modifiers.testFlag(Qt::ShiftModifier)) {
            return;
        }
        gis::Path* path = pathOf(*v);
        const std::size_t minimum = v->polygon ? 3 : (geometry_.type == gis::GeomType::Line ? 2 : 1);
        if (path->size() <= minimum) {
            return;
        }
        history_.push_back(geometry_);
        path->erase(path->begin() + static_cast<std::ptrdiff_t>(v->index));
        commit();
        notify();
        return;
    }
    if (geometry_.type == gis::GeomType::Point) {
        return;
    }
    const double mpp = std::max(globe_->metresPerPixel(), 0.01);
    double best = 8.0 * mpp;
    std::optional<std::pair<Ref, std::size_t>> hit;
    for (const Ref& r : refs()) {
        gis::Path* path = pathOf(r);
        if (!r.polygon && r.index + 1 >= path->size()) {
            continue;
        }
        const gis::Coord& a = (*path)[r.index];
        const gis::Coord& b = (*path)[(r.index + 1) % path->size()];
        const double d = gis::distanceToGeometryM(gis::Geometry::line(gis::Path{a, b}), at.lon, at.lat);
        if (d < best) {
            best = d;
            hit = std::make_pair(r, r.index + 1);
        }
    }
    if (!hit) {
        return;
    }
    history_.push_back(geometry_);
    gis::Path* path = pathOf(hit->first);
    path->insert(path->begin() + static_cast<std::ptrdiff_t>(hit->second), gis::Coord{at.lon, at.lat});
    commit();
    notify();
}

void EditVerticesInteraction::drag(const QPointF& from, const QPointF& to, bool released, Qt::KeyboardModifiers) {
    if (!dragging_) {
        dragging_ = nearestVertex(from, 12.0);
        if (!dragging_) {
            return;
        }
        history_.push_back(geometry_);
    }
    if (const auto g = globe_->engine().screenToGround(to.x(), to.y())) {
        (*pathOf(*dragging_))[dragging_->index] = gis::Coord{g->lon, g->lat};
        refresh();
    }
    if (released) {
        dragging_.reset();
        commit();
        notify();
    }
}

void EditVerticesInteraction::undo() {
    if (history_.empty()) {
        return;
    }
    geometry_ = history_.back();
    history_.pop_back();
    commit();
}

void EditVerticesInteraction::cancel() { globe_->engine().setSketch(std::nullopt); }

TwoPointInteraction::TwoPointInteraction(
GlobeView* globe, QString first, QString second,
                                         std::function<void(const gis::Coord&, const gis::Coord&)> done)
    : globe_(globe), first_(std::move(first)), second_(std::move(second)), done_(std::move(done)) {}

TwoPointInteraction::~TwoPointInteraction() { globe_->engine().setSketch(std::nullopt); }

QString TwoPointInteraction::prompt() const { return a_ ? second_ : first_; }

void TwoPointInteraction::click(const map::GeoPoint& at, const QPointF&, Qt::KeyboardModifiers) {
    if (!a_) {
        a_ = coord(at);
        notify();
        return;
    }
    const gis::Coord a = *a_;
    finished_ = true;
    globe_->engine().setSketch(std::nullopt);
    done_(a, coord(at));
    notify();
}

void TwoPointInteraction::hover(const std::optional<map::GeoPoint>& at) {
    if (!a_ || !at) {
        return;
    }
    map::Sketch s;
    s.type = map::GeometryType::Line;
    s.points = geo({*a_, coord(*at)});
    globe_->engine().setSketch(s);
    globe_->update();
}

void TwoPointInteraction::cancel() { globe_->engine().setSketch(std::nullopt); }

PickPointInteraction::PickPointInteraction(QString prompt, std::function<void(const gis::Coord&)> done)
    : prompt_(std::move(prompt)), done_(std::move(done)) {}

void PickPointInteraction::click(const map::GeoPoint& at, const QPointF&, Qt::KeyboardModifiers) {
    finished_ = true;
    done_(coord(at));
    notify();
}

}
