#include "Icons.h"
#include "DownloadAreaPane.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDate>
#include <QDir>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QProgressBar>
#include <QPushButton>
#include <QRegularExpression>
#include <QResizeEvent>
#include <QSizePolicy>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QVBoxLayout>

#include <algorithm>
#include <array>
#include <cmath>
#include <tuple>

#include "PanelKit.h"
#include "Theme.h"
#include "sa/basemaps/Basemap.h"
#include "sa/offline/TilePlan.h"

namespace sa::app {
namespace {

constexpr const char* kTerrainUrl = "https://tiles.mapterhorn.com/{z}/{x}/{y}.webp";
constexpr const char* kTerrainAttribution = "© Mapterhorn DEM";
constexpr qint64 kMapTileBytes = 12 * 1024;
constexpr qint64 kTerrainTileBytes = 60 * 1024;
constexpr qint64 kAddressTileBytes = 90 * 1024;
constexpr const char* kFolderKey = "offline/downloadFolder";

QString sizeText(qint64 b) {
    if (b < 1024) {
        return QStringLiteral("%1 B").arg(b);
    }
    if (b < 1024 * 1024) {
        return QStringLiteral("%1 KB").arg(static_cast<double>(b) / 1024.0, 0, 'f', 1);
    }
    if (b < 1024LL * 1024 * 1024) {
        return QStringLiteral("%1 MB").arg(static_cast<double>(b) / 1024.0 / 1024.0, 0, 'f', 1);
    }
    return QStringLiteral("%1 GB").arg(static_cast<double>(b) / 1024.0 / 1024.0 / 1024.0, 0, 'f', 2);
}

QWidget* inset(QWidget* w) {
    auto* box = new QWidget;
    auto* line = new QVBoxLayout(box);
    line->setContentsMargins(14, 0, 14, 0);
    line->addWidget(w);
    return box;
}


QString defaultFolder() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)).filePath(QStringLiteral("offline"));
}

}  // namespace

