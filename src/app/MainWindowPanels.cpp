// MainWindow's panes and what they drive.

#include <map>
#include <QCoreApplication>
#include <QPointer>
#include <QThreadPool>
#include <QAction>
#include <QApplication>
#include <QClipboard>
#include <QActionGroup>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFileDialog>
#include <QLineEdit>
#include <QHBoxLayout>
#include <QFileInfo>
#include <QFormLayout>
#include <QLabel>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QTimeZone>
#include <QTimer>
#include <QUrl>
#include <QUuid>
#include <QWidgetAction>

#include <array>
#include <cmath>
#include <functional>
#include <memory>

#include "GnssAutoSearch.h"
#include "GnssLink.h"
#include "Product.h"
#include "LayersPanel.h"
#include "MainWindow.h"
#include "MapItems.h"
#include "ReceiverPanel.h"
#include "CoordinateStrip.h"
#include "ShellSettings.h"
#include "Theme.h"
#ifdef SA_HAS_ENGINE
#include "GisLayerList.h"
#include "WeatherFeed.h"
#include "sa/geo/Measure.h"
#include "sa/geo/Utm.h"
#include "GisWorkbench.h"
#include "GlobeView.h"
#include "PointInfoPane.h"
#include "ViewshedPane.h"
#include "DownloadAreaPane.h"
#include "TeamPane.h"
#include "OverlayItems.h"
#include "Alerts.h"
#include "UasPane.h"
#include "UasVideo.h"
#include "FederalOverlays.h"
#include "AddressOverlays.h"
#include "PlaceNames.h"
#include "CountyOverlays.h"
#include "MapData.h"
#include "GisDocument.h"
#include "GisInteractions.h"
#else
#include "MapCanvas.h"
#endif
#include "sa/basemaps/FederalLayers.h"
#include "sa/geo/CoordParse.h"
#include "sa/geo/Utm.h"
#include "sa/nmea/Nmea.h"

namespace sa::app {
namespace {

QString overlayIcon(const QString& key) {
    static const std::map<QString, QString> icons{
        {QStringLiteral("usfsTrails"), QStringLiteral("hiking")},
        {QStringLiteral("tnmTrails"), QStringLiteral("route")},
        {QStringLiteral("usfsMvum"), QStringLiteral("directions_car")},
        {QStringLiteral("usfsRecSites"), QStringLiteral("camping")},
        {QStringLiteral("usfsRoads"), QStringLiteral("add_road")},
        {QStringLiteral("tnmRoads"), QStringLiteral("road")},
        {QStringLiteral("tnmWilderness"), QStringLiteral("forest")},
        {QStringLiteral("tnmForests"), QStringLiteral("park")},
        {QStringLiteral("tnmRefuges"), QStringLiteral("pets")},
        {QStringLiteral("usgsWatersheds"), QStringLiteral("water")},
        {QStringLiteral("femaFlood"), QStringLiteral("flood")},
        {QStringLiteral("nwiWetlands"), QStringLiteral("grass")},
        {QStringLiteral("tnmEmergency"), QStringLiteral("emergency")},
        {QStringLiteral("gnisNames"), QStringLiteral("label")},
        {QStringLiteral("blmPlss"), QStringLiteral("grid_4x4")},
        {QStringLiteral("usfsOwnership"), QStringLiteral("fence")},
        {QStringLiteral("usgsHydroCached"), QStringLiteral("waves")},
        {QStringLiteral("usgs3depTint"), QStringLiteral("gradient")},
        {QStringLiteral("usgsQuadIndex"), QStringLiteral("grid_view")},
        {QStringLiteral("usgsShadedRelief"), QStringLiteral("landscape")},
    };
    const auto it = icons.find(key);
    return it == icons.end() ? QStringLiteral("layers") : it->second;
}


#ifdef SA_HAS_ENGINE
void rememberArchive(QLatin1StringView key, const QString& path) {
    QSettings s;
    QStringList paths = s.value(key).toStringList();
    if (!paths.contains(path)) {
        paths << path;
        s.setValue(key, paths);
    }
}

void forgetArchive(const QString& path) {
    QSettings s;
    for (const QLatin1StringView key : {keys::kMapArchives, keys::kTerrainArchives, keys::kTilesets}) {
        QStringList paths = s.value(key).toStringList();
        if (paths.removeAll(path) > 0) {
            s.setValue(key, paths);
        }
    }
}

// An archive picked in the file dialog, which opens where the last one was.
QString pickArchive(QWidget* parent, const QString& title) {
    QSettings s;
    const QString path = QFileDialog::getOpenFileName(parent, title, s.value(keys::kArchiveDir).toString(),
                                                      QStringLiteral("Tile archives (*.pmtiles *.mbtiles)"));
    if (!path.isEmpty()) {
        s.setValue(keys::kArchiveDir, QFileInfo(path).absolutePath());
    }
    return path;
}

QString archiveId(const QString& path) { return QStringLiteral("archive:") + path; }

// Picks the area inside a shape already on the map, for Download Area's Map Select.
class PickAreaInteraction : public MapInteraction {
public:
    PickAreaInteraction(GisDocument* document, GlobeView* globe, std::function<void(const AreaOutline&)> done)
        : document_(document), globe_(globe), done_(std::move(done)) {}

    QString prompt() const override {
        return missed_ ? QStringLiteral("That is not an area. Click inside a shape such as a polygon, rectangle or "
                                        "circle  ·  Esc to stop")
                       : QStringLiteral("Map Select: click a shape to save the area inside it  ·  Esc to stop");
    }

    void click(const map::GeoPoint& at, const QPointF&, Qt::KeyboardModifiers) override {
        for (const Hit& hit : hitTest(document_, globe_, at, 6.0, false)) {
            const GisLayer* layer = document_->layer(hit.layer);
            if (layer == nullptr || hit.feature >= layer->data.features.size()) {
                continue;
            }
            const gis::Geometry& g = layer->data.features[hit.feature].geometry;
            if (g.type != gis::GeomType::Polygon || g.polygons.empty() || g.polygons.front().empty() ||
                g.polygons.front().front().size() < 3) {
                continue;
            }
            AreaOutline outline;
            for (const gis::Coord& c : g.polygons.front().front()) {
                outline.push_back({c.lon, c.lat});
            }
            ended_ = true;
            done_(outline);
            return;
        }
        missed_ = true;
    }

