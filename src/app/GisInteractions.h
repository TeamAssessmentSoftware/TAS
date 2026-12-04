#pragma once

#include <QString>

#include <cstdint>
#include <functional>
#include <optional>
#include <vector>

#include "MapInteraction.h"
#include "sa/gis/Feature.h"

namespace sa::app {

class GisDocument;
class GlobeView;

struct Hit {
    std::uint64_t layer = 0;
    std::size_t feature = 0;
};

std::vector<Hit> hitTest(GisDocument* document, GlobeView* globe, const map::GeoPoint& at, double tolerancePx,
                         bool firstOnly);

class SelectInteraction : public MapInteraction {
public:
    SelectInteraction(GisDocument* document, GlobeView* globe);
    QString prompt() const override;
    void click(const map::GeoPoint& at, const QPointF& screen, Qt::KeyboardModifiers modifiers) override;
    bool capturesDrag() const override { return true; }
    void drag(const QPointF& from, const QPointF& to, bool released, Qt::KeyboardModifiers modifiers) override;

private:
    GisDocument* document_;
    GlobeView* globe_;
};

class IdentifyInteraction : public MapInteraction {
public:
    IdentifyInteraction(GisDocument* document, GlobeView* globe, std::function<void(const map::GeoPoint&, std::vector<Hit>)> done);
    QString prompt() const override;
    void click(const map::GeoPoint& at, const QPointF& screen, Qt::KeyboardModifiers modifiers) override;

private:
    GisDocument* document_;
    GlobeView* globe_;
    std::function<void(const map::GeoPoint&, std::vector<Hit>)> done_;
};

enum class DrawKind {
    Point,
    Line,
    Polygon,
    Rectangle,
    Circle,
    Freehand,
    FreehandArea,
    RangeRings,
    BearingLine,
    Sector,
    Highlight,
    Buffer,
    AssignmentLine,
    AssignmentArea,
    Clue,
    ScentCone
};

QString drawKindName(DrawKind kind);

class DrawInteraction : public MapInteraction {
public:
    DrawInteraction(GlobeView* globe, DrawKind kind, std::function<void(DrawKind, gis::Geometry, double)> done);
    ~DrawInteraction() override;

    QString prompt() const override;
    void click(const map::GeoPoint& at, const QPointF& screen, Qt::KeyboardModifiers modifiers) override;
    void hover(const std::optional<map::GeoPoint>& at) override;
    bool canUndo() const override;
    void undo() override;
    bool showsFinish() const override;
    bool canFinish() const override;
    void finish() override;
    void cancel() override;
    bool capturesDrag() const override;
    void drag(const QPointF& from, const QPointF& to, bool released, Qt::KeyboardModifiers modifiers) override;
    bool finished() const override { return ended_; }
    void setColour(map::Rgba colour) { colour_ = colour; }

private:
    void refreshSketch();
    std::vector<gis::Coord> shape() const;
    void complete(gis::Geometry g, double measure);
    bool ended_ = false;

    GlobeView* globe_;
    DrawKind kind_;
    std::function<void(DrawKind, gis::Geometry, double)> done_;
    std::vector<gis::Coord> points_;
    std::optional<gis::Coord> pointer_;
    std::optional<map::Rgba> colour_;
};

struct RoutedPath {
    gis::Path path;
    std::optional<double> distanceM;
    std::optional<double> ascentM;
    bool snapped = false;
};

using Router = std::function<void(const std::vector<gis::Coord>& waypoints, std::function<void(RoutedPath)> done)>;

class RouteInteraction : public MapInteraction {
public:
    RouteInteraction(GlobeView* globe, Router router, std::function<void(RoutedPath)> done);
    ~RouteInteraction() override;
    QString prompt() const override;
    void click(const map::GeoPoint& at, const QPointF& screen, Qt::KeyboardModifiers modifiers) override;
    bool canUndo() const override { return !waypoints_.empty(); }
    void undo() override;
    bool showsFinish() const override { return true; }
    bool canFinish() const override { return waypoints_.size() >= 2 && routed_.path.size() >= 2; }
    void finish() override;
    void cancel() override;

private:
    void reroute();
    void refresh();

    GlobeView* globe_;
    Router router_;
    std::function<void(RoutedPath)> done_;
    std::vector<gis::Coord> waypoints_;
    RoutedPath routed_;
    int request_ = 0;
    std::shared_ptr<bool> alive_ = std::make_shared<bool>(true);
    bool metric_ = false;
};

class EditVerticesInteraction : public MapInteraction {

public:
    EditVerticesInteraction(GisDocument* document, GlobeView* globe, std::uint64_t layer, std::size_t feature);
    ~EditVerticesInteraction() override;
    QString prompt() const override;
    void click(const map::GeoPoint& at, const QPointF& screen, Qt::KeyboardModifiers modifiers) override;
    bool capturesDrag() const override { return true; }
    void drag(const QPointF& from, const QPointF& to, bool released, Qt::KeyboardModifiers modifiers) override;
    bool canUndo() const override { return !history_.empty(); }
    void undo() override;
    void cancel() override;

private:
    struct Ref {
        std::size_t path = 0;
        std::size_t ring = 0;
        std::size_t index = 0;
        bool polygon = false;
    };
    gis::Path* pathOf(const Ref& r);
    std::vector<Ref> refs();
    std::optional<Ref> nearestVertex(const QPointF& screen, double maxPx);
    void refresh();
    void commit();

    GisDocument* document_;
    GlobeView* globe_;
    std::uint64_t layer_;
    std::size_t feature_;
    gis::Geometry geometry_;
    std::vector<gis::Geometry> history_;
    std::optional<Ref> dragging_;
};

class TwoPointInteraction : public MapInteraction {

public:
    TwoPointInteraction(GlobeView* globe, QString first, QString second,
                        std::function<void(const gis::Coord&, const gis::Coord&)> done);
    ~TwoPointInteraction() override;
    QString prompt() const override;
    void click(const map::GeoPoint& at, const QPointF& screen, Qt::KeyboardModifiers modifiers) override;
    void hover(const std::optional<map::GeoPoint>& at) override;
    bool finished() const override { return finished_; }
    void cancel() override;

private:
    GlobeView* globe_;
    QString first_;
    QString second_;
    std::function<void(const gis::Coord&, const gis::Coord&)> done_;
    std::optional<gis::Coord> a_;
    bool finished_ = false;
};

class PickPointInteraction : public MapInteraction {
public:
    PickPointInteraction(QString prompt, std::function<void(const gis::Coord&)> done);
    QString prompt() const override { return prompt_; }
    void click(const map::GeoPoint& at, const QPointF& screen, Qt::KeyboardModifiers modifiers) override;
    bool finished() const override { return finished_; }

private:
    QString prompt_;
    std::function<void(const gis::Coord&)> done_;
    bool finished_ = false;
};

}
