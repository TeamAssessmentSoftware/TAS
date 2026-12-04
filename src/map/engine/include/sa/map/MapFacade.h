// The map as the application sees it.

#pragma once

#include <array>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace sa::map {

// A geographic position.
struct GeoPoint {
    double lat = 0.0;
    double lon = 0.0;
    std::optional<double> altM;

    bool operator==(const GeoPoint&) const = default;
};

// Where the camera is looking.
struct CameraState {
    GeoPoint focus;
    double rangeM = 12000.0;
    double headingDeg = 0.0;
    double pitchDeg = -90.0;  // straight down
};

// How a camera change should be applied.
enum class CameraMotion {
    Instant,  // Jumps at once.
    Ease,     // Eases over quickly.
    Fly,      // Flies out and back in.
};

// What a layer is, from the application's point of view.
enum class LayerKind {
    Imagery,      // a basemap or overlay raster
    Elevation,    // feeds terrain and the elevation query
    Feature,      // vector data
    // The slope angle layer.
    SlopeAngle,
    // Which way each slope faces, shaded from the same kind of source.
    SlopeAspect,
    SunShade,
    TerrainBands,
    // Buildings raised to their heights.
    Buildings,
    // A dynamic map service drawn per tile.
    DynamicService,
    // A basemap drawn from vector tiles.
    VectorBasemap,
    Tiles3D,
};

struct LayerHandle {
    std::uint64_t id = 0;
    bool valid() const { return id != 0; }
};

// What a URI alone cannot say about a layer.
struct LayerOptions {
    // The deepest zoom with data.
    std::optional<int> maxZoom;

    // The shallowest zoom the layer draws at, in its own tiling.
    std::optional<int> minZoom;

    int tileSize = 256;

    // How a raster DEM encodes height in its pixels.
    std::optional<std::string> elevationEncoding;

    // Colors that suit red-green color blindness.
    bool colourBlind = false;

    std::optional<double> sunTimeMs;

    std::optional<std::string> terrainBands;

    // Draws beneath every other imagery layer.
    bool basemap = false;

    std::optional<std::string> accessToken;

    std::optional<std::string> wmsLayers;
    std::string wmsFormat = "image/png";

    // Which sub-layers a DynamicService draws.
    std::optional<std::string> serviceLayers;

    // The `dynamicLayers` an ArcGIS DynamicService is drawn with.
    std::optional<std::string> serviceDrawing;

    // True for a WMS service.
    bool wms = false;

    // The MapLibre style a VectorBasemap is painted with.
    std::optional<std::string> stylePath;

    // A style built while running.
    std::optional<std::string> styleJson;
};

// An elevation reading.
struct ElevationSample {
    std::optional<double> metres;
    double resolutionM = 0.0;
};

// Elevations on a regular grid.
struct ElevationGrid {
    int n = 0;  // cells per side
    // Row-major n * n, row 0 north and column 0 west.
    std::vector<float> metres;
};

// An image laid over the terrain.
struct RasterOverlay {
    double south = 0.0;
    double west = 0.0;
    double north = 0.0;
    double east = 0.0;
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;  // width * height * 4, row 0 north
};

// Where a viewshed was taken from and how far it reaches.
struct ViewshedMarks {
    GeoPoint observer;
    double radiusM = 0.0;
};

// A pointer event in logical pixels.
struct PointerEvent {
    enum class Kind { Press, Release, Move, DoubleClick, Wheel, GestureBegin, Gesture, GestureEnd };
    enum Button : unsigned { None = 0, Left = 1, Right = 2, Middle = 4 };
    enum Modifier : unsigned { NoModifier = 0, Shift = 1, Ctrl = 2, Alt = 4 };

    Kind kind = Kind::Move;
    double x = 0.0;
    double y = 0.0;
    unsigned button = None;     // The button that changed.
    unsigned buttons = None;    // every button held now
    unsigned modifiers = NoModifier;
    double wheelSteps = 0.0;    // Wheel notches away from the user.
    double scale = 1.0;
    double rotateDeg = 0.0;
    double tiltPx = 0.0;
    bool follow = true;
};

