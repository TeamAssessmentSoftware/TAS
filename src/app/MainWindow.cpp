#include "MainWindow.h"
#include "MapRadial.h"
#include "Product.h"

#include <QAction>
#include <QActionGroup>
#include <QCloseEvent>
#include <QCoreApplication>
#include <QDateTime>
#include <QEvent>
#include <QFileIconProvider>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMouseEvent>
#include <QResizeEvent>
#include <QMenu>
#include <QPainter>
#include <QPixmap>
#include <QPlainTextEdit>
#include <QRegularExpression>
#include <QScreen>
#include <QSettings>
#include <QSignalBlocker>
#include <QSplitter>
#include <QStatusBar>
#include <QTabWidget>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>
#include <QWindow>

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>
#include <vector>

#include "StartLocation.h"
#include "Updater.h"
#ifdef SA_HAS_ENGINE
#include "MapData.h"
#endif
#include "ChatPane.h"
#include "CommandBar.h"
#include "CoordinateStrip.h"
#include "GnssAutoSearch.h"
#include "GnssLink.h"
#include "Icons.h"
#include "LayersPanel.h"
#include "MapsPane.h"
#include "NotificationCenter.h"
#include "ReceiverPanel.h"
#include "Ribbon.h"
#include "ShellSettings.h"
#include "SidePanel.h"
#include "Theme.h"
#ifdef SA_HAS_ENGINE
#include "TacticalMarkers.h"
#include "WeatherFeed.h"
#include "ReplayPanes.h"
#include "TakReplay.h"
#include "AttributeTable.h"
#include "AddressOverlays.h"
#include "CoordinatePane.h"
#include "GeoprocessingPane.h"
#include "GisLayerList.h"
#include "DigitalPointer.h"
#include "GisWorkbench.h"
#include "GlobeView.h"
#include "IdentifyPane.h"
#include "ItemPane.h"
#include "PrintLayout.h"
#include "ProfilePanel.h"
#include "SymbologyPane.h"
#include "TeamPane.h"
#include "UasPane.h"
#include "UasVideo.h"
#include "PluginManager.h"
#include "PluginsPane.h"
#include "ViewshedPane.h"
#include "sa/terrain/ProfileText.h"
#else
#include "MapCanvas.h"
#endif
#include "sa/basemaps/Basemap.h"
#include "sa/geo/CoordParse.h"
#include "sa/geo/Format.h"
#include "sa/geo/Utm.h"

#ifdef Q_OS_WIN
#include <QWindow>
#include <QtGui/qpa/qplatformwindow_p.h>
#include <dwmapi.h>
#include <windows.h>
#include <windowsx.h>
#endif

namespace sa::app {
namespace {

constexpr int kLayoutVersion = 5;
constexpr int kSideWidth = 380;
constexpr int kTaskWidth = 350;
constexpr int kBottomHeight = 240;

// Ask Windows for a dark title bar.
void useDarkTitleBar([[maybe_unused]] QWidget* w) {
#ifdef Q_OS_WIN
    const auto hwnd = reinterpret_cast<HWND>(w->winId());
    BOOL on = TRUE;
    // The attribute is 19 before Windows 10 build 18985.
    DwmSetWindowAttribute(hwnd, 20, &on, sizeof(on));
    DwmSetWindowAttribute(hwnd, 19, &on, sizeof(on));
#endif
}

#if defined(Q_OS_LINUX)
constexpr int kGripPx = 6;
constexpr int kGripCornerPx = 14;

class EdgeGrip final : public QWidget {
public:
    EdgeGrip(Qt::Edges edges, QWidget* parent) : QWidget(parent), edges_(edges) {
        setAttribute(Qt::WA_NoSystemBackground);
        setStyleSheet(QStringLiteral("background: transparent;"));
        const bool corner = (edges & (Qt::LeftEdge | Qt::RightEdge)) && (edges & (Qt::TopEdge | Qt::BottomEdge));
        if (!corner) {
            setCursor((edges & (Qt::LeftEdge | Qt::RightEdge)) ? Qt::SizeHorCursor : Qt::SizeVerCursor);
        } else if (edges == (Qt::TopEdge | Qt::LeftEdge) || edges == (Qt::BottomEdge | Qt::RightEdge)) {
            setCursor(Qt::SizeFDiagCursor);
        } else {
            setCursor(Qt::SizeBDiagCursor);
        }
        hide();
    }

    Qt::Edges edges() const { return edges_; }

protected:
    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton && window()->windowHandle() != nullptr) {
            window()->windowHandle()->startSystemResize(edges_);
            e->accept();
            return;
        }
        QWidget::mousePressEvent(e);
    }

private:
    Qt::Edges edges_;
};
#endif

QString notACoordinate(const QString& text) {
    return QStringLiteral("\"%1\" is not a coordinate this can read — decimal degrees, DMS, UTM or MGRS.")
        .arg(text);
}

}  // namespace

