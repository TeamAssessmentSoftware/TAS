#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QDoubleSpinBox>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QDateTime>
#include <QLineEdit>
#include <QMenu>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "VehicleIcons.h"
#include "Product.h"
#include "GisDocument.h"
#include "GisWorkbench.h"
#include "GlobeView.h"
#include "GnssLink.h"
#include "SystemLocation.h"
#include "Icons.h"
#include "ImageryCatalog.h"
#include "ItemPane.h"
#include "MapLegend.h"
#include "GisMap.h"
#include "PanelKit.h"
#include "Theme.h"
#include "WorkbenchKit.h"
#include "sa/geo/CoordParse.h"
#include "sa/geo/Measure.h"
#include "sa/gis/Analysis.h"
#include "sa/gis/Geoprocess.h"
#include "sa/gis/VectorIO.h"
#include "sa/gis/Weather.h"

namespace sa::app {
namespace {

std::vector<gis::Field> itemFields() {
    return {gis::Field{"name", gis::FieldType::String}, gis::Field{"description", gis::FieldType::String},
            gis::Field{"colour", gis::FieldType::String}, gis::Field{"created", gis::FieldType::String}};
}

LayerStyle itemStyle(gis::GeomType type, PointShape shape) {
    LayerStyle s = defaultStyle(type, 0);
    s.renderer = RendererKind::FieldColour;
    s.field = QStringLiteral("colour");
    s.labelField = QStringLiteral("name");
    if (type == gis::GeomType::Point) {
        s.symbol.shape = shape;
        s.symbol.size = shape == PointShape::Pin ? 26.0 : 14.0;
    }
    return s;
}

QString drawColour() { return QSettings().value(QStringLiteral("draw/colour"), QStringLiteral("#EF4444")).toString(); }

bool special(const GisLayer* l) {
    return l->name.startsWith(QLatin1String("Assignments")) || l->name == QLatin1String("Clues") ||
           l->name == QLatin1String("Tracks") || l->name == QLatin1String("Photos") ||
           l->name == QLatin1String("Scent Cones") || l->name.startsWith(QLatin1String("Wind")) ||
           l->name == QLatin1String("Range & Bearing");
}

}

void GisWorkbench::setGnss(GnssLink* gnss) {
    gnss_ = gnss;
    connect(gnss_, &GnssLink::positionChanged, this, &GisWorkbench::onFix);
    connect(gnss_, &GnssLink::positionChanged, this, [this] {
        if (receiverLive()) {
            noteRealFix(gnss_->lastPosition()->latitude, gnss_->lastPosition()->longitude);
        }
    });
    system_ = new SystemLocation(this);
    {
        QSettings settings;
        settings.remove(QStringLiteral("gps/manualLat"));
        settings.remove(QStringLiteral("gps/manualLon"));
    }
    connect(system_, &SystemLocation::positionChanged, this, &GisWorkbench::onSystemFix);
    connect(system_, &SystemLocation::failed, this, [this](const QString& why) {
        if (pendingLocate_ || pendingMarker_ || (actRecordTrack != nullptr && actRecordTrack->isChecked() && !receiverLive())) {
            host_.notify(why);
        }
        pendingLocate_ = false;
        pendingMarker_ = false;
        if (locating_ && !receiverLive() && !system_->last(120000)) {
            setLocating(false);
        }
    });
    if (GpsControls* gps = globe_->gpsControls(); gps != nullptr) {
        connect(gps, &GpsControls::locateToggled, this, &GisWorkbench::setLocating);
        connect(gps, &GpsControls::actionsRequested, this, &GisWorkbench::gpsActionsMenu);
    }
}

bool GisWorkbench::receiverLive() const {
    return gnss_ != nullptr && gnss_->isBusy() && gnss_->lastPosition().has_value();
}

std::optional<std::pair<double, double>> GisWorkbench::currentFix() const {
    if (receiverLive()) {
        const nmea::Position& p = *gnss_->lastPosition();
        return std::make_pair(p.latitude, p.longitude);
    }
    constexpr std::int64_t kFreshMs = 120000;
    if (system_ != nullptr) {
        if (const auto fix = system_->last(kFreshMs)) {
            return std::make_pair(fix->lat, fix->lon);
        }
    }
    return std::nullopt;
}

std::optional<std::pair<double, double>> GisWorkbench::systemFix(std::int64_t maxAgeMs) const {
    if (system_ == nullptr) {
        return std::nullopt;
    }
    if (const auto fix = system_->last(maxAgeMs)) {
        return std::make_pair(fix->lat, fix->lon);
    }
    return std::nullopt;
}

std::optional<std::pair<double, double>> GisWorkbench::selfPosition(std::int64_t maxSystemAgeMs) const {
    if (receiverLive()) {
        const nmea::Position& p = *gnss_->lastPosition();
        return std::make_pair(p.latitude, p.longitude);
    }
    if (manual_) {
        return manual_;
    }
    if (const auto fix = systemFix(maxSystemAgeMs)) {
        return fix;
    }
    return lastKnown_;
}

std::optional<double> GisWorkbench::systemAccuracyM(std::int64_t maxAgeMs) const {
    if (system_ == nullptr) {
        return std::nullopt;
    }
    const auto fix = system_->last(maxAgeMs);
    return fix ? fix->accuracyM : std::nullopt;
}

void GisWorkbench::noteRealFix(double lat, double lon) {
    lastKnown_ = std::make_pair(lat, lon);
    if (manual_) {
        manual_.reset();
        emit locationChanged();
    }
}

void GisWorkbench::setInternalGps(bool on) {
    internal_ = on;
    if (system_ == nullptr) {
        return;
    }
    if (on && system_->available()) {
        system_->startFollowing();
    } else if (!on && !locating_ && (actRecordTrack == nullptr || !actRecordTrack->isChecked())) {
        system_->stopFollowing();
    }
    emit locationChanged();
}

bool GisWorkbench::usingManual() const { return manual_.has_value() && !receiverLive(); }

void GisWorkbench::setManualLocation(std::optional<std::pair<double, double>> at) {
    manual_ = at;
    if (at) {
        host_.notify(QStringLiteral("Your location is set to %1, %2 until a GPS fix replaces it or " SA_PRODUCT_SHORT " closes.")
                         .arg(at->first, 0, 'f', 5)
                         .arg(at->second, 0, 'f', 5));
        if (!receiverLive()) {
            globe_->goTo(at->first, at->second);
        }
    } else {
        host_.notify(QStringLiteral("The location you set is cleared."));
    }
    emit locationChanged();
}

void GisWorkbench::forgetLocation() {
    pendingLocate_ = false;
    pendingMarker_ = false;
    if (actRecordTrack != nullptr) {
        actRecordTrack->setChecked(false);
    }
    manual_.reset();
    setLocating(false);
    if (system_ != nullptr) {
        system_->forget();
    }
    lastKnown_.reset();
    emit locationChanged();
}

void GisWorkbench::pickManualLocation() {
    pickPoint(QStringLiteral("Click where you are"),
              [this](const gis::Coord& c) { setManualLocation(std::make_pair(c.lat, c.lon)); });
}

void GisWorkbench::enterManualLocation() {
    const QString current = manual_ ? QStringLiteral("%1, %2").arg(manual_->first, 0, 'f', 6).arg(manual_->second, 0, 'f', 6)
                                    : QString();
    bool ok = false;
    const QString text = QInputDialog::getText(window_, QStringLiteral("Set My Location"),
                                               QStringLiteral("Coordinates: lat, lon, MGRS, UTM or DMS"), QLineEdit::Normal,
                                               current, &ok)
                             .trimmed();
    if (!ok || text.isEmpty()) {
        return;
    }
    const auto parsed = geo::parseCoordinate(text.toStdString());
    if (!parsed) {
        host_.notify(QStringLiteral("Set My Location: \"%1\" is not a coordinate.").arg(text));
        return;
    }
    setManualLocation(std::make_pair(parsed->lat, parsed->lon));
}

void GisWorkbench::locateFix() {
    if (const auto fix = selfPosition(120000)) {
        globe_->goTo(fix->first, fix->second);
        if (receiverLive() || usingManual() || system_ == nullptr) {
            return;
        }
    }
    if (system_ == nullptr || !system_->available()) {
        host_.notify(QStringLiteral("My Location: this computer has no location service. Connect a receiver (Map ▸ Receiver ▸ Connect)."));
        return;
    }
    pendingLocate_ = true;
    host_.notify(QStringLiteral("Finding your location…"));
    system_->requestOnce();
}

void GisWorkbench::setLocating(bool on) {
    if (on && !receiverLive() && !manual_ && (system_ == nullptr || !system_->available())) {
        on = false;
        locateFix();
    }
    locating_ = on;
    if (GpsControls* gps = globe_->gpsControls(); gps != nullptr) {
        gps->setLocating(on);
    }
    if (on) {
        locateFix();
        if (system_ != nullptr && system_->available()) {
            system_->startFollowing();
        }
    } else {
        if (usingManual()) {
            globe_->goTo(manual_->first, manual_->second);
        }
        if (system_ != nullptr && !internal_ && (actRecordTrack == nullptr || !actRecordTrack->isChecked())) {
            system_->stopFollowing();
        }
    }
    emit locationChanged();
}

void GisWorkbench::markerAtFix() {
    if (const auto fix = selfPosition(120000)) {
        addPoint(fix->first, fix->second,
                 QStringLiteral("GPS %1").arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm"))));
        return;
    }
    if (system_ == nullptr || !system_->available()) {
        host_.notify(QStringLiteral("Marker at GPS: this computer has no location service. Connect a receiver (Map ▸ Receiver ▸ Connect)."));
        return;
    }
    pendingMarker_ = true;
    host_.notify(QStringLiteral("Finding your location…"));
    system_->requestOnce();
}

void GisWorkbench::onSystemFix() {
    const bool recording = actRecordTrack != nullptr && actRecordTrack->isChecked();
    // A late fix does not turn the location back on.
    if (!internal_ && !locating_ && !pendingLocate_ && !pendingMarker_ && !recording) {
        system_->forget();
        return;
    }
    const auto fix = system_->last(60000);
    if (!fix) {
        return;
    }
    if (pendingLocate_) {
        pendingLocate_ = false;
        if (!receiverLive() && !manual_) {
            globe_->goTo(fix->lat, fix->lon);
        }
    }
    if (pendingMarker_) {
        pendingMarker_ = false;
        markerAtFix();
    }
    if (!receiverLive()) {
        noteRealFix(fix->lat, fix->lon);
        onFix();
    }
    emit locationChanged();
}

void GisWorkbench::gpsActionsMenu(const QPoint& anchor) {
    QMenu menu;
    if (actSetLocation != nullptr) {
        menu.addAction(actSetLocation);
    }
    QAction* enter = menu.addAction(icons::icon(QStringLiteral("add_location_alt"), theme::kIconInk, theme::kText, theme::kAccent),
                                    QStringLiteral("Enter My Location…"));
    connect(enter, &QAction::triggered, this, &GisWorkbench::enterManualLocation);
    if (manual_) {
        QAction* clear = menu.addAction(icons::icon(QStringLiteral("close"), theme::kIconInk, theme::kText, theme::kAccent),
                                        QStringLiteral("Clear My Location"));
        connect(clear, &QAction::triggered, this, [this] { setManualLocation(std::nullopt); });
    }
    menu.addSeparator();
    if (actRecordTrack != nullptr) {
        menu.addAction(actRecordTrack);
    }
    QAction* marker = menu.addAction(icons::icon(QStringLiteral("pin_drop"), theme::kIconInk, theme::kText, theme::kAccent),
                                     QStringLiteral("Marker at GPS"));
    connect(marker, &QAction::triggered, this, &GisWorkbench::markerAtFix);
    const QSize size = menu.sizeHint();
    menu.exec(anchor - QPoint(size.width(), size.height()));
}

GisLayer* GisWorkbench::targetFor(gis::GeomType type) {
    if (GisLayer* active = document_->layer(document_->active());
        active != nullptr && active->editable && active->data.geomType == type && !special(active)) {
        return active;
    }
    return document_->itemsLayer(type, true);
}

GisLayer* GisWorkbench::specialLayer(const QString& name, gis::GeomType type, const QString& colour, PointShape shape) {
    std::vector<gis::Field> fields = itemFields();
    if (name == QLatin1String("Tracks")) {
        fields.push_back(gis::Field{"started", gis::FieldType::String});
        fields.push_back(gis::Field{"ended", gis::FieldType::String});
        fields.push_back(gis::Field{"points", gis::FieldType::Integer});
    } else if (name == QLatin1String("Photos")) {
        fields.push_back(gis::Field{"photo", gis::FieldType::String});
        fields.push_back(gis::Field{"taken", gis::FieldType::String});
        fields.push_back(gis::Field{"direction", gis::FieldType::Real});
    }
    LayerStyle style = itemStyle(type, shape);
    style.symbol.fill = parseColour(colour, style.symbol.fill);
    return document_->ensureLayer(name, type, fields, style);
}

void GisWorkbench::setLivePoints(const QString& layerName, const std::vector<LivePoint>& points, bool listed,
                                 double pointSize, int labelSize, bool poiInk) {
    GisLayer* layer = nullptr;
    for (GisLayer* l : document_->topFirst()) {
        if (l->live && l->name == layerName) {
            layer = l;
        }
    }
    const bool iconed = std::any_of(points.begin(), points.end(), [](const LivePoint& p) { return !p.icon.isEmpty(); });
    if (layer == nullptr) {
        if (points.empty()) {
            return;
        }
        LayerStyle style = itemStyle(gis::GeomType::Point, PointShape::Circle);
        style.symbol.size = pointSize;
        style.labelSize = labelSize;
        if (poiInk) {
            style.labelPlate = false;
            style.labelHalo = true;
            style.labelColour = QColor(0xf2, 0xf2, 0xf2);
            style.labelHaloColour = QColor(0x2a, 0x2a, 0x2a);
            style.labelHaloWidth = 1.2;
        }
        std::vector<gis::Field> fields = itemFields();
        if (iconed) {
            fields.push_back(gis::Field{"icon", gis::FieldType::String});
            fields.push_back(gis::Field{"course", gis::FieldType::Real});
            style.iconField = QStringLiteral("icon");
            style.rotationField = QStringLiteral("course");
        }
        layer = document_->ensureLayer(layerName, gis::GeomType::Point, fields, style);
        layer->live = true;
        layer->listed = listed;
        layer->editable = false;
        emit document_->layersChanged();
    }
    layer->data.features.clear();
    for (const LivePoint& p : points) {
        gis::Feature f;
        f.id = layer->data.nextId();
        f.geometry = gis::Geometry::point(p.lon, p.lat);
        f.values.resize(layer->data.fields.size());
        const auto set = [&](const char* field, const QString& value) {
            const int i = layer->data.fieldIndex(field);
            if (i >= 0 && !value.isEmpty()) {
                f.values[static_cast<std::size_t>(i)] = value.toStdString();
            }
        };
        set("name", p.name);
        set("description", p.description);
        set("colour", p.colour);
        set("icon", vehicleicons::markerId(p.icon, p.colour));
        if (p.course) {
            if (const int i = layer->data.fieldIndex("course"); i >= 0) {
                f.values[static_cast<std::size_t>(i)] = *p.course;
            }
        }
        layer->data.features.push_back(std::move(f));
    }
    layer->selection.clear();
    document_->touch(layer->id);
}

void GisWorkbench::setLiveLines(const QString& layerName, const std::vector<LiveLine>& lines, const QColor& colour,
                                double width, bool listed) {
    GisLayer* layer = nullptr;
    for (GisLayer* l : document_->topFirst()) {
        if (l->live && l->name == layerName) {
            layer = l;
        }
    }
    if (layer == nullptr) {
        if (lines.empty()) {
            return;
        }
        LayerStyle style = defaultStyle(gis::GeomType::Line, 0);
        style.symbol.stroke = colour;
        style.symbol.width = width;
        style.labelField = QStringLiteral("name");
        style.labelSize = 10;
        layer = document_->ensureLayer(layerName, gis::GeomType::Line, itemFields(), style);
        layer->live = true;
        layer->listed = listed;
        layer->editable = false;
        emit document_->layersChanged();
    }
    layer->data.features.clear();
    const int nameField = layer->data.fieldIndex("name");
    for (const LiveLine& line : lines) {
        gis::Feature f;
        f.id = layer->data.nextId();
        std::vector<gis::Path> paths;
        for (const auto& part : line.parts) {
            gis::Path path;
            for (const auto& [lon, lat] : part) {
                path.push_back(gis::Coord{lon, lat});
            }
            if (path.size() >= 2) {
                paths.push_back(std::move(path));
            }
        }
        if (paths.empty()) {
            continue;
        }
        f.geometry.type = gis::GeomType::Line;
        f.geometry.paths = std::move(paths);
        f.values.resize(layer->data.fields.size());
        if (nameField >= 0 && !line.name.isEmpty()) {
            f.values[static_cast<std::size_t>(nameField)] = line.name.toStdString();
        }
        layer->data.features.push_back(std::move(f));
    }
    layer->selection.clear();
    document_->touch(layer->id);
}

void GisWorkbench::setLiveShapes(const QString& layerName, LiveShapeKind kind, const std::vector<LiveShape>& shapes,
                                 const LiveShapeStyle& style, bool listed) {
    const gis::GeomType type = kind == LiveShapeKind::Point  ? gis::GeomType::Point
                               : kind == LiveShapeKind::Line ? gis::GeomType::Line
                                                             : gis::GeomType::Polygon;
    GisLayer* layer = nullptr;
    for (GisLayer* l : document_->topFirst()) {
        if (l->live && l->name == layerName) {
            layer = l;
        }
    }
    if (layer != nullptr && layer->data.geomType != type) {
        document_->remove(layer->id);
        layer = nullptr;
    }
    QColor base(style.colour);
    if (!base.isValid()) {
        base = QColor(0xF9, 0x73, 0x16);
    }
    if (layer == nullptr) {
        if (shapes.empty()) {
            return;
        }
        LayerStyle s = itemStyle(type, PointShape::Circle);
        s.symbol.stroke = type == gis::GeomType::Point ? QColor(Qt::black) : base;
        s.symbol.width = style.width;
        QColor fill = base;
        fill.setAlphaF(static_cast<float>(std::clamp(style.fillOpacity, 0.0, 1.0)));
        s.symbol.fill = type == gis::GeomType::Polygon ? fill : base;
        if (type == gis::GeomType::Point) {
            s.symbol.size = std::clamp(style.size, 4.0, 48.0);
        }
        s.labelSize = 11;
        layer = document_->ensureLayer(layerName, type, itemFields(), s);
        layer->live = true;
        layer->listed = listed;
        layer->editable = false;
        emit document_->layersChanged();
    }
    layer->data.features.clear();
    const QString fallback = base.name(QColor::HexRgb);
    for (const LiveShape& shape : shapes) {
        gis::Feature f;
        f.id = layer->data.nextId();
        if (type == gis::GeomType::Point) {
            if (shape.parts.empty() || shape.parts.front().empty()) {
                continue;
            }
            const auto [lon, lat] = shape.parts.front().front();
            f.geometry = gis::Geometry::point(lon, lat);
        } else {
            f.geometry.type = type;
            for (const auto& part : shape.parts) {
                gis::Path path;
                for (const auto& [lon, lat] : part) {
                    path.push_back(gis::Coord{lon, lat});
                }
                if (type == gis::GeomType::Line && path.size() >= 2) {
                    f.geometry.paths.push_back(std::move(path));
                } else if (type == gis::GeomType::Polygon && path.size() >= 3) {
                    if (path.front().lat != path.back().lat || path.front().lon != path.back().lon) {
                        path.push_back(path.front());
                    }
                    if (f.geometry.polygons.empty()) {
                        f.geometry.polygons.emplace_back();
                    }
                    f.geometry.polygons.front().push_back(std::move(path));
                }
            }
            if (f.geometry.paths.empty() && f.geometry.polygons.empty()) {
                continue;
            }
        }
        f.values.resize(layer->data.fields.size());
        const auto set = [&](const char* field, const QString& value) {
            const int i = layer->data.fieldIndex(field);
            if (i >= 0 && !value.isEmpty()) {
                f.values[static_cast<std::size_t>(i)] = value.toStdString();
            }
        };
        set("name", shape.name);
        set("description", shape.description);
        set("colour", QColor(shape.colour).isValid() ? shape.colour : fallback);
        layer->data.features.push_back(std::move(f));
    }
    layer->selection.clear();
    document_->touch(layer->id);
}

void GisWorkbench::setLiveTiles(const QString& layerName, const QString& url, int maxZoom, double opacity) {
    for (GisLayer* l : document_->topFirst()) {
        if (l->live && l->name == layerName) {
            if (l->service && l->service->url == url && l->service->maxZoom == maxZoom) {
                document_->setOpacity(l->id, std::clamp(opacity, 0.0, 1.0));
                return;
            }
            document_->remove(l->id);
            break;
        }
    }
    GisLayer layer;
    layer.name = layerName;
    layer.live = true;
    layer.listed = true;
    layer.service = ServiceInfo{QStringLiteral("xyz"), url, QString(), maxZoom};
    layer.opacity = std::clamp(opacity, 0.0, 1.0);
    document_->add(std::move(layer));
}

void GisWorkbench::removeLiveLayer(const QString& layerName) {
    for (GisLayer* l : document_->topFirst()) {
        if (l->live && l->name == layerName) {
            document_->remove(l->id);
            return;
        }
    }
}

GisLayer* GisWorkbench::sarLayer(DrawKind kind) {
    std::vector<gis::Field> fields = itemFields();
    if (kind == DrawKind::Clue) {
        for (const char* f : {"Assignment", "Instructions", "Location", "FoundBy"}) {
            fields.push_back(gis::Field{f, gis::FieldType::String});
        }
        return document_->ensureLayer(QStringLiteral("Clues"), gis::GeomType::Point, fields,
                                      itemStyle(gis::GeomType::Point, PointShape::Pin));
    }
    for (const char* f : {"Resource", "Priority", "TeamSize", "Status", "Freq1", "Freq2", "Transport", "PrevEfforts",
                          "PodTerrain", "PodVeg", "PodResp", "PreparedBy", "Time", "OpPeriod"}) {
        fields.push_back(gis::Field{f, gis::FieldType::String});
    }
    const bool area = kind == DrawKind::AssignmentArea;
    LayerStyle style = itemStyle(area ? gis::GeomType::Polygon : gis::GeomType::Line, PointShape::Circle);
    style.symbol.width = 3.0;
    return document_->ensureLayer(area ? QStringLiteral("Assignments · Areas") : QStringLiteral("Assignments · Lines"),
                                  area ? gis::GeomType::Polygon : gis::GeomType::Line, fields, style);
}

void GisWorkbench::addItem(GisLayer* layer, gis::Geometry geometry, const QString& name, const QString& description,
                           const QString& colour) {
    gis::Feature f;
    f.id = layer->data.nextId();
    f.geometry = std::move(geometry);
    f.values.resize(layer->data.fields.size());
    const auto set = [&](const char* field, const QString& value) {
        const int i = layer->data.fieldIndex(field);
        if (i >= 0 && !value.isEmpty()) {
            f.values[static_cast<std::size_t>(i)] = value.toStdString();
        }
    };
    set("name", name);
    set("description", description);
    set("colour", colour);
    set("created", nowIso());
    layer->data.features.push_back(std::move(f));
    document_->touch(layer->id);
    for (GisLayer* other : document_->topFirst()) {
        if (other->id != layer->id) {
            document_->setSelection(other->id, {});
        }
    }
    document_->setSelection(layer->id, {layer->data.features.size() - 1});
    items_->metric = globe_->metricUnits();
    items_->showFeature(layer->id, layer->data.features.size() - 1);
    host_.openTask(items_);
}

bool GisWorkbench::drawnSpecial(DrawKind kind, gis::Geometry geometry, double measure) {
    (void)measure;
    const bool metric = globe_->metricUnits();
    switch (kind) {
        case DrawKind::Highlight: {
            GisLayer* layer = targetFor(gis::GeomType::Polygon);
            addItem(layer, std::move(geometry), QStringLiteral("Highlight %1").arg(layer->data.features.size() + 1),
                    QString(), QStringLiteral("#FACC15"));
            return true;
        }
        case DrawKind::Buffer: {
            bool ok = false;
            const double value = QInputDialog::getDouble(window_, QStringLiteral("Buffer"),
                                                         metric ? QStringLiteral("Distance either side, in meters")
                                                                : QStringLiteral("Distance either side, in feet"),
                                                         metric ? 100.0 : 300.0, 0.1, 1.0e6, 1, &ok);
            if (!ok) {
                return true;
            }
            const double metres = metric ? value : value * 0.3048;
            gis::FeatureSet set;
            set.geomType = geometry.type;
            set.features.push_back(gis::Feature{1, std::move(geometry), {}});
            const gis::ToolResult r = gis::buffer(set, metres, 16, true);
            if (!r.output || r.output->features.empty()) {
                host_.notify(QStringLiteral("Buffer: %1").arg(QString::fromStdString(r.error)));
                return true;
            }
            GisLayer* layer = targetFor(gis::GeomType::Polygon);
            addItem(layer, r.output->features.front().geometry, QStringLiteral("Buffer %1").arg(layer->data.features.size() + 1),
                    QStringLiteral("%1 either side").arg(QString::fromStdString(geo::formatDistance(metres, metric))),
                    drawColour());
            return true;
        }
        case DrawKind::AssignmentLine:
        case DrawKind::AssignmentArea: {
            GisLayer* layer = sarLayer(kind);
            QString colour = QStringLiteral("#22D3EE");
            const auto& periods = document_->searchPeriods();
            QString period;
            if (!periods.empty()) {
                period = periods.back().name;
                colour = colourName(periods.back().colour);
            }
            const std::size_t n = layer->data.features.size() + 1;
            const QString desc = kind == DrawKind::AssignmentArea
                                     ? QString::fromStdString(geo::formatArea(gis::areaSqM(geometry), metric))
                                     : QString::fromStdString(geo::formatDistance(gis::lengthM(geometry), metric));
            addItem(layer, std::move(geometry), QStringLiteral("Assignment %1").arg(n), desc, colour);
            const int status = layer->data.fieldIndex("Status");
            const int op = layer->data.fieldIndex("OpPeriod");
            gis::Feature& f = layer->data.features.back();
            if (status >= 0) {
                f.values[static_cast<std::size_t>(status)] = std::string("Draft");
            }
            if (op >= 0 && !period.isEmpty()) {
                f.values[static_cast<std::size_t>(op)] = period.toStdString();
            }
            document_->touch(layer->id);
            items_->showFeature(layer->id, layer->data.features.size() - 1);
            return true;
        }
        case DrawKind::Clue: {
            GisLayer* layer = sarLayer(kind);
            addItem(layer, std::move(geometry), QStringLiteral("Clue %1").arg(layer->data.features.size() + 1), QString(),
                    QStringLiteral("#FBBF24"));
            return true;
        }
        case DrawKind::ScentCone: {
            const gis::Coord c = geometry.paths.front().front();
            scentConeAt(c);
            return true;
        }
        default:
            return false;
    }
}

void GisWorkbench::route(const std::vector<gis::Coord>& waypoints, std::function<void(RoutedPath)> done) {
    QStringList lonlats;
    for (const gis::Coord& c : waypoints) {
        lonlats << QStringLiteral("%1,%2").arg(c.lon, 0, 'f', 6).arg(c.lat, 0, 'f', 6);
    }
    QUrl url(QStringLiteral("https://brouter.de/brouter"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("lonlats"), lonlats.join(QLatin1Char('|')));
    q.addQueryItem(QStringLiteral("profile"), QStringLiteral("hiking-mountain"));
    q.addQueryItem(QStringLiteral("alternativeidx"), QStringLiteral("0"));
    q.addQueryItem(QStringLiteral("format"), QStringLiteral("geojson"));
    url.setQuery(q);
    QNetworkRequest request(url);
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral(SA_USER_AGENT));
    request.setTransferTimeout(20000);
    QNetworkReply* reply = network_->get(request);
    connect(reply, &QNetworkReply::finished, this, [reply, waypoints, done] {
        reply->deleteLater();
        RoutedPath out;
        out.path = waypoints;
        if (reply->error() == QNetworkReply::NoError) {
            const QJsonObject root = QJsonDocument::fromJson(reply->readAll()).object();
            const QJsonArray features = root.value(QStringLiteral("features")).toArray();
            if (!features.isEmpty()) {
                const QJsonObject f = features.at(0).toObject();
                const QJsonArray coords = f.value(QStringLiteral("geometry")).toObject().value(QStringLiteral("coordinates")).toArray();
                if (coords.size() >= 2) {
                    out.path.clear();
                    for (const QJsonValue& v : coords) {
                        const QJsonArray c = v.toArray();
                        gis::Coord p{c.at(0).toDouble(), c.at(1).toDouble()};
                        if (c.size() > 2) {
                            p.z = c.at(2).toDouble();
                        }
                        out.path.push_back(p);
                    }
                    const QJsonObject props = f.value(QStringLiteral("properties")).toObject();
                    bool ok = false;
                    const double length = props.value(QStringLiteral("track-length")).toString().toDouble(&ok);
                    if (ok) {
                        out.distanceM = length;
                    }
                    const double ascent = props.value(QStringLiteral("filtered ascend")).toString().toDouble(&ok);
                    if (ok) {
                        out.ascentM = ascent;
                    }
                    out.snapped = true;
                }
            }
        }
        done(std::move(out));
    });
}

void GisWorkbench::bearingDistance(const gis::Coord& from) {
    QDialog dialog(window_);
    dialog.setWindowTitle(QStringLiteral("Bearing and Distance"));
    auto* form = new QFormLayout(&dialog);
    auto* bearing = new QDoubleSpinBox;
    bearing->setRange(0.0, 359.9);
    bearing->setDecimals(1);
    bearing->setSuffix(QStringLiteral("°"));
    bearing->setValue(QSettings().value(QStringLiteral("draw/bearing"), 0.0).toDouble());
    auto* reference = new QComboBox;
    reference->addItems({QStringLiteral("True north"), QStringLiteral("Magnetic north")});
    auto* distance = new QDoubleSpinBox;
    distance->setRange(1.0, 1.0e7);
    distance->setDecimals(1);
    distance->setValue(globe_->metricUnits() ? 1000.0 : 0.5);
    auto* unit = new QComboBox;
    unit->addItems({QStringLiteral("Meters"), QStringLiteral("Kilometers"), QStringLiteral("Feet"), QStringLiteral("Miles"),
                    QStringLiteral("Nautical miles")});
    unit->setCurrentIndex(globe_->metricUnits() ? 0 : 3);
    const double declination = geo::declinationDeg(from.lat, from.lon);
    form->addRow(kit::caption(QStringLiteral("From")), kit::value(QStringLiteral("%1, %2").arg(from.lat, 0, 'f', 6).arg(from.lon, 0, 'f', 6)));
    form->addRow(kit::caption(QStringLiteral("Bearing")), bearing);
    form->addRow(kit::caption(QStringLiteral("Reference")), reference);
    form->addRow(kit::caption(QStringLiteral("Declination")),
                 kit::value(QStringLiteral("%1%2°").arg(declination >= 0 ? QStringLiteral("+") : QString()).arg(declination, 0, 'f', 1)));
    form->addRow(kit::caption(QStringLiteral("Distance")), distance);
    form->addRow(kit::caption(QStringLiteral("Units")), unit);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    form->addRow(buttons);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    if (dialog.exec() != QDialog::Accepted) {
        return;
    }
    QSettings().setValue(QStringLiteral("draw/bearing"), bearing->value());
    const double trueBearing = reference->currentIndex() == 1 ? std::fmod(bearing->value() + declination + 360.0, 360.0)
                                                              : bearing->value();
    const double metres = distance->value() * unitFactor(unit->currentText());
    const gis::Coord to = gis::destination(from.lon, from.lat, trueBearing, metres);
    const double magnetic = std::fmod(trueBearing - declination + 360.0, 360.0);
    GisLayer* layer = targetFor(gis::GeomType::Line);
    addItem(layer, gis::Geometry::line(gis::Path{from, to}), QStringLiteral("Bearing %1°").arg(std::lround(trueBearing) % 360, 3, 10, QLatin1Char('0')),
            QStringLiteral("True %1°, magnetic %2°, %3").arg(trueBearing, 0, 'f', 1).arg(magnetic, 0, 'f', 1).arg(
                QString::fromStdString(geo::formatDistance(metres, globe_->metricUnits()))),
            QStringLiteral("#FACC15"));
}

void GisWorkbench::headingLine() {
    if (gnss_ == nullptr || !gnss_->lastPosition()) {
        host_.notify(QStringLiteral("Heading Line: connect a receiver and wait for a fix."));
        return;
    }
    const nmea::Position p = *gnss_->lastPosition();
    if (!p.heading) {
        host_.notify(QStringLiteral("Heading Line: the receiver reports no course yet — it needs to be moving."));
        return;
    }
    bool ok = false;
    const double length = QInputDialog::getDouble(window_, QStringLiteral("Heading Line"),
                                                  globe_->metricUnits() ? QStringLiteral("Length in kilometers")
                                                                   : QStringLiteral("Length in miles"),
                                                  globe_->metricUnits() ? 1.0 : 0.5, 0.01, 1000.0, 2, &ok);
    if (!ok) {
        return;
    }
    const double metres = length * (globe_->metricUnits() ? 1000.0 : 1609.344);
    const gis::Coord start{p.longitude, p.latitude};
    const gis::Coord end = gis::destination(p.longitude, p.latitude, *p.heading, metres);
    const double declination = geo::declinationDeg(p.latitude, p.longitude);
    GisLayer* layer = targetFor(gis::GeomType::Line);
    addItem(layer, gis::Geometry::line(gis::Path{start, end}),
            QStringLiteral("Heading line %1°").arg(std::lround(*p.heading) % 360),
            QStringLiteral("From the receiver's course. True %1°, magnetic about %2°, %3")
                .arg(*p.heading, 0, 'f', 1)
                .arg(std::fmod(*p.heading - declination + 360.0, 360.0), 0, 'f', 1)
                .arg(QString::fromStdString(geo::formatDistance(metres, globe_->metricUnits()))),
            QStringLiteral("#FACC15"));
}

void GisWorkbench::setRecording(bool on) {
    if (on) {
        const bool receiver = gnss_ != nullptr && gnss_->isBusy();
        if (!receiver && (system_ == nullptr || !system_->available())) {
            actRecordTrack->setChecked(false);
            host_.notify(QStringLiteral("Record Track: this computer has no location service. Connect a receiver (Map ▸ Receiver ▸ Connect)."));
            return;
        }
        if (!receiver) {
            system_->startFollowing();
        }
        GisLayer* layer = specialLayer(QStringLiteral("Tracks"), gis::GeomType::Line, QStringLiteral("#EF4444"), PointShape::Circle);
        trackLayer_ = layer->id;
        trackFeature_.reset();
        trackPending_ = 0;
        host_.notify(receiver ? QStringLiteral("Recording a track from the receiver.")
                              : QStringLiteral("Recording a track from this computer's location."));
        onFix();
        return;
    }
    GisLayer* layer = document_->layer(trackLayer_);
    if (layer != nullptr && trackFeature_ && *trackFeature_ < layer->data.features.size()) {
        gis::Feature& f = layer->data.features[*trackFeature_];
        const int ended = layer->data.fieldIndex("ended");
        const int desc = layer->data.fieldIndex("description");
        if (ended >= 0) {
            f.values[static_cast<std::size_t>(ended)] = nowIso().toStdString();
        }
        if (desc >= 0) {
            f.values[static_cast<std::size_t>(desc)] = geo::formatDistance(gis::lengthM(f.geometry), globe_->metricUnits());
        }
        document_->touch(layer->id);
        host_.notify(QStringLiteral("Track saved: %1").arg(QString::fromStdString(geo::formatDistance(gis::lengthM(f.geometry), globe_->metricUnits()))));
    }
    trackFeature_.reset();
    if (system_ != nullptr && !locating_) {
        system_->stopFollowing();
    }
}

void GisWorkbench::onFix() {
    if (actRecordTrack == nullptr || !actRecordTrack->isChecked()) {
        return;
    }
    const auto fixNow = currentFix();
    if (!fixNow) {
        return;
    }
    GisLayer* layer = document_->layer(trackLayer_);
    if (layer == nullptr) {
        actRecordTrack->setChecked(false);
        return;
    }
    const gis::Coord here{fixNow->second, fixNow->first};
    if (!trackFeature_ || *trackFeature_ >= layer->data.features.size()) {
        gis::Feature f;
        f.id = layer->data.nextId();
        f.geometry = gis::Geometry::line(gis::Path{here});
        f.values.resize(layer->data.fields.size());
        const auto set = [&](const char* field, const std::string& v) {
            const int i = layer->data.fieldIndex(field);
            if (i >= 0) {
                f.values[static_cast<std::size_t>(i)] = v;
            }
        };
        set("name", "Track " + QDateTime::currentDateTime().toString(QStringLiteral("dd MMM HH:mm")).toStdString());
        set("colour", "#EF4444");
        set("created", nowIso().toStdString());
        set("started", nowIso().toStdString());
        layer->data.features.push_back(std::move(f));
        trackFeature_ = layer->data.features.size() - 1;
        document_->touch(layer->id);
        return;
    }
    gis::Feature& f = layer->data.features[*trackFeature_];
    gis::Path& path = f.geometry.paths.front();
    if (!path.empty() && gis::lengthM(gis::Geometry::line(gis::Path{path.back(), here})) < 2.0) {
        return;
    }
    path.push_back(here);
    const int count = layer->data.fieldIndex("points");
    if (count >= 0) {
        f.values[static_cast<std::size_t>(count)] = static_cast<std::int64_t>(path.size());
    }
    if (++trackPending_ >= 3) {
        trackPending_ = 0;
        document_->touch(layer->id);
    }
}

void GisWorkbench::averagedWaypoint() {
    if (gnss_ == nullptr || !gnss_->isBusy()) {
        host_.notify(QStringLiteral("Averaged Waypoint: connect a receiver first."));
        return;
    }
    auto* dialog = new QDialog(window_);
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QStringLiteral("Averaged Waypoint"));
    auto* column = new QVBoxLayout(dialog);
    column->addWidget(kit::hint(QStringLiteral("Hold the receiver still over the point. The estimate tightens as fixes accumulate.")));
    auto* count = kit::value(QStringLiteral("0 fixes"));
    auto* accuracy = kit::value(QStringLiteral("est. ± —"));
    auto* position = kit::value(QStringLiteral("Waiting for fixes…"));
    count->setFont(theme::mono(15, QFont::DemiBold));
    column->addWidget(count);
    column->addWidget(accuracy);
    column->addWidget(position);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Save | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Save)->setEnabled(false);
    column->addWidget(buttons);
    struct Sample {
        double lat;
        double lon;
        double accuracy;
    };
    auto samples = std::make_shared<std::vector<Sample>>();
    const auto average = [samples] {
        double lat = 0.0;
        double lon = 0.0;
        double acc = 0.0;
        for (const Sample& s : *samples) {
            lat += s.lat;
            lon += s.lon;
            acc += s.accuracy;
        }
        const auto n = static_cast<double>(samples->size());
        return std::make_tuple(lat / n, lon / n, acc / n / std::sqrt(n));
    };
    const QMetaObject::Connection link = connect(gnss_, &GnssLink::positionChanged, dialog, [this, samples, count, accuracy, position, buttons, average] {
        if (!gnss_->lastPosition()) {
            return;
        }
        const nmea::Position& p = *gnss_->lastPosition();
        samples->push_back(Sample{p.latitude, p.longitude, p.accuracy.value_or(p.hdop.value_or(1.0) * 5.0)});
        const auto [lat, lon, acc] = average();
        count->setText(QStringLiteral("%1 fixes").arg(samples->size()));
        accuracy->setText(QStringLiteral("est. ± %1 m").arg(acc, 0, 'f', 1));
        position->setText(QStringLiteral("%1, %2").arg(lat, 0, 'f', 7).arg(lon, 0, 'f', 7));
        buttons->button(QDialogButtonBox::Save)->setEnabled(true);
    });
    (void)link;
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::reject);
    connect(buttons, &QDialogButtonBox::accepted, dialog, [this, dialog, samples, average] {
        if (samples->empty()) {
            return;
        }
        const auto [lat, lon, acc] = average();
        GisLayer* layer = targetFor(gis::GeomType::Point);
        addItem(layer, gis::Geometry::point(lon, lat), QStringLiteral("Averaged waypoint"),
                QStringLiteral("%1 fixes averaged, est. ± %2 m").arg(samples->size()).arg(acc, 0, 'f', 1), drawColour());
        dialog->accept();
    });
    dialog->show();
}

