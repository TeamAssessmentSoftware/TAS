#pragma once

#include <QJsonArray>
#include <QColor>
#include <QJsonObject>
#include <QObject>
#include <QPointF>
#include <QString>

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <optional>
#include <vector>

#include "GisInteractions.h"
#include "LiveLayers.h"
#include "GisTools.h"
#include "TacticalMarkers.h"

class QAction;
class QMenu;
class QNetworkAccessManager;
class QWidget;

namespace sa::app {

class AttributeTable;
class CoordinatePane;
class GeoprocessingPane;
class GisDocument;
class GisLayerList;
class GisMap;
class GlobeView;
class GnssLink;
class SystemLocation;
class IdentifyPane;
class ItemPane;
class Ribbon;
class SymbologyPane;

struct WorkbenchHost {
    std::function<void(QWidget* page)> openTask;
    std::function<void(QWidget* tab)> showBottom;
    std::function<void(const QString& line)> notify;
    std::function<void(const QString& line)> log;
    std::function<QJsonObject()> saveShell;
    std::function<void(const QJsonObject&)> restoreShell;
    std::function<void(const QString& key, const QVariant& value)> remember;
};


struct MapHit {
    enum class Kind { Marker, Line, Area };
    Kind kind = Kind::Marker;
    std::uint64_t layer = 0;
    std::size_t index = 0;
    QString name;
    QString layerName;
    QString symbol;
    QColor colour;
    gis::Coord at;
    double distancePx = 0.0;
    bool editable = false;
    bool live = false;
};

class GisWorkbench : public QObject {
    Q_OBJECT

public:
    GisWorkbench(GlobeView* globe, QWidget* window, WorkbenchHost host, QObject* parent = nullptr);
    ~GisWorkbench() override;

    GisDocument* document() const { return document_; }
    GisMap* map() const { return map_; }
    GisLayerList* layerList() const { return layerList_; }
    AttributeTable* table() const { return table_; }
    SymbologyPane* symbology() const { return symbology_; }
    GeoprocessingPane* tools() const { return tools_; }
    IdentifyPane* identify() const { return identify_; }
    CoordinatePane* coordinates() const { return coordinates_; }
    ItemPane* items() const { return items_; }
    void setGnss(GnssLink* gnss);

    void buildActions();
    void fillDrawTab(Ribbon* ribbon);
    void fillBearingsGroup(Ribbon* ribbon);
    void fillFieldGroup(Ribbon* ribbon);
    void fillSarTab(Ribbon* ribbon);
    void fillAnalysisTab(Ribbon* ribbon);
    void fillDataTab(Ribbon* ribbon);
    void fillFileMenu(QMenu* menu);
    QMenu* bookmarkMenu() const { return bookmarks_; }
    QMenu* colourMenu();
    void setLocating(bool on);

    std::vector<MapHit> hitTest(const QPointF& screen) const;
    std::optional<MapHit> hitFor(std::uint64_t layer, std::size_t index) const;
    std::optional<std::pair<std::uint64_t, std::size_t>> dropMarker(double lat, double lon, tactical::Affiliation affiliation,
                                                                    const QString& name);
    bool moveFeature(std::uint64_t layer, std::size_t index, double lat, double lon);
    bool removeFeature(std::uint64_t layer, std::size_t index);
    bool setAffiliation(std::uint64_t layer, std::size_t index, tactical::Affiliation affiliation);
    void showDetails(std::uint64_t layer, std::size_t index);
    void editShape(std::uint64_t layer, std::size_t index);
    void pickOnMap(const QString& prompt, std::function<void(const gis::Coord&)> done);
    void sketch(DrawKind kind, std::function<void(std::vector<gis::Coord>)> done);
    void pickItem(const QString& prompt, std::function<void(std::optional<MapHit>)> done);
    void lassoItems(std::function<void(std::vector<MapHit>)> done);
    std::vector<MapHit> allItems() const;
    void rangeBearingFrom(const gis::Coord& from, const QString& name);
    void addRangeBearing(const gis::Coord& from, const gis::Coord& to);