DownloadAreaPane::DownloadAreaPane(DownloadAreaHooks hooks, QWidget* parent)
    : QWidget(parent),
      hooks_(std::move(hooks)),
      downloader_(new AreaDownloader(this)) {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 14);
    column->setSpacing(0);

    column->addWidget(kit::sectionHeading(QStringLiteral("Area")));
    column->addWidget(inset(kit::hint(QStringLiteral(
        "The outline on the map is what is saved for use without a connection. Select an area, or start from the view."))));
    column->addSpacing(8);
    auto* buttons = new QWidget;
    auto* grid = new QGridLayout(buttons);
    grid->setContentsMargins(14, 0, 14, 0);
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(8);
    const std::array<std::tuple<AreaTool, QString, QString, QString>, 4> tools{
        std::tuple{AreaTool::Rectangle, QStringLiteral("Rectangle"), QStringLiteral("crop_square"),
                   QStringLiteral("Drag a box on the map")},
        std::tuple{AreaTool::FreeForm, QStringLiteral("Free Form"), QStringLiteral("pentagon"),
                   QStringLiteral("Click each corner, then Finish")},
        std::tuple{AreaTool::Lasso, QStringLiteral("Lasso"), QStringLiteral("gesture"),
                   QStringLiteral("Drag around the area")},
        std::tuple{AreaTool::MapSelect, QStringLiteral("Map Select"), QStringLiteral("ads_click"),
                   QStringLiteral("Click a shape already on the map")}};
    for (std::size_t i = 0; i < tools.size(); ++i) {
        const auto& [tool, label, icon, tip] = tools[i];
        auto* b = new QPushButton(icons::icon(icon), label);
        b->setToolTip(tip);
        b->setCursor(Qt::PointingHandCursor);
        grid->addWidget(b, static_cast<int>(i / 2), static_cast<int>(i % 2));
        connect(b, &QPushButton::clicked, this, [this, tool, label] {
            if (hooks_.pickArea) {
                hooks_.pickArea(tool, [this, label](const AreaOutline& outline) { setOutline(outline, label); });
            }
        });
    }
    auto* fromView = new QPushButton(QStringLiteral("Use Current View"));
    fromView->setCursor(Qt::PointingHandCursor);
    grid->addWidget(fromView, 2, 0, 1, 2);
    column->addWidget(buttons);
    column->addSpacing(8);
    areaText_ = kit::value();
    column->addWidget(inset(areaText_));
    connect(fromView, &QPushButton::clicked, this, [this] {
        followView_ = true;
        areaFromView();
    });

    column->addWidget(kit::sectionHeading(QStringLiteral("Map")));
    basemap_ = new QComboBox;
    minZoom_ = new QSpinBox;
    maxZoom_ = new QSpinBox;
    minZoom_->setRange(0, 19);
    maxZoom_->setRange(0, 19);
    auto* mapForm = new QWidget;
    auto* mapRows = new QGridLayout(mapForm);
    mapRows->setContentsMargins(14, 0, 14, 0);
    mapRows->setHorizontalSpacing(12);
    mapRows->setVerticalSpacing(8);
    mapRows->setColumnStretch(1, 1);
    mapRows->addWidget(kit::caption(QStringLiteral("Basemap")), 0, 0);
    mapRows->addWidget(basemap_, 0, 1);
    mapRows->addWidget(kit::caption(QStringLiteral("From zoom")), 2, 0);
    mapRows->addWidget(minZoom_, 2, 1);
    mapRows->addWidget(kit::caption(QStringLiteral("To zoom")), 3, 0);
    mapRows->addWidget(maxZoom_, 3, 1);
    column->addWidget(mapForm);

    column->addWidget(kit::sectionHeading(QStringLiteral("Terrain")));
    terrain_ = new QCheckBox(QStringLiteral("Elevation for 3D, slope and profiles"));
    terrain_->setIcon(icons::icon(QStringLiteral("landscape")));
    terrain_->setChecked(true);
    terrainMax_ = new QSpinBox;
    terrainMax_->setRange(0, kTerrainMaxZoom);
    terrainMax_->setValue(12);
    auto* terrainForm = new QWidget;
    auto* terrainRows = new QGridLayout(terrainForm);
    terrainRows->setContentsMargins(14, 0, 14, 0);
    terrainRows->setHorizontalSpacing(12);
    terrainRows->setVerticalSpacing(8);
    terrainRows->setColumnStretch(1, 1);
    terrainRows->addWidget(terrain_, 0, 0, 1, 2);
    terrainRows->addWidget(kit::caption(QStringLiteral("To zoom")), 1, 0);
    terrainRows->addWidget(terrainMax_, 1, 1);
    column->addWidget(terrainForm);

    column->addWidget(kit::sectionHeading(QStringLiteral("Addresses")));
    addresses_ = new QCheckBox(QStringLiteral("Address points, for offline use"));
    addresses_->setIcon(icons::icon(QStringLiteral("home_pin")));
    addresses_->setChecked(QSettings().value(QStringLiteral("download/addresses"), false).toBool());
    addresses_->setToolTip(QStringLiteral("Saves every address point in the area (Overture Maps), so Layers > "
                                          "Address points works here without a connection."));
    auto* addressForm = new QWidget;
    auto* addressRows = new QGridLayout(addressForm);
    addressRows->setContentsMargins(14, 0, 14, 0);
    addressRows->addWidget(addresses_, 0, 0);
    column->addWidget(addressForm);

    column->addWidget(kit::sectionHeading(QStringLiteral("Save")));
    name_ = new QLineEdit;
    folderPath_ = QSettings().value(QLatin1StringView(kFolderKey), defaultFolder()).toString();
    folder_ = kit::value();
    folder_->setWordWrap(false);
    folder_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    folder_->setMinimumWidth(0);
    auto* change = new QPushButton(QStringLiteral("Change…"));
    change->setCursor(Qt::PointingHandCursor);
    auto* saveForm = new QWidget;
    auto* saveRows = new QGridLayout(saveForm);
    saveRows->setContentsMargins(14, 0, 14, 0);
    saveRows->setHorizontalSpacing(12);
    saveRows->setVerticalSpacing(8);
    saveRows->setColumnStretch(1, 1);
    saveRows->addWidget(kit::caption(QStringLiteral("Name")), 0, 0);
    saveRows->addWidget(name_, 0, 1, 1, 2);
    saveRows->addWidget(kit::caption(QStringLiteral("Folder")), 1, 0);
    saveRows->addWidget(folder_, 1, 1);
    saveRows->addWidget(change, 1, 2);
    column->addWidget(saveForm);
    connect(change, &QPushButton::clicked, this, [this] {
        const QString dir = QFileDialog::getExistingDirectory(this, QStringLiteral("Save Offline Maps In"), folderPath_);
        if (!dir.isEmpty()) {
            setFolder(dir);
        }
    });
    showFolder();
    connect(name_, &QLineEdit::textEdited, this, [this] { nameEdited_ = !name_->text().trimmed().isEmpty(); });

    column->addSpacing(12);
    estimate_ = kit::hint(QString());
    estimate_->setTextFormat(Qt::RichText);
    column->addWidget(inset(estimate_));
    column->addSpacing(10);
    auto* actions = new QWidget;
    auto* actionRow = new QHBoxLayout(actions);
    actionRow->setContentsMargins(14, 0, 14, 0);
    actionRow->setSpacing(8);
    start_ = new QPushButton(QStringLiteral("Download"));
    start_->setProperty("role", "primary");
    start_->setCursor(Qt::PointingHandCursor);
    stop_ = new QPushButton(QStringLiteral("Cancel"));
    stop_->setCursor(Qt::PointingHandCursor);
    stop_->hide();
    actionRow->addWidget(start_, 1);
    actionRow->addWidget(stop_);
    column->addWidget(actions);
    column->addSpacing(8);
    bar_ = new QProgressBar;
    bar_->setTextVisible(false);
    bar_->setFixedHeight(6);
    bar_->hide();
    column->addWidget(inset(bar_));
    status_ = kit::hint(QString());
    column->addWidget(inset(status_));
    column->addStretch(1);

    connect(start_, &QPushButton::clicked, this, [this] { download(true); });
    connect(stop_, &QPushButton::clicked, this, [this] {
        downloader_->cancel();
        pending_.clear();
        addressesQueued_ = false;
        if (addressesRunning_ && hooks_.cancelAddresses) {
            hooks_.cancelAddresses();
        }
        addressesRunning_ = false;
        setRunning(false);
        status_->setText(QStringLiteral("Canceled. Nothing was kept."));
        emit allDone(false);
    });
    for (QSpinBox* box : {minZoom_, maxZoom_, terrainMax_}) {
        connect(box, &QSpinBox::valueChanged, this, &DownloadAreaPane::refresh);
    }
    connect(basemap_, &QComboBox::currentIndexChanged, this, [this] {
        const basemaps::Basemap* b = basemaps::byId(basemap_->currentData().toString().toStdString());
        minZoom_->setEnabled(b != nullptr);
        maxZoom_->setEnabled(b != nullptr);
        if (b != nullptr) {
            maxZoom_->setMaximum(b->nativeMaxZoom);
            minZoom_->setMaximum(b->nativeMaxZoom);
        }
        refresh();
    });
    connect(terrain_, &QCheckBox::toggled, this, [this](bool on) {
        terrainMax_->setEnabled(on);
        refresh();
    });
    connect(addresses_, &QCheckBox::toggled, this, [this](bool on) {
        QSettings().setValue(QStringLiteral("download/addresses"), on);
        refresh();
    });
    connect(downloader_, &AreaDownloader::progress, this, &DownloadAreaPane::onProgress);
    connect(downloader_, &AreaDownloader::finished, this, &DownloadAreaPane::onFinished);
    connect(downloader_, &AreaDownloader::failed, this, &DownloadAreaPane::onFailed);
    refreshBasemaps();
    refresh();
}