    bool finished() const override { return ended_; }

private:
    GisDocument* document_;
    GlobeView* globe_;
    std::function<void(const AreaOutline&)> done_;
    bool missed_ = false;
    bool ended_ = false;
};
#endif

}  // namespace

// -- the Contents pane --------------------------------------------------------------

QWidget* MainWindow::buildLayersPanel() {
    layers_ = new LayersPanel;
    connect(layers_, &LayersPanel::basemapChosen, canvas_, &MapViewport::setBasemap);

    // The basemap comes first.
#ifdef SA_HAS_ENGINE
    layers_->addGroup(QStringLiteral("Items"));
    overlayItems_ = new OverlayItems(gis_->document());
    layers_->addWidget(overlayItems_);
    layers_->addGroup(QStringLiteral("Basemap"), actOpenMapArchive_);
    layers_->addBasemapPicker(basemapMenu_);
    layers_->addGroup(QStringLiteral("Layers"), gis_->actAddData);
    layers_->addWidget(gis_->layerList());
#endif
    layers_->addGroup(QStringLiteral("Overlays"));
    layers_->addLayer(QStringLiteral("Lat/Lon graticule"), actGraticule_, QStringLiteral("Ctrl+G"), QStringLiteral("grid_on"));
    layers_->addLayer(QStringLiteral("UTM / MGRS grid"), actUtmGrid_, QStringLiteral("Ctrl+U"), QStringLiteral("grid_4x4"));
#ifdef SA_HAS_ENGINE
    addPlaceOverlays();
    layers_->addGroup(QStringLiteral("Boundaries"));
    counties_ = new CountyOverlays(gis_, canvas_, this);
    connect(canvas_, &GlobeView::viewChanged, counties_, &CountyOverlays::viewChanged);
    connect(counties_, &CountyOverlays::message, this, [this](const QString& line) { log(line); });
    {
        auto* action = new QAction(QStringLiteral("County / Provincial lines"), this);
        action->setCheckable(true);
        poiActions_[QString::fromLatin1(CountyOverlays::kKey)] = action;
        connect(action, &QAction::toggled, this, [this](bool checked) {
            remember(QStringLiteral("boundaries/counties"), checked);
            counties_->setEnabled(checked);
        });
        layers_->addLayer(QStringLiteral("County / Provincial lines"), action,
                          QStringLiteral("US county and Canadian province boundaries, from US Census TIGER and Natural Earth — offline"),
                          QStringLiteral("border_outer"));
        const bool remembered = QSettings().value(QStringLiteral("boundaries/counties"), false).toBool();
        QTimer::singleShot(0, this, [action, remembered, this] {
            if (remembered && remembering_) {
                action->setChecked(true);
            }
        });
    }

    {
        QSettings settings;
        for (const basemaps::MergedLayer& merged : basemaps::mergedLayers()) {
            const QString from = QString::fromLatin1(merged.from.data(), static_cast<int>(merged.from.size()));
            if (!settings.contains(from)) {
                continue;
            }
            const bool was = settings.value(from).toBool();
            settings.remove(from);
            const QString to = QString::fromLatin1(merged.to.data(), static_cast<int>(merged.to.size()));
            if (was && !settings.value(to, false).toBool()) {
                settings.setValue(to, true);
            }
        }
    }

    federal_ = new FederalOverlays(canvas_, this);
    connect(federal_, &FederalOverlays::message, this, [this](const QString& line) { log(line); });
    connect(federal_, &FederalOverlays::attributionsChanged, this,
            [this] { refreshExtraCredits(); });
    QString federalGroup;
    for (const basemaps::FederalLayer& layer : basemaps::federalLayers()) {
        const QString group = QString::fromUtf8(layer.group.data(), static_cast<int>(layer.group.size()));
        if (group != federalGroup) {
            layers_->addGroup(group);
            federalGroup = group;
        }
        const QString key = QString::fromUtf8(layer.key.data(), static_cast<int>(layer.key.size()));
        const QString label = QString::fromUtf8(layer.label.data(), static_cast<int>(layer.label.size()));
        auto* action = new QAction(QString(label).replace(QLatin1Char('&'), QStringLiteral("&&")), this);
        action->setCheckable(true);
        poiActions_[key] = action;
        connect(action, &QAction::toggled, this, [this, key](bool checked) {
            remember(QStringLiteral("federal/") + key, checked);
            federal_->setEnabled(key, checked);
        });
        layers_->addLayer(QString(label).replace(QLatin1Char('&'), QStringLiteral("&&")), action,
                          QString::fromUtf8(layer.tooltip.data(), static_cast<int>(layer.tooltip.size())), overlayIcon(key));
        const bool remembered = QSettings().value(QStringLiteral("federal/") + key, false).toBool();
        QTimer::singleShot(0, this, [action, remembered, this] {
            if (remembered && remembering_) {
                action->setChecked(true);
            }
        });
    }

    layers_->addGroup(QStringLiteral("Addresses"));
    addresses_ = new AddressOverlays(gis_, canvas_, this);
    connect(canvas_, &GlobeView::viewChanged, addresses_, &AddressOverlays::viewChanged);
    connect(addresses_, &AddressOverlays::message, this, [this](const QString& line) { log(line); });
    {
        auto* action = new QAction(QStringLiteral("Address points"), this);
        action->setCheckable(true);
        poiActions_[QString::fromLatin1(AddressOverlays::kKey)] = action;
        connect(action, &QAction::toggled, this, [this](bool checked) {
            remember(QStringLiteral("overlays/addresses"), checked);
            addresses_->setEnabled(checked);
            refreshExtraCredits();
        });
        layers_->addLayer(QStringLiteral("Address points"), action,
                          QStringLiteral("Every address as a point from zoom 16; click one for the address. From "
                                         "Overture Maps (OpenStreetMap, the US DOT National Address Database and "
                                         "other open sources) — online"),
                          QStringLiteral("home_pin"));
        const bool remembered = QSettings().value(QStringLiteral("overlays/addresses"), false).toBool();
        QTimer::singleShot(0, this, [action, remembered, this] {
            if (remembered && remembering_) {
                action->setChecked(true);
            }
        });
    }

    layers_->addGroup(QStringLiteral("3D features"));
    layers_->addLayer(QStringLiteral("Buildings"), actBuildings_,
                      QStringLiteral("OpenFreeMap's buildings at their heights, within 5 km of the camera"),
                      QStringLiteral("apartment"));

    // The two shadings with their opacity sliders.
    layers_->addGroup(QStringLiteral("Terrain analysis"));
    const auto opacity = [this](QAction* action, QLatin1StringView key, void (GlobeView::*apply)(double)) {
        const int initial = qRound(QSettings().value(key, GlobeView::kDefaultSlopeOpacity).toDouble() * 100.0);
        layers_->addOpacity(action, initial, [this, key, apply](int percent) {
            remember(QString(key), percent / 100.0);
            (canvas_->*apply)(percent / 100.0);
        });
    };
    layers_->addLayer(QStringLiteral("Slope angle"), actSlopeAngle_,
                      QStringLiteral("How steep the ground is, on the avalanche ramp"), QStringLiteral("change_history"));
    opacity(actSlopeAngle_, keys::kSlopeAngleOpacity, &GlobeView::setSlopeAngleOpacity);
    layers_->addLayer(QStringLiteral("Slope aspect"), actSlopeAspect_, QStringLiteral("Which way the ground faces"),
                      QStringLiteral("explore"));
    opacity(actSlopeAspect_, keys::kSlopeAspectOpacity, &GlobeView::setSlopeAspectOpacity);
    layers_->addLayer(QStringLiteral("Sun && shade"), actSunShade_,
                      QStringLiteral("Where the sun falls and where the terrain shades it, at a time you choose"),
                      QStringLiteral("sunny"));
    layers_->addOpacity(actSunShade_, qRound(QSettings().value(keys::kSunShadeOpacity, 0.55).toDouble() * 100.0),
                        [this](int percent) {
                            remember(QString(keys::kSunShadeOpacity), percent / 100.0);
                            canvas_->setSunShadeOpacity(percent / 100.0);
                        });
    {
        QWidget* controls = sunShadeControls();
        controls->setVisible(actSunShade_->isChecked());
        connect(actSunShade_, &QAction::toggled, controls, &QWidget::setVisible);
        layers_->addWidget(controls);
    }
    layers_->addLayer(QStringLiteral("Custom terrain coloring"), actTerrainBands_,
                      QStringLiteral("Your own color bands by elevation, slope or aspect"), QStringLiteral("gradient"));
    layers_->addOpacity(actTerrainBands_,
                        qRound(QSettings().value(keys::kTerrainBandsOpacity, 0.6).toDouble() * 100.0),
                        [this](int percent) {
                            remember(QString(keys::kTerrainBandsOpacity), percent / 100.0);
                            canvas_->setTerrainBandsOpacity(percent / 100.0);
                        });
    {
        QWidget* controls = terrainBandControls();
        controls->setVisible(actTerrainBands_->isChecked());
        connect(actTerrainBands_, &QAction::toggled, controls, &QWidget::setVisible);
        layers_->addWidget(controls);
    }

    layers_->addGroup(QStringLiteral("Elevation"), actOpenTerrainArchive_);
    layers_->addElevationSource(QStringLiteral("Mapterhorn"), QStringLiteral("Online  ·  global terrain"));
    layers_->addGroup(QStringLiteral("3D Tiles"), actAddTileset_);
    layers_->addTilesetList();
    layers_->addGroup(QStringLiteral("Scene"));
    layers_->addLayer(QStringLiteral("Sky"), actSky_, QStringLiteral("An atmosphere, the sun and the stars over a tilted view"), QStringLiteral("partly_cloudy_day"));
    connect(layers_, &LayersPanel::archiveRemoveRequested, this, &MainWindow::removeArchive);
#else
    layers_->addGroup(QStringLiteral("Basemap"));
    layers_->addBasemapPicker(basemapMenu_);
#endif
    return layers_;
}

#ifdef SA_HAS_ENGINE
void MainWindow::addPlaceOverlays() {
    auto* names = new PlaceNames(canvas_);
    placeNames_ = names;
    connect(canvas_, &GlobeView::viewChanged, names, &PlaceNames::viewChanged);
    connect(names, &PlaceNames::message, this, [this](const QString& line) { log(line); });
    mapData_ = new MapData(this);
    connect(mapData_, &MapData::message, this, [this](const QString& line) { log(line); });
    connect(mapData_, &MapData::updated, this, [this, names](const QString& file) {
        if (file == QLatin1String("overlays.pmtiles")) {
            names->reset();
            return;
        }
        counties_->reset();
        if (const auto it = poiActions_.find(QString::fromLatin1(CountyOverlays::kKey)); it != poiActions_.end() && it->second->isChecked()) {
            counties_->setEnabled(true);
        }
    });
    const auto add = [this](const QString& label, const QString& key, const QString& tip, const QString& icon, auto apply) {
        auto* action = new QAction(label, this);
        action->setCheckable(true);
        connect(mapData_, &MapData::updated, this, [action, apply](const QString& file) {
            if (file == QLatin1String("overlays.pmtiles") && action->isChecked()) {
                apply(false);
                apply(true);
            }
        });
        connect(action, &QAction::toggled, this, [this, key, apply](bool on) {
            remember(key, on);
            apply(on);
            refreshExtraCredits();
        });
        layers_->addLayer(label, action, tip, icon);
        // These are on until the user turns them off.
        const bool on = !remembering_ || QSettings().value(key, true).toBool();
        QTimer::singleShot(0, this, [action, on] { action->setChecked(on); });
    };
    add(QStringLiteral("Country/State Borders"), QStringLiteral("overlays/borders"),
        QStringLiteral("Country, state and province borders worldwide, from OpenStreetMap — offline"),
        QStringLiteral("border_outer"), [this](bool on) { showBorders(on); });
    add(QStringLiteral("Country/State Names"), QStringLiteral("overlays/regionNames"),
        QStringLiteral("Country, state and province names worldwide in English, from OpenStreetMap — offline"),
        QStringLiteral("label"), [names](bool on) { names->showRegions(on); });
    add(QStringLiteral("City Names"), QStringLiteral("overlays/cityNames"),
        QStringLiteral("City and town names worldwide in English, from OpenStreetMap — offline"), QStringLiteral("location_city"),
        [names](bool on) { names->showCities(on); });
}

void MainWindow::showBorders(bool on) {
    if (!on) {
        canvas_->engine().removeLayer(map::LayerHandle{borders_});
        borders_ = 0;
        canvas_->update();
        return;
    }
    const QString path = PlaceNames::dataPath();
    map::LayerOptions options;
    options.styleJson = R"({"version":8,"sources":{"b":{"type":"vector","tiles":[]}},"layers":[
{"id":"state-edge","type":"line","source":"b","source-layer":"borders","filter":["==","level",4],"minzoom":3,"paint":{"line-color":"#000000","line-opacity":0.55,"line-width":["interpolate",["linear"],["zoom"],3,2.6,8,5.0]}},
{"id":"state","type":"line","source":"b","source-layer":"borders","filter":["==","level",4],"minzoom":3,"paint":{"line-color":"#FFFFFF","line-opacity":0.85,"line-width":["interpolate",["linear"],["zoom"],3,1.3,8,2.6]}},
{"id":"country-edge","type":"line","source":"b","source-layer":"borders","filter":["==","level",2],"paint":{"line-color":"#000000","line-opacity":0.7,"line-width":["interpolate",["linear"],["zoom"],0,4.0,8,7.0]}},
{"id":"country","type":"line","source":"b","source-layer":"borders","filter":["==","level",2],"paint":{"line-color":"#FFD84D","line-width":["interpolate",["linear"],["zoom"],0,2.2,8,4.0]}}]})";
    borders_ = canvas_->engine().addLayer(map::LayerKind::VectorBasemap, "Country/State Borders", path.toStdString(), options).id;
    canvas_->update();
}
#endif