// The grids the engine can draw over the ground.
enum class Graticule {
    LatLon,  // parallels and meridians
    Utm,     // UTM grid zones.
};

// The receiver's position, as the map draws it.
struct OwnPositionMark {
    GeoPoint position;
    std::optional<double> headingDeg;  // course over ground
    // The feed has gone quiet.
    bool stale = false;
    std::optional<double> accuracyM;

    bool operator==(const OwnPositionMark&) const = default;
};

struct Rgba {
    std::uint8_t r = 0;
    std::uint8_t g = 0;
    std::uint8_t b = 0;
    std::uint8_t a = 255;
};

enum class GeometryType { Point, Line, Polygon };

struct Geometry {
    GeometryType type = GeometryType::Point;
    std::vector<std::vector<GeoPoint>> parts;
};

struct FeatureStyle {
    Rgba stroke{249, 115, 22, 255};
    double strokeWidthPx = 2.0;
    Rgba fill{249, 115, 22, 64};
    double pointRadiusPx = 5.0;
    int marker = -1;
    double rotationDeg = 0.0;
};

struct MapLabel {
    GeoPoint at;
    int image = -1;
};

struct MapFeature {
    std::vector<Geometry> geometries;
    FeatureStyle style;
    std::optional<MapLabel> label;
};

enum class MarkerScale { Fixed, PoiIcon, PoiLabel };

inline constexpr std::array<double, 5> kPoiIconStepZooms{0.0, 10.0, 12.0, 14.0, 16.0};

struct MarkerImage {
    int width = 0;
    int height = 0;
    std::vector<std::uint8_t> rgba;
    double pixelRatio = 1.0;
    double anchorX = 0.5;
    double anchorY = 0.5;
    MarkerScale scale = MarkerScale::Fixed;
    std::vector<MarkerImage> zoomSteps;
};

struct Sketch {
    GeometryType type = GeometryType::Line;
    std::vector<GeoPoint> points;
    Rgba colour{34, 211, 238, 255};
    bool showVertices = true;
};

struct ScreenPoint {
    double x = 0.0;
    double y = 0.0;
};

struct GridLabel {
    std::string text;
    ScreenPoint at;
    bool vertical = false;
    bool utm = false;
};

class MapFacade {
public:
    virtual ~MapFacade() = default;

    MapFacade(const MapFacade&) = delete;
    MapFacade& operator=(const MapFacade&) = delete;

    // Hosting

    // Once, with the context current, before the first frame.
    using GlLookup = void* (*)(const char* name);
    virtual void initializeGraphics(GlLookup lookup) = 0;

    // The drawable's size in device pixels.
    virtual void resize(int widthPx, int heightPx, double devicePixelRatio) = 0;

    // Draw one frame into `framebuffer`.
    virtual void renderFrame(unsigned framebuffer) = 0;

    // True while the engine wants another frame.
    virtual bool wantsFrame() const = 0;

    // Input, already translated out of the host toolkit's types.
    virtual void pointer(const PointerEvent& e) = 0;

    // -- overlays ----------------------------------------------------------
    virtual void setOwnPosition(const std::optional<OwnPositionMark>& mark) = 0;

    // A grid over the ground.
    virtual void setGraticuleVisible(Graticule grid, bool visible) = 0;

    // An analysis result draped on the terrain.
    virtual void setRasterOverlay(const std::optional<RasterOverlay>& overlay) = 0;

    // The observer and the ring of the viewshed setRasterOverlay shows.
    virtual void setViewshedMarks(const std::optional<ViewshedMarks>& marks) = 0;

    // The sky around the globe.
    virtual void setSkyVisible(bool visible) = 0;

    // A line being measured.
    virtual void setMeasureLine(const std::optional<std::vector<GeoPoint>>& points) = 0;