void GisWorkbench::photoWaypoints() {
    const QStringList paths = QFileDialog::getOpenFileNames(
        window_, QStringLiteral("Photo Waypoints"), QSettings().value(QStringLiteral("gis/photoDir"), QDir::homePath()).toString(),
        QStringLiteral("Photos (*.jpg *.jpeg *.tif *.tiff);;All files (*)"));
    if (paths.isEmpty()) {
        return;
    }
    QSettings().setValue(QStringLiteral("gis/photoDir"), QFileInfo(paths.front()).absolutePath());
    GisLayer* layer = specialLayer(QStringLiteral("Photos"), gis::GeomType::Point, QStringLiteral("#38BDF8"), PointShape::Pin);
    int added = 0;
    QStringList skipped;
    gis::Bounds all;
    for (const QString& path : paths) {
        std::string error;
        const auto info = gis::photoLocation(QDir::toNativeSeparators(path).toStdString(), error);
        if (!info) {
            skipped << QFileInfo(path).fileName();
            continue;
        }
        gis::Feature f;
        f.id = layer->data.nextId();
        f.geometry = gis::Geometry::point(info->lon, info->lat);
        f.values.resize(layer->data.fields.size());
        const auto set = [&](const char* field, gis::Value v) {
            const int i = layer->data.fieldIndex(field);
            if (i >= 0) {
                f.values[static_cast<std::size_t>(i)] = std::move(v);
            }
        };
        set("name", QFileInfo(path).completeBaseName().toStdString());
        set("colour", std::string("#38BDF8"));
        set("created", nowIso().toStdString());
        set("photo", QDir::toNativeSeparators(path).toStdString());
        set("taken", info->taken);
        if (info->directionDeg) {
            set("direction", *info->directionDeg);
        }
        layer->data.features.push_back(std::move(f));
        all.include(info->lon, info->lat);
        ++added;
    }
    document_->touch(layer->id);
    if (all.valid()) {
        globe_->frameBox(GlobeView::GroundBox{all.south, all.west, all.north, all.east});
    }
    host_.notify(QStringLiteral("%1 photo waypoints added%2").arg(added).arg(
        skipped.isEmpty() ? QString() : QStringLiteral("; %1 had no GPS position").arg(skipped.size())));
    if (!skipped.isEmpty()) {
        host_.log(QStringLiteral("No GPS position in: %1").arg(skipped.join(QStringLiteral(", "))));
    }
}