MainWindow::MainWindow(QWidget* parent) : QMainWindow(parent) {
#if defined(Q_OS_LINUX)
    if (!qEnvironmentVariableIsSet("SA_NATIVE_TITLEBAR") &&
        QGuiApplication::platformName() != QLatin1String("offscreen")) {
        setWindowFlag(Qt::FramelessWindowHint, true);
    }
#endif
    QTimer::singleShot(0, this, [this] { ensureTray(); });
    setWindowTitle(QStringLiteral(SA_PRODUCT_NAME));
    resize(1600, 950);

    canvas_ = new MapViewport;
#ifdef SA_HAS_ENGINE
    WorkbenchHost host;
    host.openTask = [this](QWidget* page) { openTaskWidget(page); };
    host.showBottom = [this](QWidget* tab) { showBottomPanel(tab); };
    host.notify = [this](const QString& line) { notify(line); };
    host.remember = [this](const QString& key, const QVariant& value) { remember(key, value); };

    host.log = [this](const QString& line) { log(line); };
    gis_ = new GisWorkbench(canvas_, this, host, this);
    connect(gis_, &GisWorkbench::projectChanged, this, [this](const QString& path) {
        setWindowTitle(path.isEmpty() ? QStringLiteral(SA_PRODUCT_NAME)
                                      : QStringLiteral("%1 — " SA_PRODUCT_NAME).arg(QFileInfo(path).completeBaseName()));
    });
#endif

    gnss_ = new GnssLink(this);
    autoSearch_ = new GnssAutoSearch(gnss_, this);
    connect(autoSearch_, &GnssAutoSearch::changed, this, &MainWindow::refreshGnss);
#ifdef SA_HAS_ENGINE
    gis_->setGnss(gnss_);
    connect(gis_, &GisWorkbench::locationChanged, this, &MainWindow::refreshGnss);
#endif
    connect(gnss_, &GnssLink::positionChanged, this, &MainWindow::onGnssPosition);
    connect(gnss_, &GnssLink::stateChanged, this, &MainWindow::refreshGnss);
    connect(gnss_, &GnssLink::message, this, &MainWindow::notify);

    buildActions();
    buildBasemapMenu();
    buildSettingsMenu();
    buildShell();
    buildStatusBar();
#ifdef SA_HAS_ENGINE
    buildMapWorkflows();
#endif

    notices_ = new NotificationCenter(this);
    noticePanel_ = new NotificationPanel(notices_, this);
    toasts_ = new ToastStack(canvas_);
    connect(notices_, &NotificationCenter::changed, this, [this] { commandBar_->setUnread(notices_->unread()); });
    connect(commandBar_, &CommandBar::bellClicked, this, [this] { noticePanel_->popUpUnder(commandBar_->bell()); });
    connect(commandBar_, &CommandBar::messagesClicked, this, [this] {
        const bool showing = !bottom_->isHidden() && bottom_->currentWidget() == output_;
        showBottomPanel(showing ? nullptr : output_);
    });
    connect(commandBar_, &CommandBar::connectedClicked, this, [this] {
        if (teamPage_ >= 0) {
            openTaskPane(teamPage_);
        }
    });
    connect(commandBar_, &CommandBar::minimizeRequested, this, &QWidget::showMinimized);
    connect(commandBar_, &CommandBar::maximizeRequested, this, [this] { isMaximized() ? showNormal() : showMaximized(); });
    connect(commandBar_, &CommandBar::closeRequested, this, &QWidget::close);
    commandBar_->setTitle(windowTitle());
    connect(this, &QWidget::windowTitleChanged, commandBar_, &CommandBar::setTitle);

    // The switches start in a state the viewport has to be told about.
    canvas_->setGraticuleVisible(actGraticule_->isChecked());
    canvas_->setUtmGridVisible(actUtmGrid_->isChecked());
#ifdef SA_HAS_ENGINE
    canvas_->setMetric(actMetric_->isChecked());
    profilePanel_->setMetricFirst(actMetric_->isChecked());
    // The palette and the opacities first, so a slope layer restored on is made in them.
    canvas_->setColourBlind(actColourBlind_->isChecked());
    canvas_->setSlopeAngleOpacity(
        QSettings().value(keys::kSlopeAngleOpacity, GlobeView::kDefaultSlopeOpacity).toDouble());
    canvas_->setSlopeAspectOpacity(
        QSettings().value(keys::kSlopeAspectOpacity, GlobeView::kDefaultSlopeOpacity).toDouble());
    canvas_->setSlopeAngleVisible(actSlopeAngle_->isChecked());
    canvas_->setSlopeAspectVisible(actSlopeAspect_->isChecked());
    canvas_->setSunShadeOpacity(QSettings().value(keys::kSunShadeOpacity, 0.55).toDouble());
    canvas_->setTerrainBandsOpacity(QSettings().value(keys::kTerrainBandsOpacity, 0.6).toDouble());
    applySunShade();
    applyTerrainBands();
    canvas_->setBuildingsVisible(actBuildings_->isChecked());
    canvas_->setSkyVisible(actSky_->isChecked());
#endif

#ifdef SA_HAS_ENGINE
    QTimer::singleShot(0, this, [this] { startPlugins(); });
    QTimer::singleShot(2500, this, [this] {
        applyGpsType(QSettings().value(QStringLiteral("gps/type"), QStringLiteral("external")).toString());
    });
#endif

    connect(canvas_, &MapViewport::cursorMoved, this, &MainWindow::onCursorMoved);
    connect(canvas_, &MapViewport::cursorLeft, this, &MainWindow::onCursorLeft);
    connect(canvas_, &MapViewport::viewChanged, this, &MainWindow::onViewChanged);
    connect(canvas_, &MapViewport::contextReady, this, &MainWindow::onContextReady);
    connect(canvas_, &MapViewport::basemapChanged, this, &MainWindow::onBasemapChanged);
#ifdef SA_HAS_ENGINE
    connect(canvas_, &GlobeView::cursorElevation, this, &MainWindow::showElevation);
    weather_ = new WeatherFeed(this);
    connect(weather_, &WeatherFeed::updated, this, &MainWindow::refreshLocationCard);
    connect(canvas_->locationCard(), &LocationCard::setLocationRequested, this, [this] { gis_->pickManualLocation(); });
    connect(canvas_->locationCard(), &LocationCard::centreRequested, this, [this] {
        if (const auto me = gis_->selfPosition(120000)) {
            canvas_->goTo(me->first, me->second);
        }
    });
    connect(canvas_->locationCard(), &LocationCard::clearLocationRequested, this, &MainWindow::turnOffLocation);
    connect(canvas_->locationCard(), &LocationCard::weatherRequested, this, [this] { weather_->refresh(); });
    connect(canvas_, &GlobeView::selfElevation, this, [this](double lat, double lon, std::optional<double> metres) {
        selfElevationAt_ = std::make_pair(lat, lon);
        selfElevationM_ = metres;
        refreshLocationCard();
    });
    connect(canvas_, &GlobeView::message, this, &MainWindow::notify);
    connect(canvas_, &GlobeView::profileStarted, this, [this](const QString& name) {
        profilePanel_->showLoading(name);
        showBottomPanel(profilePanel_);
    });
    connect(canvas_, &GlobeView::profileReady, this,
            [this](const QString& name, const terrain::ProfileSummary& summary) {
                profilePanel_->showProfile(name, summary);
                const bool metric = actMetric_->isChecked();
                const auto height = [metric](double metres) {
                    return QString::fromStdString(terrain::elevationBoth(metres, metric));
                };
                log(QStringLiteral("Elevation profile, %1: %2 — gain %3, loss %4, lowest %5, highest %6.")
                        .arg(name, QString::fromStdString(terrain::distanceBoth(summary.totalDistanceM, metric)),
                             height(summary.gainM), height(summary.lossM), height(summary.minM),
                             height(summary.maxM)));
            });
    connect(canvas_, &GlobeView::profileFailed, this, [this](const QString& name, const QString& reason) {
        profilePanel_->showReason(name, reason);
        log(QStringLiteral("Elevation profile, %1: %2").arg(name, reason));
    });
    connect(canvas_, &GlobeView::profileCleared, this, [this] {
        profilePanel_->clear();
        // The panel came up for the profile.
        if (!bottom_->isHidden() && bottom_->currentWidget() == profilePanel_) {
            showBottomPanel(nullptr);
        }
    });
    connect(canvas_, &GlobeView::contextRequested, this,
            [this](double lat, double lon, const QPoint& globalPos) {
                for (const MapHit& hit : gis_->hitTest(canvas_->mapFromGlobal(globalPos))) {
                    if (hit.live && hit.layerName == QLatin1String(DigitalPointer::kLayerName)) {
                        openItemRadial(hit, hit.at.lat, hit.at.lon);
                        return;
                    }
                }
                openPlacementRadial(lat, lon);
            });
    // The ribbon's tools lit for the one armed, whichever way it was armed.
    connect(canvas_, &GlobeView::toolChanged, this, [this](MapTool tool) {
        const std::pair<QAction*, MapTool> tools[] = {{actMeasureDistance_, MapTool::Distance},
                                                      {actMeasureArea_, MapTool::Area},
                                                      {actMeasureBearing_, MapTool::Bearing},
                                                      {actProfile_, MapTool::Profile},
                                                      {actViewshed_, MapTool::Viewshed},
                                                      {actPointInfo_, MapTool::PointInfo}};
        for (const auto& [action, which] : tools) {
            const QSignalBlocker quiet(action);
            action->setChecked(which == tool);
        }
    });
#else
    connect(canvas_, &MapCanvas::sourceProblem, this, &MainWindow::onSourceProblem);
#endif

    // The fix's age, and its stale label, move with the clock.
    auto* tick = new QTimer(this);
    connect(tick, &QTimer::timeout, this, &MainWindow::refreshGnss);
    tick->start(1000);

    restoreArchives();
    restoreLayout();
    if (!hadSavedView_) {
        openNearUser();
    }
    log(QStringLiteral(SA_PRODUCT_NAME " %1 (build %2)").arg(QStringLiteral(SA_VERSION)).arg(SA_BUILD));
#ifdef SA_HAS_ENGINE
    log(QStringLiteral("Terrain engine: Cesium Native 0.66 — a 3D globe on Mapterhorn elevation."));
    log(QStringLiteral("Drag to pan · right-drag, middle-drag or Ctrl/Shift+drag to tilt and turn · wheel to zoom · "
                       "double-click to fly in."));
#else
    if (const QStringList purged = canvas_->purgedTileCaches(); !purged.isEmpty()) {
        log(QStringLiteral("Removed stored tiles for %1 — their providers' terms do not allow "
                           "offline storage, and an earlier build kept them anyway.")
                .arg(purged.join(QStringLiteral(", "))));
    }
    log(QStringLiteral("Terrain engine: NOT BUILT — configure with --preset windows for the globe. "
                       "This viewport is a Web Mercator raster preview."));
#endif

    onBasemapChanged(canvas_->basemapId());
    onViewChanged();
    refreshGnss();
}

void MainWindow::setScripted(bool on) {
    Q_UNUSED(on);
#ifdef SA_HAS_ENGINE
    if (plugins_ != nullptr) {
        plugins_->setInteractive(!on);
    }
#endif
}

namespace {

// Notices a person touching the map.
class MapInputWatch : public QObject {
public:
    MapInputWatch(bool* touched, QObject* parent) : QObject(parent), touched_(touched) {}

protected:
    bool eventFilter(QObject*, QEvent* event) override {
        switch (event->type()) {
            case QEvent::MouseButtonPress:
            case QEvent::Wheel:
            case QEvent::KeyPress:
            case QEvent::TouchBegin:
                *touched_ = true;
                break;
            default:
                break;
        }
        return false;
    }

private:
    bool* touched_;
};

}  // namespace

