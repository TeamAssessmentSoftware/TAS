#pragma once

#include <QColor>
#include <QJsonObject>
#include <QObject>
#include <QString>

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

#include "sa/gis/Analysis.h"
#include "sa/gis/Feature.h"
#include "sa/map/MapFacade.h"

namespace sa::app {

enum class RendererKind { Single, Categories, Graduated, FieldColour };

enum class PointShape { Circle, Square, Triangle, Diamond, Star, Pin, Cross, WindBarb };

struct Symbol {
    QColor stroke{0xF9, 0x73, 0x16};
    double width = 2.0;
    QColor fill{0xF9, 0x73, 0x16, 90};
    double size = 10.0;
    PointShape shape = PointShape::Circle;
};

struct LayerStyle {
    RendererKind renderer = RendererKind::Single;
    Symbol symbol;
    QString iconField;
    QString field;
    QString ramp = QStringLiteral("Viridis");
    gis::ClassMethod method = gis::ClassMethod::NaturalBreaks;
    int classes = 5;
    std::vector<double> breaks;
    std::vector<std::pair<QString, QColor>> categories;
    QString labelField;
    int labelSize = 12;
    QColor labelColour{Qt::white};
    bool labelHalo = true;
    QColor labelHaloColour{10, 10, 12, 210};
    double labelHaloWidth = 1.5;
    // Draws the name on a dark plate.
    bool labelPlate = false;
    QString rotationField;
    QString valueField;
};

struct RasterInfo {
    map::RasterOverlay image;
    QString units;
    QString ramp;
    double lo = 0.0;
    double hi = 0.0;
};

struct ServiceInfo {
    QString kind;
    QString url;
    QString layers;
    int maxZoom = 19;
};

struct GisLayer {
    std::uint64_t id = 0;
    QString name;
    QString source;
    gis::FeatureSet data;
    LayerStyle style;
    bool visible = true;
    bool masked = false;
    double opacity = 1.0;
    bool editable = false;
    bool live = false;
    bool listed = true;
    std::vector<std::size_t> selection;
    map::LayerHandle handle;
    std::optional<RasterInfo> raster;
    std::optional<ServiceInfo> service;

    bool isRaster() const { return raster.has_value() || service.has_value(); }
    bool shown() const { return visible && !masked; }
    bool selected(std::size_t index) const;
};

class GisDocument : public QObject {
    Q_OBJECT

public:
    explicit GisDocument(QObject* parent = nullptr);

    std::uint64_t add(GisLayer layer);
    void remove(std::uint64_t id);
    void clear();
    GisLayer* layer(std::uint64_t id);
    const GisLayer* layer(std::uint64_t id) const;
    std::vector<GisLayer*> topFirst();
    std::vector<const GisLayer*> topFirst() const;
    GisLayer* find(const QString& name);
    QString uniqueName(const QString& wanted) const;

    void move(std::uint64_t id, int delta);
    void touch(std::uint64_t id);
    void touchStyle(std::uint64_t id);
    void setSelection(std::uint64_t id, std::vector<std::size_t> selection);
    void clearSelections();
    void setVisible(std::uint64_t id, bool visible);
    void setMasked(std::uint64_t id, bool masked);
    void setOpacity(std::uint64_t id, double opacity);
    void rename(std::uint64_t id, const QString& name);

    std::uint64_t active() const { return active_; }
    void setActive(std::uint64_t id);

    GisLayer* itemsLayer(gis::GeomType type, bool create);
    GisLayer* ensureLayer(const QString& name, gis::GeomType type, const std::vector<gis::Field>& fields,
                          const LayerStyle& style);

    struct SearchPeriod {
        QString name;
        QColor colour;
    };
    const std::vector<SearchPeriod>& searchPeriods() const { return periods_; }
    void addSearchPeriod(const QString& name);
    std::optional<QColor> periodColour(const QString& name) const;

    QJsonObject toJson(bool embedAll) const;
    void fromJson(const QJsonObject& json, const QString& projectDir);

signals:
    void layersChanged();
    void layerChanged(std::uint64_t id);
    void styleChanged(std::uint64_t id);
    void displayChanged(std::uint64_t id);
    void selectionChanged(std::uint64_t id);
    void activeChanged(std::uint64_t id);
    void periodsChanged();

private:
    std::vector<std::unique_ptr<GisLayer>> layers_;
    std::uint64_t nextId_ = 1;
    std::uint64_t active_ = 0;
    std::vector<SearchPeriod> periods_;
};


QString colourName(const QColor& c);
QColor parseColour(const QString& text, const QColor& fallback);
LayerStyle defaultStyle(gis::GeomType type, std::size_t index);
void reclassify(GisLayer& layer);
QString geometryIcon(gis::GeomType type);

}
