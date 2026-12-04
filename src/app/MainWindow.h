#pragma once

#include <QMainWindow>
#include <QPointer>
#include <QSystemTrayIcon>
#include <QString>

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

class QAction;
class QActionGroup;
class QLabel;
class QMenu;
class QNetworkAccessManager;
class QPixmap;
class QPlainTextEdit;
class QPoint;
class QSplitter;
class QTabWidget;
class QTimer;
class QToolButton;
class QVariant;

namespace sa::nav {
struct LatLon;
}

namespace sa::app {

class ChatPane;
class CoordinateStrip;
class WeatherFeed;
class CommandBar;
class Updater;
class GisWorkbench;
class GnssLink;
class GnssAutoSearch;
class Alerts;
class DataPackagePane;
class DataSyncPane;
class DigitalPointer;
class TakReplay;
class RangeTools;
struct RangeRef;
class Reports;
class ServerApi;
class LayersPanel;
class MapInfoBox;
class MapRadial;
class MapsPane;
class OverlayItems;
class PointDropperPane;
struct MapHit;
struct RadialItem;
class PointInfoPane;
class ProfilePanel;
class ReceiverPanel;
class Ribbon;
class SidePanel;
class ViewshedPane;
class DownloadAreaPane;
class TeamPane;
class UasPane;
class UasVideo;
class PluginManager;
class PluginsPane;
class NotificationCenter;
class NotificationPanel;
class ToastStack;
class FederalOverlays;
class AddressOverlays;
class CountyOverlays;
class MapData;

// The map view.
#ifdef SA_HAS_ENGINE
class GlobeView;
using MapViewport = GlobeView;
#else
class MapCanvas;
using MapViewport = MapCanvas;
#endif

class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    explicit MainWindow(QWidget* parent = nullptr);
    ~MainWindow() override;

    // Grabs the whole window with the map.
    QPixmap grabWithMap();
    bool printLayout(const QString& path);
    void setNightMode(const QString& mode);
    void showMapLegend(bool on);




    // Select a basemap by id, overriding whatever was restored from settings.
    void openBasemap(const QString& id);

    // Replay a recorded NMEA log as if a receiver were attached.
    bool replayGnssLog(const QString& path);

    // Open a serial receiver.
    void connectGnssPort(const QString& port, int baud);
    bool setMyLocation(const QString& text);
    void setGpsType(const QString& type) { applyGpsType(type); }

    // True when nothing is loading or moving.
    bool mapSettled() const;
    bool downloading() const;
    bool connectTak(const QString& url);
    bool downloadAreaFromText(const QString& box, const QString& zoom, const QString& basemap, const QString& terrain,
                              const QString& folder);

    // Goes to typed text.
    bool goToText(const QString& text);

    // Switches an overlay by its key.
    bool setOverlay(const QString& key, bool on);

    // The viewshed from a coordinate the Go To field would read.
    bool viewshedFromText(const QString& text);

    // Point Info for a coordinate the Go To field would read.
    bool pointInfoFromText(const QString& text);
    QString addressAtText(const QString& text) const;
    void setDownloadAddresses(bool on);

    // Draws the elevation profile along coordinates.
    bool profileFromText(const QString& text);

    // Measures along coordinates.
    bool measureFromText(const QString& text);

    // Opens a PMTiles map archive.
    bool openMapArchive(const QString& path);
    // Opens a terrain archive.
    bool openTerrainArchive(const QString& path);
    bool addTileset(const QString& uri, const QString& token = QString());

    // The camera's distance and tilt, keeping what it looks at.
    void setView(std::optional<double> rangeM, std::optional<double> pitchDeg);

    // Off for a scripted run.
    void setRemembering(bool on) { remembering_ = on; }
    void autosave();
    void announce(const QString& line) { notify(line); }
    void setScripted(bool on);

private:

public:

    // The panes by name.
    bool showPanel(const QString& name);
    static QStringList panelNames();