void MainWindow::openNearUser() {
    auto* watch = new MapInputWatch(&userMovedMap_, this);
    canvas_->installEventFilter(watch);
    auto* locator = new StartLocation(this);
    locator->locate([this, watch, locator](std::optional<StartPlace> place) {
        canvas_->removeEventFilter(watch);
        watch->deleteLater();
        locator->deleteLater();
        if (!place || userMovedMap_) {
            return;
        }
#ifdef SA_HAS_ENGINE
        canvas_->flyTo(place->lat, place->lon, place->rangeM);
#else
        canvas_->setCentre(place->lat, place->lon);
        canvas_->setZoom(place->rangeM >= StartLocation::kTimeZoneRangeM ? 5.0 : 9.0);
#endif
        if (!place->label.isEmpty()) {
            log(QStringLiteral("Opened over your area (%1). The map remembers your view from now on.").arg(place->label));
        }
    });
}

bool MainWindow::startsMaximized() const { return QSettings().value(QStringLiteral("layout/maximized"), true).toBool(); }

void MainWindow::centreOnScreen(QWidget* dialog) const {
    QScreen* screen = windowHandle() != nullptr ? windowHandle()->screen() : nullptr;
    if (screen == nullptr) {
        screen = QGuiApplication::primaryScreen();
    }
    if (screen == nullptr) {
        return;
    }
    const QRect area = screen->availableGeometry();
    dialog->adjustSize();
    const QSize size = dialog->size().boundedTo(area.size());
    dialog->resize(size);
    dialog->move(area.x() + (area.width() - size.width()) / 2, area.y() + (area.height() - size.height()) / 2);
}

void MainWindow::startUpdater() {
    if (updater_ != nullptr) {
        return;
    }
#ifdef SA_HAS_ENGINE
    if (mapData_ != nullptr) {
        mapData_->update();
    }
#endif
    updater_ = new Updater(QStringLiteral(SA_VERSION), [this](const QString& line) { log(line); }, this);
    connect(updater_, &Updater::quitRequested, this, &QWidget::close);
    updater_->start();
}

// -- the frame ------------------------------------------------------------------------

void MainWindow::buildShell() {
    commandBar_ = new CommandBar(buildAppMenu());
    connect(commandBar_, &CommandBar::searchSubmitted, this, &MainWindow::onSearchSubmitted);
    ribbon_ = buildRibbon();
    commandBar_->setTabs(ribbon_->tabStrip());
    commandBar_->setCollapseAction(actCollapseRibbon_);
    connect(ribbon_, &Ribbon::collapsedChanged, this, [this](bool on) {
        actCollapseRibbon_->setChecked(on);
        remember(QStringLiteral("shell/ribbonCollapsed"), on);
    });

    auto* top = new QWidget;
    auto* topColumn = new QVBoxLayout(top);
    topColumn->setContentsMargins(0, 0, 0, 0);
    topColumn->setSpacing(0);
    topColumn->addWidget(commandBar_);
    topColumn->addWidget(ribbon_);
    setMenuWidget(top);

    contents_ = new SidePanel(QStringLiteral("left"));
    contents_->addPage(QStringLiteral("Overlay Manager"), buildLayersPanel(), QStringLiteral("layers"));
    connect(contents_, &SidePanel::closeRequested, this, [this] { showContents(false); });
    tasks_ = new SidePanel(QStringLiteral("right"));
#ifdef SA_HAS_ENGINE
    mapsPane_ = new MapsPane;
    mapsPane_->addTab(QStringLiteral("Imagery"), basemapMenu_, {actDownloadArea_, actOpenMapArchive_});
    auto* offline = new QMenu(this);
    offline->addAction(actDownloadArea_);
    offline->addAction(actOpenMapArchive_);
    offline->addAction(actOpenTerrainArchive_);
    offline->addAction(actAddTileset_);
    offline->addAction(gis_->actImagery);
    mapsPane_->addTab(QStringLiteral("Offline"), offline, {actDownloadArea_});
    mapsPane_->addTab(QStringLiteral("Favs"), gis_->bookmarkMenu(), {gis_->actAddBookmark});
    connect(canvas_, &MapViewport::basemapChanged, mapsPane_, &MapsPane::refresh);
    mapsPage_ = tasks_->addPage(QStringLiteral("Maps & Favorites"), mapsPane_, QStringLiteral("map"));
    pointInfoPage_ = tasks_->addPage(QStringLiteral("Point Info"), buildPointInfoPane(), QStringLiteral("info"));
    viewshedPage_ = tasks_->addPage(QStringLiteral("Viewshed"), buildViewshedPane(), QStringLiteral("visibility"));
    downloadPage_ = tasks_->addPage(QStringLiteral("Download Area"), buildDownloadPane(), QStringLiteral("download_for_offline"));
    teamPage_ = tasks_->addPage(QStringLiteral("Contacts"), buildTeamPane(), QStringLiteral("groups"));
    uasPage_ = tasks_->addPage(QStringLiteral("UAS Tool"), buildUasPane(), QStringLiteral("drone"));
    buildPlugins();
    pluginsPage_ = tasks_->addPage(QStringLiteral("Plugin Manager"), pluginsPane_, QStringLiteral("extension"));
    chatPane_ = new ChatPane([this](const QString& text) { return sendTeamChat(text); });
    chatPage_ = tasks_->addPage(QStringLiteral("TAK Chat"), chatPane_, QStringLiteral("chat"));
    taskPages_[gis_->symbology()] = tasks_->addPage(QStringLiteral("Symbology"), gis_->symbology(), QStringLiteral("palette"));
    taskPages_[gis_->tools()] = tasks_->addPage(QStringLiteral("Geoprocessing"), gis_->tools(), QStringLiteral("handyman"));
    taskPages_[gis_->identify()] = tasks_->addPage(QStringLiteral("Identify"), gis_->identify(), QStringLiteral("ads_click"));
    taskPages_[gis_->coordinates()] = tasks_->addPage(QStringLiteral("Convert Coordinates"), gis_->coordinates(), QStringLiteral("my_location"));
    taskPages_[gis_->items()] = tasks_->addPage(QStringLiteral("Properties"), gis_->items(), QStringLiteral("edit_note"));
#endif
    receiverPage_ = tasks_->addPage(QStringLiteral("Device Manager"), buildReceiverPanel(), QStringLiteral("satellite_alt"));
    connect(tasks_, &SidePanel::closeRequested, this, [this] { openTaskPane(-1); });

    output_ = new QPlainTextEdit;
    output_->setReadOnly(true);
    output_->setFont(theme::mono(11));
    output_->setFrameShape(QFrame::NoFrame);
    bottom_ = new QTabWidget;
    bottom_->setDocumentMode(true);
#ifdef SA_HAS_ENGINE
    profilePanel_ = new ProfilePanel;
    bottom_->addTab(gis_->table(), QStringLiteral("Attribute Table"));
    bottom_->addTab(profilePanel_, QStringLiteral("Elevation Profile"));
    if (uasVideo_ != nullptr) {
        bottom_->addTab(uasVideo_, QStringLiteral("Video Player"));
    }
#endif
    bottom_->addTab(output_, QStringLiteral("Messages"));
    auto* hide = new QToolButton;
    hide->setProperty("role", "rowAction");
    hide->setIcon(icons::icon(QStringLiteral("close")));
    hide->setIconSize(QSize(theme::kIcon, theme::kIcon));
    hide->setToolTip(QStringLiteral("Close"));
    hide->setFocusPolicy(Qt::TabFocus);
    connect(hide, &QToolButton::clicked, this, [this] {
#ifdef SA_HAS_ENGINE
        if (replay_ != nullptr && bottom_->currentWidget() == replay_->timeline()) {
            replay_->close();
            return;
        }
#endif
        showBottomPanel(nullptr);
    });
    bottom_->setCornerWidget(hide, Qt::TopRightCorner);
    connect(bottom_, &QTabWidget::currentChanged, this, [this] {
        actMessages_->setChecked(!bottom_->isHidden() && bottom_->currentWidget() == output_);
    });

    stack_ = new QSplitter(Qt::Vertical);
    stack_->addWidget(canvas_);
    stack_->addWidget(bottom_);
    stack_->setStretchFactor(0, 1);
    stack_->setStretchFactor(1, 0);
    stack_->setCollapsible(0, false);
    stack_->setHandleWidth(2);
    bottom_->hide();

    sides_ = new QSplitter(Qt::Horizontal);
    sides_->addWidget(contents_);
    sides_->addWidget(stack_);
    sides_->addWidget(tasks_);
    sides_->setStretchFactor(0, 0);
    sides_->setStretchFactor(1, 1);
    sides_->setStretchFactor(2, 0);
    for (int i = 0; i < 3; ++i) {
        sides_->setCollapsible(i, false);
    }
    sides_->setHandleWidth(1);
    sides_->setSizes({kSideWidth, 1000, kTaskWidth});
    contents_->hide();
    tasks_->hide();
    setCentralWidget(sides_);
}