    // An area filled on the ground.
    virtual void setMeasureArea(const std::optional<std::vector<GeoPoint>>& ring) = 0;

    virtual LayerHandle addImageLayer(const std::string& name, const RasterOverlay& image) = 0;
    virtual int defineMarker(const MarkerImage& image) = 0;
    virtual LayerHandle addFeatureLayer(const std::string& name, std::vector<MapFeature> features) = 0;
    virtual void setLayerFeatures(LayerHandle handle, std::vector<MapFeature> features) = 0;
    virtual void setFeatureLayerOrder(const std::vector<LayerHandle>& bottomFirst) = 0;
    virtual void setHighlight(std::vector<Geometry> geometries) = 0;
    virtual void setSketch(const std::optional<Sketch>& sketch) = 0;
    virtual void setOverlayPolylines(std::vector<std::pair<std::vector<GeoPoint>, Rgba>> lines) = 0;
    virtual void setAreaOutline(std::optional<std::vector<GeoPoint>> ring) = 0;
    virtual std::optional<ScreenPoint> groundToScreen(const GeoPoint& p) const = 0;
    virtual std::vector<GridLabel> gridLabels() const = 0;

    // Camera
    virtual CameraState camera() const = 0;
    virtual void setCamera(const CameraState& next, CameraMotion motion) = 0;

    // Adds a layer and returns an invalid handle on failure.
    virtual LayerHandle addLayer(LayerKind kind, const std::string& name, const std::string& uri,
                                 const LayerOptions& options) = 0;

    // A layer whose URI says everything.
    LayerHandle addLayer(LayerKind kind, const std::string& name, const std::string& uri) {
        return addLayer(kind, name, uri, LayerOptions{});
    }
    virtual void removeLayer(LayerHandle handle) = 0;
    virtual void setLayerOpacity(LayerHandle handle, double opacity) = 0;

    // Shows or hides a layer.
    virtual void setLayerVisible(LayerHandle handle, bool visible) = 0;

    // Samples the elevation.
    virtual ElevationSample elevationAt(const GeoPoint& p) const = 0;

    // Elevations on a grid over a box.
    virtual ElevationGrid elevationGrid(double south, double west, double north, double east, int n,
                                        double resolutionM) const = 0;

    // Elevations at a batch of points.
    virtual std::vector<double> elevationsAt(const std::vector<GeoPoint>& points, double resolutionM) const = 0;

    // Screen position -> ground position.
    virtual std::optional<GeoPoint> screenToGround(double x, double y) const = 0;

    // Loads queued or in flight.
    virtual int pendingLoads() const = 0;

    virtual std::vector<std::string> credits() const = 0;

    // Where the engine explains itself.
    virtual void setMessageHandler(std::function<void(const std::string& message)> handler) = 0;

protected:
    MapFacade() = default;
};

// What an offline map archive holds, read from the file itself.
struct ArchiveInfo {
    // The tiles the header declares.
    enum class Tiles { Unknown, Vector, Png, Jpeg, Webp, Avif };
    Tiles tiles = Tiles::Unknown;
    int minZoom = 0;
    int maxZoom = 0;
    double west = 0.0;  // the bounds the header declares, in degrees
    double south = 0.0;
    double east = 0.0;
    double north = 0.0;
    // The license line the metadata carries.
    std::string attribution;
    std::uint64_t bytes = 0;  // the file's size

    // True for raster tiles.
    bool raster() const {
        return tiles == Tiles::Png || tiles == Tiles::Jpeg || tiles == Tiles::Webp || tiles == Tiles::Avif;
    }
};

// A PMTiles archive's header and metadata, read without adding it.
std::optional<ArchiveInfo> inspectArchive(const std::string& path, std::string& why);

std::unique_ptr<MapFacade> createMap();

void shutdownEngine();

void setLabelFont(std::vector<std::uint8_t> ttf);

}  // namespace sa::map