    bool openData(const QString& path);
    bool openProject(const QString& path);
    bool showTab(const QString& name);
    bool connectUas(const QString& spec);
    bool installPlugin(const QString& path);
    void allowPluginForThisRun(const QString& id);
    bool openTool(const QString& id, bool run);
    void restoreSession();
    bool styleActive(const QString& spec);

private:
    QString pendingTool_;

public:

protected:
    void closeEvent(QCloseEvent* e) override;
    void showEvent(QShowEvent* e) override;

private slots:
    void onCursorMoved(double lat, double lon);
    void onCursorLeft();
    void onViewChanged();
    void onContextReady(const QString& description);
    void onBasemapChanged(const QString& id);
    void onSourceProblem(const QString& basemapId, const QString& reason, int failures);
    void onSearchSubmitted(const QString& text);
    void onAbout();
    void onConnectReceiver();
    void onReplayLog();
    void onGnssPosition();
    void refreshGnss();
    void refreshLocationCard();
    void turnOffLocation();
    void toggleFullScreen();
    void addPlaceOverlays();
    void showBorders(bool on);
    void askToQuit();
    void applyFullScreen(bool on);
    void applyGpsType(const QString& type);
    void onOpenMapArchive();
    void onOpenTerrainArchive();
    void onAddTileset();

private:
    // Menus
    void buildActions();
    void buildBasemapMenu();
    void buildSettingsMenu();
    QMenu* buildAppMenu();
    Ribbon* buildRibbon();
    // A basemap's item in the basemap gallery, after whatever was added last.
    QAction* addBasemapItem(const QString& id, const QString& label, QMenu* into = nullptr);
    // The map menu
    void showMapMenu(double lat, double lon, const QPoint& at);
    // A point on the ground as a deep link, drawn as a QR code for a phone to read.
    void showPointQr(double lat, double lon);

public:
    // Opens a geo link and returns false when it cannot be handled.
    bool openDeepLink(const QString& url);

    // Checks for a newer release and installs it without asking.
    void startUpdater();

    // Maximized unless the user left it un-maximized last time.
    bool startsMaximized() const;

protected:
    void changeEvent(QEvent* event) override;
    void resizeEvent(QResizeEvent* e) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    bool nativeEvent(const QByteArray& eventType, void* message, qintptr* result) override;

private:

    // Window
    void buildShell();
    void centreOnScreen(QWidget* dialog) const;
    // A first launch has no saved view.
    void openNearUser();
    void buildStatusBar();
    // The Contents pane on the left, shown or closed.
    void showContents(bool on);
    // The task pane on the right, on a page, or closed with -1.
    void openTaskPane(int page);
    void closeTaskPage(int page);
    void showElevation(double metres);

    // Map
    void buildMapWorkflows();
    void openPlacementRadial(double lat, double lon);
    void onMapClicked(double lat, double lon, const QPoint& globalPos);
    void openItemRadial(const MapHit& hit, double lat, double lon);
    void openSelfRadial(double lat, double lon);
    void openRadialAt(double lat, double lon, std::vector<RadialItem> items, const QStringList& info);
    void moveRadialWithMap();
    void confirmDelete(const MapHit& hit);
    QStringList infoLines(const QString& name, double lat, double lon) const;
    void refreshContextTab(const QString& prompt, bool canUndo, bool finishable, bool canFinish);
    QString contextTitle() const;
    void dropMarkerAt(double lat, double lon, int affiliation);
    void openPointDropper();
    // The same, closing it when that page is the one showing.
    void toggleTaskPane(int page);
    // The bottom panel on `tab`, or hidden with nullptr.
    void showBottomPanel(QWidget* tab);
    void resetLayout();
    static QString formatDd(double lat, double lon);
    void updateStatus(double lat, double lon, bool fromCursor);
    // A basemap's name, from the catalog or an archive open under its id.
    QString basemapLabel(const QString& id) const;
    // Into the message log.
    void log(const QString& line);
    void refreshExtraCredits();
    void showAddress(double lat, double lon, const QPoint& globalPos);
    // Shows a message in the log and the status bar.
    void notify(const QString& line);
    // A system notification from the tray, only when this window is not the one in front.
    void alert(const QString& title, const QString& text, std::function<void()> action = {});
    void refreshConnected();
    void openTeamChat();
    bool sendTeamChat(const QString& text);
    void teamChatArrived(const QString& from, const QString& text);
    void teamPeopleChanged();
    void enableCustomChrome();
    void applyChromeMargins();
    void placeGrips();
    void setTrayDetail(const QString& detail);
    void ensureTray();
    // Saves a changed setting unless the run is scripted.
    void remember(const QString& key, const QVariant& value);
    void saveLayout();
    void restoreLayout();

    // Panels
    QWidget* buildLayersPanel();
    QWidget* buildReceiverPanel();
    QWidget* buildViewshedPane();
    QWidget* buildDownloadPane();
    QWidget* buildTeamPane();
    QWidget* buildUasPane();
    void buildPlugins();
    void startPlugins();
    void addPluginMenu(QMenu* menu, double lat, double lon);
    void openDownloadPane();
    QWidget* buildPointInfoPane();
    // Reopens the last session's archives.
    void restoreArchives();
    // An archive's row in the Contents pane.
    void addArchiveRow(const QString& path, const QString& basemapId, const QString& label, const QString& detail);
    // Off the list and off the map.
    void removeArchive(const QString& path);