void MainWindow::buildStatusBar() {
    QStatusBar* bar = statusBar();
    bar->setSizeGripEnabled(false);
    bar->setFixedHeight(24);
    auto* crosshair = new QLabel;
    crosshair->setPixmap(icons::pixmap(QStringLiteral("my_location"), 18, theme::kText));
    crosshair->setToolTip(QStringLiteral("Under the pointer, or the middle of the map"));
    bar->addWidget(crosshair);
    coordStrip_ = new CoordinateStrip;
    bar->addWidget(coordStrip_);
    elevValue_ = new QLabel;
    elevValue_->setFont(theme::ui(12));
    elevValue_->setToolTip(QStringLiteral("Ground elevation under the pointer"));
    bar->addWidget(elevValue_);
    showElevation(std::numeric_limits<double>::quiet_NaN());

    messageValue_ = new QLabel;
    messageValue_->setProperty("role", "caption");
    messageValue_->setFont(theme::ui(12));
    messageValue_->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
    bar->addWidget(messageValue_, 1);
    messageTimer_ = new QTimer(this);
    messageTimer_->setSingleShot(true);
    messageTimer_->setInterval(8000);
    connect(messageTimer_, &QTimer::timeout, messageValue_, &QLabel::clear);

    creditValue_ = new QLabel;
    creditValue_->setProperty("role", "caption");
    creditValue_->setFont(theme::ui(11));
    creditValue_->setToolTip(QStringLiteral("The basemap's license credit"));
    bar->addPermanentWidget(creditValue_);
#ifdef SA_HAS_ENGINE
    creditValue_->setText(canvas_->attribution());
    connect(canvas_, &MapViewport::attributionChanged, creditValue_, &QLabel::setText);
#endif
    bar->addPermanentWidget(commandBar_->messages());
    bar->addPermanentWidget(commandBar_->connected());
}

void MainWindow::fitSides() {
    const int left = contents_->isHidden() ? 0 : sideWidth_;
    const int right = tasks_->isHidden() ? 0 : taskWidth_;
    sides_->setSizes({left, (std::max)(200, sides_->width() - left - right), right});
}

void MainWindow::showContents(bool on) {
    const bool was = !contents_->isHidden();
    if (was && !on) {
        sideWidth_ = contents_->width();
    }
    contents_->setVisible(on);
    if (on) {
        if (!was) {
            fitSides();
        }
        contents_->showPage(0);
    } else {
        contents_->closeAll();
    }
    actContents_->setChecked(on);
}

void MainWindow::openTaskPane(int page) {
    if (page < 0) {
        if (!tasks_->isHidden()) {
            taskWidth_ = tasks_->width();
        }
        tasks_->closeAll();
        tasks_->hide();
        return;
    }
    if (tasks_->isHidden()) {
        tasks_->show();
        fitSides();
    }
    tasks_->showPage(page);
}

void MainWindow::closeTaskPage(int page) { tasks_->closePage(page); }

void MainWindow::openTaskWidget(QWidget* page) {
    const auto it = taskPages_.find(page);
    if (it != taskPages_.end()) {
        openTaskPane(it->second);
    }
}

void MainWindow::toggleTaskPane(int page) {
    if (!tasks_->isHidden() && tasks_->currentPage() == page) {
        closeTaskPage(page);
    } else {
        openTaskPane(page);
    }
}

void MainWindow::showBottomPanel(QWidget* tab) {
    if (tab == nullptr) {
        bottom_->hide();
    } else {
        bottom_->setCurrentWidget(tab);
        if (bottom_->isHidden()) {
            bottom_->show();
            const QList<int> sizes = stack_->sizes();
            if (sizes.size() == 2 && sizes[1] < 120) {
                const int total = sizes[0] + sizes[1];
                // The parentheses avoid the max macro from windows.h.
                stack_->setSizes({(std::max)(0, total - kBottomHeight), kBottomHeight});
            }
        }
    }
    actMessages_->setChecked(!bottom_->isHidden() && bottom_->currentWidget() == output_);
    if (actMessages_->isChecked()) {
        unseenMessages_ = 0;
        commandBar_->setMessages(0);
    }
}

QStringList MainWindow::panelNames() {
    return {QStringLiteral("contents"), QStringLiteral("maps"), QStringLiteral("chat"), QStringLiteral("plugins"),
            QStringLiteral("viewshed"), QStringLiteral("pointinfo"), QStringLiteral("receiver"), QStringLiteral("symbology"),
            QStringLiteral("tools"), QStringLiteral("identify"), QStringLiteral("coordinates"), QStringLiteral("team"),
            QStringLiteral("uas"), QStringLiteral("download"), QStringLiteral("table"), QStringLiteral("none")};
}

bool MainWindow::showPanel(const QString& name) {
    if (name.contains(QLatin1Char(','))) {
        bool all = true;
        for (const QString& part : name.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            all = showPanel(part) && all;
        }
        return all;
    }
    const QString key = name.trimmed().toLower();
    if (key == QStringLiteral("contents") || key == QStringLiteral("layers") || key == QStringLiteral("overlays")) {
        showContents(true);
    } else if (key == QStringLiteral("maps") && mapsPage_ >= 0) {
        openTaskPane(mapsPage_);
    } else if (key == QStringLiteral("chat") && chatPage_ >= 0) {
        openTaskPane(chatPage_);
    } else if (key == QStringLiteral("plugins") && pluginsPage_ >= 0) {
        openTaskPane(pluginsPage_);
    } else if (key == QStringLiteral("viewshed") && viewshedPage_ >= 0) {
        openTaskPane(viewshedPage_);
    } else if (key == QStringLiteral("pointinfo") && pointInfoPage_ >= 0) {
        openTaskPane(pointInfoPage_);
    } else if (key == QStringLiteral("receiver")) {
        openTaskPane(receiverPage_);
#ifdef SA_HAS_ENGINE
    } else if (key == QStringLiteral("symbology")) {
        gis_->symbology()->showLayer(gis_->document()->active());
        openTaskWidget(gis_->symbology());
    } else if (key == QStringLiteral("tools")) {
        openTaskWidget(gis_->tools());
    } else if (key == QStringLiteral("identify")) {
        openTaskWidget(gis_->identify());
    } else if (key == QStringLiteral("coordinates")) {
        openTaskWidget(gis_->coordinates());
    } else if (key == QStringLiteral("team") && teamPage_ >= 0) {
        openTaskPane(teamPage_);
    } else if (key == QStringLiteral("uas") && uasPage_ >= 0) {
        openTaskPane(uasPage_);
    } else if (key == QStringLiteral("download")) {
        openDownloadPane();
    } else if (key == QStringLiteral("table")) {
        showBottomPanel(gis_->table());
#endif
    } else if (key == QStringLiteral("none")) {
        showContents(false);
        openTaskPane(-1);
    } else {
        notify(QStringLiteral("No pane called \"%1\": %2.").arg(name, panelNames().join(QStringLiteral(", "))));
        return false;
    }
    return true;
}

void MainWindow::resetLayout() {
    showContents(false);
    openTaskPane(-1);
    showBottomPanel(nullptr);
    sideWidth_ = kSideWidth;
    taskWidth_ = kTaskWidth;
    fitSides();
}

// -- capture ----------------------------------------------------------------------------

void MainWindow::openBasemap(const QString& id) {
#ifdef SA_HAS_ENGINE
    if (!GlobeView::styleFileFor(id).isEmpty()) {
        canvas_->setBasemap(id);
        return;
    }
#endif
    if (basemaps::byId(id.toStdString()) == nullptr) {
        notify(QStringLiteral("No basemap with id '%1' — ignoring.").arg(id));
        return;
    }
    canvas_->setBasemap(id);
}