void GisWorkbench::scentConeAt(const gis::Coord& at) {
    QUrl url(QStringLiteral("https://api.open-meteo.com/v1/forecast"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("latitude"), QString::number(at.lat, 'f', 4));
    q.addQueryItem(QStringLiteral("longitude"), QString::number(at.lon, 'f', 4));
    q.addQueryItem(QStringLiteral("current"), QStringLiteral("wind_speed_10m,wind_direction_10m,wind_gusts_10m"));
    url.setQuery(q);
    QNetworkRequest request(url);
    request.setTransferTimeout(15000);
    QNetworkReply* reply = network_->get(request);
    host_.notify(QStringLiteral("Scent Cone: reading the wind…"));
    connect(reply, &QNetworkReply::finished, this, [this, reply, at] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            host_.notify(QStringLiteral("Scent Cone: no wind data (%1)").arg(reply->errorString()));
            return;
        }
        const QJsonObject current = QJsonDocument::fromJson(reply->readAll()).object().value(QStringLiteral("current")).toObject();
        if (current.isEmpty()) {
            host_.notify(QStringLiteral("Scent Cone: no wind data for that point"));
            return;
        }
        const double speed = current.value(QStringLiteral("wind_speed_10m")).toDouble();
        const std::optional<double> from = current.contains(QStringLiteral("wind_direction_10m"))
                                               ? std::optional<double>(current.value(QStringLiteral("wind_direction_10m")).toDouble())
                                               : std::nullopt;
        const auto cone = gis::scentCone(speed, from);
        if (!cone) {
            host_.notify(QStringLiteral("Scent Cone: no usable wind"));
            return;
        }
        const QString text = QString::fromStdString(gis::describeCone(*cone, speed, from));
        GisLayer* layer = specialLayer(QStringLiteral("Scent Cones"), gis::GeomType::Polygon, QStringLiteral("#A855F7"), PointShape::Circle);
        addItem(layer, gis::coneGeometry(*cone, at.lon, at.lat), QStringLiteral("Scent cone %1").arg(layer->data.features.size() + 1),
                text + QStringLiteral("\nWind at %1 (Open-Meteo)").arg(current.value(QStringLiteral("time")).toString()),
                QStringLiteral("#A855F7"));
        host_.notify(QStringLiteral("Scent Cone: %1").arg(text));
    });
}