void DownloadAreaPane::refreshBasemaps() {
    const QString current = hooks_.basemapId ? hooks_.basemapId() : QString();
    basemap_->blockSignals(true);
    basemap_->clear();
    for (const basemaps::Basemap& b : basemaps::all()) {
        if (b.offlineAllowed) {
            basemap_->addItem(QString::fromStdString(b.label), QString::fromStdString(b.id));
        }
    }
    basemap_->addItem(QStringLiteral("None — terrain only"), QString());
    int index = basemap_->findData(current);
    basemap_->setCurrentIndex(std::max(0, index));
    basemap_->blockSignals(false);
    if (const basemaps::Basemap* b = basemaps::byId(basemap_->currentData().toString().toStdString())) {
        minZoom_->setMaximum(b->nativeMaxZoom);
        maxZoom_->setMaximum(b->nativeMaxZoom);
    }
}

void DownloadAreaPane::begin() {
    if (busy()) {
        return;
    }
    refreshBasemaps();
    const int zoom = hooks_.zoom ? hooks_.zoom() : 10;
    minZoom_->setValue(0);
    maxZoom_->setValue(std::min(maxZoom_->maximum(), zoom + 5));
    if (!area_ || followView_) {
        areaFromView();
    }
    showArea();
    refresh();
}