QPixmap MainWindow::grabWithMap() {
    QPixmap shot = grab();
    if (canvas_ != nullptr) {
        const QImage fb = canvas_->grabFramebuffer();
        const QPoint at = canvas_->mapTo(this, QPoint(0, 0));
        QPainter p(&shot);
        p.drawImage(QRect(at, canvas_->size()), fb);
        // Puts the attribution back over the map.
        for (QWidget* child : canvas_->findChildren<QWidget*>(Qt::FindDirectChildrenOnly)) {
            if (child->isVisible()) {
                child->render(&p, at + child->pos(), QRegion(), QWidget::DrawChildren);
            }
        }
    }
    return shot;
}

void MainWindow::setNightMode([[maybe_unused]] const QString& mode) {
#ifdef SA_HAS_ENGINE
    const qsizetype index = QStringList{QStringLiteral("off"), QStringLiteral("dim"), QStringLiteral("red")}.indexOf(mode.toLower());
    if (index >= 0 && nightMenu_ != nullptr) {
        nightMenu_->actions().at(index)->trigger();
    }
#endif
}

void MainWindow::showMapLegend([[maybe_unused]] bool on) {
#ifdef SA_HAS_ENGINE
    gis_->actMapLegend->setChecked(on);
#endif
}

bool MainWindow::printLayout(const QString& path) {


#ifdef SA_HAS_ENGINE
    return renderLayout(path, canvas_, gis_->document(), gis_->map(), QStringLiteral("Map"), QString(),
                        QStringLiteral("Letter"), true, true);
#else
    Q_UNUSED(path);
    return false;
#endif
}

bool MainWindow::mapSettled() const {

#ifdef SA_HAS_ENGINE
    return canvas_->settled() && !gis_->tools()->busy() && pendingTool_.isEmpty() &&
           (addresses_ == nullptr || !addresses_->busy());
#else
    return true;
#endif
}

// -- state ------------------------------------------------------------------------------

QString MainWindow::formatDd(double lat, double lon) {
    return QStringLiteral("%1°, %2°").arg(lat, 0, 'f', 5).arg(lon, 0, 'f', 5);
}

void MainWindow::updateStatus(double lat, double lon, bool fromCursor) {
    statusLat_ = lat;
    statusLon_ = lon;
    coordStrip_->setPosition(lat, lon, fromCursor);
#ifdef SA_HAS_ENGINE
    if (rangeValue_ != nullptr) {
        const auto me = fromCursor && gis_ != nullptr ? gis_->selfPosition(120000) : std::nullopt;
        rangeValue_->setText(me ? tactical::rangeBearing(me->first, me->second, lat, lon, actMetric_->isChecked()) : QString());
    }
#endif
}

void MainWindow::showElevation(double metres) {
    elevationKnown_ = std::isfinite(metres);
    elevationM_ = metres;
#ifdef SA_HAS_ENGINE
    const bool metric = actMetric_ != nullptr && actMetric_->isChecked();
#else
    const bool metric = false;
#endif
    const QString unit = metric ? QStringLiteral("m MSL") : QStringLiteral("ft MSL");
    if (!elevationKnown_) {
        elevValue_->setText(QStringLiteral("---  %1").arg(unit));
        return;
    }
    const double value = metric ? metres : metres / 0.3048;
    elevValue_->setText(QStringLiteral("%1  %2").arg(QLocale(QLocale::English).toString(static_cast<qlonglong>(std::llround(value))), unit));
}

QString MainWindow::basemapLabel(const QString& id) const {
    if (const basemaps::Basemap* b = basemaps::byId(id.toStdString())) {
        return QString::fromStdString(b->label);
    }
#ifdef SA_HAS_ENGINE
    if (const auto archive = canvas_->mapArchive(id)) {
        return archive->label;
    }
#endif
    return id;
}

void MainWindow::log(const QString& line) {
    output_->appendPlainText(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")) +
                             QStringLiteral("  ") + line);
}

void MainWindow::notify(const QString& line) {
    log(line);
    if (bottom_ == nullptr || bottom_->isHidden() || bottom_->currentWidget() != output_) {
        commandBar_->setMessages(++unseenMessages_);
    }
    messageValue_->setText(line);
    messageValue_->setToolTip(line);
    messageTimer_->start();
}

void MainWindow::ensureTray() {
    if (tray_ != nullptr || !QSystemTrayIcon::isSystemTrayAvailable()) {
        return;
    }
    QIcon icon = windowIcon();
    if (icon.isNull()) {
        icon = QFileIconProvider().icon(QFileInfo(QCoreApplication::applicationFilePath()));
    }
    tray_ = new QSystemTrayIcon(icon, this);
    auto* menu = new QMenu(this);
    menu->addAction(icons::icon(QStringLiteral("map")), QStringLiteral("Open " SA_PRODUCT_NAME), this, [this] {
        showNormal();
        raise();
        activateWindow();
    });
    menu->addSeparator();
    menu->addAction(icons::icon(QStringLiteral("logout")), QStringLiteral("Quit"), this, [this] { close(); });
    tray_->setContextMenu(menu);
    connect(tray_, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason reason) {
        if (reason == QSystemTrayIcon::Trigger || reason == QSystemTrayIcon::DoubleClick) {
            showNormal();
            raise();
            activateWindow();
        }
    });
    connect(tray_, &QSystemTrayIcon::messageClicked, this, [this] {
        showNormal();
        raise();
        activateWindow();
    });
    setTrayDetail(trayDetail_);
    tray_->show();
}

void MainWindow::setTrayDetail(const QString& detail) {
    trayDetail_ = detail;
    if (tray_ == nullptr) {
        return;
    }
    QStringList parts{QStringLiteral(SA_PRODUCT_NAME " running")};
    if (!detail.isEmpty()) {
        parts << detail;
    }
    tray_->setToolTip(parts.join(QStringLiteral(" · ")));
}

void MainWindow::alert(const QString& title, const QString& text, std::function<void()> action) {
    if (notices_ != nullptr) {
        notices_->add(title, text, action);
    }
    if (isActiveWindow() && !isMinimized()) {
        if (toasts_ != nullptr) {
            toasts_->push(title, text, std::move(action));
        }
        return;
    }
    ensureTray();
    if (tray_ != nullptr && QSystemTrayIcon::supportsMessages()) {
        tray_->showMessage(title, text, QSystemTrayIcon::Information, 8000);
    }
}

void MainWindow::refreshConnected() {
#ifdef SA_HAS_ENGINE
    int count = 0;
    if (teamPane_ != nullptr) {
        count += teamPane_->peopleCount();
    }
    commandBar_->setConnected(count);
    if (chatPane_ != nullptr) {
        chatPane_->setConnected(count);
    }
#endif
}

bool MainWindow::sendTeamChat(const QString& text) {
#ifdef SA_HAS_ENGINE
    const QString body = text.trimmed();
    if (body.isEmpty()) {
        return false;
    }
    bool sent = false;
    if (teamPane_ != nullptr) {
        sent = teamPane_->sendTak(body) || sent;
    }
    if (!sent) {
        notify(QStringLiteral("Nobody to send to yet: turn on the mesh or connect to a TAK server."));
        return false;
    }
    if (chatPane_ != nullptr) {
        chatPane_->appendMessage(QStringLiteral("You"), body, true);
    }
    return true;
#else
    Q_UNUSED(text);
    return false;
#endif
}

void MainWindow::teamChatArrived(const QString& from, const QString& text) {
#ifdef SA_HAS_ENGINE
    if (chatPane_ != nullptr) {
        chatPane_->appendMessage(from, text, false);
    }
    log(QStringLiteral("Chat from %1: %2").arg(from, text));
    alert(from, text, [this] { openTeamChat(); });
#else
    Q_UNUSED(from);
    Q_UNUSED(text);
#endif
}

void MainWindow::teamPeopleChanged() {
#ifdef SA_HAS_ENGINE
    refreshConnected();
#endif
}

void MainWindow::openTeamChat() {
#ifdef SA_HAS_ENGINE
    openTaskPane(chatPage_);
    if (chatPane_ != nullptr) {
        chatPane_->focusInput();
    }
#endif
}

#ifdef Q_OS_WIN
namespace {

int frameThickness(HWND hwnd) {
    const UINT dpi = GetDpiForWindow(hwnd);
    return GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi) + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
}

int captionHeight(HWND hwnd) { return GetSystemMetricsForDpi(SM_CYCAPTION, GetDpiForWindow(hwnd)); }

}  // namespace
#endif