    MapViewport* canvas_ = nullptr;
    GisWorkbench* gis_ = nullptr;
    std::map<QWidget*, int> taskPages_;
    void openTaskWidget(QWidget* page);
    bool cursorOverMap_ = false;
    bool remembering_ = true;
    QString glDescription_;  // the renderer, for About

    // actions
    QAction* actFind_ = nullptr;
    QAction* actZoomIn_ = nullptr;
    QAction* actZoomOut_ = nullptr;
    QAction* actGraticule_ = nullptr;
    QAction* actUtmGrid_ = nullptr;
    QAction* actContents_ = nullptr;
    QAction* actReceiverPanel_ = nullptr;
    QAction* actMessages_ = nullptr;
    QAction* actResetLayout_ = nullptr;
    QAction* actQuit_ = nullptr;
    QAction* actAbout_ = nullptr;
    QAction* actDocs_ = nullptr;
    QAction* actShortcuts_ = nullptr;
    QAction* actFeedback_ = nullptr;
    QNetworkAccessManager* feedbackNet_ = nullptr;
    QAction* actGnssConnect_ = nullptr;
    QAction* actGnssReplay_ = nullptr;
    QAction* actGnssDisconnect_ = nullptr;
    // With the engine only.
    QAction* actPan_ = nullptr;
    QAction* actNorthUp_ = nullptr;
    QAction* actTilt_ = nullptr;
    QAction* actSlopeAngle_ = nullptr;
    QAction* actSlopeAspect_ = nullptr;
    QAction* actSunShade_ = nullptr;
    QAction* actTerrainBands_ = nullptr;
    void applySunShade();
    void applyTerrainBands();
    QWidget* sunShadeControls();
    QWidget* terrainBandControls();
    QAction* actBuildings_ = nullptr;
    QAction* actSky_ = nullptr;
    QAction* actColourBlind_ = nullptr;
    QAction* actViewshed_ = nullptr;
    QAction* actPointInfo_ = nullptr;
    QAction* actClearViewshed_ = nullptr;
    QAction* actViewshedOptions_ = nullptr;
    QAction* actProfile_ = nullptr;
    QAction* actClearProfile_ = nullptr;
    QAction* actMeasureDistance_ = nullptr;
    QAction* actMeasureArea_ = nullptr;
    QAction* actMeasureBearing_ = nullptr;
    QAction* actImperial_ = nullptr;
    QAction* actMetric_ = nullptr;
    QAction* actOpenMapArchive_ = nullptr;
    QAction* actOpenTerrainArchive_ = nullptr;
    QAction* actAddTileset_ = nullptr;

    // menus
    QMenu* appMenu_ = nullptr;
    QMenu* basemapMenu_ = nullptr;
    QMenu* nightMenu_ = nullptr;
    QAction* actNightCycle_ = nullptr;
    QAction* actCollapseRibbon_ = nullptr;

    QActionGroup* basemapGroup_ = nullptr;
    QString basemapIcon_ = QStringLiteral("map");
    QAction* offlineHeading_ = nullptr;  // over the archives in the basemap gallery, made with the first
    QMenu* settingsMenu_ = nullptr;
    QMenu* openMenu_ = nullptr;          // Opens a map or terrain archive.

    // receiver
    GnssLink* gnss_ = nullptr;
    GnssAutoSearch* autoSearch_ = nullptr;
    QActionGroup* gpsType_ = nullptr;
    bool gnssCentred_ = false;  // Centers on the first fix of a connection.

    // the frame
    CommandBar* commandBar_ = nullptr;
    Updater* updater_ = nullptr;
    bool hadSavedView_ = false;
    bool userMovedMap_ = false;
    Ribbon* ribbon_ = nullptr;
    SidePanel* contents_ = nullptr;  // left
    SidePanel* tasks_ = nullptr;     // right
    QSplitter* sides_ = nullptr;
    int sideWidth_ = 380;
    int taskWidth_ = 350;
    void fitSides();
    QSplitter* stack_ = nullptr;     // the map over the bottom panel
    QTabWidget* bottom_ = nullptr;
    LayersPanel* layers_ = nullptr;
    ReceiverPanel* receiver_ = nullptr;
    ViewshedPane* viewshedPane_ = nullptr;    // with the engine only
    PointInfoPane* pointInfoPane_ = nullptr;  // with the engine only
    QPlainTextEdit* output_ = nullptr;
    ProfilePanel* profilePanel_ = nullptr;  // with the engine only
    int viewshedPage_ = -1;
    int downloadPage_ = -1;
    int teamPage_ = -1;
    TeamPane* teamPane_ = nullptr;
    int uasPage_ = -1;
    UasPane* uasPane_ = nullptr;
    UasVideo* uasVideo_ = nullptr;
    struct PluginSlot {
        int page = -1;
        QWidget* container = nullptr;
        QPointer<QWidget> inner;
    };
    WId chromeWindow_ = 0;
    PluginManager* plugins_ = nullptr;
    PluginsPane* pluginsPane_ = nullptr;
    int pluginsPage_ = -1;
    std::vector<PluginSlot> pluginSlots_;
    QAction* actPlugins_ = nullptr;
    QAction* actGetPlugins_ = nullptr;
    QAction* actInstallPlugin_ = nullptr;
    QAction* actNewPlugin_ = nullptr;
    ChatPane* chatPane_ = nullptr;
    int chatPage_ = -1;
    QAction* actChat_ = nullptr;
    AddressOverlays* addresses_ = nullptr;
    CountyOverlays* counties_ = nullptr;
    MapData* mapData_ = nullptr;
    FederalOverlays* federal_ = nullptr;
    std::map<QString, QAction*> poiActions_;
    QAction* actTeam_ = nullptr;
    DownloadAreaPane* downloadPane_ = nullptr;
    QAction* actDownloadArea_ = nullptr;
    int pointInfoPage_ = -1;
    int receiverPage_ = -1;