// -- offline archives ---------------------------------------------------------------

bool MainWindow::openMapArchive([[maybe_unused]] const QString& path) {
#ifdef SA_HAS_ENGINE
    const auto archive = canvas_->openMapArchive(path);
    if (!archive) {
        return false;  // the globe said why
    }
    addArchiveRow(path, archive->id, archive->label, archive->detail);
    return true;
#else
    notify(QStringLiteral("Offline archives are drawn by the terrain engine, which this build does not have."));
    return false;
#endif
}

bool MainWindow::openTerrainArchive([[maybe_unused]] const QString& path) {
#ifdef SA_HAS_ENGINE
    const auto archive = canvas_->openTerrainArchive(path);
    if (!archive) {
        return false;
    }
    addArchiveRow(path, QString(), archive->label, archive->detail);
    log(QStringLiteral("Terrain archive: %1  (%2) — its heights win wherever it has tiles")
            .arg(archive->label, archive->detail));
    return true;
#else
    notify(QStringLiteral("Offline archives are drawn by the terrain engine, which this build does not have."));
    return false;
#endif
}

bool MainWindow::addTileset([[maybe_unused]] const QString& uri, [[maybe_unused]] const QString& token) {
#ifdef SA_HAS_ENGINE
    const auto label = canvas_->addTileset(uri, token);
    if (!label) {
        return false;
    }
    layers_->addTileset(uri, *label);
    log(QStringLiteral("3D Tiles: %1").arg(*label));
    return true;
#else
    notify(QStringLiteral("3D Tiles are drawn by the terrain engine, which this build does not have."));
    return false;
#endif
}

void MainWindow::onAddTileset() {
#ifdef SA_HAS_ENGINE
    QDialog dialog(this);
    dialog.setWindowTitle(QStringLiteral("Add 3D Tiles"));
    auto* form = new QFormLayout(&dialog);
    auto* source = new QLineEdit(&dialog);
    source->setPlaceholderText(QStringLiteral("https://…/tileset.json, a local tileset.json, or ion:<asset id>"));
    source->setMinimumWidth(360);
    auto* browse = new QPushButton(QStringLiteral("Browse…"), &dialog);
    connect(browse, &QPushButton::clicked, &dialog, [this, source] {
        const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Choose a tileset"),
                                                          QSettings().value(keys::kArchiveDir).toString(),
                                                          QStringLiteral("3D Tiles (*.json)"));
        if (!path.isEmpty()) {
            source->setText(path);
        }
    });
    auto* sourceRow = new QHBoxLayout;
    sourceRow->addWidget(source, 1);
    sourceRow->addWidget(browse);
    form->addRow(QStringLiteral("Tileset"), sourceRow);
    auto* token = new QLineEdit(&dialog);
    token->setEchoMode(QLineEdit::Password);
    token->setPlaceholderText(QStringLiteral("Only for tilesets that need one, such as Cesium ion"));
    form->addRow(QStringLiteral("Access token"), token);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel, &dialog);
    connect(buttons, &QDialogButtonBox::accepted, &dialog, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dialog, &QDialog::reject);
    form->addRow(buttons);
    if (dialog.exec() != QDialog::Accepted || source->text().trimmed().isEmpty()) {
        return;
    }
    const QString uri = source->text().trimmed();
    if (addTileset(uri, token->text())) {
        rememberArchive(keys::kTilesets, uri);
        if (!token->text().isEmpty()) {
            QSettings s;
            QVariantMap tokens = s.value(keys::kTilesetTokens).toMap();
            tokens.insert(uri, token->text());
            s.setValue(keys::kTilesetTokens, tokens);
        }
    }
#endif
}

void MainWindow::onOpenMapArchive() {
#ifdef SA_HAS_ENGINE
    const QString path = pickArchive(this, QStringLiteral("Open Offline Map"));
    if (!path.isEmpty() && openMapArchive(path)) {
        rememberArchive(keys::kMapArchives, path);
    }
#endif
}

void MainWindow::onOpenTerrainArchive() {
#ifdef SA_HAS_ENGINE
    const QString path = pickArchive(this, QStringLiteral("Open Terrain Archive"));
    if (!path.isEmpty() && openTerrainArchive(path)) {
        rememberArchive(keys::kTerrainArchives, path);
    }
#endif
}

