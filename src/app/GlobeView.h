// The globe and the layers it shows.

#pragma once

#include <QPoint>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QThreadPool>

#include <map>
#include <optional>
#include <utility>
#include <vector>

#include "EngineView.h"
#include "MapInteraction.h"
#include "MapFurniture.h"
#include "MapLegend.h"
#include "ReceiverMark.h"
#include "sa/geo/Measure.h"
#include "sa/terrain/ElevationProfile.h"

class QKeyEvent;
class QLabel;
class QTimer;
class QMouseEvent;
class QNetworkAccessManager;
class QNetworkReply;
class QResizeEvent;
class QRubberBand;

namespace sa::app {

class ReadoutCard;
class ToolPill;

class GlobeView : public EngineView {
    Q_OBJECT

public:
    GpsControls* gpsControls() const { return gps_; }
    ToolPill* toolPill() const { return pill_; }
    std::optional<QPointF> screenOf(double lat, double lon) const;
    explicit GlobeView(QWidget* parent = nullptr);
    // Waits for a viewshed still computing, which reads the engine.
    ~GlobeView() override;

    // Slope layers start at half opacity.
    static constexpr double kDefaultSlopeOpacity = 0.5;

    double centreLat() const;
    double centreLon() const;
    // The camera's distance from the point it looks at, in meters.
    double rangeM() const;
    double headingDeg() const;
    double pitchDeg() const;

    // Ground meters per logical pixel at the view center.
    double metresPerPixel() const;

    QString basemapId() const { return basemapId_; }
    QString attribution() const;

    QStringList purgedTileCaches() const { return {}; }

    // Nothing loading, the camera at rest, and no viewshed still computing.
    bool settled() const;

    // The receiver's position, or empty to draw none.
    void setReceiverMark(const std::optional<ReceiverMark>& mark);

    // Put the camera back where a previous session left it.
    void restoreCamera(double lat, double lon, double rangeM, double headingDeg, double pitchDeg);
    // The built-in first-launch view.
    static bool isHome(double lat, double lon, double rangeM);

    // The camera's distance and tilt, keeping what it looks at.
    void setView(std::optional<double> rangeM, std::optional<double> pitchDeg);
    void setViewNow(std::optional<double> rangeM, std::optional<double> pitchDeg);
    void setPulses(const std::vector<std::pair<double, double>>& places);
    MapControls* mapControls() const { return controls_; }
    LocationCard* locationCard() const { return locationCard_; }
    void readSelfElevation(double lat, double lon);

    // Arm the viewshed tool.
    void armViewshed();
    // Take the viewshed off the map.
    void clearViewshed();
    // The viewshed from a known point, as if it had been clicked.
    void viewshedFrom(double lat, double lon);

    // Arm Point Info
    void armPointInfo();
    // Describe a known point, as if it had been clicked.
    void inspectPoint(double lat, double lon);

    // Starts a measure tool with its first point down.
    void startMeasureFrom(geo::MeasureTool tool, double lat, double lon);

    // The viewshed settings.
    struct ViewshedSettings {
        double radiusM = 8000.0;
        double observerM = 2.0;
        double targetM = 0.0;
        bool radio = false;  // the 4/3 effective earth of a radio link
    };
    ViewshedSettings viewshedSettings() const { return viewshed_; }
    // Applies new settings and recomputes the viewshed.
    void setViewshedSettings(const ViewshedSettings& settings);

    // Arms a measure tool.
    void startMeasure(geo::MeasureTool tool);
    // A measurement along known points, as if they had been clicked.
    void measureAlong(geo::MeasureTool tool, const std::vector<map::GeoPoint>& points);
    // The profile along known points, as if they had been drawn.
    void profileAlong(const std::vector<map::GeoPoint>& points);

    // An offline archive the globe has open, as the shell lists it.
    struct OfflineArchive {
        QString path;
        QString id;           // The archive's basemap id, or empty for terrain.
        QString label;        // The archive's name.
        QString detail;       // The archive's description.
        QString attribution;  // The license line.
        bool vector = false;  // True for vector tiles.
    };

    // Opens a PMTiles map archive as a basemap.
    std::optional<OfflineArchive> openMapArchive(const QString& path, bool choose = true);

    // The vector basemaps this build carries.
    static std::vector<std::pair<QString, QString>> vectorBasemaps();
    // The style file behind a vector basemap.
    static QString styleFileFor(const QString& id);
    // What a vector style says it must be credited as, or empty.
    static QString styleAttributionFor(const QString& id);
    // Credits from layers the shell owns.
    void setExtraCredits(const QStringList& credits);
    // Adds a terrain archive as elevation.
    std::optional<OfflineArchive> openTerrainArchive(const QString& path);
    std::optional<QString> addTileset(const QString& uri, const QString& token);
    // Take an archive off the globe.
    void closeArchive(const QString& path);
    // The map archive a basemap id names, when one is open under it.
    std::optional<OfflineArchive> mapArchive(const QString& id) const;

