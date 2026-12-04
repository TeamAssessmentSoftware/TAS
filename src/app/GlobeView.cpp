#include "GlobeView.h"

#include "GoogleTiles.h"
#include "MapKeys.h"

#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QOpenGLContext>
#include <QOpenGLFunctions>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QRubberBand>
#include <QSurfaceFormat>
#include <QTextDocumentFragment>
#include <QTimer>
#include <QUrl>
#include <QDir>
#include <QDateTime>
#include <QLocale>
#include <QTimeZone>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

#include "AttributionWord.h"
#include "MapLegend.h"
#include "MeasureHud.h"
#include "Theme.h"
#include "sa/basemaps/Basemap.h"
#include "sa/geo/Geodesy.h"
#include "sa/geo/Path.h"
#include "sa/style/VectorStyle.h"
#include "sa/terrain/TerrainCompute.h"
#include "sa/terrain/Viewshed.h"

namespace sa::app {
namespace {

// The elevation tiles.
constexpr const char* kElevationUrl = "https://tiles.mapterhorn.com/{z}/{x}/{y}.webp";
constexpr int kElevationMaxZoom = 16;

// The building tiles.
constexpr const char* kVectorTilesTileJson = "https://tiles.openfreemap.org/planet";

// The first launch opens over Yellowstone.
constexpr double kHomeLat = 44.4280;
constexpr double kHomeLon = -110.5885;
constexpr double kHomeRangeM = 45000.0;
constexpr double kHomeHeadingDeg = 0.0;
constexpr double kHomePitchDeg = -55.0;

constexpr double kMinRangeM = 50.0;
constexpr double kMaxRangeM = 4.0e7;

// Slope tiles stop at zoom 12.
constexpr int kSlopeDemMaxZoom = 12;
// Slope layers start at zoom 8.
constexpr int kSlopeMinZoom = 8;

constexpr int kViewshedGrid = 256;
// The color of visible ground.
constexpr std::array<std::uint8_t, 4> kViewshedVisible{46, 204, 113, 84};

// A press and release closer than this is a click.
constexpr int kClickSlopPx = 4;

constexpr const char* kMeasuredLine = "Measured line";
// Its heights are read at about its samples' own spacing, from 10 m to 90 m.
constexpr double kProfileFinestM = 10.0;
constexpr double kProfileCoarsestM = 90.0;

bool sameCamera(const map::CameraState& a, const map::CameraState& b) {
    auto near = [](double x, double y, double tol) { return std::abs(x - y) <= tol; };
    return near(a.focus.lat, b.focus.lat, 1e-9) && near(a.focus.lon, b.focus.lon, 1e-9) &&
           near(a.rangeM, b.rangeM, 1e-3) && near(a.headingDeg, b.headingDeg, 1e-6) &&
           near(a.pitchDeg, b.pitchDeg, 1e-6);
}

// Formats a byte count.
QString formatBytes(std::uint64_t b) {
    if (b < 1024u) {
        return QStringLiteral("%1 B").arg(b);
    }
    if (b < 1024u * 1024u) {
        return QStringLiteral("%1 KB").arg(static_cast<double>(b) / 1024.0, 0, 'f', 1);
    }
    if (b < 1024ull * 1024u * 1024u) {
        return QStringLiteral("%1 MB").arg(static_cast<double>(b) / 1024.0 / 1024.0, 0, 'f', 1);
    }
    return QStringLiteral("%1 GB").arg(static_cast<double>(b) / 1024.0 / 1024.0 / 1024.0, 0, 'f', 2);
}

// Names a tile type.
QString tileTypeName(map::ArchiveInfo::Tiles tiles) {
    switch (tiles) {
        case map::ArchiveInfo::Tiles::Vector: return QStringLiteral("mvt");
        case map::ArchiveInfo::Tiles::Png: return QStringLiteral("png");
        case map::ArchiveInfo::Tiles::Jpeg: return QStringLiteral("jpeg");
        case map::ArchiveInfo::Tiles::Webp: return QStringLiteral("webp");
        case map::ArchiveInfo::Tiles::Avif: return QStringLiteral("avif");
        case map::ArchiveInfo::Tiles::Unknown: break;
    }
    return QStringLiteral("unknown");
}

// Describes an imported archive.
GlobeView::OfflineArchive describeArchive(const QString& path, const map::ArchiveInfo& info) {
    GlobeView::OfflineArchive archive;
    archive.path = path;
    QString label = QFileInfo(path).fileName();
    label.remove(QRegularExpression(QStringLiteral("\\.(pm|mb)tiles$"), QRegularExpression::CaseInsensitiveOption));
    label.replace(QRegularExpression(QStringLiteral("[_-]+")), QStringLiteral(" "));
    archive.label = label.trimmed().isEmpty() ? QFileInfo(path).fileName() : label.trimmed();
    archive.detail = QStringLiteral("%1 · z%2–%3 · %4%5")
                         .arg(formatBytes(info.bytes))
                         .arg(info.minZoom)
                         .arg(info.maxZoom)
                         .arg(tileTypeName(info.tiles), info.raster() ? QString() : QStringLiteral(" · vector"));
    // Strips HTML from an attribution.
    archive.attribution =
        QTextDocumentFragment::fromHtml(QString::fromStdString(info.attribution)).toPlainText().trimmed();
    return archive;
}

}  // namespace

GlobeView::GlobeView(QWidget* parent)
    : EngineView(map::createMap(), parent),
      basemapId_(QString::fromStdString(basemaps::defaultId())) {
    engine().setMessageHandler([this](const std::string& line) { emit message(QString::fromStdString(line)); });
    setCursor(Qt::CrossCursor);

    attribution_ = new QLabel(this);
    attribution_->setFont(theme::ui(10));
    attribution_->setStyleSheet(QStringLiteral("color:%1; background:%2; padding:2px 6px;")
                                    .arg(theme::kTextDim.name(), theme::kBgDark.name()));
    attribution_->setAttribute(Qt::WA_TransparentForMouseEvents);
    // The slope layers' legend.
    legend_ = new MapLegend(this);
    // The measure tools' cards.
    pill_ = new ToolPill(this);
    card_ = new ReadoutCard(this);
    connect(&MapKeys::instance(), &MapKeys::changed, this, &GlobeView::reloadKeyedBasemap);
    connect(pill_, &ToolPill::undoRequested, this, [this] {
        if (interaction_) {
            interaction_->undo();
            refreshInteraction();
            return;
        }
        undoMeasure();
    });
    connect(pill_, &ToolPill::finishRequested, this, [this] {
        if (interaction_) {
            interaction_->finish();
            refreshInteraction();
            return;
        }
        finishMeasure();
    });
    connect(pill_, &ToolPill::exitRequested, this, &GlobeView::putToolAway);
    connect(card_, &ReadoutCard::dismissRequested, this, &GlobeView::dismissMeasure);
    controls_ = new MapControls(this);
    gps_ = new GpsControls(this);
    gps_->hide();
    connect(controls_, &MapControls::northUpRequested, this, &GlobeView::northUp);
    connect(controls_, &MapControls::zoomRequested, this, &GlobeView::zoomBy);
    connect(controls_, &MapControls::zoomFractionRequested, this, [this](double fraction) {
        setViewNow(kMaxRangeM * std::pow(kMinRangeM / kMaxRangeM, fraction), std::nullopt);
    });
    connect(controls_, &MapControls::pitchRequested, this,
            [this](double pitch) { setViewNow(std::nullopt, pitch); });
    locationCard_ = new LocationCard(this);
    connect(locationCard_, &LocationCard::resized, this, &GlobeView::placeFurniture);
    elevationTimer_ = new QTimer(this);
    elevationTimer_->setSingleShot(true);
    elevationTimer_->setInterval(120);
    connect(elevationTimer_, &QTimer::timeout, this, &GlobeView::sampleCursorElevation);
    connect(this, &EngineView::cursorMoved, this, [this](double lat, double lon) {
        cursorAt_ = std::make_pair(lat, lon);
        elevationTimer_->start();
    });
    connect(this, &EngineView::cursorLeft, this, [this] {
        cursorAt_.reset();
        ++cursorRequest_;
        elevationTimer_->stop();
        emit cursorElevation(std::numeric_limits<double>::quiet_NaN());
    });
    cursorWorker_.setMaxThreadCount(1);
    scaleBar_ = new ScaleBar(this);
    gridLabels_ = new GridLabels(this);
    refreshAttribution();

    viewshedWorker_.setMaxThreadCount(1);

    network_ = new QNetworkAccessManager(this);
}

GlobeView::~GlobeView() {
    viewshedWorker_.waitForDone();
    profileWorker_.waitForDone();
    cursorWorker_.waitForDone();
}

void GlobeView::sampleCursorElevation() {
    if (!cursorAt_) {
        return;
    }
    if (cursorBusy_) {
        cursorPending_ = true;
        return;
    }
    cursorBusy_ = true;
    cursorPending_ = false;
    const int request = ++cursorRequest_;
    const auto [lat, lon] = *cursorAt_;
    const map::MapFacade* facade = &engine();
    cursorWorker_.start([this, facade, request, lat, lon] {
        const std::vector<double> heights = facade->elevationsAt({map::GeoPoint{lat, lon, std::nullopt}}, kProfileFinestM);
        const double metres = !heights.empty() && std::isfinite(heights.front()) ? heights.front()
                                                                                  : std::numeric_limits<double>::quiet_NaN();
        QMetaObject::invokeMethod(
            this,
            [this, request, metres] {
                cursorBusy_ = false;
                if (request == cursorRequest_) {
                    emit cursorElevation(metres);
                }
                if (cursorPending_) {
                    sampleCursorElevation();
                }
            },
            Qt::QueuedConnection);
    });
}

std::optional<QPointF> GlobeView::screenOf(double lat, double lon) const {
    const auto at = engine().groundToScreen(map::GeoPoint{lat, lon, std::nullopt});
    if (!at) {
        return std::nullopt;
    }
    return QPointF(at->x, at->y);
}


// -- reading the view -----------------------------------------------------------

map::CameraState GlobeView::currentCamera() const {
    if (!cameraPlaced_) {
        map::CameraState home;
        home.focus = map::GeoPoint{kHomeLat, kHomeLon, std::nullopt};
        home.rangeM = kHomeRangeM;
        home.headingDeg = kHomeHeadingDeg;
        home.pitchDeg = kHomePitchDeg;
        return home;
    }
    return engine().camera();
}

double GlobeView::centreLat() const { return currentCamera().focus.lat; }
double GlobeView::centreLon() const { return currentCamera().focus.lon; }
double GlobeView::rangeM() const { return currentCamera().rangeM; }
double GlobeView::headingDeg() const { return currentCamera().headingDeg; }
double GlobeView::pitchDeg() const { return currentCamera().pitchDeg; }

double GlobeView::metresPerPixel() const {
    constexpr double kStepM = 100.0;
    const double cx = width() / 2.0;
    const double cy = height() / 2.0;
    const auto a = engine().screenToGround(cx, cy);
    if (!a) {
        return 0.0;
    }
    const double bearing = (currentCamera().headingDeg + 90.0) * std::numbers::pi / 180.0;
    const double cosLat = std::max(std::cos(a->lat * std::numbers::pi / 180.0), 1e-6);
    const map::GeoPoint b{a->lat + kStepM * std::cos(bearing) / 111320.0,
                          a->lon + kStepM * std::sin(bearing) / (111320.0 * cosLat), a->altM};
    const auto sa = engine().groundToScreen(*a);
    const auto sb = engine().groundToScreen(b);
    if (!sa || !sb) {
        return 0.0;
    }
    const double px = std::hypot(sb->x - sa->x, sb->y - sa->y);
    return px > 1e-6 ? geo::distanceMeters(a->lat, a->lon, b.lat, b.lon) / px : 0.0;
}

QString GlobeView::attribution() const { return attribution_->text(); }

bool GlobeView::settled() const {
    return !engine().wantsFrame() && viewshedInFlight_ == 0 && profileInFlight_ == 0 && pointInFlight_ == 0;
}

// -- what the globe shows -------------------------------------------------------

void GlobeView::setReceiverMark(const std::optional<ReceiverMark>& mark) {
    std::optional<map::OwnPositionMark> own;
    if (mark) {
        map::OwnPositionMark next;
        next.position = map::GeoPoint{mark->lat, mark->lon, std::nullopt};
        next.headingDeg = mark->headingDeg;
        next.stale = mark->stale;
        next.accuracyM = mark->accuracyM;
        own = next;
    }
    if (own == ownMark_) {
        return;
    }
    ownMark_ = own;
    engine().setOwnPosition(own);
    update();
}

void GlobeView::setBasemap(const QString& id) {
    const basemaps::Basemap* b = basemaps::byId(id.toStdString());
    if (b != nullptr && basemaps::needsKey(*b)) {
        const QString provider = QString::fromStdString(b->provider);
        if (MapKeys::instance().key(provider).isEmpty()) {
            if (!isVisible()) {
                if (!basemapLayer_.valid()) {
                    applyBasemap(QString::fromStdString(basemaps::defaultId()));
                }
                return;
            }
            if (!MapKeys::instance().ask(provider, this)) {
                emit basemapChanged(basemapId_);
                return;
            }
        }
    }
    applyBasemap(id);
}

void GlobeView::reloadKeyedBasemap(const QString& provider) {
    const basemaps::Basemap* b = basemaps::byId(basemapId_.toStdString());
    if (b == nullptr || b->provider != provider.toStdString()) {
        return;
    }
    if (MapKeys::instance().key(provider).isEmpty()) {
        applyBasemap(QString::fromStdString(basemaps::defaultId()));
        return;
    }
    const QString id = basemapId_;
    basemapId_.clear();
    applyBasemap(id);
    if (basemapId_.isEmpty()) {
        basemapId_ = id;
    }
}

std::vector<std::pair<QString, QString>> GlobeView::vectorBasemaps() {
    static const std::vector<std::pair<QString, QString>> known{
        {QStringLiteral("vector:versatiles-eclipse"), QStringLiteral("VersaTiles Eclipse")},
    };
    std::vector<std::pair<QString, QString>> out;
    for (const auto& [id, label] : known) {
        if (!styleFileFor(id).isEmpty()) {
            out.emplace_back(id, label);
        }
    }
    return out;
}

QString GlobeView::styleFileFor(const QString& id) {
    if (!id.startsWith(QLatin1String("vector:"))) {
        return {};
    }
    const QString file = id.mid(static_cast<int>(std::strlen("vector:"))) + QStringLiteral(".json");
    const QString beside = QCoreApplication::applicationDirPath() + QStringLiteral("/data/styles/") + file;
    if (QFileInfo::exists(beside)) {
        return beside;
    }
#ifdef SA_STYLES_DIR
    const QString bundled = QString::fromUtf8(SA_STYLES_DIR) + QLatin1Char('/') + file;
    if (QFileInfo::exists(bundled)) {
        return bundled;
    }
#endif
    return {};
}

QString GlobeView::styleAttributionFor(const QString& id) {
    const QString path = styleFileFor(id);
    if (path.isEmpty()) {
        return {};
    }
    std::string why;
    const auto parsed = style::loadStyle(path.toStdString(), why);
    if (!parsed) {
        return {};
    }
    return QTextDocumentFragment::fromHtml(QString::fromStdString(parsed->attribution)).toPlainText().trimmed();
}

void GlobeView::setExtraCredits(const QStringList& credits) {
    if (extraCredits_ == credits) {
        return;
    }
    extraCredits_ = credits;
    refreshAttribution();
}

void GlobeView::applyBasemap(const QString& id) {
    if (basemapLayer_.valid() && id == basemapId_) {
        return;
    }
    map::LayerOptions options;
    options.basemap = true;  // beneath the slope shading, however late it arrives
    map::LayerHandle next;
    if (const QString style = styleFileFor(id); !style.isEmpty()) {
        options.stylePath = style.toStdString();
        next = engine().addLayer(map::LayerKind::VectorBasemap, id.toStdString(), std::string(), options);
    } else if (const auto archive = mapArchives_.find(id); archive != mapArchives_.end()) {
        // An archive's header carries its own zoom range.
        if (archive->second.vector) {
            const QString painted = styleFileFor(QStringLiteral("vector:versatiles-eclipse"));
            if (painted.isEmpty()) {
                emit message(QStringLiteral("This build carries no vector style, so a vector archive cannot be drawn."));
                return;
            }
            options.stylePath = painted.toStdString();
            next = engine().addLayer(map::LayerKind::VectorBasemap, archive->second.label.toStdString(),
                                     archive->second.path.toStdString(), options);
        } else {
            next = engine().addLayer(map::LayerKind::Imagery, archive->second.label.toStdString(),
                                     archive->second.path.toStdString(), options);
        }
    } else {
        const basemaps::Basemap* b = basemaps::byId(id.toStdString());
        if (b == nullptr) {
            return;
        }
        options.maxZoom = b->nativeMaxZoom;
        std::string url = b->urlTemplate;
        if (basemaps::isGoogle(*b)) {
            const QString type = QString::fromStdString(basemaps::googleType(*b));
            const QString resolved = GoogleTiles::instance().readyTemplate(type);
            if (resolved.isEmpty()) {
                auto& google = GoogleTiles::instance();
                disconnect(googleReady_);
                disconnect(googleFailed_);
                googleReady_ = connect(&google, &GoogleTiles::ready, this, [this, id, type](const QString& t) {
                    if (t == type) {
                        disconnect(googleReady_);
                        disconnect(googleFailed_);
                        applyBasemap(id);
                    }
                });
                googleFailed_ = connect(&google, &GoogleTiles::failed, this, [this, type](const QString& t, const QString& why) {
                    if (t == type) {
                        disconnect(googleReady_);
                        disconnect(googleFailed_);
                        emit message(QStringLiteral("Google imagery: %1").arg(why));
                        emit basemapChanged(basemapId_);
                    }
                });
                google.request(type);
                return;
            }
            url = resolved.toStdString();
        } else if (basemaps::needsKey(*b)) {
            const QString key = MapKeys::instance().key(QString::fromStdString(b->provider));
            if (key.isEmpty()) {
                const basemaps::KeyProvider* p = basemaps::keyProvider(b->provider);
                emit message(QStringLiteral("%1 needs your %2 %3: Basemap ▸ Map Provider Keys.")
                                 .arg(QString::fromStdString(b->label),
                                      QString::fromStdString(p != nullptr ? p->name : b->provider),
                                      QString::fromStdString(p != nullptr ? p->keyName : std::string("key"))));
                emit basemapChanged(basemapId_);
                return;
            }
            if (basemaps::isUrlTemplate(*b)) {
                url = basemaps::withKey(url, key.toStdString());
            } else {
                options.accessToken = key.toStdString();
            }
        }
        next = engine().addLayer(map::LayerKind::Imagery, b->label, url, options);
    }
    if (!next.valid()) {
        return;
    }
    // Added before the old one goes, so there is no frame with no basemap at all.
    if (basemapLayer_.valid()) {
        engine().removeLayer(basemapLayer_);
    }
    basemapLayer_ = next;
    basemapId_ = id;
    vectorAttribution_ = styleAttributionFor(id);
    if (vectorAttribution_.isEmpty()) {
        if (const auto archive = mapArchives_.find(id); archive != mapArchives_.end() && archive->second.vector) {
            vectorAttribution_ = styleAttributionFor(QStringLiteral("vector:versatiles-eclipse"));
        }
    }
    refreshAttribution();
    emit basemapChanged(id);
    update();
}

void GlobeView::ensureElevation() {
    if (elevationLayer_.valid()) {
        return;
    }
    map::LayerOptions options;
    options.maxZoom = kElevationMaxZoom;
    options.elevationEncoding = "terrarium";
    elevationLayer_ = engine().addLayer(map::LayerKind::Elevation, "Mapterhorn elevation", kElevationUrl, options);
}

// -- offline archives ---------------------------------------------------------------

std::optional<GlobeView::OfflineArchive> GlobeView::mapArchive(const QString& id) const {
    const auto open = mapArchives_.find(id);
    if (open == mapArchives_.end()) {
        return std::nullopt;
    }
    return open->second;
}

std::optional<GlobeView::OfflineArchive> GlobeView::openMapArchive(const QString& path, bool choose) {
    const QString id = QStringLiteral("archive:") + path;
    if (!mapArchives_.contains(id)) {
        std::string why;
        const auto info = map::inspectArchive(path.toStdString(), why);
        if (!info) {
            emit message(QString::fromStdString(why));
            return std::nullopt;
        }
        OfflineArchive archive = describeArchive(path, *info);
        archive.id = id;
        archive.vector = !info->raster();
        mapArchives_.emplace(id, archive);
    }
    if (choose) {
        applyBasemap(id);
        if (basemapId_ != id) {
            mapArchives_.erase(id);  // the engine refused it, and said why
            return std::nullopt;
        }
    }
    return mapArchives_.at(id);
}

std::optional<GlobeView::OfflineArchive> GlobeView::openTerrainArchive(const QString& path) {
    for (const auto& [handle, open] : terrainArchives_) {
        if (open.path == path) {
            return open;
        }
    }
    std::string why;
    const auto info = map::inspectArchive(path.toStdString(), why);
    if (!info) {
        emit message(QString::fromStdString(why));
        return std::nullopt;
    }
    if (!info->raster()) {
        emit message(QStringLiteral("\"%1\" holds vector tiles, and a terrain archive holds terrarium images.")
                         .arg(QFileInfo(path).fileName()));
        return std::nullopt;
    }
    ensureElevation();
    map::LayerOptions options;
    // Archives without a stated encoding are read as terrarium.
    options.elevationEncoding = "terrarium";
    OfflineArchive archive = describeArchive(path, *info);
    const map::LayerHandle handle =
        engine().addLayer(map::LayerKind::Elevation, archive.label.toStdString(), path.toStdString(), options);
    if (!handle.valid()) {
        return std::nullopt;
    }
    terrainArchives_.emplace_back(handle, archive);
    remakeSlopeLayers();
    refreshAttribution();
    update();
    return archive;
}

std::optional<QString> GlobeView::addTileset(const QString& uri, const QString& token) {
    for (const auto& [handle, open] : tilesets_) {
        if (open == uri) {
            return uri;
        }
    }
    map::LayerOptions options;
    if (!token.isEmpty()) {
        options.accessToken = token.toStdString();
    }
    const QString label = uri.startsWith(QLatin1String("ion:")) ? QStringLiteral("Cesium ion asset %1").arg(uri.mid(4))
                          : uri.contains(QLatin1String("://"))  ? QUrl(uri).host() + QUrl(uri).path()
                                                                 : QFileInfo(uri).dir().dirName();
    const map::LayerHandle handle = engine().addLayer(map::LayerKind::Tiles3D, label.toStdString(), uri.toStdString(), options);
    if (!handle.valid()) {
        return std::nullopt;
    }
    tilesets_.emplace_back(handle, uri);
    update();
    return label;
}

void GlobeView::closeArchive(const QString& path) {
    const auto tileset = std::find_if(tilesets_.begin(), tilesets_.end(), [&](const auto& open) { return open.second == path; });
    if (tileset != tilesets_.end()) {
        engine().removeLayer(tileset->first);
        tilesets_.erase(tileset);
        update();
        return;
    }
    const QString id = QStringLiteral("archive:") + path;
    if (mapArchives_.contains(id)) {
        if (basemapId_ == id) {
            applyBasemap(QString::fromStdString(basemaps::defaultId()));
        }
        if (basemapId_ != id) {
            mapArchives_.erase(id);
        }
    }
    const auto terrain = std::find_if(terrainArchives_.begin(), terrainArchives_.end(),
                                      [&](const auto& open) { return open.second.path == path; });
    if (terrain != terrainArchives_.end()) {
        engine().removeLayer(terrain->first);
        terrainArchives_.erase(terrain);
        remakeSlopeLayers();
    }
    refreshAttribution();
    update();
}

void GlobeView::setGraticuleVisible(bool on) {
    engine().setGraticuleVisible(map::Graticule::LatLon, on);
    queueFurniture();
    update();
}

void GlobeView::setUtmGridVisible(bool on) {
    engine().setGraticuleVisible(map::Graticule::Utm, on);
    queueFurniture();
    update();
}

void GlobeView::setSkyVisible(bool on) {
    engine().setSkyVisible(on);
    update();
}

// -- the camera -------------------------------------------------------------------

void GlobeView::moveCamera(const map::CameraState& next, map::CameraMotion motion) {
    if (navigationLocked() && cameraPlaced_) {
        if (motion == map::CameraMotion::Fly) {
            emit message(QStringLiteral("The view is locked. Turn off Lock View to move the map."));
        }
        return;
    }
    // The application's one call to setCamera.
    engine().setCamera(next, motion);
    cameraPlaced_ = true;
    update();
}

void GlobeView::setCentre(double lat, double lon) {
    map::CameraState next = currentCamera();
    next.focus = map::GeoPoint{lat, lon, std::nullopt};
    moveCamera(next, cameraPlaced_ ? map::CameraMotion::Ease : map::CameraMotion::Instant);
}

void GlobeView::goTo(double lat, double lon) {
    // Closer if the camera is further out than this, never further away.
    constexpr double kArrivalRangeM = 15000.0;
    map::CameraState next = currentCamera();
    next.focus = map::GeoPoint{lat, lon, std::nullopt};
    next.rangeM = std::min(next.rangeM, kArrivalRangeM);
    moveCamera(next, cameraPlaced_ ? map::CameraMotion::Fly : map::CameraMotion::Instant);
}

void GlobeView::flyTo(double lat, double lon, double rangeM) {
    map::CameraState next = currentCamera();
    next.focus = map::GeoPoint{lat, lon, std::nullopt};
    next.rangeM = std::clamp(rangeM, kMinRangeM, kMaxRangeM);
    moveCamera(next, cameraPlaced_ ? map::CameraMotion::Fly : map::CameraMotion::Instant);
}

std::optional<GlobeView::GroundBox> GlobeView::viewBox() const {
    constexpr int kSteps = 6;
    GroundBox box{90.0, 180.0, -90.0, -180.0};
    int hits = 0;
    for (int i = 0; i <= kSteps; ++i) {
        for (int j = 0; j <= kSteps; ++j) {
            const double x = width() * static_cast<double>(i) / kSteps;
            const double y = height() * static_cast<double>(j) / kSteps;
            if (const auto g = engine().screenToGround(x, y)) {
                box.south = std::min(box.south, g->lat);
                box.north = std::max(box.north, g->lat);
                box.west = std::min(box.west, g->lon);
                box.east = std::max(box.east, g->lon);
                ++hits;
            }
        }
    }
    if (hits < 4 || box.east <= box.west || box.north <= box.south) {
        const map::CameraState c = currentCamera();
        const double half = std::min(c.rangeM, 200000.0) / 111320.0;
        const double halfLon = half / std::max(std::cos(c.focus.lat * std::numbers::pi / 180.0), 0.05);
        return GroundBox{std::max(c.focus.lat - half, -85.0), c.focus.lon - halfLon, std::min(c.focus.lat + half, 85.0),
                         c.focus.lon + halfLon};
    }
    const double maxSpan = 6.0;
    if (box.north - box.south > maxSpan || box.east - box.west > maxSpan) {
        const map::CameraState c = currentCamera();
        box.south = std::max(box.south, c.focus.lat - maxSpan / 2.0);
        box.north = std::min(box.north, c.focus.lat + maxSpan / 2.0);
        box.west = std::max(box.west, c.focus.lon - maxSpan / 2.0);
        box.east = std::min(box.east, c.focus.lon + maxSpan / 2.0);
    }
    return box;
}

void GlobeView::frameBox(const GroundBox& box) {
    const double midLat = (box.south + box.north) / 2.0;
    const double widthM = std::max(box.east - box.west, 0.0) * 111320.0 * std::cos(midLat * std::numbers::pi / 180.0);
    const double heightM = std::max(box.north - box.south, 0.0) * 111320.0;
    const double aspect = height() > 0 ? static_cast<double>(width()) / height() : 1.0;
    const double span = std::max({heightM, widthM / std::max(aspect, 0.2), 300.0});
    map::CameraState next = currentCamera();
    next.focus = map::GeoPoint{midLat, (box.west + box.east) / 2.0, std::nullopt};
    next.rangeM = std::clamp(span * 1.25 / (2.0 * 0.27), kMinRangeM, kMaxRangeM);
    next.pitchDeg = std::min(next.pitchDeg, -60.0);
    moveCamera(next, cameraPlaced_ ? map::CameraMotion::Fly : map::CameraMotion::Instant);
}

void GlobeView::zoomBy(double steps) {
    map::CameraState next = currentCamera();
    next.rangeM = std::clamp(next.rangeM * std::pow(0.5, steps), kMinRangeM, kMaxRangeM);
    moveCamera(next, map::CameraMotion::Ease);
}

bool GlobeView::isHome(double lat, double lon, double rangeM) {
    return std::abs(lat - kHomeLat) < 1e-4 && std::abs(lon - kHomeLon) < 1e-4 && std::abs(rangeM - kHomeRangeM) < 1.0;
}

void GlobeView::restoreCamera(double lat, double lon, double rangeM, double headingDeg, double pitchDeg) {
    map::CameraState next;
    next.focus = map::GeoPoint{lat, lon, std::nullopt};
    next.rangeM = std::clamp(rangeM, kMinRangeM, kMaxRangeM);
    next.headingDeg = headingDeg;
    next.pitchDeg = pitchDeg;
    // Moves at once without animating.
    moveCamera(next, map::CameraMotion::Instant);
}

void GlobeView::setViewNow(std::optional<double> rangeM, std::optional<double> pitchDeg) {
    map::CameraState next = currentCamera();
    if (rangeM) {
        next.rangeM = std::clamp(*rangeM, kMinRangeM, kMaxRangeM);
    }
    if (pitchDeg) {
        next.pitchDeg = *pitchDeg;
    }
    moveCamera(next, map::CameraMotion::Instant);
}

void GlobeView::setView(std::optional<double> rangeM, std::optional<double> pitchDeg) {
    map::CameraState next = currentCamera();
    if (rangeM) {
        next.rangeM = std::clamp(*rangeM, kMinRangeM, kMaxRangeM);
    }
    if (pitchDeg) {
        next.pitchDeg = *pitchDeg;  // the engine holds it inside the manipulator's own limits
    }
    moveCamera(next, cameraPlaced_ ? map::CameraMotion::Ease : map::CameraMotion::Instant);
}

// -- Qt ------------------------------------------------------------------------------

void GlobeView::initializeGL() {
    EngineView::initializeGL();

    // Reports the OpenGL context in use.
    const QSurfaceFormat fmt = context()->format();
    const char* profile = "no profile";
    switch (fmt.profile()) {
        case QSurfaceFormat::CoreProfile: profile = "core"; break;
        case QSurfaceFormat::CompatibilityProfile: profile = "compatibility"; break;
        case QSurfaceFormat::NoProfile: profile = "no profile"; break;
    }
    QString description = QStringLiteral("OpenGL %1.%2 %3")
                              .arg(fmt.majorVersion())
                              .arg(fmt.minorVersion())
                              .arg(QString::fromLatin1(profile));
    const auto* renderer = reinterpret_cast<const char*>(context()->functions()->glGetString(GL_RENDERER));
    if (renderer != nullptr) {
        description += QStringLiteral("  ·  %1").arg(QString::fromLatin1(renderer));
    }
    emit contextReady(description);

    // Runs after the message log is connected.
    ensureElevation();
    if (!basemapLayer_.valid()) {
        applyBasemap(basemapId_);
    }
    if (!cameraPlaced_) {
        moveCamera(currentCamera(), map::CameraMotion::Instant);
    }
    if (pendingViewshed_) {
        const auto [lat, lon] = *pendingViewshed_;
        pendingViewshed_.reset();
        computeViewshed(lat, lon);
    }
    if (pendingProfile_) {
        const std::vector<map::GeoPoint> points = std::move(*pendingProfile_);
        pendingProfile_.reset();
        computeProfile(points);
    }
    if (pendingPoint_) {
        const auto [lat, lon] = *pendingPoint_;
        pendingPoint_.reset();
        readPointElevation(lat, lon);
    }
    if (pendingSelf_) {
        const auto [lat, lon] = *pendingSelf_;
        pendingSelf_.reset();
        readSelfElevation(lat, lon);
    }
}

void GlobeView::paintGL() {
    EngineView::paintGL();

    const map::CameraState now = engine().camera();
    if (!lastSeen_ || !sameCamera(*lastSeen_, now)) {
        lastSeen_ = now;
        emit viewChanged();
        queueFurniture();
    }
    if (std::vector<std::string> credits = engine().credits(); credits != credits_) {
        credits_ = std::move(credits);
        refreshAttribution();
    }
    const int pending = engine().pendingLoads();
    if (pending != lastPending_) {
        lastPending_ = pending;
        emit tileActivity(pending);
        // The scale is measured on the ground as loaded.
        if (pending == 0) {
            queueFurniture();
        }
    }
}

void GlobeView::resizeEvent(QResizeEvent* e) {
    EngineView::resizeEvent(e);
    placeAttribution();
    placeHud();
    queueFurniture();  // the ground under the middle moves with the middle
}

void GlobeView::refreshAttribution() {
    QString base = vectorAttribution_;
    if (base.isEmpty()) {
        if (const basemaps::Basemap* b = basemaps::byId(basemapId_.toStdString())) {
            base = QString::fromStdString(b->attribution);
        } else if (const auto archive = mapArchives_.find(basemapId_); archive != mapArchives_.end()) {
            base = archive->second.attribution;
        }
    }
    QString word = attributionWord(base);
    if (word.isEmpty() && !credits_.empty()) {
        word = attributionWord(QString::fromStdString(credits_.front()));
    }
    attribution_->setText(word);
    attribution_->hide();
    emit attributionChanged(word);
    placeAttribution();
}

void GlobeView::placeAttribution() {
    constexpr int kMargin = 6;
    attribution_->adjustSize();
    attribution_->move(width() - attribution_->width() - kMargin, height() - attribution_->height() - kMargin);
    placeFurniture();
}

void GlobeView::setLegendBlocks(std::vector<LegendBlock> blocks) {
    workbenchBlocks_ = std::move(blocks);
    refreshTintLegend();
}

void GlobeView::setTintLegendFeet(bool feet) {
    tintFeet_ = feet;
    refreshTintLegend();
}

void GlobeView::refreshTintLegend() {
    std::vector<LegendBlock> blocks = workbenchBlocks_;
    if (sunOn_ && sunLayer_.valid()) {
        const QString at =
            QDateTime::fromMSecsSinceEpoch(static_cast<qint64>(sunTimeMs_)).toString(QStringLiteral("d MMM HH:mm"));
        blocks.push_back(LegendBlock{QStringLiteral("Sun & shade  ·  %1").arg(at),
                                     {LegendRow{QStringLiteral("In direct sun"), QColor(255, 205, 40), {}},
                                      LegendRow{QStringLiteral("In shade"), QColor(40, 80, 190), {}},
                                      LegendRow{QStringLiteral("Sun below the horizon"), QColor(20, 30, 70), {}}}});
    }
    if (bandsOn_ && bandsLayer_.valid()) {
        if (const auto cfg = terrain::decodeBands(bandsText_)) {
            LegendBlock block{QStringLiteral("Terrain coloring  ·  %1")
                                  .arg(QString::fromLatin1(terrain::bandVariableName(cfg->variable).data())),
                              {}};
            const auto label = [&](double v) {
                if (cfg->variable != terrain::BandVariable::Elevation) {
                    return QStringLiteral("%1°").arg(std::llround(v));
                }
                return tintFeet_ ? QStringLiteral("%1 ft").arg(QLocale().toString(std::llround(v * 3.28084)))
                                 : QStringLiteral("%1 m").arg(std::llround(v));
            };
            for (const terrain::TerrainBand& b : cfg->bands) {
                block.rows.push_back(LegendRow{QStringLiteral("%1 – %2").arg(label(b.min), label(b.max)),
                                               QColor(QString::fromStdString(b.colour)), {}});
            }
            blocks.push_back(std::move(block));
        }
    }
    legend_->setExtraBlocks(std::move(blocks));
    placeFurniture();
}

void GlobeView::refreshLegend() {

    legend_->setLayers(slopeAngleOn_ && slopeAngleLayer_.valid(), slopeAspectOn_ && slopeAspectLayer_.valid(),
                       colourBlind_);
    placeFurniture();
}

// -- the map's furniture ------------------------------------------------------------

void GlobeView::setPulses(const std::vector<std::pair<double, double>>& places) {
    if (places == pulsePlaces_) {
        return;
    }
    pulsePlaces_ = places;
    for (MapPulse* pulse : pulses_) {
        pulse->deleteLater();
    }
    pulses_.clear();
    for (const auto& [lat, lon] : places) {
        pulses_.push_back(new MapPulse([this, lat, lon] { return screenOf(lat, lon); }, this));
        pulses_.back()->lower();
    }
}

void GlobeView::placeFurniture() {
    constexpr int kMargin = 10;  // #mapLegend's left, and every other edge's
    if (controls_ == nullptr || legend_ == nullptr) {
        return;  // still being made
    }
    constexpr int kCorner = 6;
    controls_->resize(controls_->sizeHint());
    controls_->move(kCorner + 2, kCorner + 2);
    controls_->raise();
    if (locationCard_ != nullptr) {
        locationCard_->move(width() - locationCard_->width() - kCorner, height() - locationCard_->height() - kCorner);
        locationCard_->raise();
    }

    // Bottom left, the scale bar with the legend over it.
    const int leftWidth =
        std::max(scaleBar_->isHidden() ? 0 : scaleBar_->width(), legend_->isHidden() ? 0 : legend_->width());
    Q_UNUSED(leftWidth);
    int bottom = height() - 2;
    if (!scaleBar_->isHidden()) {
        scaleBar_->move(0, bottom - scaleBar_->height());
        scaleBar_->raise();
        bottom = scaleBar_->y() - 2;
    } else {
        bottom -= kMargin - 2;
    }
    if (!legend_->isHidden()) {
        legend_->move(kMargin, bottom - legend_->height());
        legend_->raise();
    }
}

void GlobeView::refreshFurniture() {
    if (controls_ == nullptr) {
        return;
    }
    const map::CameraState camera = currentCamera();
    controls_->setHeading(camera.headingDeg);
    controls_->setZoomFraction(std::log(std::clamp(camera.rangeM, kMinRangeM, kMaxRangeM) / kMaxRangeM) /
                               std::log(kMinRangeM / kMaxRangeM));
    controls_->setPitch(camera.pitchDeg);
    scaleBar_->setScale(metresPerPixel(), metric_);
    std::vector<GridText> grid;
    for (const map::GridLabel& g : engine().gridLabels()) {
        grid.push_back({QString::fromStdString(g.text), QPointF(g.at.x, g.at.y), g.vertical, g.utm});
    }
    placeFurniture();  // the scale bar's width moves with its label

    std::vector<QRect> furniture;
    for (const QWidget* w : {static_cast<QWidget*>(controls_), static_cast<QWidget*>(scaleBar_), static_cast<QWidget*>(locationCard_),
                             static_cast<QWidget*>(legend_), static_cast<QWidget*>(attribution_),
                             static_cast<QWidget*>(card_)}) {
        if (w != nullptr && !w->isHidden()) {
            furniture.push_back(w->geometry());
        }
    }
    gridLabels_->setGeometry(rect());
    gridLabels_->setLabels(std::move(grid), std::move(furniture));
    gridLabels_->lower();
}

void GlobeView::queueFurniture() {
    if (std::exchange(furnitureQueued_, true)) {
        return;
    }
    QMetaObject::invokeMethod(
        this,
        [this] {
            furnitureQueued_ = false;
            refreshFurniture();
        },
        Qt::QueuedConnection);
}

void GlobeView::northUp() {
    map::CameraState next = currentCamera();
    next.headingDeg = 0.0;
    moveCamera(next, map::CameraMotion::Ease);
}

void GlobeView::setTilted(bool tilted) {
    // Tilted as the globe first opens.
    map::CameraState next = currentCamera();
    next.pitchDeg = tilted ? kHomePitchDeg : -90.0;
    moveCamera(next, map::CameraMotion::Ease);
}

void GlobeView::setViewLocked(bool locked) {
    if (locked && cameraPlaced_) {
        // Stops any movement under way.
        moveCamera(currentCamera(), map::CameraMotion::Instant);
    }
    setNavigationLocked(locked);
    controls_->setLocked(locked);
}

MapTool GlobeView::armedTool() const {
    if (interaction_) {
        return MapTool::Custom;
    }
    if (viewshedArmed_) {
        return MapTool::Viewshed;
    }
    if (pointInfoArmed_) {
        return MapTool::PointInfo;
    }
    if (!measure_.armed() || !measure_.tool) {
        return MapTool::Pan;
    }
    switch (*measure_.tool) {
        case geo::MeasureTool::Distance: return MapTool::Distance;
        case geo::MeasureTool::Area: return MapTool::Area;
        case geo::MeasureTool::Bearing: return MapTool::Bearing;
        case geo::MeasureTool::Profile: return MapTool::Profile;
    }
    return MapTool::Pan;
}

void GlobeView::setInteraction(std::shared_ptr<MapInteraction> interaction) {
    if (interaction_) {
        auto old = std::move(interaction_);
        old->changed = nullptr;
        old->cancel();
    }
    if (interaction) {
        if (measure_.armed()) {
            dismissMeasure();
        }
        viewshedArmed_ = false;
        pointInfoArmed_ = false;
        interaction_ = std::move(interaction);
        interaction_->changed = [this] { QMetaObject::invokeMethod(this, [this] { refreshInteraction(); }, Qt::QueuedConnection); };
        setCursor(Qt::CrossCursor);
        setFocus(Qt::OtherFocusReason);
    } else {
        setCursor(Qt::CrossCursor);
    }
    if (band_ != nullptr) {
        band_->hide();
    }
    dragging_ = false;
    refreshToolState();
}

void GlobeView::refreshInteraction() {
    if (interaction_ && interaction_->finished()) {
        setInteraction(nullptr);
        return;
    }
    refreshToolState();
}

void GlobeView::requestTool(MapTool tool) {
    if (tool == MapTool::Custom) {
        return;
    }
    if (tool == MapTool::Pan || tool == armedTool()) {
        putToolAway();
        return;
    }
    if (interaction_) {
        setInteraction(nullptr);
    }
    switch (tool) {
        case MapTool::Distance: startMeasure(geo::MeasureTool::Distance); break;
        case MapTool::Area: startMeasure(geo::MeasureTool::Area); break;
        case MapTool::Bearing: startMeasure(geo::MeasureTool::Bearing); break;
        case MapTool::Profile: startMeasure(geo::MeasureTool::Profile); break;
        case MapTool::Viewshed: armViewshed(); break;
        case MapTool::PointInfo: armPointInfo(); break;
        case MapTool::Pan: break;
        case MapTool::Custom: break;
    }
}

void GlobeView::putToolAway() {
    if (interaction_) {
        setInteraction(nullptr);
        return;
    }
    if (measure_.armed()) {
        dismissMeasure();
    }
    if (viewshedArmed_ || pointInfoArmed_) {
        viewshedArmed_ = false;
        pointInfoArmed_ = false;
        setCursor(Qt::CrossCursor);
    }
    refreshToolState();
}

void GlobeView::refreshToolState() {
    QString prompt;
    bool canUndo = false;
    bool finishable = false;
    bool canFinish = false;
    if (interaction_) {
        prompt = interaction_->prompt();
        canUndo = interaction_->canUndo();
        finishable = interaction_->showsFinish();
        canFinish = interaction_->canFinish();
    } else if (measure_.armed()) {
        prompt = QString::fromStdString(measure_.prompt());
        canUndo = measure_.canUndo();
        finishable = measure_.tool != geo::MeasureTool::Bearing;
        canFinish = measure_.canFinish();
    } else if (viewshedArmed_) {
        prompt = QStringLiteral("Click the observer's position for the viewshed");
    } else if (pointInfoArmed_) {
        prompt = QStringLiteral("Click any point on the ground for Point Info");
    }
    if (prompt.isEmpty()) {
        pill_->hide();
    } else {
        pill_->showState(prompt, canUndo, finishable, canFinish);
    }
    emit toolStateChanged(prompt, canUndo, finishable, canFinish);
    placeHud();
    const MapTool now = armedTool();
    if (now != tool_) {
        tool_ = now;
        emit toolChanged(now);
    }
}

// -- terrain analysis --------------------------------------------------------------

void GlobeView::setSlopeAngleVisible(bool on) { setSlopeLayer(map::LayerKind::SlopeAngle, on); }

void GlobeView::setSlopeAspectVisible(bool on) { setSlopeLayer(map::LayerKind::SlopeAspect, on); }

std::string GlobeView::slopeSource() const {
    return terrainArchives_.empty() ? std::string(kElevationUrl)
                                    : terrainArchives_.back().second.path.toStdString();
}

void GlobeView::remakeSlopeLayers() {
    if (sunLayer_.valid()) {
        remakeTint(map::LayerKind::SunShade);
    }
    if (bandsLayer_.valid()) {
        remakeTint(map::LayerKind::TerrainBands);
    }
    std::vector<std::pair<std::uint64_t, map::LayerKind>> made;
    if (slopeAngleLayer_.valid()) {
        made.emplace_back(slopeAngleLayer_.id, map::LayerKind::SlopeAngle);
    }
    if (slopeAspectLayer_.valid()) {
        made.emplace_back(slopeAspectLayer_.id, map::LayerKind::SlopeAspect);
    }
    if (made.empty()) {
        return;
    }
    std::sort(made.begin(), made.end());
    for (const auto& [id, kind] : made) {
        map::LayerHandle& handle = kind == map::LayerKind::SlopeAngle ? slopeAngleLayer_ : slopeAspectLayer_;
        engine().removeLayer(handle);
        handle = map::LayerHandle{};
    }
    for (const auto& [id, kind] : made) {
        setSlopeLayer(kind, kind == map::LayerKind::SlopeAngle ? slopeAngleOn_ : slopeAspectOn_);
    }
}

void GlobeView::setSlopeLayer(map::LayerKind kind, bool on) {
    const bool angle = kind == map::LayerKind::SlopeAngle;
    map::LayerHandle& handle = angle ? slopeAngleLayer_ : slopeAspectLayer_;
    (angle ? slopeAngleOn_ : slopeAspectOn_) = on;
    if (!handle.valid() && on) {
        const std::string source = slopeSource();
        map::LayerOptions options;
        options.maxZoom = kSlopeDemMaxZoom;
        options.minZoom = kSlopeMinZoom;
        options.elevationEncoding = "terrarium";
        options.colourBlind = colourBlind_;
        if (source != kElevationUrl) {
            options.maxZoom = std::nullopt;
            options.minZoom = std::nullopt;
        }
        handle = engine().addLayer(kind, angle ? "Slope angle" : "Slope aspect", source, options);
        if (handle.valid()) {
            engine().setLayerOpacity(handle, angle ? slopeAngleOpacity_ : slopeAspectOpacity_);
        }
    }
    if (handle.valid()) {
        engine().setLayerVisible(handle, on);
    }
    refreshLegend();
    update();
}

void GlobeView::remakeTint(map::LayerKind kind) {
    const bool sun = kind == map::LayerKind::SunShade;
    map::LayerHandle& handle = sun ? sunLayer_ : bandsLayer_;
    if (handle.valid()) {
        engine().removeLayer(handle);
        handle = map::LayerHandle{};
    }
    if (sun ? sunOn_ : bandsOn_) {
        const std::string source = slopeSource();
        map::LayerOptions options;
        options.maxZoom = kSlopeDemMaxZoom;
        options.minZoom = kSlopeMinZoom;
        options.elevationEncoding = "terrarium";
        if (source != kElevationUrl) {
            options.maxZoom = std::nullopt;
            options.minZoom = std::nullopt;
        }
        if (sun) {
            options.sunTimeMs = sunTimeMs_;
        } else {
            options.terrainBands = bandsText_;
        }
        handle = engine().addLayer(kind, sun ? "Sun & shade" : "Custom terrain coloring", source, options);
        if (handle.valid()) {
            engine().setLayerOpacity(handle, sun ? sunOpacity_ : bandsOpacity_);
        }
    }
    refreshTintLegend();
    update();
}

void GlobeView::setSunShade(bool on, double timeMs) {
    if (on == sunOn_ && timeMs == sunTimeMs_ && (sunLayer_.valid() || !on)) {
        return;
    }
    sunOn_ = on;
    sunTimeMs_ = timeMs;
    remakeTint(map::LayerKind::SunShade);
}

void GlobeView::setSunShadeOpacity(double opacity) {
    sunOpacity_ = std::clamp(opacity, 0.0, 1.0);
    if (sunLayer_.valid()) {
        engine().setLayerOpacity(sunLayer_, sunOpacity_);
        update();
    }
}

void GlobeView::setTerrainBands(bool on, const std::string& encodedBands) {
    if (on == bandsOn_ && encodedBands == bandsText_ && (bandsLayer_.valid() || !on)) {
        return;
    }
    bandsOn_ = on;
    bandsText_ = encodedBands;
    remakeTint(map::LayerKind::TerrainBands);
}

void GlobeView::setTerrainBandsOpacity(double opacity) {
    bandsOpacity_ = std::clamp(opacity, 0.0, 1.0);
    if (bandsLayer_.valid()) {
        engine().setLayerOpacity(bandsLayer_, bandsOpacity_);
        update();
    }
}

void GlobeView::setSlopeAngleOpacity(double opacity) {
    slopeAngleOpacity_ = std::clamp(opacity, 0.0, 1.0);
    if (slopeAngleLayer_.valid()) {
        engine().setLayerOpacity(slopeAngleLayer_, slopeAngleOpacity_);
        update();
    }
}

void GlobeView::setSlopeAspectOpacity(double opacity) {
    slopeAspectOpacity_ = std::clamp(opacity, 0.0, 1.0);
    if (slopeAspectLayer_.valid()) {
        engine().setLayerOpacity(slopeAspectLayer_, slopeAspectOpacity_);
        update();
    }
}

void GlobeView::setColourBlind(bool on) {
    if (on == colourBlind_) {
        return;
    }
    colourBlind_ = on;
    // The palette is baked into each tile as it is shaded.
    remakeSlopeLayers();
    refreshLegend();
    update();
}

void GlobeView::setBuildingsVisible(bool on) {
    buildingsWanted_ = on;
    if (buildingsLayer_.valid()) {
        engine().setLayerVisible(buildingsLayer_, on);
        refreshAttribution();
        update();
        return;
    }
    ensureVectorTileLayers();
}

void GlobeView::ensureVectorTileLayers() {
    if (!buildingsWanted_ || buildingsLayer_.valid()) {
        return;
    }
    if (vectorTiles_.isEmpty()) {
        if (vectorTilesRequest_ != nullptr) {
            return;  // already asking where they are
        }
        QNetworkRequest request(QUrl(QString::fromLatin1(kVectorTilesTileJson)));
        request.setTransferTimeout(30000);  // Ends a stalled request.
        vectorTilesRequest_ = network_->get(request);
        connect(vectorTilesRequest_, &QNetworkReply::finished, this, [this] {
            QNetworkReply* reply = std::exchange(vectorTilesRequest_, nullptr);
            reply->deleteLater();
            const QJsonObject tileJson = QJsonDocument::fromJson(reply->readAll()).object();
            const QJsonArray templates = tileJson.value(QStringLiteral("tiles")).toArray();
            const QString tiles = templates.isEmpty() ? QString() : templates.first().toString();
            if (reply->error() != QNetworkReply::NoError || tiles.isEmpty()) {
                emit message(QStringLiteral("OpenFreeMap did not say where its vector tiles are (%1), so there "
                                            "are no 3D buildings.")
                                 .arg(reply->errorString()));
                return;
            }
            vectorTiles_ = tiles;
            vectorTilesMaxZoom_ = tileJson.value(QStringLiteral("maxzoom")).toInt(14);
            ensureVectorTileLayers();  // whatever is wanted by now, which may be nothing
        });
        return;
    }
    map::LayerOptions options;
    options.maxZoom = vectorTilesMaxZoom_;
    buildingsLayer_ = engine().addLayer(map::LayerKind::Buildings, "3D buildings", vectorTiles_.toStdString(), options);
    refreshAttribution();
    update();
}

void GlobeView::armViewshed() {
    if (measure_.armed()) {  // one tool at a time
        dismissMeasure();
    }
    pointInfoArmed_ = false;
    viewshedArmed_ = true;
    setCursor(Qt::CrossCursor);
    setFocusPolicy(Qt::ClickFocus);  // for Esc, as a measure tool takes it
    setFocus(Qt::OtherFocusReason);
    refreshToolState();  // the pill says what the click is for
}

void GlobeView::clearViewshed() {
    ++viewshedRequest_;  // a result still computing now lands nowhere
    viewshedArmed_ = false;
    viewshedShown_.reset();
    setCursor(Qt::CrossCursor);
    engine().setRasterOverlay(std::nullopt);
    engine().setViewshedMarks(std::nullopt);
    refreshToolState();
    emit viewshedSummary(QString());
    update();
}

void GlobeView::setViewshedSettings(const ViewshedSettings& settings) {
    viewshed_ = settings;
    if (viewshedShown_) {
        const auto [lat, lon] = *viewshedShown_;
        computeViewshed(lat, lon);
    }
}

void GlobeView::viewshedFrom(double lat, double lon) {
    viewshedArmed_ = false;
    setCursor(Qt::CrossCursor);
    refreshToolState();
    if (!elevationLayer_.valid()) {
        // No elevation to compute on until the context exists.
        pendingViewshed_ = std::make_pair(lat, lon);
        return;
    }
    computeViewshed(lat, lon);
}

void GlobeView::armPointInfo() {
    if (measure_.armed()) {  // one tool at a time
        dismissMeasure();
    }
    viewshedArmed_ = false;
    pointInfoArmed_ = true;
    setCursor(Qt::CrossCursor);
    setFocusPolicy(Qt::ClickFocus);  // for Esc, as a measure tool takes it
    setFocus(Qt::OtherFocusReason);
    refreshToolState();
}

void GlobeView::inspectPoint(double lat, double lon) {
    // Takes one point and puts the tool away.
    if (pointInfoArmed_) {
        pointInfoArmed_ = false;
        setCursor(Qt::CrossCursor);
        refreshToolState();
    }
    emit pointInspected(lat, lon);
    if (!elevationLayer_.valid()) {
        // No elevation to read until the context exists.
        pendingPoint_ = std::make_pair(lat, lon);
        return;
    }
    readPointElevation(lat, lon);
}

void GlobeView::readSelfElevation(double lat, double lon) {
    if (!elevationLayer_.valid()) {
        pendingSelf_ = std::make_pair(lat, lon);
        return;
    }
    const int request = ++selfRequest_;
    ++pointInFlight_;
    const map::MapFacade* facade = &engine();
    profileWorker_.start([this, facade, request, lat, lon] {
        const std::vector<double> heights =
            facade->elevationsAt({map::GeoPoint{lat, lon, std::nullopt}}, kProfileFinestM);
        const std::optional<double> metres = !heights.empty() && std::isfinite(heights.front())
                                                 ? std::optional<double>(heights.front())
                                                 : std::nullopt;
        QMetaObject::invokeMethod(
            this,
            [this, request, lat, lon, metres] {
                --pointInFlight_;
                if (request == selfRequest_) {
                    emit selfElevation(lat, lon, metres);
                }
            },
            Qt::QueuedConnection);
    });
}

void GlobeView::readPointElevation(double lat, double lon) {
    const int request = ++pointRequest_;
    ++pointInFlight_;  // until its height is shown or dropped, on this thread
    const map::MapFacade* facade = &engine();
    profileWorker_.start([this, facade, request, lat, lon] {
        const std::vector<double> heights =
            facade->elevationsAt({map::GeoPoint{lat, lon, std::nullopt}}, kProfileFinestM);
        const std::optional<double> metres = !heights.empty() && std::isfinite(heights.front())
                                                 ? std::optional<double>(heights.front())
                                                 : std::nullopt;
        QMetaObject::invokeMethod(
            this,
            [this, request, lat, lon, metres] {
                --pointInFlight_;
                if (request != pointRequest_) {
                    return;  // a later point took its place
                }
                emit pointElevation(lat, lon, metres);
            },
            Qt::QueuedConnection);
    });
}

void GlobeView::mousePressEvent(QMouseEvent* e) {
    pressAt_ = e->position().toPoint();
    measureJustSettled_ = false;
    if (interaction_ && interaction_->capturesDrag() && e->button() == Qt::LeftButton) {
        dragging_ = true;
        return;
    }
    EngineView::mousePressEvent(e);
}

void GlobeView::mouseReleaseEvent(QMouseEvent* e) {
    if (dragging_ && e->button() == Qt::LeftButton) {
        dragging_ = false;
        if (band_ != nullptr) {
            band_->hide();
        }
        if (interaction_) {
            if ((e->position().toPoint() - pressAt_).manhattanLength() > kClickSlopPx) {
                interaction_->drag(QPointF(pressAt_), e->position(), true, e->modifiers());
                refreshInteraction();
                return;
            }
            if (const auto ground = engine().screenToGround(e->position().x(), e->position().y())) {
                interaction_->click(*ground, e->position(), e->modifiers());
                refreshInteraction();
            }
        }
        return;
    }
    EngineView::mouseReleaseEvent(e);
    // A right click without a drag opens the map menu.
    if (e->button() == Qt::RightButton && (e->position().toPoint() - pressAt_).manhattanLength() <= kClickSlopPx) {
        if (interaction_) {
            if (const auto ground = engine().screenToGround(e->position().x(), e->position().y());
                ground && interaction_->contextClick(*ground)) {
                refreshInteraction();
                return;
            }
        }
        if (armedTool() == MapTool::Pan) {
            if (const auto ground = engine().screenToGround(e->position().x(), e->position().y())) {
                emit contextRequested(ground->lat, ground->lon, e->globalPosition().toPoint());
            }
        }
        return;
    }
    if (std::exchange(swallowRelease_, false) || e->button() != Qt::LeftButton ||
        (e->position().toPoint() - pressAt_).manhattanLength() > kClickSlopPx) {
        return;
    }
    if (interaction_) {
        const auto ground = engine().screenToGround(e->position().x(), e->position().y());
        if (!ground) {
            emit message(QStringLiteral("That was sky — click the ground."));
            return;
        }
        interaction_->click(*ground, e->position(), e->modifiers());
        refreshInteraction();
        return;
    }
    if (measure_.armed()) {
        addMeasurePoint(e->position().x(), e->position().y());
        return;
    }
    if (pointInfoArmed_) {
        const auto ground = engine().screenToGround(e->position().x(), e->position().y());
        if (!ground) {
            emit message(QStringLiteral("Point Info: that was sky — click the ground."));
            return;
        }
        inspectPoint(ground->lat, ground->lon);
        return;
    }
    if (!viewshedArmed_) {
        if (const auto ground = engine().screenToGround(e->position().x(), e->position().y())) {
            emit mapClicked(ground->lat, ground->lon, e->globalPosition().toPoint());
        }
        return;
    }
    const auto ground = engine().screenToGround(e->position().x(), e->position().y());
    if (!ground) {
        emit message(QStringLiteral("Viewshed: that was sky — click the ground."));
        return;
    }
    viewshedArmed_ = false;
    setCursor(Qt::CrossCursor);
    refreshToolState();
    computeViewshed(ground->lat, ground->lon);
}

void GlobeView::computeViewshed(double lat, double lon) {
    const int request = ++viewshedRequest_;
    ++viewshedInFlight_;  // until its result is on the map or dropped, on this thread
    const ViewshedSettings settings = viewshed_;

    // The sampled box.
    const double cosLat = std::max(0.01, std::cos(lat * std::numbers::pi / 180.0));
    const double dLat = settings.radiusM / 111320.0;
    const double dLon = settings.radiusM / (111320.0 * cosLat);
    const double north = lat + dLat;
    const double south = lat - dLat;
    const double west = lon - dLon;
    const double east = lon + dLon;
    const double cellEastM = (east - west) * 111320.0 * cosLat / (kViewshedGrid - 1);
    const double cellNorthM = (north - south) * 111320.0 / (kViewshedGrid - 1);

    // The image reaches half a cell past the sampled box.
    const double halfCellLat = (north - south) / (kViewshedGrid - 1) / 2.0;
    const double halfCellLon = (east - west) / (kViewshedGrid - 1) / 2.0;
    map::RasterOverlay drape;
    drape.south = south - halfCellLat;
    drape.west = west - halfCellLon;
    drape.north = north + halfCellLat;
    drape.east = east + halfCellLon;
    drape.width = kViewshedGrid;
    drape.height = kViewshedGrid;

    const QString where = QStringLiteral("%1°, %2°").arg(lat, 0, 'f', 5).arg(lon, 0, 'f', 5);
    emit message(QStringLiteral("Viewshed: computing from %1…").arg(where));
    emit viewshedSummary(QStringLiteral("Computing from %1…").arg(where));

    const map::MapFacade* facade = &engine();
    viewshedWorker_.start([this, facade, request, where, lat, lon, settings, north, south, west, east, cellEastM,
                           cellNorthM, drape]() mutable {
        constexpr int n = kViewshedGrid;
        constexpr auto side = static_cast<std::size_t>(n);
        const map::ElevationGrid grid =
            facade->elevationGrid(south, west, north, east, n, std::min(cellEastM, cellNorthM));

        terrain::ViewshedOptions options;
        options.cellEastM = cellEastM;
        options.cellNorthM = cellNorthM;
        options.observerHeightM = settings.observerM;
        options.targetHeightM = settings.targetM;
        options.radioMode = settings.radio;
        std::optional<std::vector<std::uint8_t>> mask;
        try {
            mask = terrain::computeViewshed(grid.metres, grid.n, options);
        } catch (const std::invalid_argument&) {
            // A grid of the wrong shape is the engine's failure.
        }

        // Paints the visible ground inside the radius.
        drape.rgba.assign(side * side * 4, 0);
        int visible = 0;
        if (mask) {
            constexpr int c = n >> 1;
            for (int gy = 0; gy < n; ++gy) {
                for (int gx = 0; gx < n; ++gx) {
                    const std::size_t index = static_cast<std::size_t>(gy) * side + static_cast<std::size_t>(gx);
                    const double dist = std::hypot((gx - c) * cellEastM, (gy - c) * cellNorthM);
                    if (dist > settings.radiusM || (*mask)[index] == 0) {
                        continue;
                    }
                    std::copy(kViewshedVisible.begin(), kViewshedVisible.end(),
                              drape.rgba.begin() + static_cast<std::ptrdiff_t>(index * 4));
                    ++visible;
                }
            }
        }
        const double areaKm2 = visible * cellEastM * cellNorthM / 1.0e6;
        const bool ok = mask.has_value();

        QMetaObject::invokeMethod(
            this,
            [this, request, ok, areaKm2, where, lat, lon, settings, drape = std::move(drape)] {
                --viewshedInFlight_;
                if (request != viewshedRequest_) {
                    return;  // superseded by a later click, or cleared
                }
                if (!ok) {
                    emit message(QStringLiteral("Viewshed from %1: no elevation under the observer, so nothing "
                                                "to see from.").arg(where));
                    emit viewshedSummary(QStringLiteral("No elevation under %1, so nothing to see from").arg(where));
                    return;
                }
                engine().setRasterOverlay(drape);
                engine().setViewshedMarks(map::ViewshedMarks{map::GeoPoint{lat, lon, std::nullopt}, settings.radiusM});
                viewshedShown_ = std::make_pair(lat, lon);
                update();
                // The viewshed summary in metric units.
                const QString targets = settings.targetM > 0.0
                                            ? QStringLiteral("targets %1 m up").arg(settings.targetM, 0, 'f', 0)
                                            : QStringLiteral("targets at ground level");
                emit viewshedSummary(QStringLiteral("≈ %1 km² visible within %2 km of %3")
                                         .arg(areaKm2, 0, 'f', 2)
                                         .arg(settings.radiusM / 1000.0, 0, 'f', 0)
                                         .arg(where));
                emit message(QStringLiteral("Viewshed from %1: ≈ %2 km² visible within %3 km — %4, eye height %5 m, "
                                            "%6.")
                                 .arg(where)
                                 .arg(areaKm2, 0, 'f', 3)
                                 .arg(settings.radiusM / 1000.0, 0, 'f', 0)
                                 .arg(settings.radio ? QStringLiteral("radio (4/3 earth)") : QStringLiteral("optical"))
                                 .arg(settings.observerM, 0, 'f', 0)
                                 .arg(targets));
            },
            Qt::QueuedConnection);
    });
}

// -- the measure tools ----------------------------------------------------------------

void GlobeView::startMeasure(geo::MeasureTool tool) {
    // One tool at a time.
    viewshedArmed_ = false;
    pointInfoArmed_ = false;
    ++profileRequest_;  // a profile still reading now lands nowhere
    pendingProfile_.reset();
    measure_ = geo::MeasureSession::start(tool);
    pointer_.reset();
    emit profileCleared();
    setCursor(Qt::CrossCursor);
    // Enter, Backspace and Esc come here.
    setFocusPolicy(Qt::ClickFocus);
    setFocus(Qt::OtherFocusReason);
    refreshMeasure();
}

void GlobeView::measureAlong(geo::MeasureTool tool, const std::vector<map::GeoPoint>& points) {
    viewshedArmed_ = false;
    ++profileRequest_;
    pendingProfile_.reset();
    pointer_.reset();
    geo::MeasureSession session = geo::MeasureSession::start(tool);
    for (const map::GeoPoint& p : points) {
        session = session.tap(geo::LatLng{p.lat, p.lon});
    }
    measure_ = session.finish();  // a bearing has settled itself already
    emit profileCleared();
    refreshMeasure();
    if (tool == geo::MeasureTool::Profile && measure_.settled) {
        if (!elevationLayer_.valid()) {
            // No elevation to read until the context exists.
            pendingProfile_ = points;
            return;
        }
        computeProfile(points);
    }
}

void GlobeView::profileAlong(const std::vector<map::GeoPoint>& points) {
    measureAlong(geo::MeasureTool::Profile, points);
}

void GlobeView::startMeasureFrom(geo::MeasureTool tool, double lat, double lon) {
    startMeasure(tool);
    measure_ = measure_.tap(geo::LatLng{lat, lon});
    refreshMeasure();
}

void GlobeView::finishMeasure() {
    // Refused below the tool's minimum.
    if (!measure_.canFinish()) {
        return;
    }
    measure_ = measure_.finish();
    pointer_.reset();
    if (!viewshedArmed_) {
        setCursor(Qt::CrossCursor);
    }
    refreshMeasure();
    if (measure_.tool == geo::MeasureTool::Profile) {
        std::vector<map::GeoPoint> line;
        line.reserve(measure_.points.size());
        for (const geo::LatLng& p : measure_.points) {
            line.push_back(map::GeoPoint{p.lat, p.lng, std::nullopt});
        }
        computeProfile(line);
    }
}

void GlobeView::undoMeasure() {
    measure_ = measure_.undo();
    refreshMeasure();
}

void GlobeView::dismissMeasure() {
    ++profileRequest_;  // a profile still reading now lands nowhere
    pendingProfile_.reset();
    const bool wasArmed = measure_.armed();
    measure_ = geo::MeasureSession{};
    pointer_.reset();
    if (wasArmed && !viewshedArmed_) {
        setCursor(Qt::CrossCursor);
    }
    refreshMeasure();
    emit profileCleared();
}

void GlobeView::setMetric(bool on) {
    metric_ = on;
    refreshMeasure();
    refreshFurniture();  // the scale bar, in the same units
}

void GlobeView::mouseMoveEvent(QMouseEvent* e) {
    if (dragging_) {
        if (band_ == nullptr) {
            band_ = new QRubberBand(QRubberBand::Rectangle, this);
        }
        band_->setGeometry(QRect(pressAt_, e->position().toPoint()).normalized());
        band_->show();
        if (interaction_) {
            interaction_->drag(QPointF(pressAt_), e->position(), false, e->modifiers());
        }
        return;
    }
    EngineView::mouseMoveEvent(e);
    if (interaction_) {
        interaction_->hover(engine().screenToGround(e->position().x(), e->position().y()));
        return;
    }
    if (!measure_.armed() || measure_.points.empty()) {
        return;
    }
    // The line runs on to the pointer, so the next leg shows before it is put down.
    const auto ground = engine().screenToGround(e->position().x(), e->position().y());
    pointer_ = ground ? std::optional<geo::LatLng>(geo::LatLng{ground->lat, ground->lon}) : std::nullopt;
    refreshMeasure();
    // The status shows that leg.
    if (pointer_ && (measure_.tool == geo::MeasureTool::Distance || measure_.tool == geo::MeasureTool::Profile)) {
        if (const auto leg = geo::legStatus(measure_.points, *pointer_, metric_)) {
            pill_->setText(QString::fromStdString(*leg));
            placeHud();
        }
    }
}

void GlobeView::mouseDoubleClickEvent(QMouseEvent* e) {
    if (interaction_ && e->button() == Qt::LeftButton) {
        swallowRelease_ = true;
        if (interaction_->showsFinish()) {
            interaction_->finish();
            refreshInteraction();
        }
        return;
    }
    // The first click already placed the last point.
    if (!measure_.armed() && !measureJustSettled_) {
        EngineView::mouseDoubleClickEvent(e);  // the manipulator's fly-in
        return;
    }
    swallowRelease_ = true;
    if (e->button() == Qt::LeftButton && measure_.armed()) {
        finishMeasure();
    }
}

void GlobeView::keyPressEvent(QKeyEvent* e) {
    if (interaction_) {
        if (e->key() == Qt::Key_Escape) {
            putToolAway();
        } else if ((e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) && interaction_->showsFinish()) {
            interaction_->finish();
            refreshInteraction();
        } else if (e->key() == Qt::Key_Backspace && interaction_->canUndo()) {
            interaction_->undo();
            refreshInteraction();
        } else {
            EngineView::keyPressEvent(e);
        }
        return;
    }

    if ((viewshedArmed_ || pointInfoArmed_) && e->key() == Qt::Key_Escape) {
        putToolAway();
        return;
    }
    if (!measure_.armed()) {
        EngineView::keyPressEvent(e);
        return;
    }
    if (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter) {
        finishMeasure();
    } else if (e->key() == Qt::Key_Backspace) {
        undoMeasure();
    } else if (e->key() == Qt::Key_Escape) {
        dismissMeasure();
    } else {
        EngineView::keyPressEvent(e);
    }
}

void GlobeView::addMeasurePoint(double x, double y) {
    const auto ground = engine().screenToGround(x, y);
    if (!ground) {
        emit message(QStringLiteral("Measure: that was sky — click the ground."));
        return;
    }
    measure_ = measure_.tap(geo::LatLng{ground->lat, ground->lon});
    if (!measure_.armed()) {
        // A bearing answers at its second point, by itself.
        measureJustSettled_ = true;
        pointer_.reset();
        if (!viewshedArmed_) {
            setCursor(Qt::CrossCursor);
        }
    }
    refreshMeasure();
}

void GlobeView::refreshMeasure() {
    // On the ground
    std::vector<map::GeoPoint> shape;
    shape.reserve(measure_.points.size() + 2);
    for (const geo::LatLng& p : measure_.points) {
        shape.push_back(map::GeoPoint{p.lat, p.lng, std::nullopt});
    }
    if (measure_.armed() && pointer_ && !shape.empty()) {
        shape.push_back(map::GeoPoint{pointer_->lat, pointer_->lng, std::nullopt});
    }
    if (measure_.tool == geo::MeasureTool::Area && shape.size() >= 3) {
        engine().setMeasureArea(shape);
        shape.push_back(shape.front());  // and its edges closed back to the start
    } else {
        engine().setMeasureArea(std::nullopt);
    }
    engine().setMeasureLine(shape.size() >= 2 ? std::optional<std::vector<map::GeoPoint>>(shape) : std::nullopt);

    // The measured result and the next step.
    const auto readout = measure_.readout(metric_);
    card_->showText(readout ? QString::fromStdString(*readout) : QString());
    refreshToolState();
    update();
}

void GlobeView::placeHud() {
    // The readout sits at the top center.
    constexpr int kTop = 0;
    constexpr int kGap = 6;
    if (pill_ == nullptr || card_ == nullptr) {
        return;
    }
    int y = kTop;
    if (!pill_->isHidden()) {
        pill_->adjustSize();
        pill_->move(std::max(0, (width() - pill_->width()) / 2), y);
        pill_->raise();
        y += pill_->height() + kGap;
    }
    if (!card_->isHidden()) {
        card_->adjustSize();
        card_->move(std::max(0, (width() - card_->width()) / 2), y);
        card_->raise();
    }
}

void GlobeView::computeProfile(const std::vector<map::GeoPoint>& points) {
    const int request = ++profileRequest_;
    const QString name = QString::fromLatin1(kMeasuredLine);
    emit profileStarted(name);

    // The walk is core/geo's port of _showElevationProfile's sampling pass.
    std::vector<geo::LatLng> path;
    path.reserve(points.size());
    for (const map::GeoPoint& p : points) {
        path.push_back(geo::LatLng{p.lat, p.lon});
    }
    std::optional<std::vector<geo::PathSample>> walk = geo::resampleByDistance(path, terrain::kDefaultProfileSamples);
    if (!walk) {
        emit profileFailed(name, QStringLiteral("Too short for a profile — it has no length."));
        return;
    }
    const double resolutionM =
        std::clamp(walk->back().distanceM / terrain::kDefaultProfileSamples, kProfileFinestM, kProfileCoarsestM);

    ++profileInFlight_;  // until its result is shown or dropped, on this thread
    const map::MapFacade* facade = &engine();
    profileWorker_.start([this, facade, request, name, samples = std::move(*walk), resolutionM] {
        std::vector<map::GeoPoint> where;
        where.reserve(samples.size());
        for (const geo::PathSample& s : samples) {
            where.push_back(map::GeoPoint{s.lat, s.lng, std::nullopt});
        }
        const std::vector<double> heights = facade->elevationsAt(where, resolutionM);

        // Every sample keeps its distance.
        std::vector<terrain::ProfilePoint> readings;
        readings.reserve(samples.size());
        for (std::size_t i = 0; i < samples.size(); ++i) {
            readings.push_back(terrain::ProfilePoint{
                samples[i].distanceM, i < heights.size() ? heights[i] : std::numeric_limits<double>::quiet_NaN()});
        }
        std::optional<terrain::ProfileSummary> summary = terrain::summariseProfile(readings);

        QMetaObject::invokeMethod(
            this,
            [this, request, name, summary = std::move(summary)] {
                --profileInFlight_;
                if (request != profileRequest_) {
                    return;  // superseded by a later line, or cleared
                }
                if (!summary) {
                    emit profileFailed(name, QStringLiteral("No elevation data covers this line, or the terrain "
                                                            "source could not be reached."));
                    return;
                }
                emit profileReady(name, *summary);
            },
            Qt::QueuedConnection);
    });
}

}  // namespace sa::app