void MainWindow::enableCustomChrome() {
#ifdef Q_OS_WIN
    if (qEnvironmentVariableIsSet("SA_NATIVE_TITLEBAR")) {
        return;
    }
    winId();
    if (windowHandle() == nullptr ||
        windowHandle()->nativeInterface<QNativeInterface::Private::QWindowsWindow>() == nullptr) {
        return;
    }
    customChrome_ = true;
    commandBar_->setWindowControls(true);
    applyChromeMargins();
    commandBar_->setMaximized(isMaximized());
#elif defined(Q_OS_LINUX)
    if (!windowFlags().testFlag(Qt::FramelessWindowHint) || customChrome_) {
        return;
    }
    customChrome_ = true;
    commandBar_->setWindowControls(true);
    commandBar_->setMaximized(isMaximized());
    commandBar_->installEventFilter(this);
    for (const Qt::Edges edges : {Qt::Edges(Qt::LeftEdge), Qt::Edges(Qt::RightEdge), Qt::Edges(Qt::TopEdge),
                                  Qt::Edges(Qt::BottomEdge), Qt::TopEdge | Qt::LeftEdge, Qt::TopEdge | Qt::RightEdge,
                                  Qt::BottomEdge | Qt::LeftEdge, Qt::BottomEdge | Qt::RightEdge}) {
        grips_.push_back(new EdgeGrip(edges, this));
    }
    placeGrips();
#endif
}

void MainWindow::placeGrips() {
#if defined(Q_OS_LINUX)
    const bool show = customChrome_ && !(windowState() & (Qt::WindowMaximized | Qt::WindowFullScreen));
    const int w = width();
    const int h = height();
    for (QWidget* widget : grips_) {
        auto* grip = static_cast<EdgeGrip*>(widget);
        if (!show) {
            grip->hide();
            continue;
        }
        const Qt::Edges e = grip->edges();
        const int c = kGripCornerPx;
        const int t = kGripPx;
        QRect r;
        if (e == Qt::LeftEdge) r = QRect(0, c, t, h - 2 * c);
        else if (e == Qt::RightEdge) r = QRect(w - t, c, t, h - 2 * c);
        else if (e == Qt::TopEdge) r = QRect(c, 0, w - 2 * c, t);
        else if (e == Qt::BottomEdge) r = QRect(c, h - t, w - 2 * c, t);
        else if (e == (Qt::TopEdge | Qt::LeftEdge)) r = QRect(0, 0, c, c);
        else if (e == (Qt::TopEdge | Qt::RightEdge)) r = QRect(w - c, 0, c, c);
        else if (e == (Qt::BottomEdge | Qt::LeftEdge)) r = QRect(0, h - c, c, c);
        else r = QRect(w - c, h - c, c, c);
        grip->setGeometry(r);
        grip->show();
        grip->raise();
    }
#endif
}

void MainWindow::resizeEvent(QResizeEvent* e) {
    QMainWindow::resizeEvent(e);
    placeGrips();
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event) {
#if defined(Q_OS_LINUX)
    if (customChrome_ && watched == commandBar_ &&
        (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonDblClick)) {
        auto* m = static_cast<QMouseEvent*>(event);
        if (m->button() == Qt::LeftButton && commandBar_->isDragArea(m->position().toPoint())) {
            if (event->type() == QEvent::MouseButtonDblClick) {
                isMaximized() ? showNormal() : showMaximized();
            } else if (windowHandle() != nullptr) {
                windowHandle()->startSystemMove();
            }
            return true;
        }
    }
#endif
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::applyChromeMargins() {
#ifdef Q_OS_WIN
    if (!customChrome_) {
        return;
    }
    const auto hwnd = reinterpret_cast<HWND>(winId());
    if (auto* native = windowHandle()->nativeInterface<QNativeInterface::Private::QWindowsWindow>()) {
        const QMargins wanted(0, -(captionHeight(hwnd) + frameThickness(hwnd)), 0, 0);
        if (native->customMargins() != wanted) {
            native->setCustomMargins(wanted);
        }
    }
    commandBar_->setTopInset(IsZoomed(hwnd) ? qRound(frameThickness(hwnd) / devicePixelRatioF()) : 0);
#endif
}

void MainWindow::askToQuit() {
#ifdef SA_HAS_ENGINE
    if (!confirmAction(this, QStringLiteral("Quit " SA_PRODUCT_SHORT "?"), QStringLiteral("Are you sure you want to quit?"),
                       QStringLiteral("Quit"), QStringLiteral("Cancel"))) {
        return;
    }
#endif
    close();
}

void MainWindow::toggleFullScreen() {
    if (!isFullScreen()) {
        maximizedBefore_ = isMaximized();
        geometryBefore_ = saveGeometry();
        showFullScreen();
    } else if (maximizedBefore_) {
        showMaximized();
    } else {
        showNormal();
    }
}

void MainWindow::applyFullScreen(bool on) {
    if (on == fullScreen_) {
        return;
    }
    fullScreen_ = on;
    if (on) {
        sidesBefore_ = sides_->sizes();
        for (QWidget* w : {menuWidget(), static_cast<QWidget*>(statusBar()), static_cast<QWidget*>(contents_),
                           static_cast<QWidget*>(tasks_), static_cast<QWidget*>(bottom_)}) {
            if (w != nullptr && !w->isHidden()) {
                hiddenForFullScreen_.push_back(w);
                w->hide();
            }
        }
    } else {
        for (QWidget* w : std::as_const(hiddenForFullScreen_)) {
            w->show();
        }
        hiddenForFullScreen_.clear();
        sides_->setSizes(sidesBefore_);
    }
#ifdef SA_HAS_ENGINE
    canvas_->mapControls()->setFullScreen(on);
#endif
}

void MainWindow::changeEvent(QEvent* event) {
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::WindowStateChange && sides_ != nullptr) {
        applyFullScreen(isFullScreen());
    }
#if defined(Q_OS_LINUX)
    if (customChrome_ && event->type() == QEvent::WindowStateChange) {
        commandBar_->setMaximized(isMaximized());
        placeGrips();
    }
#endif
#ifdef Q_OS_WIN
    if (!customChrome_) {
        return;
    }
    if (event->type() == QEvent::WindowStateChange) {
        commandBar_->setMaximized(isMaximized());
        const auto hwnd = reinterpret_cast<HWND>(winId());
        commandBar_->setTopInset(IsZoomed(hwnd) ? qRound(frameThickness(hwnd) / devicePixelRatioF()) : 0);
    }
#if QT_VERSION >= QT_VERSION_CHECK(6, 6, 0)
    if (event->type() == QEvent::DevicePixelRatioChange) {
        applyChromeMargins();
    }
#endif
#endif
}

bool MainWindow::nativeEvent(const QByteArray& eventType, void* message, qintptr* result) {
#ifdef Q_OS_WIN
    const auto* msg = static_cast<const MSG*>(message);
    if (customChrome_ && msg->message == WM_NCHITTEST) {
        const LRESULT hit = DefWindowProcW(msg->hwnd, msg->message, msg->wParam, msg->lParam);
        if (hit != HTCLIENT) {
            *result = hit;
            return true;
        }
        POINT pt{GET_X_LPARAM(msg->lParam), GET_Y_LPARAM(msg->lParam)};
        ScreenToClient(msg->hwnd, &pt);
        const int frame = frameThickness(msg->hwnd);
        if (!IsZoomed(msg->hwnd) && pt.y < frame) {
            RECT client{};
            GetClientRect(msg->hwnd, &client);
            *result = pt.x < frame ? HTTOPLEFT : pt.x >= client.right - frame ? HTTOPRIGHT : HTTOP;
            return true;
        }
        const qreal dpr = devicePixelRatioF();
        const QPoint local(qRound(pt.x / dpr), qRound(pt.y / dpr));
        const QPoint inBar = commandBar_->mapFrom(this, local);
        if (commandBar_->rect().contains(inBar)) {
            *result = commandBar_->isDragArea(inBar) ? HTCAPTION : HTCLIENT;
            return true;
        }
    }
#endif
    return QMainWindow::nativeEvent(eventType, message, result);
}

void MainWindow::remember(const QString& key, const QVariant& value) {
    if (remembering_) {
        QSettings().setValue(key, value);
    }
}

void MainWindow::onCursorMoved(double lat, double lon) {
    cursorOverMap_ = true;
    updateStatus(lat, lon, true);
}