void DownloadAreaPane::areaFromView() {
    if (const auto view = hooks_.viewBox ? hooks_.viewBox() : std::nullopt) {
        const double latPad = (view->north - view->south) * 0.22;
        const double lonPad = (view->east - view->west) * 0.22;
        placeArea(GlobeView::GroundBox{view->south + latPad, view->west + lonPad, view->north - latPad,
                                       view->east - lonPad});
    }
}

void DownloadAreaPane::viewMoved() {
    if (followView_ && isVisible() && !busy()) {
        areaFromView();
    }
}

void DownloadAreaPane::end() {
    if (!busy() && hooks_.showArea) {
        hooks_.showArea(std::nullopt, {});
    }
}

void DownloadAreaPane::hideEvent(QHideEvent* e) {
    QWidget::hideEvent(e);
    end();
}

void DownloadAreaPane::setAddresses(bool on) { addresses_->setChecked(on); }

bool DownloadAreaPane::busy() const {
    return downloader_->busy() || !pending_.empty() || addressesRunning_ || addressesQueued_;
}

qint64 DownloadAreaPane::addressTiles() const {
    if (!area_ || !addresses_->isChecked() || !hooks_.addressTiles) {
        return 0;
    }
    return hooks_.addressTiles(*area_);
}

void DownloadAreaPane::startAddresses() {
    addressesQueued_ = false;
    if (!area_ || !hooks_.saveAddresses) {
        setRunning(false);
        emit allDone(!anyFailed_);
        return;
    }
    addressesRunning_ = true;
    status_->setText(QStringLiteral("Saving address points…"));
    hooks_.saveAddresses(
        *area_,
        [this](int done, int total) {
            bar_->setRange(0, std::max(1, total));
            bar_->setValue(done);
            status_->setText(QStringLiteral("Addresses: %1 of %2 tiles").arg(QLocale().toString(done), QLocale().toString(total)));
        },
        [this](int saved, int total, const QString& problem) {
            addressesRunning_ = false;
            const QString line = problem.isEmpty()
                                     ? QStringLiteral("Saved address points for the area (%1 tiles).").arg(QLocale().toString(saved))
                                     : QStringLiteral("Address points: saved %1 of %2 tiles; %3.")
                                           .arg(QLocale().toString(saved), QLocale().toString(total), problem);
            if (!problem.isEmpty()) {
                anyFailed_ = true;
            }
            status_->setText(line);
            if (hooks_.log) {
                hooks_.log(line);
            }
            setRunning(false);
            emit allDone(!anyFailed_);
        });
}

void DownloadAreaPane::setArea(const std::optional<GlobeView::GroundBox>& box) {
    followView_ = false;
    placeArea(box);
}

void DownloadAreaPane::placeArea(const std::optional<GlobeView::GroundBox>& box) {
    area_ = box;
    outline_.clear();
    outlineKind_.clear();
    showArea();
    refresh();
}