    // What the next click on the ground is for.
    MapTool armedTool() const;

    void setInteraction(std::shared_ptr<MapInteraction> interaction);
    MapInteraction* interaction() const { return interaction_.get(); }
    void refreshInteraction();
    bool metricUnits() const { return metric_; }
    struct GroundBox {
        double south = 0.0;
        double west = 0.0;
        double north = 0.0;
        double east = 0.0;
    };
    std::optional<GroundBox> viewBox() const;
    void frameBox(const GroundBox& box);

public slots:
    // A tool from the palette.
    void requestTool(sa::app::MapTool tool);
    // Put the armed tool away, as Esc does.
    void putToolAway();
    // Turn the view to face north, keeping everything else.
    void northUp();
    // Tilt the view to look across the ground, or flatten it to look straight down.
    void setTilted(bool tilted);
    // Holds the map still until unlocked.
    void setViewLocked(bool locked);
    void setBasemap(const QString& id);
    void setCentre(double lat, double lon);
    // Fly to a place somebody asked for, close enough to read the ground there.
    void goTo(double lat, double lon);
    void flyTo(double lat, double lon, double rangeM);
    void zoomBy(double steps);
    void setGraticuleVisible(bool on);
    void setUtmGridVisible(bool on);
    // The atmosphere, the sun and the stars around the globe.
    void setSkyVisible(bool on);
    // The avalanche ramp and the aspect rose, shaded from the same elevation the globe stands on.
    void setSlopeAngleVisible(bool on);
    void setSlopeAspectVisible(bool on);
    // How much of each slope layer is drawn over the ground, 0 to 1.
    void setSlopeAngleOpacity(double opacity);
    void setSlopeAspectOpacity(double opacity);
    void setSunShade(bool on, double timeMs);
    void setSunShadeOpacity(double opacity);
    void setTerrainBands(bool on, const std::string& encodedBands);
    void setTerrainBandsOpacity(double opacity);
    void setTintLegendFeet(bool feet);
    // Uses colors that suit red-green color blindness.
    void setColourBlind(bool on);
    void setLegendBlocks(std::vector<LegendBlock> blocks);