void MainWindow::onCursorLeft() {
    cursorOverMap_ = false;
    updateStatus(canvas_->centreLat(), canvas_->centreLon(), false);
}

void MainWindow::onViewChanged() {
    // Tracks the state apart from the label's text.
    if (!cursorOverMap_) {
        updateStatus(canvas_->centreLat(), canvas_->centreLon(), false);
    }
#ifdef SA_HAS_ENGINE
    if (weather_ != nullptr && gis_ != nullptr && !gis_->selfPosition(120000)) {
        weather_->follow(canvas_->centreLat(), canvas_->centreLon());
    }
    const QSignalBlocker quiet(actTilt_);
    actTilt_->setChecked(canvas_->pitchDeg() > -80.0);
#endif
}

void MainWindow::onContextReady(const QString& description) {
    glDescription_ = description;
    log(QStringLiteral("Renderer: %1").arg(description));
}

void MainWindow::onBasemapChanged(const QString& id) {
    for (QAction* a : basemapGroup_->actions()) {
        if (a->data().toString() == id) {
            a->setChecked(true);
            break;
        }
    }
    const QString label = basemapLabel(id);
    QString detail;
    if (const basemaps::Basemap* b = basemaps::byId(id.toStdString())) {
        detail = QStringLiteral("%1  ·  to zoom %2")
                     .arg(QString::fromLatin1(basemaps::categoryLabel(b->category)))
                     .arg(b->nativeMaxZoom);
        log(QStringLiteral("Basemap: %1  (max zoom %2)  %3")
                .arg(label)
                .arg(b->nativeMaxZoom)
                .arg(QString::fromStdString(b->attribution)));
    }
#ifdef SA_HAS_ENGINE
    else if (const auto archive = canvas_->mapArchive(id)) {
        detail = QStringLiteral("Offline  ·  %1").arg(archive->detail);
        log(QStringLiteral("Basemap: %1  (offline archive · %2)  %3")
                .arg(archive->label, archive->detail, archive->attribution));
    }
#endif
    layers_->setBasemap(label, detail);
}

void MainWindow::onSourceProblem(const QString& basemapId, const QString& reason, int failures) {
    notify(QStringLiteral("%1: %2  (%3 tile%4 failed)")
               .arg(basemapLabel(basemapId), reason)
               .arg(failures)
               .arg(failures == 1 ? QString() : QStringLiteral("s")));
}

void MainWindow::onSearchSubmitted(const QString& text) {
    if (text.trimmed().isEmpty()) {
        return;
    }
#ifdef SA_HAS_ENGINE
    if (!geo::parseCoordinate(text.trimmed().toStdString())) {
        gis_->searchPlace(text.trimmed(), commandBar_->search());
        return;
    }
#endif
    if (goToText(text)) {
        commandBar_->hideGoTo();
        canvas_->setFocus(Qt::OtherFocusReason);
    } else {
        commandBar_->flagSearch();
    }
}

bool MainWindow::openData([[maybe_unused]] const QString& path) {
#ifdef SA_HAS_ENGINE
    if (path.startsWith(QLatin1String("imagery:"))) {
        return gis_->addCatalogEntry(path.mid(8));
    }
    if (path.endsWith(QLatin1String(SA_PACKAGE_SUFFIX), Qt::CaseInsensitive)) {
        return installPlugin(path);
    }
    return gis_->openVector(path);

#else
    return false;
#endif
}

bool MainWindow::openProject([[maybe_unused]] const QString& path) {
#ifdef SA_HAS_ENGINE
    return gis_->openProject(path);
#else
    return false;
#endif
}

bool MainWindow::showTab(const QString& name) { return ribbon_->showTab(name); }

bool MainWindow::connectUas([[maybe_unused]] const QString& spec) {
#ifdef SA_HAS_ENGINE
    if (uasPane_ == nullptr) {
        return false;
    }
    openTaskPane(uasPage_);
    return uasPane_->connectTo(spec);
#else
    return false;
#endif
}

bool MainWindow::openTool([[maybe_unused]] const QString& id, [[maybe_unused]] bool run) {
#ifdef SA_HAS_ENGINE
    gis_->tools()->openTool(id);
    openTaskWidget(gis_->tools());
    if (run) {
        pendingTool_ = id;
        auto* wait = new QTimer(this);
        connect(wait, &QTimer::timeout, this, [this, wait] {
            if (!canvas_->settled()) {
                return;
            }
            wait->deleteLater();
            pendingTool_.clear();
            gis_->tools()->runNow();
        });
        wait->start(250);
    }
    return true;
#else
    return false;
#endif
}

bool MainWindow::styleActive([[maybe_unused]] const QString& spec) {
#ifdef SA_HAS_ENGINE
    return gis_->styleActive(spec);
#else
    return false;
#endif
}

void MainWindow::restoreSession() {
    ribbon_->setCollapsed(QSettings().value(QStringLiteral("shell/ribbonCollapsed"), false).toBool());
#ifdef SA_HAS_ENGINE

    gis_->restoreSession();
#endif
}

// -- what the command line and the search field ask for --------------------------

bool MainWindow::goToText(const QString& raw) {
    // Goes to a typed coordinate.
    const QString text = raw.trimmed();
    if (text.isEmpty()) {
        return false;
    }
    const auto parsed = geo::parseCoordinate(text.toStdString());
    if (!parsed) {
        notify(notACoordinate(text));
        return false;
    }
    log(QStringLiteral("Go to %1  (%2)%3")
            .arg(formatDd(parsed->lat, parsed->lon), QString::fromLatin1(geo::kindName(parsed->kind)),
                 parsed->swapped ? QStringLiteral(" — read as longitude, latitude and swapped") : QString()));
    userMovedMap_ = true;
#ifdef SA_HAS_ENGINE
    canvas_->goTo(parsed->lat, parsed->lon);
#else
    canvas_->setCentre(parsed->lat, parsed->lon);
#endif
    return true;
}

bool MainWindow::setOverlay(const QString& key, bool on) {
    QAction* action = nullptr;
    if (key == QStringLiteral("graticule")) {
        action = actGraticule_;
    } else if (key == QStringLiteral("utm")) {
        action = actUtmGrid_;
    }
#ifdef SA_HAS_ENGINE
    else if (key == QStringLiteral("slopeAngle")) {
        action = actSlopeAngle_;
    } else if (key == QStringLiteral("slopeAspect")) {
        action = actSlopeAspect_;
    } else if (key == QStringLiteral("sunShade")) {
        action = actSunShade_;
    } else if (key == QStringLiteral("terrainBands")) {
        action = actTerrainBands_;
    } else if (key == QStringLiteral("buildings")) {
        action = actBuildings_;
    } else if (key == QStringLiteral("sky")) {
        action = actSky_;
    } else if (const auto poi = poiActions_.find(key); poi != poiActions_.end()) {
        action = poi->second;
    }
#else
    else if (key == QStringLiteral("slopeAngle") || key == QStringLiteral("slopeAspect") ||
             key == QStringLiteral("buildings") || key == QStringLiteral("sky")) {
        notify(QStringLiteral("\"%1\" is drawn by the terrain engine, which this build does not have.").arg(key));
        return false;
    }
#endif
    if (action == nullptr) {
        notify(QStringLiteral("No overlay called \"%1\".").arg(key));
        return false;
    }
    action->setChecked(on);
    return true;
}

bool MainWindow::viewshedFromText([[maybe_unused]] const QString& raw) {
#ifdef SA_HAS_ENGINE
    const QString text = raw.trimmed();
    const auto parsed = geo::parseCoordinate(text.toStdString());
    if (!parsed) {
        notify(notACoordinate(text));
        return false;
    }
    canvas_->viewshedFrom(parsed->lat, parsed->lon);
    return true;
#else
    notify(QStringLiteral("The viewshed runs on the terrain engine, which this configuration does not build."));
    return false;
#endif
}

bool MainWindow::pointInfoFromText([[maybe_unused]] const QString& raw) {
#ifdef SA_HAS_ENGINE
    const QString text = raw.trimmed();
    const auto parsed = geo::parseCoordinate(text.toStdString());
    if (!parsed) {
        notify(notACoordinate(text));
        return false;
    }
    canvas_->inspectPoint(parsed->lat, parsed->lon);
    return true;
#else
    notify(QStringLiteral("Point Info reads the terrain engine, which this configuration does not build."));
    return false;
#endif
}