void MainWindow::removeArchive([[maybe_unused]] const QString& path) {
#ifdef SA_HAS_ENGINE
    canvas_->closeArchive(path);  // a map archive on screen gives way to the default first
    forgetArchive(path);
    bool anyLeft = false;
    for (QAction* a : basemapGroup_->actions()) {
        const QString id = a->data().toString();
        if (id == archiveId(path)) {
            basemapGroup_->removeAction(a);
            basemapMenu_->removeAction(a);
            a->deleteLater();
        } else if (id.startsWith(QLatin1String("archive:"))) {
            anyLeft = true;
        }
    }
    if (!anyLeft && offlineHeading_ != nullptr) {
        basemapMenu_->removeAction(offlineHeading_);
        offlineHeading_->deleteLater();
        offlineHeading_ = nullptr;
    }
    layers_->removeArchive(path);
    notify(QStringLiteral("Removed from the list: %1 — the file itself is untouched")
               .arg(QDir::toNativeSeparators(path)));
#endif
}

void MainWindow::restoreArchives() {
#ifdef SA_HAS_ENGINE
    QSettings s;
    // Terrain opens first so the archives take precedence.
    for (const QString& path : s.value(keys::kTerrainArchives).toStringList()) {
        if (!QFileInfo::exists(path)) {
            log(QStringLiteral("Terrain archive not found, skipped: %1").arg(QDir::toNativeSeparators(path)));
            continue;
        }
        openTerrainArchive(path);
    }
    for (const QString& path : s.value(keys::kMapArchives).toStringList()) {
        if (!QFileInfo::exists(path)) {
            log(QStringLiteral("Offline map not found, skipped: %1").arg(QDir::toNativeSeparators(path)));
            continue;
        }
        if (const auto archive = canvas_->openMapArchive(path, false)) {
            addArchiveRow(path, archive->id, archive->label, archive->detail);
        }
    }
    const QVariantMap tokens = s.value(keys::kTilesetTokens).toMap();
    for (const QString& uri : s.value(keys::kTilesets).toStringList()) {
        addTileset(uri, tokens.value(uri).toString());
    }
#endif
}

void MainWindow::addArchiveRow([[maybe_unused]] const QString& path, [[maybe_unused]] const QString& basemapId,
                               [[maybe_unused]] const QString& label, [[maybe_unused]] const QString& detail) {
#ifdef SA_HAS_ENGINE
    layers_->addArchive(path, basemapId, label, detail);
    if (basemapId.isEmpty()) {
        return;  // terrain is not a basemap
    }
    for (QAction* a : basemapGroup_->actions()) {
        if (a->data().toString() == basemapId) {
            return;  // listed already
        }
    }
    addBasemapItem(basemapId, label);
#endif
}

// -- the Viewshed pane ----------------------------------------------------------------

QWidget* MainWindow::buildViewshedPane() {
#ifdef SA_HAS_ENGINE
    viewshedPane_ = new ViewshedPane(actViewshed_, actClearViewshed_);
    viewshedPane_->setSettings(canvas_->viewshedSettings());
    connect(viewshedPane_, &ViewshedPane::settingsChanged, this, [this](const GlobeView::ViewshedSettings& next) {
        remember(QStringLiteral("viewshed/radiusM"), next.radiusM);
        remember(QStringLiteral("viewshed/observerM"), next.observerM);
        remember(QStringLiteral("viewshed/targetM"), next.targetM);
        remember(QStringLiteral("viewshed/radio"), next.radio);
        canvas_->setViewshedSettings(next);
    });
    connect(canvas_, &GlobeView::viewshedSummary, viewshedPane_, &ViewshedPane::setSummary);
    return viewshedPane_;
#else
    return nullptr;
#endif
}

QWidget* MainWindow::buildDownloadPane() {
#ifdef SA_HAS_ENGINE
    DownloadAreaHooks hooks;
    hooks.viewBox = [this]() -> std::optional<GlobeView::GroundBox> {
        const double mpp = canvas_->metresPerPixel();
        const double lat = canvas_->centreLat();
        const double lon = canvas_->centreLon();
        if (!(mpp > 0.0)) {
            return std::nullopt;
        }
        const double halfLat = std::min(mpp * canvas_->height() / 2.0 / 111320.0, 3.0);
        const double halfLon = std::min(mpp * canvas_->width() / 2.0 /
                                            (111320.0 * std::max(std::cos(lat * 3.14159265358979 / 180.0), 0.05)),
                                        3.0);
        return GlobeView::GroundBox{std::max(lat - halfLat, -85.0), lon - halfLon, std::min(lat + halfLat, 85.0),
                                    lon + halfLon};
    };
    hooks.pickArea = [this](AreaTool tool, std::function<void(const AreaOutline&)> done) {
        const auto finish = [this, done](const AreaOutline& outline) {
            done(outline);
            QTimer::singleShot(0, this, [this] { canvas_->setInteraction(nullptr); });
        };
        if (tool == AreaTool::MapSelect) {
            canvas_->setInteraction(std::make_shared<PickAreaInteraction>(gis_->document(), canvas_, finish));
            return;
        }
        const DrawKind kind = tool == AreaTool::Rectangle  ? DrawKind::Rectangle
                              : tool == AreaTool::FreeForm ? DrawKind::Polygon
                                                           : DrawKind::FreehandArea;
        auto draw = std::make_shared<DrawInteraction>(canvas_, kind, [finish](DrawKind, gis::Geometry g, double) {
            AreaOutline outline;
            if (!g.polygons.empty() && !g.polygons.front().empty()) {
                for (const gis::Coord& c : g.polygons.front().front()) {
                    outline.push_back({c.lon, c.lat});
                }
            }
            finish(outline);
        });
        draw->setColour(map::Rgba{255, 255, 255, 255});
        canvas_->setInteraction(draw);
    };
    hooks.showArea = [this](const std::optional<GlobeView::GroundBox>& box, const AreaOutline& outline) {
        if (box && outline.size() >= 3) {
            std::vector<map::GeoPoint> points;
            for (const auto& p : outline) {
                points.push_back(map::GeoPoint{p[1], p[0], std::nullopt});
            }
            canvas_->engine().setAreaOutline(points);
        } else if (box) {
            canvas_->engine().setAreaOutline(std::vector<map::GeoPoint>{
                {box->south, box->west, std::nullopt},
                {box->north, box->west, std::nullopt},
                {box->north, box->east, std::nullopt},
                {box->south, box->east, std::nullopt}});
        } else {
            canvas_->engine().setAreaOutline(std::nullopt);
        }
        canvas_->update();
    };
    hooks.basemapId = [this] { return canvas_->basemapId(); };
    hooks.zoom = [this] {
        const double mpp = canvas_->metresPerPixel();
        const double lat = canvas_->centreLat();
        if (!(mpp > 0.0)) {
            return 10;
        }
        return static_cast<int>(std::lround(std::log2(156543.03392 * std::cos(lat * 3.14159265358979 / 180.0) / mpp)));
    };
    hooks.opened = [this](const QString& path, bool terrain) {
        if (terrain ? openTerrainArchive(path) : openMapArchive(path)) {
            rememberArchive(terrain ? keys::kTerrainArchives : keys::kMapArchives, path);
        }
    };
    hooks.log = [this](const QString& line) { log(line); };
    hooks.notify = [this](const QString& line) { notify(line); };
    hooks.addressTiles = [](const GlobeView::GroundBox& b) {
        return AddressOverlays::areaTileCount(b.south, b.west, b.north, b.east);
    };
    hooks.saveAddresses = [this](const GlobeView::GroundBox& b, std::function<void(int, int)> progress,
                                 std::function<void(int, int, const QString&)> done) {
        if (addresses_ == nullptr) {
            done(0, 0, QStringLiteral("address points are not available in this build"));
            return;
        }
        addresses_->saveArea(b.south, b.west, b.north, b.east, std::move(progress), std::move(done));
    };
    hooks.cancelAddresses = [this] {
        if (addresses_ != nullptr) {
            addresses_->cancelSave();
        }
    };
    downloadPane_ = new DownloadAreaPane(std::move(hooks));
    connect(canvas_, &GlobeView::viewChanged, downloadPane_, &DownloadAreaPane::viewMoved);
    connect(canvas_, &GlobeView::tileActivity, downloadPane_, &DownloadAreaPane::viewMoved);
    connect(canvas_, &GlobeView::basemapChanged, downloadPane_, [this] {
        if (downloadPane_->isVisible()) {
            downloadPane_->begin();
        }
    });
    return downloadPane_;
#else
    return nullptr;
#endif
}