    bool openVector(const QString& path);
    bool openProject(const QString& path);
    bool saveProject(const QString& path);
    void saveSession();
    void restoreSession();
    bool exportImage(const QString& path);
    bool addCatalogEntry(const QString& id);
    void refreshMapLegend();

    bool runTool(const QString& id, const std::map<QString, QVariant>& values);
    void searchPlace(const QString& text, QWidget* anchor);
    void addPoint(double lat, double lon, const QString& name);
    void addLayerFrom(gis::FeatureSet set, const QString& source, std::optional<LayerStyle> style = std::nullopt);
    std::optional<gis::Bounds> viewBounds() const;
    void zoomToLayer(std::uint64_t id, bool selectedOnly);
    bool styleActive(const QString& spec);
    std::optional<std::pair<double, double>> systemFix(std::int64_t maxAgeMs) const;
    bool locating() const { return locating_; }
    void setInternalGps(bool on);
    bool internalGps() const { return internal_; }
    std::optional<std::pair<double, double>> lastKnown() const { return lastKnown_; }
    std::optional<double> systemAccuracyM(std::int64_t maxAgeMs) const;
    std::optional<std::pair<double, double>> selfPosition(std::int64_t maxSystemAgeMs) const;
    std::optional<std::pair<double, double>> manualLocation() const { return manual_; }
    bool usingManual() const;
    void setManualLocation(std::optional<std::pair<double, double>> at);
    void forgetLocation();
    void pickManualLocation();
    void enterManualLocation();
    void setLivePoints(const QString& layerName, const std::vector<LivePoint>& points, bool listed = true,
                       double pointSize = 16.0, int labelSize = 12, bool poiInk = false);
    void removeLiveLayer(const QString& layerName);
    void setInert(const QString& layerName) { inert_.insert(layerName); }
    void setLiveShapes(const QString& layerName, LiveShapeKind kind, const std::vector<LiveShape>& shapes,
                       const LiveShapeStyle& style, bool listed = true);
    void setLiveTiles(const QString& layerName, const QString& url, int maxZoom, double opacity);
    void setLiveLines(const QString& layerName, const std::vector<LiveLine>& lines, const QColor& colour, double width,
                      bool listed = true);

    QAction* actIdentify = nullptr;
    QAction* actSelect = nullptr;
    QAction* actClearSelection = nullptr;
    QAction* actZoomSelection = nullptr;
    QAction* actDeleteSelected = nullptr;
    QAction* actEditVertices = nullptr;
    QAction* actAddData = nullptr;
    QAction* actAddUrl = nullptr;
    QAction* actAddXyz = nullptr;
    QAction* actAddWms = nullptr;
    QAction* actPaste = nullptr;
    QAction* actExportLayer = nullptr;
    QAction* actExportImage = nullptr;
    QAction* actPrintLayout = nullptr;

    QAction* actNewProject = nullptr;
    QAction* actOpenProject = nullptr;
    QAction* actSaveProject = nullptr;
    QAction* actSaveProjectAs = nullptr;
    QAction* actAttributeTable = nullptr;
    QAction* actSymbology = nullptr;
    QAction* actTools = nullptr;
    QAction* actCoordinates = nullptr;
    QAction* actLineOfSight = nullptr;
    QAction* actClearGraphics = nullptr;
    QAction* actAddBookmark = nullptr;
    std::map<DrawKind, QAction*> actDraw;
    std::map<QString, QAction*> actQuick;
    QAction* actRoute = nullptr;
    QAction* actBearingDistance = nullptr;
    QAction* actHeadingLine = nullptr;
    QAction* actNewLayer = nullptr;
    QAction* actSearchPeriod = nullptr;
    QAction* actRecordTrack = nullptr;
    QAction* actSetLocation = nullptr;
    QAction* actAveraged = nullptr;
    QAction* actPhotos = nullptr;
    QAction* actWindPlot = nullptr;
    QAction* actProperties = nullptr;
    QAction* actWfs = nullptr;
    QAction* actImagery = nullptr;
    QAction* actMapLegend = nullptr;

signals:
    void projectChanged(const QString& path);
    void locationChanged();

private:
    void arm(QAction* action, std::shared_ptr<MapInteraction> interaction);
    void pickPoint(const QString& prompt, std::function<void(const gis::Coord&)> done);
    void drawn(DrawKind kind, gis::Geometry geometry, double measure);
    void layerMenu(std::uint64_t id, const QPoint& at);
    void exportLayer(std::uint64_t id);
    void showStatistics(std::uint64_t id);
    void calculateField(std::uint64_t id);
    void lineOfSight(const gis::Coord& a, const gis::Coord& b);
    void toolDone(const ToolSpec& tool, ToolOutput output);
    void addRaster(const RasterOutput& raster);
    void addXyz();
    void addWms();

