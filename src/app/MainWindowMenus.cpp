#include <functional>
#include <QAction>
#include <QActionGroup>
#include <QClipboard>
#include <QCoreApplication>
#include <QNetworkAccessManager>
#include <QSysInfo>
#include <QUrl>
#include <QGuiApplication>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPlainTextEdit>
#include <QSettings>
#include <QSignalBlocker>
#include <QWidgetAction>

#include <algorithm>
#include <map>
#include <utility>
#include <vector>

#include "KeyboardNav.h"
#include "CommandBar.h"
#include "Product.h"
#include "GnssLink.h"
#include "HelpDialogs.h"
#include "DataSyncPane.h"
#include "DigitalPointer.h"
#include "Reports.h"
#include "TakReplay.h"
#include "RangeTools.h"
#include "Hashtags.h"
#include "Icons.h"
#include "MainWindow.h"
#include "MapKeys.h"
#include "QrDialog.h"
#include "MapRadial.h"
#include "Alerts.h"
#include "Ribbon.h"
#include "ShellSettings.h"
#include "SidePanel.h"
#include "Theme.h"
#ifdef SA_HAS_ENGINE
#include "CoordinatePane.h"
#include "UasPane.h"
#include "UasVideo.h"
#include "PluginManager.h"
#include "GisWorkbench.h"
#include "GlobeView.h"
#include "ProfilePanel.h"
#else
#include "MapCanvas.h"
#endif
#include "sa/basemaps/Basemap.h"
#include "ExternalLinks.h"