bool MainWindow::downloading() const {
#ifdef SA_HAS_ENGINE
    return downloadPane_ != nullptr && downloadPane_->busy();
#else
    return false;
#endif
}

bool MainWindow::downloadAreaFromText([[maybe_unused]] const QString& box, [[maybe_unused]] const QString& zoom,
                                      [[maybe_unused]] const QString& basemap, [[maybe_unused]] const QString& terrain,
                                      [[maybe_unused]] const QString& folder) {
#ifdef SA_HAS_ENGINE
    const QStringList parts = box.split(QLatin1Char(','));
    if (parts.size() != 4) {
        return false;
    }
    std::array<double, 4> v{};
    for (int i = 0; i < 4; ++i) {
        bool ok = false;
        v[static_cast<std::size_t>(i)] = parts[i].trimmed().toDouble(&ok);
        if (!ok) {
            return false;
        }
    }
    openDownloadPane();
    downloadPane_->setArea(GlobeView::GroundBox{std::min(v[0], v[2]), std::min(v[1], v[3]), std::max(v[0], v[2]),
                                                std::max(v[1], v[3])});
    if (!basemap.isEmpty()) {
        downloadPane_->setBasemap(basemap == QStringLiteral("none") ? QString() : basemap);
    }
    if (const QStringList range = zoom.split(QLatin1Char('-')); range.size() == 2) {
        downloadPane_->setZoomRange(range[0].toInt(), range[1].toInt());
    }
    if (!terrain.isEmpty()) {
        downloadPane_->setTerrain(terrain != QStringLiteral("off"), terrain.toInt());
    }
    if (!folder.isEmpty()) {
        downloadPane_->setFolder(QFileInfo(folder).absoluteFilePath());
    }
    return downloadPane_->download(false);
#else
    return false;
#endif
}

#ifdef SA_HAS_ENGINE
namespace {

std::vector<nlohmann::json> shareableObjects(GisWorkbench* gis) { return mapitems::shareable(gis->document()); }

}  // namespace
#endif

QWidget* MainWindow::buildTeamPane() {
#ifdef SA_HAS_ENGINE
    TeamHooks hooks;
    hooks.receiverFix = [this]() -> std::optional<std::pair<double, double>> {
        if (gnss_ == nullptr || gnss_->feed().state() != gnss::FeedState::Live || !gnss_->lastPosition()) {
            return std::nullopt;
        }
        return std::make_pair(gnss_->lastPosition()->latitude, gnss_->lastPosition()->longitude);
    };
    hooks.pickPoint = [this](std::function<void(double, double)> done) {
        canvas_->setInteraction(std::make_shared<PickPointInteraction>(
            QStringLiteral("Click where you are"), [done](const gis::Coord& c) { done(c.lat, c.lon); }));
    };
    hooks.goTo = [this](double lat, double lon) { canvas_->goTo(lat, lon); };
    hooks.showContacts = [this](const std::vector<LivePoint>& points) {
        gis_->setLivePoints(QString::fromLatin1(TeamPane::kLayerName), points);
    };
    hooks.systemFix = [this]() -> std::optional<std::pair<double, double>> {
        constexpr std::int64_t kSystemFixMs = 30 * 60 * 1000;
        return gis_->selfPosition(kSystemFixMs);
    };
    hooks.manualFix = [this]() -> std::optional<std::pair<double, double>> {
        return gis_->usingManual() ? gis_->manualLocation() : std::nullopt;
    };
    hooks.setManualFix = [this](std::optional<std::pair<double, double>> at) { gis_->setManualLocation(at); };
    hooks.requirePro = [] { return true; };
    hooks.accountCallsign = [] { return QString(); };
    hooks.selfId = [] {
        QSettings settings;
        QString id = settings.value(QStringLiteral("device/id")).toString();
        if (id.isEmpty()) {
            id = QUuid::createUuid().toString(QUuid::WithoutBraces);
            settings.setValue(QStringLiteral("device/id"), id);
        }
        return id;
    };
    hooks.teamPeerIds = [] { return std::vector<QString>{}; };
    hooks.log = [this](const QString& line) { log(line); };
    hooks.notify = [this](const QString& line) { notify(line); };
    hooks.localObjects = [this] { return shareableObjects(gis_); };
    hooks.applyItem = [this](const nlohmann::json& object) { return mapitems::apply(gis_->document(), object); };
    hooks.removeItem = [this](const std::string& id) { return mapitems::remove(gis_->document(), id); };
    hooks.extraDetail = [this](const std::string& id) { return alerts_ != nullptr ? alerts_->fenceDetail(id) : std::string(); };
    hooks.alert = [this](const QString& title, const QString& text) { alert(title, text); };
    hooks.alertAt = [this](const QString& title, const QString& text, double lat, double lon) {
        alert(title, text, [this, lat, lon] { canvas_->goTo(lat, lon); });
    };
    hooks.chatReceived = [this](const QString& from, const QString& text) { teamChatArrived(from, text); };
    hooks.sendChat = [this](const QString& text) { return sendTeamChat(text); };
    hooks.peopleChanged = [this] { teamPeopleChanged(); };
    hooks.presence = [this](const QString& detail) { setTrayDetail(detail); };
    hooks.showTakPoints = [this](const std::vector<LivePoint>& points) {
        gis_->setLivePoints(QString::fromLatin1(TeamPane::kObjectLayerName), points);
    };
    hooks.showTakLines = [this](const std::vector<LiveLine>& lines) {
        gis_->setLiveLines(QString::fromLatin1(TeamPane::kObjectLayerName) + QStringLiteral(" Lines"), lines,
                           QColor(QStringLiteral("#00e5ff")), 2.0);
    };
    teamPane_ = new TeamPane(std::move(hooks));
    connect(gis_->document(), &GisDocument::layersChanged, teamPane_, &TeamPane::localChanged);
    connect(gis_->document(), &GisDocument::layerChanged, teamPane_, [this](std::uint64_t) { teamPane_->localChanged(); });
    return teamPane_;
#else
    return nullptr;
#endif
}