void GisWorkbench::setWindPlot(bool on) {
    if (!on) {
        if (windTimer_ != nullptr) {
            windTimer_->stop();
        }
        if (windLayer_ != 0) {
            document_->remove(windLayer_);
            windLayer_ = 0;
        }
        return;
    }
    if (windTimer_ == nullptr) {
        windTimer_ = new QTimer(this);
        windTimer_->setSingleShot(true);
        windTimer_->setInterval(2000);
        connect(windTimer_, &QTimer::timeout, this, &GisWorkbench::refreshWind);
        connect(globe_, &GlobeView::viewChanged, this, [this] {
            if (actWindPlot->isChecked()) {
                windTimer_->start();
            }
        });
    }
    refreshWind();
}

void GisWorkbench::refreshWind() {
    const auto box = viewBounds();
    if (!box) {
        return;
    }
    const std::vector<gis::GridPoint> grid = gis::windGrid(*box, 64);
    if (grid.empty()) {
        return;
    }
    QStringList lats;
    QStringList lons;
    for (const gis::GridPoint& p : grid) {
        lats << QString::number(std::clamp(p.lat, -90.0, 90.0), 'f', 4);
        lons << QString::number(std::fmod(std::fmod(p.lon + 180.0, 360.0) + 360.0, 360.0) - 180.0, 'f', 4);
    }
    QUrl url(QStringLiteral("https://api.open-meteo.com/v1/forecast"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("latitude"), lats.join(QLatin1Char(',')));
    q.addQueryItem(QStringLiteral("longitude"), lons.join(QLatin1Char(',')));
    q.addQueryItem(QStringLiteral("current"), QStringLiteral("wind_speed_10m,wind_direction_10m,wind_gusts_10m"));
    q.addQueryItem(QStringLiteral("wind_speed_unit"), QStringLiteral("kn"));
    url.setQuery(q);
    QNetworkRequest request(url);
    request.setTransferTimeout(20000);
    QNetworkReply* reply = network_->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (!actWindPlot->isChecked()) {
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            host_.notify(QStringLiteral("Wind Plot: %1").arg(reply->errorString()));
            return;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
        const QJsonArray list = doc.isArray() ? doc.array() : QJsonArray{doc.object()};
        gis::FeatureSet set;
        set.name = "Wind (now)";
        set.geomType = gis::GeomType::Point;
        set.fields = {gis::Field{"knots", gis::FieldType::Integer}, gis::Field{"gust", gis::FieldType::Integer},
                      gis::Field{"from_deg", gis::FieldType::Integer}, gis::Field{"colour", gis::FieldType::String}};
        std::int64_t id = 1;
        for (const QJsonValue& v : list) {
            const QJsonObject o = v.toObject();
            const QJsonObject cur = o.value(QStringLiteral("current")).toObject();
            if (cur.isEmpty()) {
                continue;
            }
            const double knots = cur.value(QStringLiteral("wind_speed_10m")).toDouble();
            const double dir = cur.value(QStringLiteral("wind_direction_10m")).toDouble();
            gis::Feature f;
            f.id = id++;
            f.geometry = gis::Geometry::point(o.value(QStringLiteral("longitude")).toDouble(), o.value(QStringLiteral("latitude")).toDouble());
            f.values = {static_cast<std::int64_t>(std::lround(knots)),
                        static_cast<std::int64_t>(std::lround(cur.value(QStringLiteral("wind_gusts_10m")).toDouble())),
                        static_cast<std::int64_t>(std::lround(dir)), gis::windColour(knots)};
            set.features.push_back(std::move(f));
        }
        if (set.features.empty()) {
            return;
        }
        if (GisLayer* existing = document_->layer(windLayer_)) {
            existing->data.features = std::move(set.features);
            document_->touch(existing->id);
            return;
        }
        GisLayer layer;
        layer.name = QStringLiteral("Wind (now)");
        layer.data = std::move(set);
        layer.style = defaultStyle(gis::GeomType::Point, 0);
        layer.style.renderer = RendererKind::FieldColour;
        layer.style.field = QStringLiteral("colour");
        layer.style.symbol.shape = PointShape::WindBarb;
        layer.style.symbol.size = 44.0;
        layer.style.rotationField = QStringLiteral("from_deg");
        layer.style.valueField = QStringLiteral("knots");
        windLayer_ = document_->add(std::move(layer));
    });
}