namespace sa::app {
namespace {

// The grids start on.
#ifdef SA_HAS_ENGINE
constexpr bool kGridsOnByDefault = false;
#else
constexpr bool kGridsOnByDefault = true;
#endif

// A heading inside a menu.
QAction* addHeading(QMenu* menu, const QString& title) {
    auto* label = new QLabel(title);
    label->setProperty("role", "menuHeading");
    label->setFont(theme::ui(12, QFont::DemiBold));
    auto* heading = new QWidgetAction(menu);
    heading->setDefaultWidget(label);
    heading->setEnabled(false);  // not somewhere the keyboard stops
    menu->addAction(heading);
    return heading;
}

QAction* toggleAction(QObject* parent, const QString& text, bool checked) {
    auto* a = new QAction(text, parent);
    a->setCheckable(true);
    a->setChecked(checked);
    return a;
}

// How an action shows on the ribbon.
void describe(QAction* a, const char* icon, const QString& name, const QString& tip) {
    a->setIcon(icons::icon(QString::fromLatin1(icon), theme::kIconInk, theme::kText, theme::kAccent));
    a->setIconText(name);
    const QString keys = a->shortcut().toString(QKeySequence::NativeText);
    a->setToolTip(keys.isEmpty() ? tip : QStringLiteral("%1  ·  %2").arg(tip, keys));
}

}  // namespace

void MainWindow::buildActions() {
    actFind_ = new QAction(QStringLiteral("&Go To…"), this);
    actFind_->setShortcut(QKeySequence::Find);
    connect(actFind_, &QAction::triggered, this, [this] {
        commandBar_->showGoTo(goToButton_ != nullptr && goToButton_->isVisible() ? goToButton_ : nullptr);
    });
    describe(actFind_, "travel_explore", QStringLiteral("GoTo"), QStringLiteral("Go to a coordinate or a place"));

    actZoomIn_ = new QAction(QStringLiteral("Zoom &In"), this);
    actZoomIn_->setShortcut(QKeySequence::ZoomIn);
    connect(actZoomIn_, &QAction::triggered, this, [this] { canvas_->zoomBy(1.0); });
    describe(actZoomIn_, "zoom_in", QStringLiteral("Zoom In"), QStringLiteral("Zoom in"));

    actZoomOut_ = new QAction(QStringLiteral("Zoom &Out"), this);
    actZoomOut_->setShortcut(QKeySequence::ZoomOut);
    connect(actZoomOut_, &QAction::triggered, this, [this] { canvas_->zoomBy(-1.0); });
    describe(actZoomOut_, "zoom_out", QStringLiteral("Zoom Out"), QStringLiteral("Zoom out"));

    actGraticule_ = toggleAction(this, QStringLiteral("Lat/Lon &Graticule"), kGridsOnByDefault);
    actGraticule_->setShortcut(QKeySequence(QStringLiteral("Ctrl+G")));
    connect(actGraticule_, &QAction::toggled, canvas_, &MapViewport::setGraticuleVisible);

    actUtmGrid_ = toggleAction(this, QStringLiteral("&UTM / MGRS Grid"), kGridsOnByDefault);
    actUtmGrid_->setShortcut(QKeySequence(QStringLiteral("Ctrl+U")));
    connect(actUtmGrid_, &QAction::toggled, canvas_, &MapViewport::setUtmGridVisible);

    // The panes and the message log.
    actContents_ = toggleAction(this, QStringLiteral("&Overlay Manager"), false);
    actContents_->setShortcut(QKeySequence(QStringLiteral("Ctrl+1")));
    connect(actContents_, &QAction::triggered, this, &MainWindow::showContents);
    describe(actContents_, "layers", QStringLiteral("Overlays"), QStringLiteral("The Overlay Manager: what the map shows"));

    actLockView_ = toggleAction(this, QStringLiteral("&Lock View"), false);
#ifdef SA_HAS_ENGINE
    connect(actLockView_, &QAction::toggled, canvas_, &GlobeView::setViewLocked);
#endif
    describe(actLockView_, "lock", QStringLiteral("Lock View"), QStringLiteral("Lock the map so it cannot be moved, zoomed or tilted"));

#ifdef SA_HAS_ENGINE
    actPointDropper_ = toggleAction(this, QStringLiteral("&Point Dropper"), false);
    connect(actPointDropper_, &QAction::triggered, this, [this](bool on) {
        if (on) {
            openPointDropper();
        } else {
            canvas_->putToolAway();
            closeTaskPage(dropperPage_);
        }
    });
    describe(actPointDropper_, "add_location_alt", QStringLiteral("Point Dropper"),
             QStringLiteral("Drop hostile, friendly, neutral and unknown markers by clicking the map"));
#endif

#ifdef SA_HAS_ENGINE
    actEmergency_ = toggleAction(this, QStringLiteral("&Emergency"), false);
    connect(actEmergency_, &QAction::triggered, this, [this] {
        const QSignalBlocker quiet(actEmergency_);
        actEmergency_->setChecked(alerts_ != nullptr && alerts_->emergencyActive());
        if (alerts_ == nullptr) {
            return;
        }
        if (!gis_->selfPosition(120000)) {
            if (confirmAction(this, QStringLiteral("NO GPS"),
                              QStringLiteral("No GPS marker currently present. Would you like to create one?"))) {
                gis_->pickManualLocation();
            }
            return;
        }
        toggleTaskPane(emergencyPage_);
    });
    describe(actEmergency_, "warning", QStringLiteral("Emergency"),
             QStringLiteral("My Emergency Beacons: set both switches to send an emergency to everyone connected"));
    actCasevac_ = toggleAction(this, QStringLiteral("&Casevac"), false);
    connect(actCasevac_, &QAction::triggered, this, [this] {
        actCasevac_->setChecked(false);
        placeCasevac();
    });
    describe(actCasevac_, "add_circle", QStringLiteral("Casevac"), QStringLiteral("Place a CASEVAC point and fill in the 9-line"));
    actGeoFences_ = new QAction(QStringLiteral("&Geo Fences"), this);
    connect(actGeoFences_, &QAction::triggered, this, [this] { toggleTaskPane(fencesPage_); });
    describe(actGeoFences_, "fence", QStringLiteral("Geo Fences"),
             QStringLiteral("Alerts when people or markers enter or leave a shape: enable one from a shape's radial menu"));
#endif

    actReceiverPanel_ = new QAction(QStringLiteral("Receiver &Status"), this);
    actReceiverPanel_->setShortcut(QKeySequence(QStringLiteral("Ctrl+2")));
    connect(actReceiverPanel_, &QAction::triggered, this, [this] { toggleTaskPane(receiverPage_); });
    describe(actReceiverPanel_, "satellite_alt", QStringLiteral("Status"),
             QStringLiteral("The receiver's state and its last fix"));

    actMessages_ = toggleAction(this, QStringLiteral("&Message Log"), false);
    actMessages_->setShortcut(QKeySequence(QStringLiteral("Ctrl+J")));
    connect(actMessages_, &QAction::triggered, this,
            [this](bool on) { showBottomPanel(on ? static_cast<QWidget*>(output_) : nullptr); });
    describe(actMessages_, "terminal", QStringLiteral("Message Log"), QStringLiteral("What the application has said"));

#ifdef SA_HAS_ENGINE
    // Esc leaves the Go To field or puts the tool away.
    actPan_ = new QAction(icons::icon(QStringLiteral("pan_tool")), QStringLiteral("&Pan and Look"), this);
    actPan_->setShortcut(QKeySequence(Qt::Key_Escape));
    connect(actPan_, &QAction::triggered, this, [this] {
        if (commandBar_->search()->hasFocus()) {
            canvas_->setFocus(Qt::ShortcutFocusReason);
            return;
        }
        if (fullScreen_ && canvas_->armedTool() == MapTool::Pan) {
            toggleFullScreen();
            return;
        }
        canvas_->putToolAway();
    });

    auto* fullScreen = new QAction(QStringLiteral("&Full Screen"), this);
    fullScreen->setShortcut(QKeySequence(Qt::Key_F11));
    connect(fullScreen, &QAction::triggered, this, &MainWindow::toggleFullScreen);
    addAction(fullScreen);
    addAction(actPan_);
    new KeyboardNav(this);
    const auto regions = [this] {
        std::vector<QWidget*> all{canvas_, ribbon_->tabStrip(), ribbon_};
        for (SidePanel* panel : findChildren<SidePanel*>()) {
            all.push_back(panel);
        }
        return all;
    };
    const auto navigate = [this](const QString& text, const QKeySequence& keys, std::function<void()> run) {
        auto* a = new QAction(text, this);
        a->setShortcut(keys);
        connect(a, &QAction::triggered, this, std::move(run));
        addAction(a);
    };
    navigate(QStringLiteral("Next Part of the Window"), QKeySequence(Qt::Key_F6), [regions] { KeyboardNav::cycle(regions(), 1); });
    navigate(QStringLiteral("Previous Part of the Window"), QKeySequence(Qt::SHIFT | Qt::Key_F6),
             [regions] { KeyboardNav::cycle(regions(), -1); });
    navigate(QStringLiteral("Ribbon"), QKeySequence(Qt::Key_F10), [this] { KeyboardNav::enter(ribbon_->tabStrip()); });
    canvas_->setFocus(Qt::OtherFocusReason);
    connect(canvas_->mapControls(), &MapControls::fullScreenRequested, this, &MainWindow::toggleFullScreen);

    actNorthUp_ = new QAction(QStringLiteral("&North Up"), this);
    connect(actNorthUp_, &QAction::triggered, canvas_, &GlobeView::northUp);
    describe(actNorthUp_, "north", QStringLiteral("North Up"), QStringLiteral("Turn the view to face north"));

    // Checked while the view is tilted, however it got that way.
    actTilt_ = toggleAction(this, QStringLiteral("&3D View"), true);
    connect(actTilt_, &QAction::triggered, canvas_, &GlobeView::setTilted);
    describe(actTilt_, "view_in_ar", QStringLiteral("3D View"),
             QStringLiteral("Tilt the view to look across the ground; off looks straight down"));

    // Terrain shading and 3D layers.
    const auto remembered = [this](const QString& text, const QString& key, bool fallback,
                                   void (GlobeView::*apply)(bool)) {
        QAction* a = toggleAction(this, text, QSettings().value(key, fallback).toBool());
        connect(a, &QAction::toggled, this, [this, key, apply](bool on) {
            remember(key, on);
            (canvas_->*apply)(on);
        });
        return a;
    };
    actSlopeAngle_ = remembered(QStringLiteral("Slope &Angle"), QStringLiteral("overlays/slopeAngle"), false,
                                &GlobeView::setSlopeAngleVisible);
    actSlopeAspect_ = remembered(QStringLiteral("Slope As&pect"), QStringLiteral("overlays/slopeAspect"), false,
                                 &GlobeView::setSlopeAspectVisible);
    actSunShade_ = toggleAction(this, QStringLiteral("Sun && &Shade"), QSettings().value(keys::kSunShade, false).toBool());
    actSunShade_->setIcon(icons::icon(QStringLiteral("sunny")));
    connect(actSunShade_, &QAction::toggled, this, [this](bool on) {
        remember(QString(keys::kSunShade), on);
        applySunShade();
    });
    actTerrainBands_ = toggleAction(this, QStringLiteral("Custom &Terrain Coloring"),
                                    QSettings().value(keys::kTerrainBands, false).toBool());
    actTerrainBands_->setIcon(icons::icon(QStringLiteral("gradient")));
    connect(actTerrainBands_, &QAction::toggled, this, [this](bool on) {
        remember(QString(keys::kTerrainBands), on);
        applyTerrainBands();
    });
    actColourBlind_ = remembered(QStringLiteral("&Color-Blind Palette"), QStringLiteral("display/colourBlind"),
                                 false, &GlobeView::setColourBlind);
    actBuildings_ = remembered(QStringLiteral("3D &Buildings"), QStringLiteral("overlays/buildings"), false,
                               &GlobeView::setBuildingsVisible);
    actSky_ = remembered(QStringLiteral("S&ky"), QStringLiteral("overlays/sky"), true, &GlobeView::setSkyVisible);
    describe(actSky_, "sunny", QStringLiteral("Sky"), QStringLiteral("An atmosphere, the sun and the stars"));
    describe(actBuildings_, "apartment", QStringLiteral("Buildings"), QStringLiteral("Buildings raised to their heights"));
    describe(actColourBlind_, "contrast", QStringLiteral("Color-Blind"), QStringLiteral("Palettes that stay apart for red-green color blindness"));
#ifdef SA_HAS_ENGINE
    nightMenu_ = new QMenu(this);
    auto* nightGroup = new QActionGroup(this);
    const int savedNight = QSettings().value(QStringLiteral("display/nightMode"), 0).toInt();
    const std::pair<const char*, const char*> nightModes[] = {
        {"Off", "The map as it is drawn"},
        {"Dim", "The map darkened for use at night"},
        {"Red Light", "The map washed red, to keep night vision"}};
    for (int i = 0; i < 3; ++i) {
        static const char* const nightIcons[] = {"sunny", "nightlight", "dark_mode"};
        QAction* a = nightMenu_->addAction(icons::icon(QString::fromLatin1(nightIcons[i])), QString::fromLatin1(nightModes[i].first));
        a->setStatusTip(QString::fromLatin1(nightModes[i].second));
        a->setCheckable(true);
        a->setChecked(i == savedNight);
        nightGroup->addAction(a);
        connect(a, &QAction::triggered, this, [this, i] {
            remember(QStringLiteral("display/nightMode"), i);
            canvas_->setNightMode(static_cast<EngineView::NightMode>(i));
        });
    }
    canvas_->setNightMode(static_cast<EngineView::NightMode>(std::clamp(savedNight, 0, 2)));
    actNightCycle_ = new QAction(icons::icon(QStringLiteral("dark_mode")), QStringLiteral("Cycle &Night Mode"), this);
    actNightCycle_->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+N")));
    connect(actNightCycle_, &QAction::triggered, this, [this] {
        const int next = (static_cast<int>(canvas_->nightMode()) + 1) % 3;
        nightMenu_->actions().at(next)->trigger();
    });
    addAction(actNightCycle_);
#endif

    describe(actGraticule_, "grid_on", QStringLiteral("Lat/Lon Grid"), QStringLiteral("Parallels and meridians"));
    describe(actUtmGrid_, "grid_4x4", QStringLiteral("UTM Grid"), QStringLiteral("UTM zones and the MGRS grid"));

    // The map's tools
    const auto toolAction = [this](const QString& text, const QString& shortcut, MapTool tool) {
        auto* a = new QAction(text, this);
        a->setCheckable(true);
        a->setShortcut(QKeySequence(shortcut));
        connect(a, &QAction::triggered, this, [this, tool] { canvas_->requestTool(tool); });
        return a;
    };
    actMeasureDistance_ = toolAction(QStringLiteral("Measure &Distance"), QStringLiteral("Ctrl+Shift+D"),
                                     MapTool::Distance);
    describe(actMeasureDistance_, "straighten", QStringLiteral("Distance"),
             QStringLiteral("Measure a distance along a line of clicks"));
    actMeasureArea_ = toolAction(QStringLiteral("Measure &Area"), QStringLiteral("Ctrl+Shift+A"), MapTool::Area);
    describe(actMeasureArea_, "pentagon", QStringLiteral("Area"),
             QStringLiteral("Measure the area inside a shape of clicks"));
    actMeasureBearing_ =
        toolAction(QStringLiteral("Measure &Bearing"), QStringLiteral("Ctrl+Shift+B"), MapTool::Bearing);
    describe(actMeasureBearing_, "explore", QStringLiteral("Bearing"),
             QStringLiteral("The true and magnetic bearing from one click to the next"));
    actProfile_ = toolAction(QStringLiteral("Elevation &Profile"), QStringLiteral("Ctrl+Shift+E"), MapTool::Profile);
    describe(actProfile_, "area_chart", QStringLiteral("Profile"),
             QStringLiteral("The elevation profile along a line of clicks"));

    actClearProfile_ = new QAction(QStringLiteral("Clear &Measurement"), this);
    connect(actClearProfile_, &QAction::triggered, canvas_, &GlobeView::dismissMeasure);
    describe(actClearProfile_, "delete", QStringLiteral("Clear"), QStringLiteral("Take the measurement off the map"));

    actViewshed_ = toolAction(QStringLiteral("&Viewshed"), QStringLiteral("Ctrl+Shift+V"), MapTool::Viewshed);
    connect(actViewshed_, &QAction::triggered, this, [this] { openTaskPane(viewshedPage_); });
    describe(actViewshed_, "visibility", QStringLiteral("Viewshed"),
             QStringLiteral("What can be seen from a point: click the observer's position"));

    // Point Info
    actPointInfo_ = toolAction(QStringLiteral("Point &Info"), QStringLiteral("Ctrl+Shift+I"), MapTool::PointInfo);
    connect(actPointInfo_, &QAction::triggered, this, [this] { openTaskPane(pointInfoPage_); });
    describe(actPointInfo_, "info", QStringLiteral("Point Info"),
             QStringLiteral("A point's position in every format, its elevation and its daylight: click the ground"));

    actViewshedOptions_ = new QAction(QStringLiteral("Viewshed &Parameters"), this);
    connect(actViewshedOptions_, &QAction::triggered, this, [this] { openTaskPane(viewshedPage_); });
    describe(actViewshedOptions_, "tune", QStringLiteral("Parameters"),
             QStringLiteral("The viewshed's radius and heights"));

    actClearViewshed_ = new QAction(QStringLiteral("&Clear Viewshed"), this);
    connect(actClearViewshed_, &QAction::triggered, canvas_, &GlobeView::clearViewshed);
    describe(actClearViewshed_, "visibility_off", QStringLiteral("Clear Viewshed"), QStringLiteral("Take the viewshed off the map"));

    // Units
    auto* units = new QActionGroup(this);
    actImperial_ = new QAction(icons::icon(QStringLiteral("square_foot")), QStringLiteral("&Imperial (mi, ft)"), units);
    actMetric_ = new QAction(icons::icon(QStringLiteral("straighten")), QStringLiteral("&Metric (km, m)"), units);
    actImperial_->setCheckable(true);
    actMetric_->setCheckable(true);
    (QSettings().value(QStringLiteral("display/metric"), false).toBool() ? actMetric_ : actImperial_)
        ->setChecked(true);
    connect(actMetric_, &QAction::toggled, this, [this](bool on) {
        remember(QStringLiteral("display/metric"), on);
        canvas_->setMetric(on);
        profilePanel_->setMetricFirst(on);
    });

    // Map and terrain archives have their own menu items.
    actOpenMapArchive_ = new QAction(QStringLiteral("Open &Offline Map…"), this);
    actOpenMapArchive_->setShortcut(QKeySequence::Open);
    connect(actOpenMapArchive_, &QAction::triggered, this, &MainWindow::onOpenMapArchive);
    describe(actOpenMapArchive_, "folder_open", QStringLiteral("Offline Map"),
             QStringLiteral("Open a PMTiles map archive from disk, as a basemap"));

    actOpenTerrainArchive_ = new QAction(QStringLiteral("Open &Terrain Archive…"), this);
    connect(actOpenTerrainArchive_, &QAction::triggered, this, &MainWindow::onOpenTerrainArchive);
    describe(actOpenTerrainArchive_, "landscape", QStringLiteral("Terrain Archive"),
             QStringLiteral("Open a terrarium elevation archive from disk"));

    actAddTileset_ = new QAction(QStringLiteral("Add &3D Tiles…"), this);
    connect(actAddTileset_, &QAction::triggered, this, &MainWindow::onAddTileset);
    describe(actAddTileset_, "apartment", QStringLiteral("3D Tiles"),
             QStringLiteral("Add an OGC 3D Tiles tileset: a tileset.json by URL or from disk, or a Cesium ion asset"));

    actChat_ = new QAction(QStringLiteral("&Chat…"), this);
    connect(actChat_, &QAction::triggered, this, [this] { openTeamChat(); });
    describe(actChat_, "chat", QStringLiteral("Chat"),
             QStringLiteral("Message everyone connected: the mesh and your TAK servers"));

    actTeam_ = new QAction(QStringLiteral("&Team…"), this);
    connect(actTeam_, &QAction::triggered, this, [this] { openTaskPane(teamPage_); });
    describe(actTeam_, "groups", QStringLiteral("TAK Server"),
             QStringLiteral("Share your position with ATAK, WinTAK and iTAK, nearby or on a TAK server"));

    actDownloadArea_ = new QAction(QStringLiteral("&Download Area…"), this);
    connect(actDownloadArea_, &QAction::triggered, this, [this] { openDownloadPane(); });
    describe(actDownloadArea_, "download_for_offline", QStringLiteral("Download Area"),
             QStringLiteral("Save an area's basemap and terrain to use without a connection"));

    gis_->buildActions();
    openMenu_ = new QMenu(this);
    openMenu_->addAction(gis_->actAddData);
    openMenu_->addAction(gis_->actAddUrl);
    openMenu_->addAction(gis_->actPaste);
    openMenu_->addSeparator();
    openMenu_->addAction(gis_->actAddXyz);
    openMenu_->addAction(gis_->actAddWms);
    openMenu_->addSeparator();
    openMenu_->addAction(actOpenMapArchive_);
    openMenu_->addAction(actOpenTerrainArchive_);
    openMenu_->addAction(actAddTileset_);
#endif

    actResetLayout_ = new QAction(QStringLiteral("&Reset Layout"), this);
    connect(actResetLayout_, &QAction::triggered, this, &MainWindow::resetLayout);
    describe(actResetLayout_, "toc", QStringLiteral("Reset Layout"), QStringLiteral("Put the panes back where they started"));
    actCollapseRibbon_ = toggleAction(this, QStringLiteral("&Collapse Ribbon"), false);
    actCollapseRibbon_->setShortcut(QKeySequence(QStringLiteral("Ctrl+F1")));
    connect(actCollapseRibbon_, &QAction::toggled, this, [this](bool on) {
        if (ribbon_ != nullptr) {
            ribbon_->setCollapsed(on);
        }
    });
    describe(actCollapseRibbon_, "keyboard_arrow_up", QStringLiteral("Collapse Ribbon"),
             QStringLiteral("Show only the tab names, for more map  ·  Ctrl+F1, or double-click a tab"));
    addAction(actCollapseRibbon_);

    actQuit_ = new QAction(icons::icon(QStringLiteral("logout")), QStringLiteral("E&xit"), this);
    actQuit_->setShortcut(QKeySequence::Quit);
    connect(actQuit_, &QAction::triggered, this, &MainWindow::askToQuit);

    actAbout_ = new QAction(icons::icon(QStringLiteral("info")), QStringLiteral("&About " SA_PRODUCT_NAME), this);
    connect(actAbout_, &QAction::triggered, this, &MainWindow::onAbout);
    actDocs_ = new QAction(QStringLiteral("&Documentation"), this);
    actDocs_->setShortcut(QKeySequence::HelpContents);
    connect(actDocs_, &QAction::triggered, this,
            [] { openExternal(QUrl::fromLocalFile(QCoreApplication::applicationDirPath() + QStringLiteral("/docs/index.html"))); });
    describe(actDocs_, "menu_book", QStringLiteral("Documentation"), QStringLiteral("The user guide, in your browser  ·  F1"));
    addAction(actDocs_);
    actShortcuts_ = new QAction(QStringLiteral("&Keyboard Shortcuts"), this);
    actShortcuts_->setShortcut(QKeySequence(QStringLiteral("Ctrl+/")));
    connect(actShortcuts_, &QAction::triggered, this, [this] {
        QList<QAction*> all = findChildren<QAction*>();
#ifdef SA_HAS_ENGINE
        all += gis_->findChildren<QAction*>();
#endif
        showShortcutsDialog(this, all);
    });
    describe(actShortcuts_, "keyboard", QStringLiteral("Shortcuts"), QStringLiteral("Every keyboard shortcut  ·  Ctrl+/"));
    addAction(actShortcuts_);
    actFeedback_ = new QAction(QStringLiteral("Send &Feedback…"), this);
    connect(actFeedback_, &QAction::triggered, this, [this] {
        if (feedbackNet_ == nullptr) {
            feedbackNet_ = new QNetworkAccessManager(this);
        }
        const QString diag = QStringLiteral(SA_PRODUCT_NAME " %1; %2; Qt %3; %4")
                                 .arg(QCoreApplication::applicationVersion(), QSysInfo::prettyProductName(),
                                      QStringLiteral(QT_VERSION_STR), glDescription_);
        showFeedbackDialog(this, feedbackNet_, diag);
    });
    describe(actFeedback_, "feedback", QStringLiteral("Feedback"), QStringLiteral("Tell us what is broken or what would help"));


    actGnssConnect_ = new QAction(QStringLiteral("&Connect Receiver…"), this);
    actGnssConnect_->setShortcut(QKeySequence(QStringLiteral("Ctrl+Shift+G")));
    connect(actGnssConnect_, &QAction::triggered, this, &MainWindow::onConnectReceiver);
    describe(actGnssConnect_, "usb", QStringLiteral("Connect"),
             QStringLiteral("Connect a USB or paired Bluetooth GNSS receiver"));

    actGnssReplay_ = new QAction(QStringLiteral("&Replay NMEA Log…"), this);
    connect(actGnssReplay_, &QAction::triggered, this, &MainWindow::onReplayLog);
    describe(actGnssReplay_, "history", QStringLiteral("Replay Log"),
             QStringLiteral("Replay a recorded NMEA log as if a receiver were connected"));

    actGnssDisconnect_ = new QAction(QStringLiteral("&Disconnect Receiver"), this);
    connect(actGnssDisconnect_, &QAction::triggered, this, [this] { gnss_->disconnectLink(); });
    describe(actGnssDisconnect_, "link_off", QStringLiteral("Disconnect"), QStringLiteral("Disconnect the receiver"));

    // Shortcuts work anywhere in the window.
    for (QAction* a : findChildren<QAction*>(Qt::FindDirectChildrenOnly)) {
        if (!a->shortcut().isEmpty()) {
            addAction(a);
        }
    }
}

void MainWindow::buildBasemapMenu() {
    basemapMenu_ = new QMenu(QStringLiteral("&Basemap"), this);
    basemapGroup_ = new QActionGroup(this);
    basemapGroup_->setExclusive(true);
    // Groups basemaps by category.
    std::map<int, std::pair<QString, std::vector<std::pair<QString, QString>>>> groups;
    for (const auto& b : basemaps::all()) {
        if (basemaps::needsKey(b)) {
            continue;
        }
        auto& group = groups[static_cast<int>(b.category)];
        group.first = QString::fromLatin1(basemaps::categoryLabel(b.category));
        group.second.emplace_back(QString::fromStdString(b.id), QString::fromStdString(b.label));
    }
#ifdef SA_HAS_ENGINE
    const auto vector = GlobeView::vectorBasemaps();
    if (!vector.empty()) {
        addHeading(basemapMenu_, QStringLiteral("Vector"));
        basemapIcon_ = QStringLiteral("layers");
        for (const auto& [id, label] : vector) {
            addBasemapItem(id, label);
        }
    }
#endif
    for (const auto& [category, group] : groups) {
        addHeading(basemapMenu_, group.first);
        const QString lower = group.first.toLower();
        basemapIcon_ = lower.contains(QLatin1String("imag"))   ? QStringLiteral("satellite_alt")
                       : lower.contains(QLatin1String("topo")) ? QStringLiteral("landscape")
                       : lower.contains(QLatin1String("aero")) ? QStringLiteral("air")
                       : (lower.contains(QLatin1String("water")) || lower.contains(QLatin1String("naut")) ||
                          lower.contains(QLatin1String("marine")))
                           ? QStringLiteral("waves")
                           : QStringLiteral("map");
        for (const auto& [id, label] : group.second) {
            addBasemapItem(id, label);
        }
    }
    addHeading(basemapMenu_, QStringLiteral("With Your Own Key"));
    for (const basemaps::KeyProvider& p : basemaps::keyProviders()) {
        const QString provider = QString::fromStdString(p.id);
        QMenu* sub = basemapMenu_->addMenu(icons::icon(QStringLiteral("key")), QString::fromStdString(p.name));
        for (const basemaps::Basemap* b : basemaps::byProvider(p.id)) {
            basemapIcon_ = b->category == basemaps::Category::Imagery ? QStringLiteral("satellite_alt")
                           : b->category == basemaps::Category::Topo  ? QStringLiteral("landscape")
                                                                      : QStringLiteral("map");
            addBasemapItem(QString::fromStdString(b->id), QString::fromStdString(b->label), sub);
        }
        sub->addSeparator();
        sub->addAction(icons::icon(QStringLiteral("key")),
                       QStringLiteral("%1 %2…").arg(QString::fromStdString(p.name), QString::fromStdString(p.keyName)),
                       this, [this, provider] { MapKeys::instance().ask(provider, this); });
    }
    basemapMenu_->addAction(icons::icon(QStringLiteral("key")), QStringLiteral("Map Provider Keys…"), this,
                            [this] { MapKeys::instance().manage(this); });
}

QAction* MainWindow::addBasemapItem(const QString& id, const QString& label, QMenu* into) {
    // An archive's item goes under a heading of its own, made with the first.
    if (id.startsWith(QLatin1String("archive:")) && offlineHeading_ == nullptr) {
        offlineHeading_ = addHeading(basemapMenu_, QStringLiteral("Offline"));
    }
    QAction* a = (into != nullptr ? into : basemapMenu_)->addAction(label);
    a->setIcon(icons::icon(id.startsWith(QLatin1String("archive:")) ? QStringLiteral("download_for_offline")
                                                                     : basemapIcon_));
    a->setCheckable(true);
    a->setData(id);
    basemapGroup_->addAction(a);
    a->setChecked(canvas_->basemapId() == id);
    connect(a, &QAction::triggered, this, [this, id] { canvas_->setBasemap(id); });
    return a;
}

bool MainWindow::openDeepLink(const QString& url) {
    const QString text = url.trimmed();
    if (text.startsWith(QLatin1String("geo:"), Qt::CaseInsensitive)) {
        const QString body = text.mid(4).section(QLatin1Char(';'), 0, 0).section(QLatin1Char('?'), 0, 0);
        const QStringList parts = body.split(QLatin1Char(','));
        if (parts.size() >= 2) {
            const QString where = parts.at(0) + QStringLiteral(", ") + parts.at(1);
            if (goToText(where)) {
                log(QStringLiteral("Opened the shared point at %1.").arg(where));
                return true;
            }
        }
    }
    log(QStringLiteral("That link could not be opened: %1").arg(text));
    return false;
}

void MainWindow::showPointQr(double lat, double lon) {
    const QString url = QStringLiteral("geo:%1,%2").arg(lat, 0, 'f', 6).arg(lon, 0, 'f', 6);
    QrDialog::show(this, QStringLiteral("Share Point"), url,
                   QStringLiteral("Scan this with any phone to open the point in its map app."));
}

void MainWindow::showMapMenu([[maybe_unused]] double lat, [[maybe_unused]] double lon,
                             [[maybe_unused]] const QPoint& at) {
#ifdef SA_HAS_ENGINE
    // The map's context menu.
    QMenu menu(this);
    const QString where = QStringLiteral("%1, %2").arg(lat, 0, 'f', 5).arg(lon, 0, 'f', 5);
    addHeading(&menu, where);
    menu.addAction(icons::icon(QStringLiteral("info")), QStringLiteral("Point Info Here"), this,
                   [this, lat, lon] { canvas_->inspectPoint(lat, lon); });
    menu.addAction(icons::icon(QStringLiteral("content_copy")), QStringLiteral("Copy Coordinates"), this,
                   [where] { QGuiApplication::clipboard()->setText(where); });
    menu.addAction(icons::icon(QStringLiteral("qr_code")), QStringLiteral("Share This Point as a QR Code"), this,
                   [this, lat, lon] { showPointQr(lat, lon); });
    menu.addAction(icons::icon(QStringLiteral("my_location")), QStringLiteral("Center Map Here"), this,
                   [this, lat, lon] { canvas_->goTo(lat, lon); });
    menu.addSeparator();
    menu.addAction(icons::icon(QStringLiteral("straighten")), QStringLiteral("Measure From Here"), this,
                   [this, lat, lon] { canvas_->startMeasureFrom(geo::MeasureTool::Distance, lat, lon); });
    menu.addAction(icons::icon(QStringLiteral("visibility")), QStringLiteral("Viewshed From Here"), this,
                   [this, lat, lon] {
                       openTaskPane(viewshedPage_);
                       canvas_->viewshedFrom(lat, lon);
                   });
    menu.addSeparator();
    menu.addAction(icons::icon(QStringLiteral("add_location_alt")), QStringLiteral("Add Point Here"), this,
                   [this, lat, lon, where] { gis_->addPoint(lat, lon, where); });
    menu.addAction(icons::icon(QStringLiteral("my_location")), QStringLiteral("Convert Coordinates Here"), this,
                   [this, lat, lon] {
                       gis_->coordinates()->setPoint(lat, lon);
                       openTaskWidget(gis_->coordinates());
                   });
    addPluginMenu(&menu, lat, lon);
    menu.exec(at);
#endif
}

namespace {

QMenu* bigMenu(QWidget* parent, const QString& title = QString()) {
    auto* menu = new QMenu(title, parent);
    menu->setObjectName(QStringLiteral("MainMenu"));
    menu->setFont(theme::ui(13));
    return menu;
}

}  // namespace

void MainWindow::buildSettingsMenu() {
    settingsMenu_ = bigMenu(this, QStringLiteral("&Settings"));
    settingsMenu_->setIcon(icons::icon(QStringLiteral("settings")));
#ifdef SA_HAS_ENGINE
    addHeading(settingsMenu_, QStringLiteral("Units"));
    settingsMenu_->addAction(actImperial_);
    settingsMenu_->addAction(actMetric_);
    addHeading(settingsMenu_, QStringLiteral("Display"));
    nightMenu_->setTitle(QStringLiteral("&Night Mode"));
    nightMenu_->setIcon(icons::icon(QStringLiteral("dark_mode")));
    settingsMenu_->addMenu(nightMenu_);
    settingsMenu_->addAction(actColourBlind_);
    settingsMenu_->addAction(gis_->actMapLegend);
    addHeading(settingsMenu_, QStringLiteral("GPS"));
    gpsType_ = new QActionGroup(this);
    for (const auto& [key, label] : {std::pair{"off", "GPS Off"}, std::pair{"external", "External GPS (search for a receiver)"},
                                     std::pair{"internal", "Internal GPS (Windows location)"}}) {
        QAction* a = settingsMenu_->addAction(QString::fromLatin1(label));
        a->setCheckable(true);
        a->setData(QString::fromLatin1(key));
        gpsType_->addAction(a);
        connect(a, &QAction::triggered, this, [this, a] {
            const QString type = a->data().toString();
            applyGpsType(type);
            if (type == QLatin1String("off")) {
                turnOffLocation();
            }
        });
    }
    addHeading(settingsMenu_, QStringLiteral("Scene"));
    settingsMenu_->addAction(actSky_);
    settingsMenu_->addAction(actBuildings_);
    settingsMenu_->addSeparator();
#endif
    settingsMenu_->addAction(actCollapseRibbon_);
    settingsMenu_->addAction(actResetLayout_);
}

QMenu* MainWindow::buildAppMenu() {
    appMenu_ = bigMenu(this);

    QMenu* support = bigMenu(appMenu_, QStringLiteral("Support"));
    support->setIcon(icons::icon(QStringLiteral("help")));
    support->addAction(actDocs_);
    support->addAction(actShortcuts_);
    support->addAction(actFeedback_);
    support->addAction(actMessages_);
    appMenu_->addMenu(support);
    appMenu_->addAction(actAbout_);
#ifdef SA_HAS_ENGINE
    QMenu* import = bigMenu(appMenu_, QStringLiteral("Import Manager"));
    import->setIcon(icons::icon(QStringLiteral("download")));
    for (QAction* a : openMenu_->actions()) {
        import->addAction(a);
    }
    import->addAction(actDownloadArea_);
    buildReplay();
    import->addAction(actImportReplay_);
    appMenu_->addMenu(import);
    QMenu* projects = bigMenu(appMenu_, QStringLiteral("Projects"));
    projects->setIcon(icons::icon(QStringLiteral("folder")));
    gis_->fillFileMenu(projects);
    appMenu_->addMenu(projects);
    buildPlugins();
    auto* pluginManager = new QAction(icons::icon(QStringLiteral("extension")), QStringLiteral("Plugin Manager"), this);
    connect(pluginManager, &QAction::triggered, actPlugins_, &QAction::trigger);
    appMenu_->addAction(pluginManager);
#endif
    appMenu_->addMenu(settingsMenu_);
    appMenu_->addAction(icons::icon(QStringLiteral("logout")), QStringLiteral("Quit"), this, &MainWindow::askToQuit);
    return appMenu_;
}

Ribbon* MainWindow::buildRibbon() {
    auto* ribbon = new Ribbon;
#ifdef SA_HAS_ENGINE
    const auto menuOf = [this](std::initializer_list<QAction*> actions) {
        auto* menu = new QMenu(this);
        for (QAction* a : actions) {
            if (a == nullptr) {
                menu->addSeparator();
            } else {
                menu->addAction(a);
            }
        }
        return menu;
    };
    const auto open = [this](const char* icon, const QString& name, const QString& tip, std::function<void()> run) {
        auto* a = new QAction(name, this);
        describe(a, icon, name, tip);
        connect(a, &QAction::triggered, this, std::move(run));
        return a;
    };

    ribbon->addTab(QStringLiteral("Home"));
    RibbonGroup* map = ribbon->addGroup(QStringLiteral("Map"));
    map->add(actLockView_);

    RibbonGroup* overlays = ribbon->addGroup(QStringLiteral("Overlays"));
    overlays->add(actContents_);
    overlays->addMenu(QStringLiteral("Elevation Tools"), QStringLiteral("landscape"),
                      QStringLiteral("Profiles, viewsheds, line of sight and terrain shading"),
                      menuOf({actProfile_, actViewshed_, gis_->actLineOfSight, actPointInfo_, nullptr, actViewshedOptions_,
                              actClearViewshed_, nullptr, actSlopeAngle_, actSlopeAspect_, actSunShade_, actTerrainBands_,
                              nullptr, gis_->actQuick[QStringLiteral("contours")], gis_->actQuick[QStringLiteral("hillshade")]}));
    overlays->addMenu(QStringLiteral("Select"), QStringLiteral("lasso_select"), QStringLiteral("Select, identify and edit what is on the map"),
                      menuOf({gis_->actSelect, gis_->actIdentify, nullptr, gis_->actClearSelection, gis_->actZoomSelection,
                              gis_->actProperties, gis_->actEditVertices, gis_->actDeleteSelected, nullptr, gis_->actCoordinates}));

    RibbonGroup* layers = ribbon->addGroup(QStringLiteral("Layers"));
    layers->add(open("map", QStringLiteral("Maps && Favorites"), QStringLiteral("Imagery, offline maps and saved views"),
                     [this] { toggleTaskPane(mapsPage_); }));

    RibbonGroup* placement = ribbon->addGroup(QStringLiteral("Placement"));
    placement->add(actEmergency_);
    placement->add(actPointDropper_);
    QMenu* drawing = menuOf({gis_->actDraw[DrawKind::Point], gis_->actDraw[DrawKind::Line], gis_->actDraw[DrawKind::Polygon],
                             gis_->actDraw[DrawKind::Rectangle],
                             gis_->actDraw[DrawKind::Circle], gis_->actDraw[DrawKind::Freehand],
                             gis_->actDraw[DrawKind::FreehandArea], gis_->actDraw[DrawKind::Highlight],
                             gis_->actDraw[DrawKind::Buffer], nullptr});
    drawing->addMenu(gis_->colourMenu());
    drawing->addAction(gis_->actNewLayer);
    drawing->addAction(gis_->actClearGraphics);
    placement->addMenu(QStringLiteral("Drawing Tools"), QStringLiteral("edit_square"), QStringLiteral("Lines, shapes and freehand"),
                       drawing);
    describe(gis_->actRoute, "route", QStringLiteral("Routes"), QStringLiteral("Draw a route"));
    placement->add(gis_->actRoute);
    goToButton_ = placement->add(actFind_);
    placement->add(actCasevac_);
    placement->add(actGeoFences_);
    placement->add(open("tag", QStringLiteral("Hashtags"), QStringLiteral("Sticky hashtags added to everything you place"),
                        [this] { hashtags::editSticky(this); }));

    RibbonGroup* tools = ribbon->addGroup(QStringLiteral("Tools"));
    tools->add(open("groups", QStringLiteral("Contacts"), QStringLiteral("Who is on the network, and your connections"),
                    [this] { toggleTaskPane(teamPage_); }));
    tools->add(open("smart_display", QStringLiteral("Video Player"), QStringLiteral("Watch a video stream"), [this] {
        if (uasVideo_ != nullptr) {
            showBottomPanel(bottom_->isHidden() || bottom_->currentWidget() != uasVideo_ ? uasVideo_ : nullptr);
        }
    }));
    tools->add(open("package_2", QStringLiteral("Data Package"), QStringLiteral("Build, send and receive data packages"),
                    [this] { toggleTaskPane(packagesPage_); }));
    tools->addMenu(QStringLiteral("Track History"), QStringLiteral("history"), QStringLiteral("Record and replay tracks"),
                   menuOf({gis_->actRecordTrack, actGnssReplay_}));
    tools->addMenu(QStringLiteral("Device Manager"), QStringLiteral("devices"), QStringLiteral("GPS receivers and your location"),
                   menuOf({actGnssConnect_, actGnssReplay_, actGnssDisconnect_, actReceiverPanel_, nullptr, gis_->actSetLocation,
                           gis_->actAveraged, gis_->actPhotos}));
    tools->add(open("radio", QStringLiteral("Radio Controls"), QStringLiteral("The mesh network and radios"),
                    [this] { toggleTaskPane(teamPage_); }));
    tools->addMenu(QStringLiteral("TAK Chat"), QStringLiteral("chat"), QStringLiteral("Chat with everyone connected"),
                   menuOf({actChat_, actTeam_}));

    RibbonGroup* sync = ribbon->addGroup(QStringLiteral("Data Sync"));
    sync->add(open("sync", QStringLiteral("Data Sync"), QStringLiteral("Feeds shared through a TAK server"), [this] {
        toggleTaskPane(dataSyncPage_);
        dataSync_->refresh();
    }));
    sync->add(open("rss_feed", QStringLiteral("New Feed"), QStringLiteral("Create a feed on the TAK server"),
                   [this] { dataSync_->newFeed(); }));

    RibbonGroup* reporting = ribbon->addGroup(QStringLiteral("Reporting"));
    reporting->add(open("description", QStringLiteral("Reports"), QStringLiteral("Create, publish and read reports on the TAK server"), [this] {
        toggleTaskPane(reportsPage_);
        if (reports_ != nullptr) {
            reports_->refresh();
        }
    }));
    reporting->add(open("dashboard", QStringLiteral("Dashboard"), QStringLiteral("Charts of the reports"), [this] {
        toggleTaskPane(dashboardPage_);
        if (reports_ != nullptr) {
            reports_->refresh();
        }
    }));

    buildPointer();
    ribbon->addTab(QStringLiteral("Digital Pointer"));
    RibbonGroup* pointer = ribbon->addGroup(QStringLiteral("Digital Pointer"));
    pointer_->attach(pointer_->actMark, pointer->add(pointer_->actMark));
    for (QAction* a : pointer_->actPointer) {
        pointer_->attach(a, pointer->add(a));
    }
    pointer_->attach(pointer_->actReds, pointer->add(pointer_->actReds));
    pointer_->attach(pointer_->actLocal, pointer->add(pointer_->actLocal));
    pointer->add(pointer_->actRemove);

    buildPlugins();
    ribbon->addTab(QStringLiteral("Plugins"));
    buildUasPane();
    RibbonGroup* plugins = ribbon->addGroup(QStringLiteral("Plugins"));
    plugins->add(uasPane_->actPane);
    plugins->add(actPlugins_);
    plugins->add(actGetPlugins_);
    plugins->add(actInstallPlugin_);
    plugins->add(actNewPlugin_);
    buildReplay();
    RibbonGroup* replay = ribbon->addGroup(QStringLiteral("TAK Replay"));
    replay->add(replay_->actRecord);
    replay->add(replay_->actStop);
    replay->add(replay_->actRecordings);

    buildRange();
    ribbon->addTab(QStringLiteral("Range & Bearing"));
    RibbonGroup* range = ribbon->addGroup(QStringLiteral("Range & Bearing"));
    range->addMenu(QStringLiteral("Bloodhound"), QStringLiteral("pets"), QStringLiteral("Steer to a moving target"),
                   menuOf({rangeTools_->actBloodhound, rangeTools_->actHounds, rangeTools_->actCompass, nullptr, rangeTools_->actHoundPrefs}));
    range->add(rangeTools_->actDynamic);
    range->add(gis_->actBearingDistance);
    range->addMenu(QStringLiteral("Measure"), QStringLiteral("straighten"), QStringLiteral("Distance, area, bearing and profile"),
                   menuOf({actMeasureDistance_, actMeasureArea_, actMeasureBearing_, actProfile_, nullptr, actClearProfile_,
                           gis_->actClearGraphics}));
    range->add(gis_->actDraw[DrawKind::Circle]);
    range->add(rangeTools_->actBullseye);
    range->add(gis_->actDraw[DrawKind::RangeRings]);
    range->add(gis_->actDraw[DrawKind::BearingLine]);
    range->add(gis_->actDraw[DrawKind::Sector]);
    range->add(gis_->actHeadingLine);
    range->add(rangeTools_->actDeadReckoning);
    range->add(rangeTools_->actResection);

    ribbon->addTab(QStringLiteral("Analysis"));
    RibbonGroup* visibility = ribbon->addGroup(QStringLiteral("Visibility"));
    visibility->add(actViewshed_);
    visibility->add(gis_->actLineOfSight);
    visibility->add(actViewshedOptions_);
    visibility->add(actClearViewshed_);
    gis_->fillAnalysisTab(ribbon);
    gis_->fillSarTab(ribbon);
    RibbonGroup* dataGroup = ribbon->addGroup(QStringLiteral("Data"));
    dataGroup->add(gis_->actAttributeTable);
    dataGroup->add(gis_->actSymbology);
    dataGroup->add(gis_->actQuick[QStringLiteral("selattr")]);
    dataGroup->add(gis_->actQuick[QStringLiteral("selloc")]);
    dataGroup->add(gis_->actExportLayer);
    dataGroup->add(gis_->actExportImage);
    dataGroup->add(gis_->actPrintLayout);

    ribbon->addTab(QStringLiteral("Offline"));
    RibbonGroup* offline = ribbon->addGroup(QStringLiteral("Offline"));
    offline->add(actDownloadArea_);
    offline->add(actOpenMapArchive_);
    offline->add(actOpenTerrainArchive_);
    offline->add(actAddTileset_);
    RibbonGroup* sources = ribbon->addGroup(QStringLiteral("Sources"));
    sources->addMenu(QStringLiteral("Basemap"), QStringLiteral("map"), QStringLiteral("Choose the basemap"), basemapMenu_);
    sources->add(gis_->actImagery);
    sources->addMenu(QStringLiteral("Add Data"), QStringLiteral("folder_open"),
                     QStringLiteral("GIS files, web data, tile services, offline archives and 3D Tiles"), openMenu_);
    sources->add(gis_->actWfs);
#else
    RibbonGroup* map = ribbon->addGroup(QStringLiteral("Map"));
    map->add(actZoomIn_);
    map->add(actZoomOut_);
    map->addMenu(QStringLiteral("Basemap"), QStringLiteral("map"), QStringLiteral("Choose the basemap"), basemapMenu_);
    RibbonGroup* receiver = ribbon->addGroup(QStringLiteral("Device Manager"));
    receiver->add(actGnssConnect_);
    receiver->add(actGnssReplay_);
    receiver->add(actGnssDisconnect_);
    receiver->add(actReceiverPanel_);
#endif
    return ribbon;
}


}  // namespace sa::app