QWidget* MainWindow::buildUasPane() {
#ifdef SA_HAS_ENGINE
    if (uasPane_ != nullptr) {
        return uasPane_;
    }
    UasHooks hooks;
    hooks.pickPoint = [this](const QString& prompt, std::function<void(double, double)> done) {
        canvas_->setInteraction(std::make_shared<PickPointInteraction>(
            prompt, [done](const gis::Coord& c) { done(c.lat, c.lon); }));
    };
    hooks.pickPath = [this](bool area, std::function<void(LatLonPath)> done) {
        canvas_->setInteraction(std::make_shared<DrawInteraction>(
            canvas_, area ? DrawKind::Polygon : DrawKind::Line, [done](DrawKind, gis::Geometry g, double) {
                LatLonPath out;
                const gis::Path* path = nullptr;
                if (g.type == gis::GeomType::Polygon && !g.polygons.empty() && !g.polygons.front().empty()) {
                    path = &g.polygons.front().front();
                } else if (g.type == gis::GeomType::Line && !g.paths.empty()) {
                    path = &g.paths.front();
                }
                if (path != nullptr) {
                    for (const gis::Coord& c : *path) {
                        out.emplace_back(c.lat, c.lon);
                    }
                }
                if (out.size() > 2 && out.front() == out.back()) {
                    out.pop_back();
                }
                done(std::move(out));
            }));
    };
    hooks.goTo = [this](double lat, double lon) { canvas_->goTo(lat, lon); };
    hooks.showPoints = [this](const QString& layer, const std::vector<LivePoint>& points) {
        gis_->setLivePoints(layer, points);
    };
    hooks.showLines = [this](const QString& layer, const std::vector<LiveLine>& lines, const QColor& colour, double width) {
        gis_->setLiveLines(layer, lines, colour, width);
    };
    hooks.clearLayer = [this](const QString& layer) { gis_->removeLiveLayer(layer); };
    hooks.elevations = [this](LatLonPath points, double resolutionM, std::function<void(std::vector<double>)> done) {
        const map::MapFacade* engine = &canvas_->engine();
        QPointer<MainWindow> self(this);
        QThreadPool::globalInstance()->start([self, engine, points = std::move(points), resolutionM, done = std::move(done)] {
            std::vector<map::GeoPoint> pts;
            pts.reserve(points.size());
            for (const auto& [lat, lon] : points) {
                pts.push_back(map::GeoPoint{lat, lon, std::nullopt});
            }
            std::vector<double> h = engine->elevationsAt(pts, resolutionM);
            QMetaObject::invokeMethod(QCoreApplication::instance(), [self, h = std::move(h), done] {
                if (self) {
                    done(h);
                }
            });
        });
    };
    hooks.shareCot = [this](const std::string& xml) { return teamPane_ != nullptr && teamPane_->shareCot(xml); };
    hooks.metric = [this] { return canvas_->metricUnits(); };
    hooks.saveTrack = [this](const QString& name, const LatLonPath& path) {
        gis::FeatureSet set;
        set.name = name.toStdString();
        set.geomType = gis::GeomType::Line;
        set.addField("name", gis::FieldType::String);
        gis::Path line;
        for (const auto& [lat, lon] : path) {
            gis::Coord c;
            c.lat = lat;
            c.lon = lon;
            line.push_back(c);
        }
        gis::Feature f;
        f.id = 1;
        f.geometry = gis::Geometry::line(std::move(line));
        f.values.emplace_back(name.toStdString());
        set.features.push_back(std::move(f));
        gis_->addLayerFrom(std::move(set), name);
    };
    hooks.addPoint = [this](double lat, double lon, const QString& name) { gis_->addPoint(lat, lon, name); };
    hooks.log = [this](const QString& line) { log(line); };
    hooks.notify = [this](const QString& line) { notify(line); };
    hooks.alert = [this](const QString& title, const QString& text) { alert(title, text, [this] { openTaskPane(uasPage_); }); };
    hooks.playVideo = [this](const QString& url) {
        showBottomPanel(uasVideo_);
        uasVideo_->play(url);
    };
    uasVideo_ = new UasVideo;
    uasVideo_->notify = [this](const QString& line) { notify(line); };
    uasPane_ = new UasPane(std::move(hooks));
    uasVideo_->snapshotName = [this] { return uasPane_->aircraftName(); };
    connect(uasPane_, &UasPane::overlayChanged, uasVideo_, &UasVideo::setOverlay);
    connect(uasPane_, &UasPane::openRequested, this, [this] { openTaskPane(uasPage_); });
    return uasPane_;
#else
    return nullptr;
#endif
}

bool MainWindow::connectTak([[maybe_unused]] const QString& url) {
#ifdef SA_HAS_ENGINE
    openTaskPane(teamPage_);
    return !url.isEmpty() && teamPane_->connectTo(TakLink::normaliseUrl(url));
#else
    return false;
#endif
}

void MainWindow::openDownloadPane() {
#ifdef SA_HAS_ENGINE
    openTaskPane(downloadPage_);
    downloadPane_->begin();
#endif
}

// -- the Point Info pane --------------------------------------------------------------

QWidget* MainWindow::buildPointInfoPane() {
#ifdef SA_HAS_ENGINE
    pointInfoPane_ = new PointInfoPane(actPointInfo_);
    connect(pointInfoPane_, &PointInfoPane::centreRequested, canvas_, &GlobeView::goTo);
    connect(canvas_, &GlobeView::pointInspected, this, [this](double lat, double lon) {
        pointInfoPane_->showPoint(lat, lon);
        openTaskPane(pointInfoPage_);
    });
    connect(canvas_, &GlobeView::pointElevation, pointInfoPane_,
            [this](double lat, double lon, std::optional<double> metres) {
                pointInfoPane_->showElevation(lat, lon, metres);
            });
    return pointInfoPane_;
#else
    return nullptr;
#endif
}

// -- the receiver ---------------------------------------------------------------------

QWidget* MainWindow::buildReceiverPanel() {
    receiver_ = new ReceiverPanel(actGnssConnect_, actGnssReplay_, actGnssDisconnect_);
    return receiver_;
}

bool MainWindow::replayGnssLog(const QString& path) {
    QString why;
    gnssCentred_ = false;
    gnss_->setQuiet(false);
    if (!gnss_->startReplay(path, &why)) {
        notify(QStringLiteral("Could not replay %1: %2").arg(path, why));
        return false;
    }
    return true;
}

void MainWindow::connectGnssPort(const QString& port, int baud) {
    gnssCentred_ = false;
    gnss_->setQuiet(false);
    gnss_->connectSerial(port, baud);
}

void MainWindow::onConnectReceiver() {
    const QStringList ports = GnssLink::availablePorts();

    QDialog dlg(this);
    dlg.setWindowTitle(QStringLiteral("Connect Receiver"));
    auto* form = new QFormLayout(&dlg);
    form->setContentsMargins(18, 18, 18, 14);
    form->setSpacing(10);

    auto* portBox = new QComboBox;
    portBox->setEditable(true);  // a port the system did not enumerate can still be typed
    portBox->addItems(ports);
    QSettings s;
    const QString lastPort = s.value(QStringLiteral("gnss/port")).toString();
    if (!lastPort.isEmpty()) {
        const int i = portBox->findText(lastPort, Qt::MatchStartsWith);
        if (i >= 0) {
            portBox->setCurrentIndex(i);
        } else {
            portBox->setEditText(lastPort);
        }
    }
    form->addRow(QStringLiteral("Port"), portBox);

    auto* baudBox = new QComboBox;
    baudBox->addItem(QStringLiteral("Find it automatically"), 0);
    for (const int rate : gnss::kCommonBaudRates) {
        baudBox->addItem(QString::number(rate), rate);
    }
    const int savedBaud = baudBox->findData(s.value(QStringLiteral("gnss/baud"), 0).toInt());
    baudBox->setCurrentIndex(savedBaud < 0 ? 0 : savedBaud);
    form->addRow(QStringLiteral("Baud rate"), baudBox);

    auto* hint = new QLabel(ports.isEmpty()
                                ? QStringLiteral("No serial ports found. Plug the receiver in, or pair a "
                                                 "Bluetooth receiver first so it gets a port of its own.")
                                : QStringLiteral("USB receivers and paired Bluetooth receivers both appear "
                                                 "as serial ports."));
    hint->setWordWrap(true);
    hint->setProperty("role", "hint");
    form->addRow(hint);

    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Cancel);
    buttons->button(QDialogButtonBox::Ok)->setText(QStringLiteral("Connect"));
    buttons->button(QDialogButtonBox::Ok)->setProperty("role", "primary");
    connect(buttons, &QDialogButtonBox::accepted, &dlg, &QDialog::accept);
    connect(buttons, &QDialogButtonBox::rejected, &dlg, &QDialog::reject);
    form->addRow(buttons);

    if (dlg.exec() != QDialog::Accepted) {
        return;
    }
    // The chooser shows "COM3 · description".
    const QString port = portBox->currentText().section(QStringLiteral("  ·  "), 0, 0).trimmed();
    if (port.isEmpty()) {
        return;
    }
    const int baud = baudBox->currentData().toInt();
    s.setValue(QStringLiteral("gnss/port"), port);
    s.setValue(QStringLiteral("gnss/baud"), baud);
    connectGnssPort(port, baud);
    openTaskPane(receiverPage_);  // where it says how the connection goes
}

void MainWindow::onReplayLog() {
    QSettings s;
    const QString path = QFileDialog::getOpenFileName(
        this, QStringLiteral("Replay NMEA Log"), s.value(QStringLiteral("gnss/replayDir")).toString(),
        QStringLiteral("NMEA logs (*.nmea *.nma *.log *.txt);;All files (*)"));
    if (path.isEmpty()) {
        return;
    }
    s.setValue(QStringLiteral("gnss/replayDir"), QFileInfo(path).absolutePath());
    if (replayGnssLog(path)) {
        openTaskPane(receiverPage_);
    }
}

void MainWindow::onGnssPosition() {
    const auto& fix = gnss_->lastPosition();
    if (fix && !gnssCentred_) {
        // Once per connection, on its first fix.
        canvas_->setCentre(fix->latitude, fix->longitude);
        gnssCentred_ = true;
    }
    refreshGnss();
}