void DownloadAreaPane::setOutline(const AreaOutline& outline, const QString& kind) {
    if (outline.size() < 3) {
        return;
    }
    GlobeView::GroundBox box{90.0, 180.0, -90.0, -180.0};
    for (const auto& p : outline) {
        box.west = std::min(box.west, p[0]);
        box.east = std::max(box.east, p[0]);
        box.south = std::min(box.south, p[1]);
        box.north = std::max(box.north, p[1]);
    }
    followView_ = false;
    area_ = box;
    outline_ = outline;
    outlineKind_ = kind;
    showArea();
    refresh();
}

void DownloadAreaPane::showArea() {
    if (hooks_.showArea) {
        hooks_.showArea(area_, outline_);
    }
}

offline::Area DownloadAreaPane::plannedArea() const {
    return offline::Area{area_->south, area_->west, area_->north, area_->east, outline_};
}

void DownloadAreaPane::setBasemap(const QString& id) {
    const int i = basemap_->findData(id);
    if (i >= 0) {
        basemap_->setCurrentIndex(i);
    }
}

void DownloadAreaPane::setZoomRange(int minZoom, int maxZoom) {
    minZoom_->setValue(minZoom);
    maxZoom_->setValue(maxZoom);
}

void DownloadAreaPane::setTerrain(bool on, int maxZoom) {
    terrain_->setChecked(on);
    terrainMax_->setValue(maxZoom);
}

void DownloadAreaPane::setFolder(const QString& folder) {
    folderPath_ = folder;
    showFolder();
    QSettings().setValue(QLatin1StringView(kFolderKey), folder);
}

void DownloadAreaPane::showFolder() {
    const QString full = QDir::toNativeSeparators(folderPath_);
    folder_->setToolTip(full);
    folder_->setText(folder_->fontMetrics().elidedText(full, Qt::ElideMiddle, std::max(80, folder_->width())));
}

void DownloadAreaPane::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    showFolder();
}

qint64 DownloadAreaPane::mapTiles() const {
    if (!area_ || basemap_->currentData().toString().isEmpty()) {
        return 0;
    }
    return offline::estimateTileCount(plannedArea(), minZoom_->value(), std::max(minZoom_->value(), maxZoom_->value()));
}

qint64 DownloadAreaPane::terrainTiles() const {
    if (!area_ || !terrain_->isChecked()) {
        return 0;
    }
    return offline::estimateTileCount(plannedArea(), 0, terrainMax_->value());
}

void DownloadAreaPane::refresh() {
    if (maxZoom_->value() < minZoom_->value()) {
        maxZoom_->setValue(minZoom_->value());
    }
    const QLocale locale;
    if (area_) {
        const double midLat = (area_->north + area_->south) / 2.0;
        const double heightKm = (area_->north - area_->south) * 111.32;
        const double widthKm = (area_->east - area_->west) * 111.32 * std::cos(midLat * 3.14159265358979 / 180.0);
        // Only hand-drawn outlines say how many points they have.
        const bool drawn = outlineKind_ == QLatin1String("Free Form") || outlineKind_ == QLatin1String("Lasso");
        const QString shape = outlineKind_.isEmpty() ? QString()
                              : drawn ? QStringLiteral("%1, %2 points\n").arg(outlineKind_).arg(outline_.size())
                                      : outlineKind_ + QLatin1Char('\n');
        areaText_->setText(shape + QStringLiteral("SW  %1, %2\nNE  %3, %4\n%5 × %6 km")
                               .arg(area_->south, 0, 'f', 4)
                               .arg(area_->west, 0, 'f', 4)
                               .arg(area_->north, 0, 'f', 4)
                               .arg(area_->east, 0, 'f', 4)
                               .arg(widthKm, 0, 'f', 1)
                               .arg(heightKm, 0, 'f', 1));
    } else {
        areaText_->setText(QStringLiteral("No area yet."));
    }
    const QString label = basemap_->currentData().toString().isEmpty()
                              ? QStringLiteral("Terrain")
                              : basemap_->currentText();
    if (!nameEdited_) {
        name_->setText(QStringLiteral("%1 · area · z%2–%3").arg(label).arg(minZoom_->value()).arg(maxZoom_->value()));
    }
    const qint64 map = mapTiles();
    const qint64 dem = terrainTiles();
    const qint64 addr = addressTiles();
    const qint64 tiles = map + dem;
    const qint64 bytes = map * kMapTileBytes + dem * kTerrainTileBytes + addr * kAddressTileBytes;
    QString text;
    if (tiles + addr == 0) {
        text = area_ ? QStringLiteral("Choose a basemap or terrain to save.") : QStringLiteral("Select an area first.");
    } else {
        text = QStringLiteral("<b>%1</b> tiles · about <b>%2</b>").arg(locale.toString(tiles), sizeText(bytes));
        if (map > 0 && dem > 0) {
            text += QStringLiteral("<br>%1 map, %2 terrain").arg(locale.toString(map), locale.toString(dem));
        }
        if (addr > 0) {
            text += QStringLiteral("<br>plus %1 address tiles").arg(locale.toString(addr));
        }
        if (tiles > kLargeTiles) {
            text += QStringLiteral("<br><span style=\"color:%1\">Large download — several minutes and significant data "
                                   "and storage.</span>")
                        .arg(theme::kWarn.name());
        }
    }
    estimate_->setText(text);
    start_->setEnabled(!busy() && tiles + addr > 0);
}