    void addFromUrl();
    void pasteFeatures();
    void chooseAndOpen();
    void newProject();
    void refreshBookmarks();
    void loadBookmarks(const QJsonArray& list);
    QJsonArray bookmarkJson() const;
    void refreshActions();
    void buildFieldActions();
    GisLayer* targetFor(gis::GeomType type);
    GisLayer* sarLayer(DrawKind kind);
    GisLayer* specialLayer(const QString& name, gis::GeomType type, const QString& colour, PointShape shape);
    void addItem(GisLayer* layer, gis::Geometry geometry, const QString& name, const QString& description,
                 const QString& colour);
    bool drawnSpecial(DrawKind kind, gis::Geometry geometry, double measure);
    void route(const std::vector<gis::Coord>& waypoints, std::function<void(RoutedPath)> done);
    void bearingDistance(const gis::Coord& from);
    void headingLine();
    void setRecording(bool on);
    void locateFix();
    void markerAtFix();
    std::optional<std::pair<double, double>> currentFix() const;
    bool receiverLive() const;
    void onSystemFix();
    void gpsActionsMenu(const QPoint& anchor);
    void onFix();
    void noteRealFix(double lat, double lon);
    void averagedWaypoint();
    void photoWaypoints();
    void scentConeAt(const gis::Coord& at);
    void setWindPlot(bool on);
    void refreshWind();
    void newLayer();
    void addWfs();
    QJsonObject projectJson(const QString& path) const;
    void applyProject(const QJsonObject& root, const QString& dir);
    static QString sessionPath();

    GlobeView* globe_;
    QWidget* window_;
    WorkbenchHost host_;
    GisDocument* document_ = nullptr;
    GisMap* map_ = nullptr;
    GisLayerList* layerList_ = nullptr;
    AttributeTable* table_ = nullptr;
    SymbologyPane* symbology_ = nullptr;
    GeoprocessingPane* tools_ = nullptr;
    IdentifyPane* identify_ = nullptr;
    CoordinatePane* coordinates_ = nullptr;
    QNetworkAccessManager* network_ = nullptr;
    QMenu* bookmarks_ = nullptr;
    QMenu* colours_ = nullptr;
    QString projectPath_;
    struct Bookmark {
        QString name;
        double lat = 0.0;
        double lon = 0.0;
        double range = 0.0;
        double heading = 0.0;
        double pitch = -90.0;
    };
    std::vector<Bookmark> bookmarkList_;
    std::vector<std::pair<std::vector<map::GeoPoint>, map::Rgba>> graphics_;
    std::map<QString, map::LayerHandle> services_;
    ItemPane* items_ = nullptr;
    GnssLink* gnss_ = nullptr;
    SystemLocation* system_ = nullptr;
    bool pendingLocate_ = false;
    bool locating_ = false;
    bool pendingMarker_ = false;
    std::optional<std::pair<double, double>> manual_;
    std::optional<std::pair<double, double>> lastKnown_;
    bool internal_ = false;
    std::uint64_t trackLayer_ = 0;
    std::optional<std::size_t> trackFeature_;
    int trackPending_ = 0;
    std::uint64_t windLayer_ = 0;
    std::set<QString> inert_;
    class QTimer* windTimer_ = nullptr;

};

}