void GisWorkbench::newLayer() {
    bool ok = false;
    const QString name = QInputDialog::getText(window_, QStringLiteral("New Layer"), QStringLiteral("Name"), QLineEdit::Normal,
                                               QStringLiteral("New layer"), &ok)
                             .trimmed();
    if (!ok || name.isEmpty()) {
        return;
    }
    const QStringList kinds{QStringLiteral("Points"), QStringLiteral("Lines"), QStringLiteral("Areas")};
    const QString kind = QInputDialog::getItem(window_, QStringLiteral("New Layer"), QStringLiteral("It holds"), kinds, 0, false, &ok);
    if (!ok) {
        return;
    }
    const gis::GeomType type = kind == kinds[0] ? gis::GeomType::Point
                               : kind == kinds[1] ? gis::GeomType::Line
                                                  : gis::GeomType::Polygon;
    GisLayer* layer = document_->ensureLayer(document_->uniqueName(name), type, itemFields(), itemStyle(type, PointShape::Pin));
    document_->setActive(layer->id);
    host_.notify(QStringLiteral("New %1 layer %2 — drawing goes into it while it is the active layer.").arg(kind.toLower(), layer->name));
}

void GisWorkbench::addWfs() {
    bool ok = false;
    const QString url = QInputDialog::getText(window_, QStringLiteral("Add WFS"), QStringLiteral("Service address"),
                                              QLineEdit::Normal, QString(), &ok)
                            .trimmed();
    if (!ok || url.isEmpty()) {
        return;
    }
    const std::string source = "WFS:" + url.toStdString();
    QApplication::setOverrideCursor(Qt::WaitCursor);
    std::string error;
    const std::vector<std::string> names = gis::layerNames(source, error);
    QApplication::restoreOverrideCursor();
    if (names.empty()) {
        host_.notify(QStringLiteral("WFS: %1").arg(error.empty() ? QStringLiteral("the service lists no layers") : QString::fromStdString(error)));
        return;
    }
    QStringList list;
    for (const std::string& n : names) {
        list << QString::fromStdString(n);
    }
    const QString chosen = QInputDialog::getItem(window_, QStringLiteral("Add WFS"), QStringLiteral("Layer"), list, 0, false, &ok);
    if (!ok) {
        return;
    }
    QApplication::setOverrideCursor(Qt::WaitCursor);
    const gis::ReadResult r = gis::readVectorLayer(source, chosen.toStdString());
    QApplication::restoreOverrideCursor();
    if (r.layers.empty()) {
        host_.notify(QStringLiteral("WFS: %1").arg(QString::fromStdString(r.error)));
        return;
    }
    gis::Bounds all;
    for (const gis::FeatureSet& set : r.layers) {
        all.include(set.bounds());
        addLayerFrom(set, QString());
    }
    if (all.valid()) {
        globe_->frameBox(GlobeView::GroundBox{all.south, all.west, all.north, all.east});
    }
}