bool MainWindow::profileFromText([[maybe_unused]] const QString& raw) {
#ifdef SA_HAS_ENGINE
    std::vector<map::GeoPoint> points;
    for (const QString& part : raw.split(QLatin1Char(';'), Qt::SkipEmptyParts)) {
        const QString text = part.trimmed();
        const auto parsed = geo::parseCoordinate(text.toStdString());
        if (!parsed) {
            notify(notACoordinate(text));
            return false;
        }
        points.push_back(map::GeoPoint{parsed->lat, parsed->lon, std::nullopt});
    }
    if (points.size() < 2) {
        notify(QStringLiteral("An elevation profile needs a line: two or more coordinates, separated by semicolons."));
        return false;
    }
    canvas_->profileAlong(points);
    return true;
#else
    notify(QStringLiteral("The elevation profile reads the terrain engine, which this configuration does not build."));
    return false;
#endif
}

bool MainWindow::measureFromText([[maybe_unused]] const QString& raw) {
#ifdef SA_HAS_ENGINE
    QStringList parts = raw.split(QLatin1Char(';'), Qt::SkipEmptyParts);
    const QString name = parts.isEmpty() ? QString() : parts.takeFirst().trimmed().toLower();
    geo::MeasureTool tool = geo::MeasureTool::Distance;
    if (name == QStringLiteral("area")) {
        tool = geo::MeasureTool::Area;
    } else if (name == QStringLiteral("bearing")) {
        tool = geo::MeasureTool::Bearing;
    } else if (name != QStringLiteral("distance")) {
        notify(QStringLiteral("\"%1\" is not a measure tool: distance, area or bearing, then its points.").arg(name));
        return false;
    }
    std::vector<map::GeoPoint> points;
    for (const QString& part : parts) {
        const QString text = part.trimmed();
        const auto parsed = geo::parseCoordinate(text.toStdString());
        if (!parsed) {
            notify(notACoordinate(text));
            return false;
        }
        points.push_back(map::GeoPoint{parsed->lat, parsed->lon, std::nullopt});
    }
    if (points.size() < geo::MeasureSession::minimumPoints(tool)) {
        notify(QStringLiteral("A %1 needs %2 or more coordinates, separated by semicolons.")
                   .arg(name)
                   .arg(geo::MeasureSession::minimumPoints(tool)));
        return false;
    }
    canvas_->measureAlong(tool, points);
    return true;
#else
    notify(QStringLiteral("The measure tools draw on the terrain engine, which this configuration does not build."));
    return false;
#endif
}

void MainWindow::setView([[maybe_unused]] std::optional<double> rangeM,
                         [[maybe_unused]] std::optional<double> pitchDeg) {
    userMovedMap_ = true;
#ifdef SA_HAS_ENGINE
    canvas_->setView(rangeM, pitchDeg);
#else
    notify(QStringLiteral("--range and --pitch move the globe's camera, which this build does not have."));
#endif
}

// -- layout persistence ---------------------------------------------------------------

void MainWindow::saveLayout() {
    QSettings s;
    s.setValue(QStringLiteral("layout/version"), kLayoutVersion);
    s.setValue(QStringLiteral("layout/geometry"), fullScreen_ ? geometryBefore_ : saveGeometry());
    s.setValue(QStringLiteral("layout/maximized"), fullScreen_ ? maximizedBefore_ : isMaximized());
    s.setValue(QStringLiteral("layout/contents"), !contents_->isHidden() || hiddenForFullScreen_.contains(contents_));
    s.setValue(QStringLiteral("layout/sideWidth"), contents_->isHidden() ? sideWidth_ : contents_->width());
    s.setValue(QStringLiteral("layout/taskWidth"), tasks_->isHidden() ? taskWidth_ : tasks_->width());
    s.remove(QStringLiteral("layout/state"));  // the docks' arrangement, from before there were none
    s.setValue(QStringLiteral("map/basemap"), canvas_->basemapId());
#ifdef SA_HAS_ENGINE
    s.setValue(QStringLiteral("globe/lat"), canvas_->centreLat());
    s.setValue(QStringLiteral("globe/lon"), canvas_->centreLon());
    s.setValue(QStringLiteral("globe/range"), canvas_->rangeM());
    s.setValue(QStringLiteral("globe/heading"), canvas_->headingDeg());
    s.setValue(QStringLiteral("globe/pitch"), canvas_->pitchDeg());
#else
    s.setValue(QStringLiteral("map/lat"), canvas_->centreLat());
    s.setValue(QStringLiteral("map/lon"), canvas_->centreLon());
    s.setValue(QStringLiteral("map/zoom"), canvas_->zoom());
#endif
}

void MainWindow::restoreLayout() {
    QSettings s;
    if (s.contains(QStringLiteral("layout/geometry"))) {
        restoreGeometry(s.value(QStringLiteral("layout/geometry")).toByteArray());
    }
    bool contents = false;
    if (s.value(QStringLiteral("layout/version")).toInt() == kLayoutVersion) {
        contents = s.value(QStringLiteral("layout/contents"), false).toBool();
        sideWidth_ = std::clamp(s.value(QStringLiteral("layout/sideWidth"), kSideWidth).toInt(), 260, 640);
        taskWidth_ = std::clamp(s.value(QStringLiteral("layout/taskWidth"), kTaskWidth).toInt(), 260, 640);
    }
    showContents(contents);
    if (s.contains(QStringLiteral("map/basemap"))) {
        canvas_->setBasemap(s.value(QStringLiteral("map/basemap")).toString());
    }
#ifdef SA_HAS_ENGINE
    hadSavedView_ = s.contains(QStringLiteral("globe/range")) &&
                    !GlobeView::isHome(s.value(QStringLiteral("globe/lat")).toDouble(), s.value(QStringLiteral("globe/lon")).toDouble(),
                                       s.value(QStringLiteral("globe/range")).toDouble());
    if (s.contains(QStringLiteral("globe/range"))) {
        canvas_->restoreCamera(s.value(QStringLiteral("globe/lat")).toDouble(),
                               s.value(QStringLiteral("globe/lon")).toDouble(),
                               s.value(QStringLiteral("globe/range")).toDouble(),
                               s.value(QStringLiteral("globe/heading")).toDouble(),
                               s.value(QStringLiteral("globe/pitch")).toDouble());
    }
    if (s.contains(QStringLiteral("viewshed/radiusM"))) {
        GlobeView::ViewshedSettings v;
        v.radiusM = s.value(QStringLiteral("viewshed/radiusM"), v.radiusM).toDouble();
        v.observerM = s.value(QStringLiteral("viewshed/observerM"), v.observerM).toDouble();
        v.targetM = s.value(QStringLiteral("viewshed/targetM"), v.targetM).toDouble();
        v.radio = s.value(QStringLiteral("viewshed/radio"), v.radio).toBool();
        canvas_->setViewshedSettings(v);
        viewshedPane_->setSettings(v);
    }
#else
    hadSavedView_ = s.contains(QStringLiteral("map/zoom")) &&
                    !MapCanvas::isHome(s.value(QStringLiteral("map/lat")).toDouble(), s.value(QStringLiteral("map/lon")).toDouble(),
                                       s.value(QStringLiteral("map/zoom")).toDouble());
    if (s.contains(QStringLiteral("map/zoom"))) {
        canvas_->setCentre(s.value(QStringLiteral("map/lat")).toDouble(), s.value(QStringLiteral("map/lon")).toDouble());
        canvas_->setZoom(s.value(QStringLiteral("map/zoom")).toDouble());
    }
#endif
}

void MainWindow::showEvent(QShowEvent* e) {
    QMainWindow::showEvent(e);
    if (chromeWindow_ != winId()) {
        chromeWindow_ = winId();
        useDarkTitleBar(this);
        enableCustomChrome();
    }
}

MainWindow::~MainWindow() {
#ifdef SA_HAS_ENGINE
    if (plugins_ != nullptr) {
        plugins_->stopAll();
    }
#endif
}

void MainWindow::autosave() {
    if (!remembering_) {
        return;
    }
    saveLayout();
#ifdef SA_HAS_ENGINE
    gis_->saveSession();
#endif
}

void MainWindow::closeEvent(QCloseEvent* e) {
    saveLayout();
#ifdef SA_HAS_ENGINE
    if (plugins_ != nullptr) {
        plugins_->stopAll();
    }
    if (remembering_) {
        gis_->saveSession();
    }
#endif

    QMainWindow::closeEvent(e);
}

}  // namespace sa::app