void MainWindow::refreshGnss() {
    if (receiver_ == nullptr) {
        return;  // called before the pane and the status strip exist
    }
    const gnss::ExternalFeed& feed = gnss_->feed();
    const auto& fix = gnss_->lastPosition();
    const qint64 ageS = gnss_->fixAgeMs().value_or(0) / 1000;
    const bool stale = feed.state() == gnss::FeedState::Stale;

    // Green is live, amber stale, red a problem, and nothing else wears them.
    const QString sweep = gnss_->sweepStatus();
    QString state;
    QString word;
    QColor colour = theme::kTextMuted;
    if (!sweep.isEmpty()) {
        state = autoSearch_ != nullptr && autoSearch_->opened() ? autoSearch_->status() : QStringLiteral("Finding the baud rate");
        word = QStringLiteral("searching");
        colour = theme::kTextDim;
    } else {
        switch (feed.state()) {
            case gnss::FeedState::Idle:
                state = autoSearch_ != nullptr && autoSearch_->enabled() ? autoSearch_->status() : QStringLiteral("Not connected");
                word = autoSearch_ != nullptr && autoSearch_->enabled() ? QStringLiteral("searching") : QStringLiteral("off");
                break;
            case gnss::FeedState::Connecting:
                state = QStringLiteral("Connected — waiting for a fix");
                word = QStringLiteral("waiting");
                colour = theme::kTextDim;
                break;
            case gnss::FeedState::Live:
                state = QStringLiteral("Live");
                word = QStringLiteral("live");
                colour = theme::kOk;
                break;
            case gnss::FeedState::Stale:
                state = fix ? QStringLiteral("Stale — no fix for %1 s").arg(ageS)
                            : QStringLiteral("Connected — no fix");
                word = QStringLiteral("stale");
                colour = theme::kWarn;
                break;
            case gnss::FeedState::Error:
                state = QStringLiteral("Error");
                word = QStringLiteral("error");
                colour = theme::kDanger;
                break;
        }
    }

    QString source = gnss_->sourceLabel();
    if (!sweep.isEmpty()) {
        source = sweep;
    } else if (feed.state() == gnss::FeedState::Error && feed.lastError()) {
        source = QString::fromStdString(*feed.lastError());
    }
    receiver_->showState(state, colour, source);
    receiver_->setBusy(gnss_->isBusy());

    if (fix) {
        ReceiverPanel::Fix shown;
        shown.position = formatDd(fix->latitude, fix->longitude);
        shown.grid = QString::fromStdString(geo::toMgrs(fix->latitude, fix->longitude));
        // MSL is what a person compares with a map's contours.
        shown.altitude = fix->mslAltitude
                             ? QStringLiteral("%1 m MSL  ·  %2 m HAE")
                                   .arg(*fix->mslAltitude, 0, 'f', 1)
                                   .arg(fix->altitude ? QString::number(*fix->altitude, 'f', 1)
                                                      : QStringLiteral("—"))
                             : QStringLiteral("—");
        QString quality = QString::fromLatin1(nmea::qualityName(fix->quality)).toUpper();
        quality.replace(QLatin1Char('-'), QLatin1Char(' '));
        if (fix->satellitesUsed) {
            quality += QStringLiteral("  ·  %1 sats").arg(static_cast<int>(*fix->satellitesUsed));
        }
        if (fix->hdop) {
            quality += QStringLiteral("  ·  HDOP %1").arg(*fix->hdop, 0, 'f', 1);
        }
        shown.quality = quality;
        const QString stamp = QDateTime::fromMSecsSinceEpoch(fix->timestampMs).toString(QStringLiteral("HH:mm:ss"));
        shown.time = QStringLiteral("%1 %2  ·  %3 s ago")
                         .arg(stamp,
                              fix->timestampSource == nmea::TimestampSource::Gnss ? QStringLiteral("receiver clock")
                                                                                  : QStringLiteral("arrival"))
                         .arg(ageS);
        receiver_->showFix(shown);

        ReceiverMark mark;
        mark.lat = fix->latitude;
        mark.lon = fix->longitude;
        // A course over ground means nothing standing still, so no arrow below walking pace.
        if (fix->heading && fix->speed && *fix->speed > 0.5) {
            mark.headingDeg = fix->heading;
        }
        mark.stale = stale;
        mark.staleLabel = QStringLiteral("NO FIX %1 s").arg(ageS);
        canvas_->setReceiverMark(mark);
    } else {
        receiver_->showFix(std::nullopt);
        std::optional<ReceiverMark> own;
#ifdef SA_HAS_ENGINE
        if (gis_ != nullptr && gis_->usingManual()) {
            ReceiverMark mark;
            mark.lat = gis_->manualLocation()->first;
            mark.lon = gis_->manualLocation()->second;
            own = mark;
        } else if (gis_ != nullptr) {
            constexpr std::int64_t kFreshMs = 30000;
            constexpr std::int64_t kKeepMs = 600000;
            const auto here = gis_->locating() || gis_->internalGps() ? gis_->systemFix(kKeepMs) : std::nullopt;
            if (here) {
                ReceiverMark mark;
                mark.lat = here->first;
                mark.lon = here->second;
                mark.stale = !gis_->systemFix(kFreshMs);
                mark.staleLabel = QStringLiteral("LAST KNOWN");
                mark.accuracyM = gis_->systemAccuracyM(kKeepMs);
                own = mark;
            } else if (const auto last = gis_->lastKnown()) {
                ReceiverMark mark;
                mark.lat = last->first;
                mark.lon = last->second;
                mark.stale = true;
                mark.staleLabel = QStringLiteral("LAST KNOWN");
                own = mark;
            }
        }
#endif
        canvas_->setReceiverMark(own);
    }

    Q_UNUSED(word);
#ifdef SA_HAS_ENGINE
    if (gis_ != nullptr) {
        refreshLocationCard();
    }
#endif
    actGnssDisconnect_->setEnabled(gnss_->isBusy());
}

bool MainWindow::setMyLocation(const QString& text) {
#ifdef SA_HAS_ENGINE
    const auto parsed = geo::parseCoordinate(text.trimmed().toStdString());
    if (!parsed || gis_ == nullptr) {
        return false;
    }
    gis_->setManualLocation(std::make_pair(parsed->lat, parsed->lon));
    return true;
#else
    Q_UNUSED(text);
    return false;
#endif
}

void MainWindow::applyGpsType(const QString& type) {
    const QString chosen = type == QLatin1String("off") || type == QLatin1String("internal") ? type : QStringLiteral("external");
    remember(QStringLiteral("gps/type"), chosen);
    if (gpsType_ != nullptr) {
        for (QAction* a : gpsType_->actions()) {
            const QSignalBlocker quiet(a);
            a->setChecked(a->data().toString() == chosen);
        }
    }
    autoSearch_->setEnabled(chosen == QLatin1String("external"));
#ifdef SA_HAS_ENGINE
    if (gis_ != nullptr) {
        gis_->setInternalGps(chosen == QLatin1String("internal"));
    }
#endif
    refreshGnss();
}

void MainWindow::turnOffLocation() {
#ifdef SA_HAS_ENGINE
    if (gis_->internalGps() || gnss_->isBusy()) {
        applyGpsType(QStringLiteral("off"));
        notify(QStringLiteral("Your location is off. Turn it back on in Settings under GPS."));
    }
    gnss_->disconnectLink();
    gis_->forgetLocation();
    refreshGnss();
#endif
}

