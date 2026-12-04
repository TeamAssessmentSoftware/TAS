#pragma once

#include <QColor>
#include <QImage>
#include <QObject>
#include <QString>

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

#include "GisDocument.h"
#include "sa/map/MapFacade.h"

namespace sa::app {

class GlobeView;

struct LegendEntry {
    QString label;
    QColor stroke;
    QColor fill;
    gis::GeomType type = gis::GeomType::None;
    PointShape shape = PointShape::Circle;
};

class GisMap : public QObject {
    Q_OBJECT

public:
    GisMap(GisDocument* document, GlobeView* globe, QObject* parent = nullptr);

    QColor colourOf(const GisLayer& layer, const gis::Feature& feature) const;
    std::vector<LegendEntry> legend(const GisLayer& layer) const;
    static QImage symbolImage(const Symbol& symbol, gis::GeomType type, int size);
    static QImage barbImage(int rounded, bool calm, const QColor& colour, double ratio);
    static QImage shapeImage(PointShape shape, const QColor& fill, const QColor& stroke, double sizePx, double ratio);

    void refreshAll();

private:
    void sync();
    void rebuild(std::uint64_t id);
    void restyle(std::uint64_t id);
    void refreshHighlight();
    void pushOrder();
    std::vector<map::MapFeature> render(GisLayer& layer);
    int marker(PointShape shape, const QColor& fill, const QColor& stroke, double size, double value = 0.0);
    int iconMarker(const QString& id);
    int tacticalMarker(const QString& symbol, double px);
    int tacticalLabelFor(const QString& text, const LayerStyle& style, double clearance);
    int symbolMarker(const QString& symbol, const QColor& colour, double size);
    int label(const QString& text, const LayerStyle& style, double clearance, map::MarkerScale scale, bool above = false);
    void kick();

    GisDocument* document_;
    GlobeView* globe_;
    std::map<std::uint64_t, map::LayerHandle> handles_;
    std::map<QString, int> markers_;
    std::map<QString, int> labels_;
};

}