    CoordinateStrip* coordStrip_ = nullptr;
    QLabel* elevValue_ = nullptr;
    WeatherFeed* weather_ = nullptr;
    std::optional<std::pair<double, double>> selfElevationAt_;
    std::optional<double> selfElevationM_;
    double statusLat_ = 0.0;
    double statusLon_ = 0.0;
    double elevationM_ = 0.0;
    bool elevationKnown_ = false;
    QLabel* messageValue_ = nullptr;
    QTimer* messageTimer_ = nullptr;
    QLabel* creditValue_ = nullptr;
    QWidget* goToButton_ = nullptr;
    QAction* actLockView_ = nullptr;
    MapsPane* mapsPane_ = nullptr;
    int mapsPage_ = -1;
    MapRadial* radial_ = nullptr;
    MapInfoBox* infoBox_ = nullptr;
    std::optional<std::pair<double, double>> radialAt_;
    QWidget* contextContent_ = nullptr;
    QLabel* contextText_ = nullptr;
    QAction* actContextFinish_ = nullptr;
    QAction* actContextUndo_ = nullptr;
    QAction* actContextCancel_ = nullptr;
    QLabel* rangeValue_ = nullptr;
    PointDropperPane* dropper_ = nullptr;
    int dropperPage_ = -1;
    QAction* actPointDropper_ = nullptr;
    int unseenMessages_ = 0;
    OverlayItems* overlayItems_ = nullptr;
    Alerts* alerts_ = nullptr;
    int emergencyPage_ = -1;
    int casevacPage_ = -1;
    int fencesPage_ = -1;
    QAction* actEmergency_ = nullptr;
    QAction* actCasevac_ = nullptr;
    QAction* actGeoFences_ = nullptr;
    void buildAlerts();
    void openGeofence(const MapHit& hit);
    void placeCasevac();
    void refreshEmergencyBadge(bool mine, int others);
    ServerApi* serverApi_ = nullptr;
    DataPackagePane* packages_ = nullptr;
    DataSyncPane* dataSync_ = nullptr;
    int packagesPage_ = -1;
    int dataSyncPage_ = -1;
    void buildPackages();
    Reports* reports_ = nullptr;
    DigitalPointer* pointer_ = nullptr;
    int reportsPage_ = -1;
    int reportDetailsPage_ = -1;
    int dashboardPage_ = -1;
    void buildReports();
    void buildPointer();
    TakReplay* replay_ = nullptr;
    int replayPage_ = -1;
    QAction* actImportReplay_ = nullptr;
    QMetaObject::Connection replayMask_;
    void buildReplay();
    void attachReplay();
    RangeTools* rangeTools_ = nullptr;
    void buildRange();
    void attachRange();
    RangeRef rangeRefFor(const MapHit& hit) const;
    std::optional<nav::LatLon> locateRef(const RangeRef& ref) const;
    int importPackageCot(const std::vector<std::string>& cot, const QString& from);
    void chooseOverlayItems(std::function<void(std::vector<MapHit>)> done);
    QSystemTrayIcon* tray_ = nullptr;
    QString trayDetail_;
    NotificationCenter* notices_ = nullptr;
    NotificationPanel* noticePanel_ = nullptr;
    ToastStack* toasts_ = nullptr;
    bool customChrome_ = false;
    bool fullScreen_ = false;
    std::uint64_t borders_ = 0;
    QWidget* placeNames_ = nullptr;
    bool maximizedBefore_ = false;
    QByteArray geometryBefore_;
    QList<int> sidesBefore_;
    QList<QWidget*> hiddenForFullScreen_;
    std::vector<QWidget*> grips_;
};

}  // namespace sa::app