QString DownloadAreaPane::uniquePath(const QString& stem) const {
    QString clean = stem;
    clean.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|]")), QStringLiteral("-"));
    clean = clean.trimmed();
    if (clean.isEmpty()) {
        clean = QStringLiteral("Offline area");
    }
    const QDir dir(folderPath_);
    QString path = dir.filePath(clean + QStringLiteral(".pmtiles"));
    for (int n = 2; QFileInfo::exists(path); ++n) {
        path = dir.filePath(QStringLiteral("%1 (%2).pmtiles").arg(clean).arg(n));
    }
    return path;
}

bool DownloadAreaPane::download(bool confirm) {
    if (busy() || !area_) {
        return false;
    }
    const qint64 map = mapTiles();
    const qint64 dem = terrainTiles();
    const qint64 addr = addressTiles();
    if (map + dem + addr == 0) {
        return false;
    }
    if (confirm) {
        const QLocale locale;
        const QString question =
            QStringLiteral("Download the selected area?\n\n%1 tiles (about %2)\n%3%4\n\nIt downloads in the background; "
                           "you can keep using the map.")
                .arg(locale.toString(map + dem), sizeText(map * kMapTileBytes + dem * kTerrainTileBytes),
                     map > 0 ? QStringLiteral("Map: %1, zoom %2–%3").arg(basemap_->currentText()).arg(minZoom_->value()).arg(maxZoom_->value())
                             : QString(),
                     dem > 0 ? QStringLiteral("%1Terrain: zoom 0–%2").arg(map > 0 ? QStringLiteral("\n") : QString()).arg(terrainMax_->value())
                             : QString());
        const QString withAddresses =
            addr > 0 ? question + QStringLiteral("\n\nAlso saves address points: %1 tiles.").arg(locale.toString(addr)) : question;
        if (QMessageBox::question(this, QStringLiteral("Download Area"), withAddresses,
                                  QMessageBox::Yes | QMessageBox::Cancel, QMessageBox::Yes) != QMessageBox::Yes) {
            return false;
        }
    }
    if (!QDir().mkpath(folderPath_)) {
        onFailed(QStringLiteral("Cannot create the folder %1.").arg(QDir::toNativeSeparators(folderPath_)));
        return false;
    }
    pending_.clear();
    anyFailed_ = false;
    const QString name = name_->text().trimmed();
    if (const basemaps::Basemap* b = basemaps::byId(basemap_->currentData().toString().toStdString())) {
        DownloadJob job;
        job.name = name;
        job.urlTemplate = QString::fromStdString(b->urlTemplate);
        job.area = plannedArea();
        job.minZoom = minZoom_->value();
        job.maxZoom = std::max(minZoom_->value(), maxZoom_->value());
        job.attribution = QString::fromStdString(b->attribution);
        job.path = uniquePath(name);
        pending_.push_back(job);
    }
    if (terrain_->isChecked()) {
        DownloadJob job;
        job.name = QStringLiteral("Terrain DEM %1").arg(QDate::currentDate().toString(Qt::ISODate));
        job.urlTemplate = QString::fromLatin1(kTerrainUrl);
        job.area = plannedArea();
        job.minZoom = 0;
        job.maxZoom = terrainMax_->value();
        job.attribution = QString::fromUtf8(kTerrainAttribution);
        job.tileType = offline::TileType::Webp;
        job.terrain = true;
        job.path = uniquePath(pending_.empty() ? job.name : name + QStringLiteral(" terrain"));
        pending_.push_back(job);
    }
    addressesQueued_ = addr > 0;
    setRunning(true);
    startNext();
    return true;
}