void MainWindow::refreshLocationCard() {
#ifdef SA_HAS_ENGINE
    if (canvas_ == nullptr || gis_ == nullptr || weather_ == nullptr || canvas_->locationCard() == nullptr) {
        return;
    }
    const bool metric = actMetric_ != nullptr && actMetric_->isChecked();
    const QLocale english(QLocale::English);
    LocationCard::State s;
    const auto me = gis_->selfPosition(120000);
    if (me) {
        const auto [lat, lon] = *me;
        const auto& fix = gnss_->lastPosition();
        const bool manual = gis_->usingManual();
        const bool fromReceiver = !manual && fix && fix->latitude == lat && fix->longitude == lon;
        const bool receiver = fromReceiver && gnss_->feed().state() == gnss::FeedState::Live;
        s.located = true;
        s.noGps = manual;
        s.callsign = teamPane_ != nullptr ? teamPane_->callsign() : QString();
        s.grid = spacedMgrs(lat, lon);
        s.latLon = QStringLiteral("%1 %2° %3 %4°")
                       .arg(lat >= 0.0 ? QLatin1Char('N') : QLatin1Char('S'))
                       .arg(std::fabs(lat), 0, 'f', 5)
                       .arg(lon >= 0.0 ? QLatin1Char('E') : QLatin1Char('W'))
                       .arg(std::fabs(lon), 0, 'f', 5);
        std::optional<double> elevation;
        if (fromReceiver && fix->mslAltitude) {
            elevation = fix->mslAltitude;
        } else {
            const bool near = selfElevationAt_ && std::fabs(selfElevationAt_->first - lat) < 5e-5 &&
                              std::fabs(selfElevationAt_->second - lon) < 5e-5;
            if (near) {
                elevation = selfElevationM_;
            } else {
                selfElevationAt_ = std::make_pair(lat, lon);
                selfElevationM_.reset();
                canvas_->readSelfElevation(lat, lon);
            }
        }
        const QString unit = metric ? QStringLiteral("m MSL") : QStringLiteral("ft MSL");
        s.elevation = elevation ? QStringLiteral("%1 %2").arg(english.toString(static_cast<qlonglong>(std::llround(metric ? *elevation : *elevation / 0.3048))), unit)
                                : QStringLiteral("--- %1").arg(unit);
        const bool moving = receiver && fix->speed && *fix->speed > 0.5;
        if (moving && fix->heading) {
            const double magnetic = std::fmod(*fix->heading - geo::declinationDeg(lat, lon) + 720.0, 360.0);
            s.heading = QStringLiteral("%1 ° M").arg(static_cast<int>(std::lround(magnetic)) % 360);
        } else {
            s.heading = QStringLiteral("--- ° M");
        }
        s.motion = !manual;
        if (s.motion) {
            const QString speedUnit = metric ? QStringLiteral("km/h") : QStringLiteral("mph");
            s.speed = receiver && fix->speed
                          ? QStringLiteral("%1 %2").arg(static_cast<int>(std::lround(*fix->speed * (metric ? 3.6 : 2.236936)))).arg(speedUnit)
                          : QStringLiteral("--- %1").arg(speedUnit);
            if (fromReceiver) {
                s.accuracy = fix->hdop ? QStringLiteral("HDOP %1").arg(*fix->hdop, 0, 'f', 1) : QString();
            } else if (const auto accuracy = gis_->systemAccuracyM(120000)) {
                s.accuracy = QStringLiteral("± %1 m").arg(*accuracy, 0, 'f', 2);
            }
        }
        weather_->follow(lat, lon);
        s.weatherWhere = QStringLiteral("at your location");
    } else {
        weather_->follow(canvas_->centreLat(), canvas_->centreLon());
        s.weatherWhere = QStringLiteral("near the middle of the map");
    }
    if (const auto& w = weather_->current()) {
        const gis::WeatherLabel label = gis::weatherLabel(w->code);
        s.weatherIcon = weatherGlyph(label.glyph, 18, QColor(0x00, 0xFF, 0xFF));
        s.weather = QStringLiteral("%1°%2  %3 · %4 %5")
                        .arg(static_cast<int>(std::lround(w->temperature)))
                        .arg(w->imperial ? QLatin1Char('F') : QLatin1Char('C'))
                        .arg(QString::fromStdString(label.label))
                        .arg(static_cast<int>(std::lround(w->windSpeed)))
                        .arg(w->imperial ? QStringLiteral("mph") : QStringLiteral("km/h"));
    } else if (weather_->unavailable()) {
        s.weather = QStringLiteral("Weather unavailable");
    }
    canvas_->locationCard()->setState(s);
#endif
}

void MainWindow::onAbout() {
#ifdef SA_HAS_ENGINE
    const QString engine = QStringLiteral(
        "Map engine: <b>Cesium Native 0.66</b> (Apache 2.0), statically linked with its dependencies: "
        "abseil, S2 Geometry, Draco, KTX, OpenSSL (Apache 2.0); curl, Blend2D, AsmJit, zlib (permissive); "
        "libwebp, libjpeg-turbo, zstd (BSD); meshoptimizer, glm, spdlog, fmt, ada (MIT); SQLite (public domain); "
        "glad (MIT); PMTiles reader (BSD-3-Clause, Protomaps).<br>"
        "Elevation: Mapterhorn.<br>"
        "GIS: GDAL 3.12 and PROJ (MIT), GEOS (LGPL 2.1), SQLite (public domain), expat, libpng, qhull.<br>"
        "Imagery catalog: the OSM Editor Layer Index.<br>"
        "UAS video: Qt Multimedia with FFmpeg (LGPL 2.1 or later), as separate libraries; source at "
        "<a href='https://ffmpeg.org/download.html'>ffmpeg.org</a>.<br>"
        "Plugins: QuickJS-ng (MIT).<br>");

#else
    const QString engine =
        QStringLiteral("Map engine: <b>Cesium Native 0.66</b> (not built into this configuration)<br>");
#endif
    QMessageBox::about(
        this, QStringLiteral("About " SA_PRODUCT_NAME),
        QStringLiteral("<b>" SA_PRODUCT_NAME " " SA_VERSION "</b> (build %4)<br><br>%1"
                       "UI: <b>Qt %2</b>, used under the LGPL v3 and dynamically linked.<br>"
                       "Qt source for this version: <a href='https://download.qt.io/archive/qt/'>"
                       "download.qt.io/archive/qt</a><br>"
                       "Icons: Material Symbols (Apache 2.0).<br><br>"
                       "Renderer: %3<br><br>"
                       "Licences and notices of the software above: <a href=\"%5\">the licenses folder</a>.")
            .arg(engine, QStringLiteral(QT_VERSION_STR),
                 glDescription_.isEmpty() ? QStringLiteral("not started") : glDescription_.toHtmlEscaped(),
                 QString::number(SA_BUILD),
                 QUrl::fromLocalFile(QCoreApplication::applicationDirPath() + QStringLiteral("/licenses"))
                     .toString(QUrl::FullyEncoded)
                     .toHtmlEscaped()));
}

#ifdef SA_HAS_ENGINE
void MainWindow::refreshExtraCredits() {
    QStringList credits = federal_ != nullptr ? federal_->attributions() : QStringList();
    if (addresses_ != nullptr && addresses_->enabled()) {
        credits << QString::fromUtf8(AddressOverlays::kCredit);
    }
    if (borders_ != 0 || (placeNames_ != nullptr && !placeNames_->isHidden())) {
        credits << QStringLiteral("© OpenStreetMap contributors");
    }
    canvas_->setExtraCredits(credits);
}

void MainWindow::setDownloadAddresses(bool on) {
    if (downloadPane_ != nullptr) {
        downloadPane_->setAddresses(on);
    }
}

QString MainWindow::addressAtText(const QString& text) const {
    const auto parsed = geo::parseCoordinate(text.trimmed().toStdString());
    if (!parsed || addresses_ == nullptr) {
        return {};
    }
    const auto hit = addresses_->pick(parsed->lat, parsed->lon, 40.0);
    return hit ? hit->text : QString();
}

void MainWindow::showAddress(double lat, double lon, const QPoint& globalPos) {
    if (addresses_ == nullptr) {
        return;
    }
    const auto hit = addresses_->pick(lat, lon, 8.0);
    if (!hit) {
        return;
    }
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    auto* card = new QLabel(QStringLiteral("<b>%1</b><br>%2")
                                .arg(hit->title.toHtmlEscaped(),
                                     hit->text.section(QLatin1Char('\n'), hit->text.startsWith(hit->title) ? 1 : 0)
                                         .toHtmlEscaped()
                                         .replace(QLatin1Char('\n'), QStringLiteral("<br>"))));
    card->setTextFormat(Qt::RichText);
    card->setContentsMargins(12, 8, 12, 8);
    auto* header = new QWidgetAction(menu);
    header->setDefaultWidget(card);
    menu->addAction(header);
    menu->addSeparator();
    const QString text = hit->text;
    menu->addAction(QStringLiteral("Copy address"), this, [text] { QApplication::clipboard()->setText(text); });
    menu->popup(globalPos);
}
#endif

}  // namespace sa::app