    // Buildings raised to their heights, from OpenFreeMap's vector tiles.
    void setBuildingsVisible(bool on);
    // Finishes the measurement unless it has too few points.
    void finishMeasure();
    // Take the last point back.
    void undoMeasure();
    // Removes the measurement from the map.
    void dismissMeasure();
    // A measurement with metric first.
    void setMetric(bool on);

signals:
    void viewChanged();
    void toolStateChanged(const QString& prompt, bool canUndo, bool finishable, bool canFinish);
    void cursorElevation(double metres);
    void contextReady(const QString& description);
    void basemapChanged(const QString& id);
    void tileActivity(int pending);
    // Reports what the engine refused.
    void message(const QString& line);
    // A line is on the map and its heights are being read.
    void profileStarted(const QString& name);
    void profileReady(const QString& name, const sa::terrain::ProfileSummary& summary);
    // Why the line has no profile, in words.
    void profileFailed(const QString& name, const QString& reason);
    // The line is gone, and its profile with it.
    void profileCleared();
    // A tool was armed or put away.
    void toolChanged(sa::app::MapTool tool);
    void attributionChanged(const QString& credit);
    // What the viewshed on the map shows, in a line.
    void viewshedSummary(const QString& text);
    // A right-click on the ground with no tool waiting for a click.
    void contextRequested(double lat, double lon, const QPoint& globalPos);
    // A point to describe, at once.
    void pointInspected(double lat, double lon);
    void mapClicked(double lat, double lon, const QPoint& globalPos);
    void pointElevation(double lat, double lon, std::optional<double> metres);
    void selfElevation(double lat, double lon, std::optional<double> metres);

protected:
    void initializeGL() override;
    void paintGL() override;
    void resizeEvent(QResizeEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;

private:
    QMetaObject::Connection googleReady_;
    QMetaObject::Connection googleFailed_;
    map::CameraState currentCamera() const;
    void moveCamera(const map::CameraState& next, map::CameraMotion motion);
    void ensureElevation();
    void applyBasemap(const QString& id);
    void reloadKeyedBasemap(const QString& provider);
    void refreshAttribution();
    void placeAttribution();
    void setSlopeLayer(map::LayerKind kind, bool on);
    std::string slopeSource() const;
    void remakeSlopeLayers();
    void remakeTint(map::LayerKind kind);
    void refreshTintLegend();
    // The legend, for the slope layers on and the palette they are in.
    void refreshLegend();
    // The pill that says what the armed tool wants, and the palette lit for it.
    void refreshToolState();
    // The compass, the 3D switch and the scale bar, for the camera as it is.
    void refreshFurniture();
    // The same, after the frame being drawn.
    void queueFurniture();
    // The palette top left, the controls bottom right, the scale bar and the legend bottom left.
    void placeFurniture();
    void computeViewshed(double lat, double lon);
    // The ground under a click, as the measurement's next point.
    void addMeasurePoint(double x, double y);
    // The measurement onto the ground, and what it says onto the cards over it.
    void refreshMeasure();
    void placeHud();
    void computeProfile(const std::vector<map::GeoPoint>& points);
    // The height at a point, read off the GUI thread, then pointElevation.
    void readPointElevation(double lat, double lon);
    // Adds the wanted vector tile layers once their source is known.
    void ensureVectorTileLayers();

    QString basemapId_;
    map::LayerHandle basemapLayer_;
    map::LayerHandle elevationLayer_;
    map::LayerHandle slopeAngleLayer_;
    map::LayerHandle slopeAspectLayer_;
    bool slopeAngleOn_ = false;
    bool slopeAspectOn_ = false;
    double slopeAngleOpacity_ = kDefaultSlopeOpacity;
    double slopeAspectOpacity_ = kDefaultSlopeOpacity;
    map::LayerHandle sunLayer_;
    map::LayerHandle bandsLayer_;
    bool sunOn_ = false;
    bool bandsOn_ = false;
    double sunTimeMs_ = 0.0;
    std::string bandsText_;
    double sunOpacity_ = 0.55;
    double bandsOpacity_ = 0.6;
    bool tintFeet_ = true;
    std::vector<LegendBlock> workbenchBlocks_;
    bool colourBlind_ = false;
    map::LayerHandle buildingsLayer_;
    bool buildingsWanted_ = false;
    QNetworkAccessManager* network_ = nullptr;
    QString vectorAttribution_;  // the credit the current vector style requires
    QStringList extraCredits_;   // credits for layers added outside this class
    QString vectorTiles_;  // OpenFreeMap's {z}/{x}/{y} template, once its TileJSON has named it
    int vectorTilesMaxZoom_ = 14;
    QNetworkReply* vectorTilesRequest_ = nullptr;  // the TileJSON, while it is being asked for
    std::map<QString, OfflineArchive> mapArchives_;  // by basemap id
    std::vector<std::pair<map::LayerHandle, OfflineArchive>> terrainArchives_;
    std::vector<std::pair<map::LayerHandle, QString>> tilesets_;
    std::vector<std::string> credits_;
    bool cameraPlaced_ = false;
    QLabel* attribution_ = nullptr;
    MapLegend* legend_ = nullptr;
    ToolPill* pill_ = nullptr;
    ReadoutCard* card_ = nullptr;
    MapControls* controls_ = nullptr;
    GpsControls* gps_ = nullptr;
    LocationCard* locationCard_ = nullptr;
    QTimer* elevationTimer_ = nullptr;
    std::optional<std::pair<double, double>> cursorAt_;
    int cursorRequest_ = 0;
    bool cursorBusy_ = false;
    bool cursorPending_ = false;
    void sampleCursorElevation();
    ScaleBar* scaleBar_ = nullptr;
    GridLabels* gridLabels_ = nullptr;
    std::vector<MapPulse*> pulses_;
    std::vector<std::pair<double, double>> pulsePlaces_;
    MapTool tool_ = MapTool::Pan;  // as last announced
    bool furnitureQueued_ = false;
    std::optional<map::CameraState> lastSeen_;
    std::optional<map::OwnPositionMark> ownMark_;
    int lastPending_ = -1;
    bool viewshedArmed_ = false;
    QPoint pressAt_;
    int viewshedRequest_ = 0;  // The newest request.
    int viewshedInFlight_ = 0;
    std::optional<std::pair<double, double>> pendingViewshed_;
    ViewshedSettings viewshed_;
    // The observer of the viewshed on the map, so new settings can redo it.
    std::optional<std::pair<double, double>> viewshedShown_;
    bool pointInfoArmed_ = false;
    int pointRequest_ = 0;  // The newest request.
    int pointInFlight_ = 0;
    std::optional<std::pair<double, double>> pendingPoint_;  // asked for before there was elevation to read
    int selfRequest_ = 0;
    std::optional<std::pair<double, double>> pendingSelf_;
    geo::MeasureSession measure_;
    std::optional<geo::LatLng> pointer_;  // the ground under the pointer while a tool is armed
    bool measureJustSettled_ = false;     // a bearing answered by the first click of a double-click
    bool metric_ = false;
    bool swallowRelease_ = false;         // the release ending a double-click, which is not a click
    int profileRequest_ = 0;                    // The newest request.
    int profileInFlight_ = 0;
    std::optional<std::vector<map::GeoPoint>> pendingProfile_;
    std::shared_ptr<MapInteraction> interaction_;
    QRubberBand* band_ = nullptr;
    bool dragging_ = false;

    // Declared last so they are destroyed first.
    QThreadPool viewshedWorker_;
    QThreadPool profileWorker_;
    QThreadPool cursorWorker_;
};

}  // namespace sa::app