void DownloadAreaPane::startNext() {
    if (pending_.empty() && addressesQueued_) {
        startAddresses();
        return;
    }
    if (pending_.empty()) {
        setRunning(false);
        emit allDone(!anyFailed_);
        return;
    }
    const DownloadJob job = pending_.front();
    pending_.erase(pending_.begin());
    QString why;
    if (!downloader_->start(job, &why)) {
        onFailed(why);
        return;
    }
    status_->setText(job.terrain ? QStringLiteral("Downloading terrain…") : QStringLiteral("Downloading the map…"));
    if (hooks_.log) {
        hooks_.log(QStringLiteral("Downloading %1 to %2").arg(job.name, QDir::toNativeSeparators(job.path)));
    }
}

void DownloadAreaPane::setRunning(bool on) {
    stop_->setVisible(on);
    bar_->setVisible(on);
    start_->setEnabled(!on);
    if (!on) {
        refresh();
    }
}

void DownloadAreaPane::onProgress(qint64 done, qint64 total, qint64 bytes) {
    bar_->setRange(0, static_cast<int>(std::max<qint64>(1, total)));
    bar_->setValue(static_cast<int>(done));
    const QLocale locale;
    const QString what = downloader_->job().terrain ? QStringLiteral("Terrain") : QStringLiteral("Map");
    status_->setText(QStringLiteral("%1: %2 of %3 tiles · %4")
                         .arg(what, locale.toString(done), locale.toString(total), sizeText(bytes)));
}

void DownloadAreaPane::onFinished(const DownloadOutcome& outcome) {
    const QLocale locale;
    const double ratio = outcome.planned > 0 ? static_cast<double>(outcome.result.written) /
                                                   static_cast<double>(outcome.planned)
                                             : 0.0;
    QString line = QStringLiteral("Saved %1 (%2, %3 tiles)")
                       .arg(QFileInfo(outcome.job.path).completeBaseName(),
                            sizeText(static_cast<qint64>(outcome.result.totalSize)),
                            locale.toString(static_cast<qint64>(outcome.result.written)));
    if (outcome.planned > 0 && ratio < 0.9) {
        line += QStringLiteral(". Only %1 of %2 planned tiles were saved (%3%). Some areas may need a retry.")
                    .arg(locale.toString(static_cast<qint64>(outcome.result.written)),
                         locale.toString(static_cast<qint64>(outcome.planned)))
                    .arg(static_cast<int>(std::lround(ratio * 100.0)));
    }
    status_->setText(line);
    if (hooks_.log) {
        hooks_.log(line);
    }
    if (hooks_.opened) {
        hooks_.opened(outcome.job.path, outcome.job.terrain);
    }
    startNext();
}

void DownloadAreaPane::onFailed(const QString& reason) {
    anyFailed_ = true;
    status_->setText(reason);
    if (hooks_.notify) {
        hooks_.notify(QStringLiteral("Download failed: %1").arg(reason));
    }
    startNext();
}

}  // namespace sa::app