void GisWorkbench::buildFieldActions() {
    for (const auto& [kind, icon, shortcut, tip] : std::initializer_list<std::tuple<DrawKind, const char*, const char*, const char*>>{
             {DrawKind::Highlight, "border_color", "", "Mark an area with a translucent highlight"},
             {DrawKind::Buffer, "adjust", "", "Draw a line, then the area within a distance of it"},
             {DrawKind::AssignmentLine, "route", "", "A search assignment along a line, with its team, status and POD"},
             {DrawKind::AssignmentArea, "pentagon", "", "A search assignment over an area, with its team, status and POD"},
             {DrawKind::Clue, "flag", "", "Mark a clue where it was found"},
             {DrawKind::ScentCone, "air", "", "Where scent from a point is carried by the wind now"}}) {
        QAction* a = makeAction(this, drawKindName(kind), icon, drawKindName(kind), QString::fromLatin1(tip), QString::fromLatin1(shortcut));
        a->setCheckable(true);
        const DrawKind k = kind;
        connect(a, &QAction::triggered, this, [this, a, k] {
            arm(a, std::make_shared<DrawInteraction>(globe_, k, [this](DrawKind kk, gis::Geometry g, double m) { drawn(kk, std::move(g), m); }));
        });
        actDraw[kind] = a;
    }
    actRoute = makeAction(this, QStringLiteral("&Route"), "conversion_path", QStringLiteral("Route"),
                          QStringLiteral("Plan a route that follows trails between waypoints (BRouter)"), QStringLiteral("Alt+0"));
    actRoute->setCheckable(true);
    connect(actRoute, &QAction::triggered, this, [this] {
        arm(actRoute, std::make_shared<RouteInteraction>(
                          globe_, [this](const std::vector<gis::Coord>& w, std::function<void(RoutedPath)> done) { route(w, std::move(done)); },
                          [this](RoutedPath r) {
                              const double metres = r.distanceM.value_or(gis::lengthM(gis::Geometry::line(r.path)));
                              QString desc = QString::fromStdString(geo::formatDistance(metres, globe_->metricUnits()));
                              if (r.ascentM) {
                                  desc += QStringLiteral(", ascent %1 m").arg(std::lround(*r.ascentM));
                              }
                              if (!r.snapped) {
                                  desc += QStringLiteral(", straight lines (no trail found)");
                              }
                              addItem(targetFor(gis::GeomType::Line), gis::Geometry::line(r.path), QStringLiteral("Planned route"), desc,
                                      QStringLiteral("#2563EB"));
                          }));
    });
    actBearingDistance = makeAction(this, QStringLiteral("Bearing and &Distance"), "explore", QStringLiteral("Bearing and Distance"),
                                    QStringLiteral("A line from a point on a typed bearing, true or magnetic, for a typed distance"));
    connect(actBearingDistance, &QAction::triggered, this, [this] {
        pickPoint(QStringLiteral("Bearing and Distance: click the starting point"),
                  [this](const gis::Coord& c) { QTimer::singleShot(0, this, [this, c] { bearingDistance(c); }); });
    });
    actHeadingLine = makeAction(this, QStringLiteral("&Heading Line"), "navigation", QStringLiteral("Heading Line"),
                                QStringLiteral("A line along the receiver's current course"));
    connect(actHeadingLine, &QAction::triggered, this, &GisWorkbench::headingLine);
    actNewLayer = makeAction(this, QStringLiteral("New &Layer…"), "note_add", QStringLiteral("New Layer"),
                             QStringLiteral("An empty layer to draw into, like a folder of map items"));
    connect(actNewLayer, &QAction::triggered, this, &GisWorkbench::newLayer);
    actSearchPeriod = makeAction(this, QStringLiteral("New &Search Period…"), "schedule", QStringLiteral("Search Period"),
                                 QStringLiteral("A named operational period; new assignments join it, in its color"));
    connect(actSearchPeriod, &QAction::triggered, this, [this] {
        bool ok = false;
        const QString name = QInputDialog::getText(window_, QStringLiteral("New Search Period"), QStringLiteral("Name"), QLineEdit::Normal,
                                                   QStringLiteral("Search %1").arg(document_->searchPeriods().size() + 1), &ok)
                                 .trimmed();
        if (ok && !name.isEmpty()) {
            document_->addSearchPeriod(name);
            host_.notify(QStringLiteral("Search period %1 created; new assignments join it.").arg(name));
        }
    });
    actSetLocation = makeAction(this, QStringLiteral("Set &My Location"), "person_pin_circle", QStringLiteral("Set My Location"),
                                QStringLiteral("Place yourself on the map; it stays until you clear it"));
    connect(actSetLocation, &QAction::triggered, this, &GisWorkbench::pickManualLocation);
    actRecordTrack = makeAction(this, QStringLiteral("Record &Track"), "timeline", QStringLiteral("Record Track"),
                                QStringLiteral("Record the receiver's path as a track"));
    actRecordTrack->setCheckable(true);
    connect(actRecordTrack, &QAction::toggled, this, &GisWorkbench::setRecording);
    actAveraged = makeAction(this, QStringLiteral("&Averaged Waypoint"), "my_location", QStringLiteral("Averaged Waypoint"),
                             QStringLiteral("A waypoint averaged from many receiver fixes"));
    connect(actAveraged, &QAction::triggered, this, &GisWorkbench::averagedWaypoint);
    actPhotos = makeAction(this, QStringLiteral("&Photo Waypoints…"), "photo_camera", QStringLiteral("Photo Waypoint"),
                           QStringLiteral("Place geotagged photos where they were taken"));
    connect(actPhotos, &QAction::triggered, this, &GisWorkbench::photoWaypoints);
    actWindPlot = makeAction(this, QStringLiteral("&Wind Plot"), "air", QStringLiteral("Wind Plot"),
                             QStringLiteral("Wind barbs across the view, now (Open-Meteo)"));
    actWindPlot->setCheckable(true);
    connect(actWindPlot, &QAction::toggled, this, &GisWorkbench::setWindPlot);
    actProperties = makeAction(this, QStringLiteral("&Properties"), "edit_note", QStringLiteral("Properties"),
                               QStringLiteral("The selected feature's name, notes, color and fields"), QStringLiteral("Ctrl+Return"));
    connect(actProperties, &QAction::triggered, this, [this] {
        items_->metric = globe_->metricUnits();
        items_->follow();
        host_.openTask(items_);
    });
    actWfs = makeAction(this, QStringLiteral("Add W&FS…"), "language", QStringLiteral("WFS"),
                        QStringLiteral("Add features from an OGC Web Feature Service"));
    connect(actWfs, &QAction::triggered, this, &GisWorkbench::addWfs);
    actImagery = makeAction(this, QStringLiteral("&Imagery Catalog…"), "image_search", QStringLiteral("Imagery Catalog"),
                            QStringLiteral("Browse 1,300 public imagery, map and WMS sources and add one to the map"));
    connect(actImagery, &QAction::triggered, this, [this] {
        auto* dialog = new ImageryCatalog(window_);
        dialog->setAttribute(Qt::WA_DeleteOnClose);
        dialog->onAdd = [this](const CatalogEntry& entry) { addCatalogEntry(entry.id); };
        dialog->show();
    });
    actMapLegend = makeAction(this, QStringLiteral("Map &Legend"), "legend_toggle", QStringLiteral("Legend"),
                              QStringLiteral("Show the symbols of the visible layers on the map"));
    actMapLegend->setCheckable(true);
    actMapLegend->setChecked(QSettings().value(QStringLiteral("display/mapLegend"), false).toBool());
    connect(actMapLegend, &QAction::toggled, this, [this](bool on) {
        if (host_.remember) {
            host_.remember(QStringLiteral("display/mapLegend"), on);
        }
        refreshMapLegend();
    });
    connect(document_, &GisDocument::layersChanged, this, &GisWorkbench::refreshMapLegend);
    connect(document_, &GisDocument::styleChanged, this, &GisWorkbench::refreshMapLegend);
    connect(document_, &GisDocument::layerChanged, this, &GisWorkbench::refreshMapLegend);

    refreshMapLegend();
}

