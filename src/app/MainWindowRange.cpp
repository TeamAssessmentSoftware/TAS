#include <QAction>
#include <QIcon>

#include <cmath>
#include <memory>

#include "GisDocument.h"
#include "GisWorkbench.h"
#include "GlobeView.h"
#include "Icons.h"
#include "MainWindow.h"
#include "MapInteraction.h"
#include "MapItems.h"
#include "MarkerSymbols.h"
#include "RangePanes.h"
#include "RangeTools.h"
#include "SidePanel.h"
#include "TacticalMarkers.h"
#include "TeamPane.h"
#include "Theme.h"
#include "sa/geo/CoordParse.h"
#include "sa/geo/Utm.h"
#include "sa/gis/Analysis.h"

namespace sa::app {
namespace {

constexpr std::int64_t kSelfAgeMs = 120000;
constexpr double kSelfTolerancePx = 22.0;

QString fieldText(const GisLayer& layer, const gis::Feature& f, const char* field) {
    const int i = layer.data.fieldIndex(field);
    if (i < 0 || static_cast<std::size_t>(i) >= f.values.size()) {
        return {};
    }
    return QString::fromStdString(gis::toText(f.values[static_cast<std::size_t>(i)])).trimmed();
}

std::optional<nav::LatLon> anchorOf(const gis::Geometry& g) {
    if (const auto at = gis::labelPoint(g)) {
        return nav::LatLon{at->lat, at->lon};
    }
    return std::nullopt;
}

class PickRefInteraction : public MapInteraction {
public:
    PickRefInteraction(QString prompt, std::function<void(const map::GeoPoint&, const QPointF&)> done)
        : prompt_(std::move(prompt)), done_(std::move(done)) {}
    QString prompt() const override { return prompt_; }
    void click(const map::GeoPoint& at, const QPointF& screen, Qt::KeyboardModifiers) override {
        finished_ = true;
        done_(at, screen);
        notify();
    }
    bool finished() const override { return finished_; }

private:
    QString prompt_;
    std::function<void(const map::GeoPoint&, const QPointF&)> done_;
    bool finished_ = false;
};

}  // namespace

RangeRef MainWindow::rangeRefFor(const MapHit& hit) const {
    RangeRef ref;
    ref.name = hit.name;
    ref.symbol = hit.symbol;
    ref.colour = hit.colour.name();
    ref.lat = hit.at.lat;
    ref.lon = hit.at.lon;
    if (!hit.live) {
        if (const GisLayer* layer = gis_->document()->layer(hit.layer)) {
            if (const auto id = mapitems::syncIdOf(*layer, hit.index)) {
                ref.kind = RangeRef::Kind::Item;
                ref.id = *id;
                return ref;
            }
        }
    }
    ref.kind = RangeRef::Kind::Live;
    ref.layer = hit.layerName;
    return ref;
}

std::optional<nav::LatLon> MainWindow::locateRef(const RangeRef& ref) const {
    switch (ref.kind) {
        case RangeRef::Kind::Self:
            if (const auto me = gis_->selfPosition(kSelfAgeMs)) {
                return nav::LatLon{me->first, me->second};
            }
            return std::nullopt;
        case RangeRef::Kind::Point:
            return nav::LatLon{ref.lat, ref.lon};
        case RangeRef::Kind::Item:
            for (const GisLayer* layer : gis_->document()->topFirst()) {
                if (layer->live || layer->isRaster()) {
                    continue;
                }
                for (std::size_t i = 0; i < layer->data.features.size(); ++i) {
                    const auto id = mapitems::syncIdOf(*layer, i);
                    if (id && *id == ref.id) {
                        return anchorOf(layer->data.features[i].geometry);
                    }
                }
            }
            return std::nullopt;
        case RangeRef::Kind::Live:
            for (const GisLayer* layer : gis_->document()->topFirst()) {
                if (!layer->live || layer->name != ref.layer) {
                    continue;
                }
                for (const gis::Feature& f : layer->data.features) {
                    if (fieldText(*layer, f, "name") == ref.name) {
                        return anchorOf(f.geometry);
                    }
                }
            }
            return std::nullopt;
    }
    return std::nullopt;
}

void MainWindow::buildRange() {
    if (rangeTools_ != nullptr) {
        return;
    }
    RangeHooks hooks;
    hooks.self = [this]() -> std::optional<nav::LatLon> {
        if (const auto me = gis_->selfPosition(kSelfAgeMs)) {
            return nav::LatLon{me->first, me->second};
        }
        return std::nullopt;
    };
    hooks.selfName = [this] { return teamPane_ != nullptr ? teamPane_->callsign() : QString(); };
    hooks.selfUid = [this] { return teamPane_ != nullptr ? teamPane_->localUid() : QString(); };
    hooks.locate = [this](const RangeRef& ref) { return locateRef(ref); };
    hooks.pickRef = [this](const QString& prompt, bool ownOnly, std::function<void(std::optional<RangeRef>)> done) {
        canvas_->setInteraction(std::make_shared<PickRefInteraction>(prompt, [this, ownOnly, done](const map::GeoPoint& at, const QPointF& screen) {
            if (!ownOnly) {
                if (const auto me = gis_->selfPosition(kSelfAgeMs)) {
                    if (const auto s = canvas_->screenOf(me->first, me->second);
                        s && std::hypot(s->x() - screen.x(), s->y() - screen.y()) <= kSelfTolerancePx) {
                        RangeRef self;
                        self.kind = RangeRef::Kind::Self;
                        done(self);
                        return;
                    }
                }
            }
            for (const MapHit& hit : gis_->hitTest(screen)) {
                if (ownOnly && (hit.live || !hit.editable || hit.kind != MapHit::Kind::Marker)) {
                    continue;
                }
                done(rangeRefFor(hit));
                return;
            }
            if (ownOnly) {
                notify(QStringLiteral("Must be a marker that was placed by you previously."));
                done(std::nullopt);
                return;
            }
            RangeRef point;
            point.kind = RangeRef::Kind::Point;
            point.lat = at.lat;
            point.lon = at.lon;
            point.name = QString::fromStdString(geo::toMgrs(at.lat, at.lon));
            done(point);
        }));
    };
    hooks.pickPoint = [this](const QString& prompt, std::function<void(double, double)> done) {
        gis_->pickOnMap(prompt, [done](const gis::Coord& c) { done(c.lat, c.lon); });
    };
    hooks.arm = [this](std::shared_ptr<MapInteraction> interaction) { canvas_->setInteraction(std::move(interaction)); };
    hooks.disarm = [this] { canvas_->putToolAway(); };
    hooks.moveItem = [this](const RangeRef& ref, double lat, double lon) {
        if (ref.kind != RangeRef::Kind::Item) {
            return false;
        }
        for (const GisLayer* layer : gis_->document()->topFirst()) {
            if (layer->live || layer->isRaster()) {
                continue;
            }
            for (std::size_t i = 0; i < layer->data.features.size(); ++i) {
                const auto id = mapitems::syncIdOf(*layer, i);
                if (id && *id == ref.id) {
                    return gis_->moveFeature(layer->id, i, lat, lon);
                }
            }
        }
        return false;
    };
    hooks.iconOf = [](const RangeRef& ref) -> QIcon {
        if (const auto affiliation = tactical::affiliationOf(ref.symbol)) {
            return tactical::icon(*affiliation, 28);
        }
        const QColor colour(ref.colour.isEmpty() ? QStringLiteral("#EF4444") : ref.colour);
        if (markersymbols::known(ref.symbol)) {
            return markersymbols::icon(ref.symbol, colour, 28);
        }
        return icons::icon(QStringLiteral("location_on"), colour, colour, colour);
    };
    hooks.shapes = [this](const QString& layer, LiveShapeKind kind, const std::vector<LiveShape>& shapes, const LiveShapeStyle& style) {
        gis_->setLiveShapes(layer, kind, shapes, style, false);
    };
    hooks.points = [this](const QString& layer, const std::vector<LivePoint>& points, double size, int labelSize, bool listed) {
        gis_->setLivePoints(layer, points, listed, size, labelSize);
    };
    hooks.send = [this](const std::string& xml) { return teamPane_ != nullptr && teamPane_->shareCot(xml); };
    hooks.openPane = [this](QWidget* pane) {
        const auto it = taskPages_.find(pane);
        if (it != taskPages_.end()) {
            openTaskPane(it->second);
        }
    };
    hooks.fit = [this](double south, double west, double north, double east) {
        constexpr double kRad = 3.14159265358979323846 / 180.0;
        const double dLat = (north - south) * 111320.0;
        const double dLon = (east - west) * 111320.0 * std::cos((north + south) / 2.0 * kRad);
        canvas_->flyTo((south + north) / 2.0, (west + east) / 2.0, std::max(600.0, std::hypot(dLat, dLon) * 2.0));
    };
    hooks.goTo = [this](double lat, double lon) { canvas_->goTo(lat, lon); };
    hooks.metric = [this] { return actMetric_ != nullptr && actMetric_->isChecked(); };
    hooks.parseCoordinate = [](const QString& text) -> std::optional<nav::LatLon> {
        if (const auto parsed = geo::parseCoordinate(text.trimmed().toStdString())) {
            return nav::LatLon{parsed->lat, parsed->lon};
        }
        return std::nullopt;
    };
    hooks.formatCoordinate = [](double lat, double lon) {
        return QStringLiteral("%1\n%2°, %3°").arg(QString::fromStdString(geo::toMgrs(lat, lon))).arg(lat, 0, 'f', 5).arg(lon, 0, 'f', 5);
    };
    hooks.setLocation = [this](double lat, double lon) {
        gis_->setManualLocation(std::make_pair(lat, lon));
        notify(QStringLiteral("Your location is set from the resection"));
    };
    hooks.dropMarker = [this](double lat, double lon, const QString& name) {
        gis_->dropMarker(lat, lon, tactical::Affiliation::Friend, name);
    };
    hooks.notify = [this](const QString& line) { notify(line); };
    hooks.log = [this](const QString& line) { log(line); };
    hooks.globe = canvas_;
    hooks.window = this;
    rangeTools_ = new RangeTools(std::move(hooks), this);
    for (const char* name : {RangeTools::kBullseyeLines, RangeTools::kBullseyeLabels, RangeTools::kInterceptLayer}) {
        gis_->setInert(QString::fromLatin1(name));
    }
    gis_->setInert(QString::fromLatin1(RangeTools::kInterceptLayer) + QStringLiteral(" Line"));
    gis_->setInert(QString::fromLatin1(RangeTools::kResectionLayer) + QStringLiteral(" Lines"));
}

void MainWindow::attachRange() {
    buildRange();
    taskPages_[rangeTools_->houndPane()] = tasks_->addPage(QStringLiteral("Bloodhound"), rangeTools_->houndPane(), QStringLiteral("pets"));
    taskPages_[rangeTools_->reckonPane()] =
        tasks_->addPage(QStringLiteral("Dead Reckoning"), rangeTools_->reckonPane(), QStringLiteral("moving"));
    taskPages_[rangeTools_->bullseyePane()] =
        tasks_->addPage(QStringLiteral("Bullseye Details"), rangeTools_->bullseyePane(), QStringLiteral("brightness_empty"));
    taskPages_[rangeTools_->resectionPane()] =
        tasks_->addPage(QStringLiteral("Resection"), rangeTools_->resectionPane(), QStringLiteral("my_location"));
    if (teamPane_ != nullptr) {
        connect(teamPane_, &TeamPane::cotReceived, rangeTools_, [this](const QByteArray& bytes, const QString&) { rangeTools_->received(bytes); });
    }
}

}  // namespace sa::app
