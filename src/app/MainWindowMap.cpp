#include <QAction>
#include <QCursor>
#include <QDateTime>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QRegularExpression>
#include <QSettings>
#include <QStatusBar>
#include <QVBoxLayout>

#include <cmath>
#include <memory>

#include "GisWorkbench.h"
#include "GlobeView.h"
#include "Icons.h"
#include "MainWindow.h"
#include "MapRadial.h"
#include "MarkerSymbols.h"
#include "MeasureHud.h"
#include "OverlayItems.h"
#include "Alerts.h"
#include "CasevacPane.h"
#include "CoordinateStrip.h"
#include "DigitalPointer.h"
#include "Reports.h"
#include "RangeTools.h"
#include "EmergencyPane.h"
#include "GeofenceDialog.h"
#include "MapItems.h"
#include "GisDocument.h"
#include "PointDropperPane.h"
#include "Product.h"
#include "Ribbon.h"
#include "SidePanel.h"
#include "TacticalMarkers.h"
#include "TeamPane.h"
#include "Theme.h"
#include "sa/geo/CoordParse.h"
#include "sa/geo/Format.h"
#include "sa/geo/Utm.h"

namespace sa::app {
namespace {

constexpr double kSelfTolerancePx = 22.0;
constexpr std::int64_t kSelfAgeMs = 120000;
const QColor kInk(0x1E, 0x1E, 0x1E);
const QColor kRed(0xE8, 0x11, 0x23);

RadialItem wedge(const char* icon, const QString& tip, std::function<void()> run, bool enabled = true,
                 const QColor& ink = kInk) {
    RadialItem item;
    item.icon = QString::fromLatin1(icon);
    item.ink = ink;
    item.tip = tip;
    item.run = std::move(run);
    item.enabled = enabled;
    return item;
}

QIcon iconFor(const MapHit& hit) {
    if (const auto affiliation = tactical::affiliationOf(hit.symbol)) {
        return tactical::icon(*affiliation, 28);
    }
    switch (hit.kind) {
        case MapHit::Kind::Marker:
            if (markersymbols::known(hit.symbol)) {
                return markersymbols::icon(hit.symbol, hit.colour, 28);
            }
            return icons::icon(QStringLiteral("location_on"), hit.colour, hit.colour, hit.colour);
        case MapHit::Kind::Line:
            if (hit.layerName == QLatin1String("Range & Bearing")) {
                return icons::icon(QStringLiteral("open_in_full"), kRed, kRed, kRed);
            }
            return icons::icon(QStringLiteral("polyline"), theme::kText, theme::kText, theme::kText);
        case MapHit::Kind::Area:
            return icons::icon(QStringLiteral("pentagon"), theme::kText, theme::kText, theme::kText);
    }
    return {};
}

std::vector<std::pair<double, double>> outlineOf(const gis::Feature& feature) {
    std::vector<std::pair<double, double>> ring;
    if (feature.geometry.polygons.empty() || feature.geometry.polygons.front().empty()) {
        return ring;
    }
    for (const gis::Coord& c : feature.geometry.polygons.front().front()) {
        ring.emplace_back(c.lat, c.lon);
    }
    if (ring.size() > 1 && ring.front() == ring.back()) {
        ring.pop_back();
    }
    return ring;
}

}  // namespace

void MainWindow::buildMapWorkflows() {
    radial_ = new MapRadial(canvas_);
    infoBox_ = new MapInfoBox(canvas_);
    connect(radial_, &MapRadial::closed, this, [this] {
        radialAt_.reset();
        infoBox_->hide();
    });
    connect(canvas_, &GlobeView::viewChanged, this, &MainWindow::moveRadialWithMap);
    connect(canvas_, &GlobeView::mapClicked, this, &MainWindow::onMapClicked);
    connect(canvas_, &GlobeView::toolStateChanged, this, &MainWindow::refreshContextTab);

    actContextFinish_ = new QAction(QStringLiteral("End Shape"), this);
    actContextFinish_->setIcon(icons::icon(QStringLiteral("check"), theme::kIconInk, theme::kIconInk, theme::kIconInk));
    actContextFinish_->setIconText(QStringLiteral("End Shape"));
    actContextFinish_->setToolTip(QStringLiteral("Finish  ·  Enter, or double-click the last point"));
    connect(actContextFinish_, &QAction::triggered, this, [this] { emit canvas_->toolPill()->finishRequested(); });
    actContextUndo_ = new QAction(QStringLiteral("Undo"), this);
    actContextUndo_->setIcon(icons::icon(QStringLiteral("undo"), theme::kIconInk, theme::kIconInk, theme::kIconInk));
    actContextUndo_->setIconText(QStringLiteral("Undo"));
    actContextUndo_->setToolTip(QStringLiteral("Take back the last point  ·  Backspace"));
    connect(actContextUndo_, &QAction::triggered, this, [this] { emit canvas_->toolPill()->undoRequested(); });
    actContextCancel_ = new QAction(QStringLiteral("Cancel"), this);
    actContextCancel_->setIcon(icons::icon(QStringLiteral("close"), theme::kIconInk, theme::kIconInk, theme::kIconInk));
    actContextCancel_->setIconText(QStringLiteral("Cancel"));
    actContextCancel_->setToolTip(QStringLiteral("Put the tool away  ·  Esc"));
    connect(actContextCancel_, &QAction::triggered, this, [this] { canvas_->putToolAway(); });

    contextContent_ = new QWidget;
    auto* row = new QHBoxLayout(contextContent_);
    row->setContentsMargins(0, 0, 0, 0);
    row->setSpacing(10);
    auto* group = new RibbonGroup(QString());
    group->add(actContextFinish_);
    group->add(actContextUndo_);
    group->add(actContextCancel_);
    contextText_ = new QLabel;
    contextText_->setFont(theme::ui(12));
    contextText_->setAlignment(Qt::AlignLeft | Qt::AlignTop);
    contextText_->setContentsMargins(0, 6, 0, 0);
    row->addWidget(group, 0, Qt::AlignTop);
    auto* rule = new QFrame;
    rule->setObjectName(QStringLiteral("RibbonRule"));
    rule->setFixedWidth(1);
    row->addWidget(contextText_, 0, Qt::AlignTop);
    row->addWidget(rule);
    contextContent_->hide();

    dropper_ = new PointDropperPane;
    dropperPage_ = tasks_->addPage(QStringLiteral("Point Dropper"), dropper_, QStringLiteral("add_location_alt"));
    dropper_->dropAt = [this](double lat, double lon) {
        dropMarkerAt(lat, lon, static_cast<int>(dropper_->affiliation()));
    };
    dropper_->parse = [](const QString& text) -> std::optional<std::pair<double, double>> {
        if (const auto parsed = geo::parseCoordinate(text.trimmed().toStdString())) {
            return std::make_pair(parsed->lat, parsed->lon);
        }
        return std::nullopt;
    };
    dropper_->edit = [this](const PointDropperPane::Dropped& d) { gis_->showDetails(d.layer, d.index); };
    dropper_->remove = [this](const PointDropperPane::Dropped& d) {
        if (const auto hit = gis_->hitFor(d.layer, d.index)) {
            confirmDelete(*hit);
        }
    };
    connect(tasks_, &SidePanel::pageClosed, this, [this](int page) {
        if (page == dropperPage_ && actPointDropper_->isChecked()) {
            canvas_->putToolAway();
        }
    });

    overlayItems_->self = [this] { return gis_->selfPosition(kSelfAgeMs); };
    overlayItems_->metric = [this] { return actMetric_->isChecked(); };
    overlayItems_->open = [this](std::uint64_t layer, std::size_t index) {
        if (const auto hit = gis_->hitFor(layer, index)) {
            canvas_->setCentre(hit->at.lat, hit->at.lon);
            openItemRadial(*hit, hit->at.lat, hit->at.lon);
        }
    };

    rangeValue_ = new QLabel;
    rangeValue_->setFont(theme::ui(12));
    rangeValue_->setToolTip(QStringLiteral("Range and magnetic bearing from you to the pointer"));
    statusBar()->insertWidget(3, rangeValue_);
    buildAlerts();
    buildPackages();
    buildReports();
    attachReplay();
    attachRange();
}

void MainWindow::buildAlerts() {
    AlertsHooks hooks;
    hooks.selfUid = [this] { return teamPane_ != nullptr ? teamPane_->localUid() : QString(); };
    hooks.callsign = [this] {
        const QString c = teamPane_ != nullptr ? teamPane_->callsign() : QString();
        return c.isEmpty() ? QStringLiteral(SA_PRODUCT_SHORT) : c;
    };
    hooks.selfPosition = [this] { return gis_->selfPosition(kSelfAgeMs); };
    hooks.send = [this](const std::string& xml) { return teamPane_ != nullptr && teamPane_->shareCot(xml); };
    hooks.alertAt = [this](const QString& title, const QString& text, double lat, double lon) {
        alert(title, text, [this, lat, lon] { canvas_->goTo(lat, lon); });
    };
    hooks.alert = [this](const QString& title, const QString& text) { alert(title, text, {}); };
    hooks.pulse = [this](const std::vector<std::pair<double, double>>& places) { canvas_->setPulses(places); };
    hooks.log = [this](const QString& line) { log(line); };
    hooks.notify = [this](const QString& line) { notify(line); };
    hooks.showPoints = [this](const QString& layer, const std::vector<LivePoint>& points) {
        gis_->setLivePoints(layer, points, true, 30.0, 14);
    };
    hooks.showShapes = [this](const QString& layer, LiveShapeKind kind, const std::vector<LiveShape>& shapes, const LiveShapeStyle& style) {
        gis_->setLiveShapes(layer, kind, shapes, style, false);
    };
    hooks.goTo = [this](double lat, double lon) { canvas_->goTo(lat, lon); };
    hooks.openPane = [this](QWidget* pane) {
        if (pane == alerts_->casevacPane()) {
            openTaskPane(casevacPage_);
        }
    };
    hooks.formatLocation = [](double lat, double lon) {
        return QStringLiteral("%1\n%2°, %3°").arg(spacedMgrs(lat, lon)).arg(lat, 0, 'f', 5).arg(lon, 0, 'f', 5);
    };
    hooks.pickPoint = [this](std::function<void(double, double)> done) {
        gis_->pickOnMap(QStringLiteral("Click the landing zone"), [done](const gis::Coord& c) { done(c.lat, c.lon); });
    };
    hooks.shareShapes = [this] {
        if (teamPane_ != nullptr) {
            teamPane_->localChanged();
        }
    };
    hooks.localItems = [this] {
        std::vector<tak::Tracked> out;
        for (const GisLayer* layer : gis_->document()->topFirst()) {
            if (layer == nullptr || layer->live || !layer->editable || layer->data.geomType != gis::GeomType::Point) {
                continue;
            }
            const int symbol = layer->data.fieldIndex("symbol");
            const int name = layer->data.fieldIndex("name");
            for (std::size_t i = 0; i < layer->data.features.size(); ++i) {
                const gis::Feature& f = layer->data.features[i];
                if (f.geometry.paths.empty() || f.geometry.paths.front().empty()) {
                    continue;
                }
                tak::Tracked t;
                t.uid = "local:" + std::to_string(layer->id) + ":" + std::to_string(f.id);
                const QString sym = symbol >= 0 && static_cast<std::size_t>(symbol) < f.values.size()
                                        ? QString::fromStdString(gis::toText(f.values[static_cast<std::size_t>(symbol)]))
                                        : QString();
                t.cotType = tactical::cotTypeOf(sym).value_or(QStringLiteral("b-m-p-s-m")).toStdString();
                t.callsign = name >= 0 && static_cast<std::size_t>(name) < f.values.size() ? gis::toText(f.values[static_cast<std::size_t>(name)])
                                                                                       : layer->name.toStdString();
                t.lat = f.geometry.paths.front().front().lat;
                t.lon = f.geometry.paths.front().front().lon;
                out.push_back(std::move(t));
            }
        }
        return out;
    };
    hooks.shapeRing = [this](const QString& key) {
        for (const GisLayer* layer : gis_->document()->topFirst()) {
            if (layer == nullptr || layer->live || !layer->editable || layer->data.geomType != gis::GeomType::Polygon) {
                continue;
            }
            for (std::size_t i = 0; i < layer->data.features.size(); ++i) {
                const gis::Feature& f = layer->data.features[i];
                if (key == QStringLiteral("local:%1:%2").arg(layer->id).arg(f.id) ||
                    key.toStdString() == mapitems::syncIdOf(*layer, i).value_or(std::string())) {
                    return outlineOf(f);
                }
            }
        }
        return std::vector<std::pair<double, double>>{};
    };
    alerts_ = new Alerts(std::move(hooks), this);
    emergencyPage_ = tasks_->addPage(QStringLiteral("My Emergency Beacons"), alerts_->emergencyPane(), QStringLiteral("warning"));
    casevacPage_ = tasks_->addPage(QStringLiteral("CASEVAC Details"), alerts_->casevacPane(), QStringLiteral("add_circle"));
    fencesPage_ = tasks_->addPage(QStringLiteral("Geo Fences"), alerts_->fencesPane(), QStringLiteral("fence"));
    connect(teamPane_, &TeamPane::cotReceived, alerts_, [this](const QByteArray& bytes, const QString&) { alerts_->received(bytes); });
    connect(alerts_, &Alerts::emergencyChanged, this, &MainWindow::refreshEmergencyBadge);
    connect(gis_, &GisWorkbench::locationChanged, alerts_, &Alerts::ownPositionChanged);
}

void MainWindow::refreshEmergencyBadge(bool mine, int others) {
    const QSignalBlocker quiet(actEmergency_);
    actEmergency_->setChecked(mine);
    actEmergency_->setIcon(mine || others > 0
                               ? icons::icon(QStringLiteral("warning"), theme::kDanger, theme::kDanger, theme::kDanger)
                               : icons::icon(QStringLiteral("warning"), theme::kIconInk, theme::kText, theme::kAccent));
    actEmergency_->setIconText(others > 0 ? QStringLiteral("Emergency (%1)").arg(others) : QStringLiteral("Emergency"));
}

void MainWindow::placeCasevac() {
    gis_->pickOnMap(QStringLiteral("Click on the map to place a CASEVAC point."),
                    [this](const gis::Coord& c) { alerts_->newCasevac(c.lat, c.lon); });
}

void MainWindow::openGeofence(const MapHit& hit) {
    GisLayer* layer = gis_->document()->layer(hit.layer);
    if (layer == nullptr || hit.index >= layer->data.features.size()) {
        return;
    }
    const gis::Feature& feature = layer->data.features[hit.index];
    if (feature.geometry.type != gis::GeomType::Polygon || feature.geometry.polygons.empty() ||
        feature.geometry.polygons.front().empty()) {
        notify(QStringLiteral("Shape must be closed to use as a Geo Fence"));
        return;
    }
    mapitems::ensureIdsFor(*layer);
    const QString sync = QString::fromStdString(mapitems::syncIdOf(*layer, hit.index).value_or(std::string()));
    const QString key = sync.isEmpty() ? QStringLiteral("local:%1:%2").arg(hit.layer).arg(feature.id) : sync;
    tak::Geofence fence = alerts_->fence(key).value_or(tak::Geofence{});
    fence.name = hit.name.toStdString();
    fence.ring = outlineOf(feature);
    const bool existing = alerts_->fence(key).has_value();
    GeofenceDialog dialog(fence, existing, alerts_->tracking(key), actMetric_->isChecked(), this);
    dialog.adjustSize();
    dialog.move(mapToGlobal(rect().center()) - QPoint(dialog.width() / 2, dialog.height() / 2));
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    alerts_->setFence(key, sync, dialog.fence(), dialog.result() == GeofenceDialog::Result::Send);
}

void MainWindow::openPointDropper() {
    openTaskPane(dropperPage_);
    auto armed = std::make_shared<DropInteraction>(
        [this](const map::GeoPoint& at) { dropMarkerAt(at.lat, at.lon, static_cast<int>(dropper_->affiliation())); },
        [this] { actPointDropper_->setChecked(false); });
    canvas_->setInteraction(armed);
    actPointDropper_->setChecked(true);
}

void MainWindow::dropMarkerAt(double lat, double lon, int affiliation) {
    const auto a = static_cast<tactical::Affiliation>(affiliation);
    const QString name = dropper_ != nullptr ? dropper_->nextName(a) : tactical::markerName(a, QDateTime::currentDateTimeUtc());
    const auto made = gis_->dropMarker(lat, lon, a, name);
    if (!made) {
        return;
    }
    if (dropper_ != nullptr) {
        dropper_->addRecent(PointDropperPane::Dropped{made->first, made->second, name, spacedMgrs(lat, lon), a});
    }
}

void MainWindow::openPlacementRadial(double lat, double lon) {
    canvas_->setCentre(lat, lon);
    std::vector<RadialItem> items;
    const tactical::Affiliation order[] = {tactical::Affiliation::Hostile, tactical::Affiliation::Friend,
                                           tactical::Affiliation::Unknown, tactical::Affiliation::Neutral};
    const double dpr = canvas_->devicePixelRatioF();
    for (const tactical::Affiliation a : order) {
        RadialItem item;
        item.image = tactical::frame(a, 40.0, dpr);
        item.tip = QStringLiteral("Drop a %1 marker here").arg(tactical::label(a).toLower());
        item.run = [this, lat, lon, a] { dropMarkerAt(lat, lon, static_cast<int>(a)); };
        items.push_back(std::move(item));
    }
    radialAt_ = std::make_pair(lat, lon);
    const QPointF at = canvas_->screenOf(lat, lon).value_or(QPointF(canvas_->width() / 2.0, canvas_->height() / 2.0));
    radial_->open(at, std::move(items), [this, lat, lon] { showMapMenu(lat, lon, QCursor::pos()); },
                  QStringLiteral("More at this point: Point Info, copy the coordinates, measure, viewshed"));
}

void MainWindow::openRadialAt(double lat, double lon, std::vector<RadialItem> items, const QStringList& info) {
    radialAt_ = std::make_pair(lat, lon);
    QPointF at = canvas_->screenOf(lat, lon).value_or(QPointF(canvas_->width() / 2.0, canvas_->height() / 2.0));
    constexpr double kRoom = MapRadial::kOuter + 6.0;
    if (at.x() < kRoom || at.y() < kRoom || at.x() > canvas_->width() - kRoom || at.y() > canvas_->height() - kRoom) {
        canvas_->setCentre(lat, lon);
        at = QPointF(canvas_->width() / 2.0, canvas_->height() / 2.0);
    }
    radial_->open(at, std::move(items), [this, lat, lon] { showMapMenu(lat, lon, QCursor::pos()); },
                  QStringLiteral("More at this point"));
    infoBox_->showLines(info);
}

void MainWindow::moveRadialWithMap() {
    if (radial_ == nullptr || !radialAt_ || !radial_->isOpen()) {
        return;
    }
    if (const auto at = canvas_->screenOf(radialAt_->first, radialAt_->second)) {
        radial_->moveCentre(*at);
    }
    infoBox_->place();
}

QStringList MainWindow::infoLines(const QString& name, double lat, double lon) const {
    QStringList lines{name, spacedMgrs(lat, lon),
                      QStringLiteral("N %1°  %2 %3°")
                          .arg(std::abs(lat), 0, 'f', 5)
                          .arg(lon < 0 ? QStringLiteral("W") : QStringLiteral("E"))
                          .arg(std::abs(lon), 0, 'f', 5)};
    if (lat < 0) {
        lines[2].replace(0, 1, QStringLiteral("S"));
    }
    if (const auto me = gis_->selfPosition(kSelfAgeMs)) {
        lines << QStringLiteral("From you  %1").arg(tactical::rangeBearing(me->first, me->second, lat, lon, actMetric_->isChecked()));
    }
    return lines;
}

void MainWindow::onMapClicked(double lat, double lon, const QPoint& globalPos) {
    const QPointF local = canvas_->mapFromGlobal(globalPos);
    const std::vector<MapHit> hits = gis_->hitTest(local);
    const auto me = gis_->selfPosition(kSelfAgeMs);
    bool self = false;
    if (me) {
        if (const auto at = canvas_->screenOf(me->first, me->second)) {
            self = std::hypot(at->x() - local.x(), at->y() - local.y()) <= kSelfTolerancePx;
        }
    }
    if (hits.empty() && !self) {
        infoBox_->hide();
        showAddress(lat, lon, globalPos);
        return;
    }
    if (hits.empty()) {
        openSelfRadial(me->first, me->second);
        return;
    }
    if (hits.size() == 1 && !self) {
        const MapHit& hit = hits.front();
        if (hit.kind == MapHit::Kind::Marker) {
            openItemRadial(hit, hit.at.lat, hit.at.lon);
        } else {
            openItemRadial(hit, lat, lon);
        }
        return;
    }
    std::vector<ChoiceRow> rows;
    if (self) {
        const QString callsign = teamPane_ != nullptr ? teamPane_->callsign() : QString();
        rows.push_back(ChoiceRow{icons::icon(QStringLiteral("navigation"), theme::kSelf, theme::kSelf, theme::kSelf),
                                 callsign.isEmpty() ? QStringLiteral("You") : callsign});
    }
    for (const MapHit& hit : hits) {
        rows.push_back(ChoiceRow{iconFor(hit), hit.name});
    }
    const int pick = chooseFrom(this, QStringLiteral("Select from the items below"), rows);
    if (pick < 0) {
        return;
    }
    if (self && pick == 0) {
        canvas_->setCentre(me->first, me->second);
        openSelfRadial(me->first, me->second);
        return;
    }
    const MapHit& hit = hits[static_cast<std::size_t>(pick - (self ? 1 : 0))];
    const double atLat = hit.kind == MapHit::Kind::Marker ? hit.at.lat : lat;
    const double atLon = hit.kind == MapHit::Kind::Marker ? hit.at.lon : lon;
    canvas_->setCentre(atLat, atLon);
    openItemRadial(hit, atLat, atLon);
}

void MainWindow::openItemRadial(const MapHit& hit, double lat, double lon) {
    const QString name = hit.name;
    const gis::Coord anchor = hit.kind == MapHit::Kind::Marker ? hit.at : gis::Coord{lon, lat};
    const auto me = gis_->selfPosition(kSelfAgeMs);
    const std::uint64_t layer = hit.layer;
    const std::size_t index = hit.index;
    const auto rangeBearing = [this, anchor, name] { gis_->rangeBearingFrom(anchor, name); };
    const auto details = [this, layer, index] { gis_->showDetails(layer, index); };
    const auto centre = [this, anchor] { canvas_->goTo(anchor.lat, anchor.lon); };
    const auto fromYou = [this, anchor] {
        if (const auto here = gis_->selfPosition(kSelfAgeMs)) {
            gis_->addRangeBearing(gis::Coord{here->second, here->first}, anchor);
        }
    };
    const QString fromTip = me ? QStringLiteral("Range & bearing from you to %1").arg(name)
                               : QStringLiteral("Set your location first (click NO GPS)");
    std::vector<RadialItem> items;
    if (hit.kind == MapHit::Kind::Marker && hit.editable) {
        const MapHit copy = hit;
        items = {
            wedge("control_camera", QStringLiteral("Move %1").arg(name),
                  [this, layer, index, name] {
                      gis_->pickOnMap(QStringLiteral("Click the new location for %1").arg(name),
                                      [this, layer, index](const gis::Coord& c) { gis_->moveFeature(layer, index, c.lat, c.lon); });
                  }),
            wedge("open_in_full", QStringLiteral("Range & Bearing from %1").arg(name), rangeBearing),
            wedge("visibility", QStringLiteral("Viewshed from %1").arg(name),
                  [this, anchor] {
                      openTaskPane(viewshedPage_);
                      canvas_->viewshedFrom(anchor.lat, anchor.lon);
                  }),
            wedge("article", QStringLiteral("Details"), details),
            wedge("delete", QStringLiteral("Delete %1").arg(name), [this, copy] { confirmDelete(copy); }, true, kRed),
            wedge("near_me", fromTip, fromYou, me.has_value()),
            wedge("center_focus_strong", QStringLiteral("Centre the map on %1").arg(name), centre),
            wedge("pets", me ? QStringLiteral("Bloodhound to %1").arg(name) : QStringLiteral("Set your location first (click NO GPS)"),
                  [this, copy] { rangeTools_->houndTo(rangeRefFor(copy)); }, me.has_value() && rangeTools_ != nullptr),
        };
    } else if (hit.editable) {
        const MapHit copy = hit;
        items = {
            wedge("fence", hit.kind == MapHit::Kind::Area ? QStringLiteral("Geo Fence") : QStringLiteral("Shape must be closed to use as a Geo Fence"),
                  [this, copy] { openGeofence(copy); }, hit.kind == MapHit::Kind::Area),
            wedge("edit", QStringLiteral("Edit %1").arg(name), [this, layer, index] { gis_->editShape(layer, index); }),
            wedge("article", QStringLiteral("Details"), details),
            wedge("delete", QStringLiteral("Delete %1").arg(name), [this, copy] { confirmDelete(copy); }, true, kRed),
            wedge("control_camera", QStringLiteral("Move %1").arg(name),
                  [this, layer, index, name] {
                      gis_->pickOnMap(QStringLiteral("Click the new centre for %1").arg(name),
                                      [this, layer, index](const gis::Coord& c) { gis_->moveFeature(layer, index, c.lat, c.lon); });
                  }),
            wedge("open_in_full", QStringLiteral("Range & Bearing from %1").arg(name), rangeBearing),
        };
    } else if (hit.live && hit.layerName == QLatin1String(Alerts::kCasevacLayer)) {
        QString uid;
        for (const tak::Casevac& c : alerts_->casevacs()) {
            if (QString::fromStdString(c.title) == name) {
                uid = QString::fromStdString(c.uid);
            }
        }
        items = {
            wedge("open_in_full", QStringLiteral("Range & Bearing from %1").arg(name), rangeBearing),
            wedge("article", QStringLiteral("CASEVAC Details"), [this, uid] { alerts_->openCasevac(uid); }),
            wedge("delete", QStringLiteral("Delete %1").arg(name),
                  [this, uid, name] {
                      if (confirmAction(this, QStringLiteral("Are You Sure?"), QStringLiteral("Remove %1?").arg(name))) {
                          alerts_->removeCasevac(uid);
                      }
                  },
                  true, kRed),
            wedge("near_me", fromTip, fromYou, me.has_value()),
            wedge("control_camera", QStringLiteral("Move %1").arg(name),
                  [this, uid, name] {
                      gis_->pickOnMap(QStringLiteral("Click the new location for %1").arg(name), [this, uid](const gis::Coord& c) {
                          if (auto cv = alerts_->casevacAt(uid)) {
                              cv->lat = c.lat;
                              cv->lon = c.lon;
                              alerts_->casevacPane()->edit(*cv, true);
                              alerts_->casevacPane()->changed(*cv);
                          }
                      });
                  }),
        };
    } else if (hit.live && hit.layerName == QLatin1String(Reports::kLayerName) && reports_ != nullptr) {
        const QString id = reports_->idAt(hit.index);
        items = {
            wedge("article", QStringLiteral("Report Details"), [this, id] { reports_->open(id); }, !id.isEmpty()),
            wedge("open_in_full", QStringLiteral("Range & Bearing from %1").arg(name), rangeBearing),
            wedge("near_me", fromTip, fromYou, me.has_value()),
            wedge("center_focus_strong", QStringLiteral("Centre the map on %1").arg(name), centre),
        };
    } else if (hit.live && hit.layerName == QLatin1String(RangeTools::kBullseyeLayer) && rangeTools_ != nullptr) {
        const std::string uid = rangeTools_->bullseyeAt(hit.index);
        const auto b = rangeTools_->bullseye(uid);
        const QString ref = b ? QString::fromStdString(sa::nav::northSuffix(b->bearingRef)) : QString();
        items = {
            wedge("adjust", b && b->rangeRingVisible ? QStringLiteral("Hide Range Rings") : QStringLiteral("Show Range Rings"),
                  [this, uid] { rangeTools_->toggleRings(uid); }, b.has_value()),
            wedge("palette", QStringLiteral("Color"), [this, uid] { rangeTools_->cycleColour(uid); }, b.has_value()),
            wedge("explore", QStringLiteral("Bearing reference (now %1)").arg(ref == QLatin1String("M") ? QStringLiteral("Deg Mag")
                                                                                 : ref == QLatin1String("T") ? QStringLiteral("Deg True")
                                                                                                             : QStringLiteral("Deg Grid")),
                  [this, uid] { rangeTools_->cycleBearingRef(uid); }, b.has_value()),
            wedge("article", QStringLiteral("Details"), [this, uid] { rangeTools_->openBullseye(uid); }, b.has_value()),
            wedge("delete", QStringLiteral("Delete %1").arg(name), [this, uid] { rangeTools_->removeBullseye(uid, true); }, b.has_value(), kRed),
            wedge("control_camera", QStringLiteral("Move %1").arg(name), [this, uid] { rangeTools_->moveBullseye(uid); },
                  b.has_value() && rangeTools_->ownBullseye(uid)),
        };
    } else if (hit.live && hit.layerName == QLatin1String(DigitalPointer::kLayerName) && pointer_ != nullptr) {
        const std::size_t at = hit.index;
        items = {
            wedge("open_in_full", QStringLiteral("Range & Bearing from %1").arg(name), rangeBearing),
            wedge("near_me", fromTip, fromYou, me.has_value()),
            wedge("center_focus_strong", QStringLiteral("Centre the map on %1").arg(name), centre),
            wedge("delete", QStringLiteral("Remove %1").arg(name), [this, at] { pointer_->removeAt(at); }, pointer_->removable(at), kRed),
        };
    } else {
        items = {
            wedge("open_in_full", QStringLiteral("Range & Bearing from %1").arg(name), rangeBearing),
            wedge("article", QStringLiteral("Details"), details),
            wedge("near_me", fromTip, fromYou, me.has_value()),
            wedge("center_focus_strong", QStringLiteral("Centre the map on %1").arg(name), centre),
        };
        if (hit.live && hit.layerName == QLatin1String(TeamPane::kLayerName)) {
            items.push_back(wedge("chat", QStringLiteral("Chat"), [this] { openTeamChat(); }));
        }
        if (rangeTools_ != nullptr && hit.kind == MapHit::Kind::Marker) {
            const MapHit copy = hit;
            items.push_back(wedge("pets", me ? QStringLiteral("Bloodhound to %1").arg(name) : QStringLiteral("Set your location first (click NO GPS)"),
                                  [this, copy] { rangeTools_->houndTo(rangeRefFor(copy)); }, me.has_value()));
        }
    }
    openRadialAt(lat, lon, std::move(items), infoLines(name, anchor.lat, anchor.lon));
}

void MainWindow::openSelfRadial(double lat, double lon) {
    const QString callsign = teamPane_ != nullptr ? teamPane_->callsign() : QString();
    const QString me = callsign.isEmpty() ? QStringLiteral("you") : callsign;
    const gis::Coord here{lon, lat};
    std::vector<RadialItem> items{
        wedge("open_in_full", QStringLiteral("Range & Bearing from %1").arg(me), [this, here, me] { gis_->rangeBearingFrom(here, me); }),
        wedge("my_location", gis_->locating() ? QStringLiteral("Stop live location") : QStringLiteral("Start live location"),
              [this] { gis_->setLocating(!gis_->locating()); }, true, gis_->locating() ? theme::kAccent : kInk),
        wedge("history", gis_->actRecordTrack->isChecked() ? QStringLiteral("Stop recording your track") : QStringLiteral("Record your track"),
              [this] { gis_->actRecordTrack->trigger(); }, true, gis_->actRecordTrack->isChecked() ? kRed : kInk),
        wedge("article", QStringLiteral("Device Manager: your GPS and location"), [this] { openTaskPane(receiverPage_); }),
        wedge("control_camera", QStringLiteral("Set your location by clicking the map"), [this] { gis_->pickManualLocation(); }),
        wedge("location_off", QStringLiteral("Turn off your location"), [this] { turnOffLocation(); }),
    };
    QStringList info{QStringLiteral("Callsign: %1").arg(callsign.isEmpty() ? QStringLiteral("—") : callsign), spacedMgrs(lat, lon)};
    if (gis_->usingManual()) {
        info << QStringLiteral("Set by hand");
    }
    openRadialAt(lat, lon, std::move(items), info);
}

void MainWindow::confirmDelete(const MapHit& hit) {
    if (!confirmAction(this, QStringLiteral("Are You Sure?"), QStringLiteral("Remove %1?").arg(hit.name))) {
        return;
    }
    if (alerts_ != nullptr) {
        if (GisLayer* layer = gis_->document()->layer(hit.layer); layer != nullptr && hit.index < layer->data.features.size()) {
            const QString sync = QString::fromStdString(mapitems::syncIdOf(*layer, hit.index).value_or(std::string()));
            alerts_->removeFence(sync.isEmpty() ? QStringLiteral("local:%1:%2").arg(hit.layer).arg(layer->data.features[hit.index].id) : sync);
        }
    }
    if (gis_->removeFeature(hit.layer, hit.index)) {
        if (dropper_ != nullptr) {
            dropper_->removeRecent(hit.layer, hit.index);
        }
        log(QStringLiteral("Removed %1").arg(hit.name));
    }
}

QString MainWindow::contextTitle() const {
    for (const auto& [kind, action] : gis_->actDraw) {
        if (action != nullptr && action->isChecked()) {
            return QStringLiteral("Creating %1").arg(action->iconText());
        }
    }
    if (gis_->actRoute != nullptr && gis_->actRoute->isChecked()) {
        return QStringLiteral("Creating Route");
    }
    if (gis_->actEditVertices != nullptr && gis_->actEditVertices->isChecked()) {
        return QStringLiteral("Edit");
    }
    if (actPointDropper_ != nullptr && actPointDropper_->isChecked()) {
        return QStringLiteral("Point Dropper");
    }
    for (QAction* a : {actMeasureDistance_, actMeasureArea_, actMeasureBearing_, actProfile_}) {
        if (a != nullptr && a->isChecked()) {
            return QStringLiteral("Measuring");
        }
    }
    return {};
}

void MainWindow::refreshContextTab(const QString& prompt, bool canUndo, bool finishable, bool canFinish) {
    const QString title = contextTitle();
    if (prompt.isEmpty() || ((!finishable && !canUndo) && !title.startsWith(QLatin1String("Creating")) &&
                             title != QLatin1String("Edit"))) {
        ribbon_->hideContext();
        return;
    }
    QStringList lines{prompt};
    if (finishable && !prompt.contains(QLatin1String("double-click"), Qt::CaseInsensitive)) {
        lines << QStringLiteral("Click \"End Shape\", press Enter or double-click to finish.");
    }
    lines << QStringLiteral("Undo (Backspace) takes back the last point; Cancel (Esc) puts the tool away.");
    contextText_->setText(lines.join(QLatin1Char('\n')));
    actContextFinish_->setVisible(finishable);
    actContextFinish_->setEnabled(canFinish);
    actContextUndo_->setEnabled(canUndo);
    ribbon_->showContext(title.isEmpty() ? QStringLiteral("Map Tool") : title, contextContent_);
}

}  // namespace sa::app