void GisWorkbench::refreshMapLegend() {
    std::vector<LegendBlock> blocks;
    if (actMapLegend != nullptr && actMapLegend->isChecked()) {
        for (const GisLayer* layer : document_->topFirst()) {
            if (!layer->shown() || layer->isRaster() || layer->data.geomType == gis::GeomType::None) {
                continue;
            }
            std::vector<LegendEntry> entries = map_->legend(*layer);
            if (entries.empty()) {
                LegendEntry e;
                e.stroke = layer->style.symbol.stroke;
                e.fill = layer->style.symbol.fill;
                e.type = layer->data.geomType;
                e.shape = layer->style.symbol.shape;
                entries.push_back(e);
            }
            LegendBlock block{layer->name, {}};
            for (const LegendEntry& e : entries) {
                Symbol s = layer->style.symbol;
                s.stroke = e.stroke;
                s.fill = e.fill;
                s.shape = e.shape;
                const bool single = entries.size() == 1 && (e.label.isEmpty() || e.label == layer->name);
                block.rows.push_back({single ? QStringLiteral("All features") : e.label, QColor(),
                                      GisMap::symbolImage(s, e.type, e.type == gis::GeomType::Point ? 14 : 16)});
            }
            blocks.push_back(std::move(block));
        }
    }
    globe_->setLegendBlocks(std::move(blocks));
}


bool GisWorkbench::addCatalogEntry(const QString& id) {
    for (const CatalogEntry& entry : imageryCatalog()) {
        if (entry.id != id) {
            continue;
        }
        QString error;
        std::optional<GisLayer> layer = layerForEntry(entry, &error);
        if (!layer) {
            host_.notify(error);
            return false;
        }
        layer->name = document_->uniqueName(layer->name);
        const QString name = layer->name;
        document_->add(std::move(*layer));
        host_.notify(QStringLiteral("Added %1").arg(name));
        return true;
    }
    host_.notify(QStringLiteral("No imagery source with id '%1'.").arg(id));
    return false;
}


}
