#include "GisMap.h"

#include <QFontMetricsF>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <numbers>
#include <optional>

#include "GlobeView.h"
#include "MapGlyphs.h"
#include "MapItems.h"
#include "MarkerSymbols.h"
#include "TacticalMarkers.h"
#include "VehicleIcons.h"
#include "Theme.h"
#include "sa/gis/Weather.h"

namespace sa::app {
namespace {

constexpr std::size_t kMaxLabels = 4000;
constexpr double kPoiIconPx = 22.0;
constexpr std::array<double, 5> kPoiIconStepPx{7.0, 10.0, 15.0, 19.0, 22.0};
constexpr std::array<int, 5> kPoiLabelStepPx{7, 8, 9, 10, 11};
static_assert(kPoiIconStepPx.size() == map::kPoiIconStepZooms.size());
static_assert(kPoiLabelStepPx.size() == map::kPoiIconStepZooms.size());
constexpr std::size_t kMaxHighlight = 5000;

map::Rgba rgba(const QColor& c, double alpha = 1.0) {
    return map::Rgba{static_cast<std::uint8_t>(c.red()), static_cast<std::uint8_t>(c.green()),
                     static_cast<std::uint8_t>(c.blue()),
                     static_cast<std::uint8_t>(std::lround(std::clamp(c.alphaF() * alpha, 0.0, 1.0) * 255.0))};
}

std::vector<map::GeoPoint> points(const gis::Path& path) {
    std::vector<map::GeoPoint> out;
    out.reserve(path.size());
    for (const gis::Coord& c : path) {
        out.push_back(map::GeoPoint{c.lat, c.lon, std::nullopt});
    }
    return out;
}

std::vector<map::Geometry> toMap(const gis::Geometry& g) {
    std::vector<map::Geometry> out;
    switch (g.type) {
        case gis::GeomType::Point: {
            map::Geometry m;
            m.type = map::GeometryType::Point;
            for (const gis::Path& p : g.paths) {
                m.parts.push_back(points(p));
            }
            out.push_back(std::move(m));
            break;
        }
        case gis::GeomType::Line: {
            map::Geometry m;
            m.type = map::GeometryType::Line;
            for (const gis::Path& p : g.paths) {
                m.parts.push_back(points(p));
            }
            out.push_back(std::move(m));
            break;
        }
        case gis::GeomType::Polygon:
            for (const gis::Polygon& poly : g.polygons) {
                map::Geometry m;
                m.type = map::GeometryType::Polygon;
                for (const gis::Path& ring : poly) {
                    m.parts.push_back(points(ring));
                }
                out.push_back(std::move(m));
            }
            break;
        case gis::GeomType::None:
            break;
    }
    return out;
}

constexpr double kTacticalPx = 34.0;

map::MarkerImage toMarker(const QImage& image, double ratio, double anchorX, double anchorY) {
    const QImage rgba = image.convertToFormat(QImage::Format_RGBA8888);
    map::MarkerImage m;
    m.width = rgba.width();
    m.height = rgba.height();
    m.pixelRatio = ratio;
    m.anchorX = anchorX;
    m.anchorY = anchorY;
    m.rgba.resize(static_cast<std::size_t>(m.width) * static_cast<std::size_t>(m.height) * 4);
    for (int y = 0; y < m.height; ++y) {
        std::memcpy(m.rgba.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(m.width) * 4,
                    rgba.constScanLine(y), static_cast<std::size_t>(m.width) * 4);
    }
    return m;
}

QPainterPath shapePath(PointShape shape, double r) {
    QPainterPath path;
    switch (shape) {
        case PointShape::Circle:
            path.addEllipse(QPointF(0, 0), r, r);
            break;
        case PointShape::Square:
            path.addRect(QRectF(-r * 0.85, -r * 0.85, r * 1.7, r * 1.7));
            break;
        case PointShape::Triangle: {
            QPolygonF tri;
            tri << QPointF(0, -r) << QPointF(r * 0.95, r * 0.75) << QPointF(-r * 0.95, r * 0.75);
            path.addPolygon(tri);
            path.closeSubpath();
            break;
        }
        case PointShape::Diamond: {
            QPolygonF d;
            d << QPointF(0, -r) << QPointF(r, 0) << QPointF(0, r) << QPointF(-r, 0);
            path.addPolygon(d);
            path.closeSubpath();
            break;
        }
        case PointShape::Star: {
            QPolygonF star;
            for (int i = 0; i < 10; ++i) {
                const double a = -std::numbers::pi / 2.0 + i * std::numbers::pi / 5.0;
                const double rr = i % 2 == 0 ? r : r * 0.45;
                star << QPointF(rr * std::cos(a), rr * std::sin(a));
            }
            path.addPolygon(star);
            path.closeSubpath();
            break;
        }
        case PointShape::Pin: {
            const double head = r * 0.62;
            path.moveTo(0, r);
            path.cubicTo(QPointF(-head * 0.3, r * 0.45), QPointF(-head, -r * 0.05), QPointF(-head, -r + head));
            path.arcTo(QRectF(-head, -r, head * 2, head * 2), 180, -180);
            path.cubicTo(QPointF(head, -r * 0.05), QPointF(head * 0.3, r * 0.45), QPointF(0, r));
            path.closeSubpath();
            break;
        }
        case PointShape::WindBarb:
            path.addEllipse(QPointF(0, 0), r * 0.45, r * 0.45);
            break;
        case PointShape::Cross: {
            const double t = r * 0.32;
            path.addRect(QRectF(-t, -r, 2 * t, 2 * r));
            path.addRect(QRectF(-r, -t, 2 * r, 2 * t));
            path = path.simplified();
            break;
        }
    }
    return path;
}

}

GisMap::GisMap(GisDocument* document, GlobeView* globe, QObject* parent)
    : QObject(parent), document_(document), globe_(globe) {
    connect(document_, &GisDocument::layersChanged, this, &GisMap::sync);
    connect(document_, &GisDocument::layerChanged, this, [this](std::uint64_t id) {
        rebuild(id);
        refreshHighlight();
    });
    connect(document_, &GisDocument::styleChanged, this, &GisMap::rebuild);
    connect(document_, &GisDocument::displayChanged, this, &GisMap::restyle);
    connect(document_, &GisDocument::selectionChanged, this, [this](std::uint64_t) { refreshHighlight(); });
}

void GisMap::refreshAll() {
    for (GisLayer* l : document_->topFirst()) {
        rebuild(l->id);
    }
    refreshHighlight();
}

void GisMap::kick() { globe_->update(); }

void GisMap::sync() {
    map::MapFacade& engine = globe_->engine();
    std::vector<std::uint64_t> gone;
    for (const auto& [id, handle] : handles_) {
        if (document_->layer(id) == nullptr) {
            engine.removeLayer(handle);
            gone.push_back(id);
        }
    }
    for (std::uint64_t id : gone) {
        handles_.erase(id);
    }
    for (GisLayer* l : document_->topFirst()) {
        if (handles_.count(l->id) != 0) {
            continue;
        }
        map::LayerHandle h;
        if (l->service) {
            map::LayerOptions options;
            options.maxZoom = l->service->maxZoom;
            if (l->service->kind == QLatin1String("wms")) {
                options.wmsLayers = l->service->layers.toStdString();
            }
            h = engine.addLayer(map::LayerKind::Imagery, l->name.toStdString(), l->service->url.toStdString(), options);
        } else if (l->raster) {
            h = engine.addImageLayer(l->name.toStdString(), l->raster->image);
        } else {
            h = engine.addFeatureLayer(l->name.toStdString(), render(*l));
        }
        if (h.valid()) {
            handles_[l->id] = h;
            l->handle = h;
            engine.setLayerVisible(h, l->shown());
            engine.setLayerOpacity(h, l->opacity);
        }
    }
    pushOrder();
    refreshHighlight();
    kick();
}

void GisMap::pushOrder() {
    std::vector<map::LayerHandle> bottomFirst;
    const std::vector<GisLayer*> top = document_->topFirst();
    for (auto it = top.rbegin(); it != top.rend(); ++it) {
        const auto h = handles_.find((*it)->id);
        if (h != handles_.end() && !(*it)->isRaster()) {
            bottomFirst.push_back(h->second);
        }
    }
    globe_->engine().setFeatureLayerOrder(bottomFirst);
}

void GisMap::rebuild(std::uint64_t id) {
    GisLayer* l = document_->layer(id);
    const auto h = handles_.find(id);
    if (l == nullptr || h == handles_.end()) {
        return;
    }
    if (!l->isRaster()) {
        globe_->engine().setLayerFeatures(h->second, render(*l));
    }
    restyle(id);
}

void GisMap::restyle(std::uint64_t id) {
    GisLayer* l = document_->layer(id);
    const auto h = handles_.find(id);
    if (l == nullptr || h == handles_.end()) {
        return;
    }
    globe_->engine().setLayerVisible(h->second, l->shown());
    globe_->engine().setLayerOpacity(h->second, l->opacity);
    refreshHighlight();
    kick();
}

void GisMap::refreshHighlight() {
    std::vector<map::Geometry> shapes;
    for (const GisLayer* l : document_->topFirst()) {
        if (!l->shown() || l->isRaster()) {
            continue;
        }
        for (std::size_t i : l->selection) {
            if (i >= l->data.features.size() || shapes.size() >= kMaxHighlight) {
                break;
            }
            for (map::Geometry& g : toMap(l->data.features[i].geometry)) {
                shapes.push_back(std::move(g));
            }
        }
    }
    globe_->engine().setHighlight(std::move(shapes));
    kick();
}

QColor GisMap::colourOf(const GisLayer& layer, const gis::Feature& feature) const {
    const LayerStyle& s = layer.style;
    const QColor base = layer.data.geomType == gis::GeomType::Line ? s.symbol.stroke : s.symbol.fill;
    const int field = s.field.isEmpty() ? -1 : layer.data.fieldIndex(s.field.toStdString());
    if (s.renderer == RendererKind::Single || field < 0 || static_cast<std::size_t>(field) >= feature.values.size()) {
        return base;
    }
    const gis::Value& v = feature.values[static_cast<std::size_t>(field)];
    switch (s.renderer) {
        case RendererKind::Categories: {
            const QString text = QString::fromStdString(gis::toText(v));
            for (const auto& [value, colour] : s.categories) {
                if (value == text) {
                    return colour;
                }
            }
            return QColor(0x80, 0x80, 0x80);
        }
        case RendererKind::Graduated: {
            const auto n = gis::toNumber(v);
            if (!n || s.breaks.empty()) {
                return QColor(0x80, 0x80, 0x80);
            }
            const std::vector<gis::Rgb> ramp = gis::ramp(s.ramp.toStdString(), static_cast<int>(s.breaks.size()));
            const int c = std::clamp(gis::classOf(*n, s.breaks), 0, static_cast<int>(ramp.size()) - 1);
            const gis::Rgb& rgb = ramp[static_cast<std::size_t>(c)];
            return QColor(rgb.r, rgb.g, rgb.b);
        }
        case RendererKind::FieldColour:
            return parseColour(QString::fromStdString(gis::toText(v)), base);
        case RendererKind::Single:
            break;
    }
    return base;
}

std::vector<LegendEntry> GisMap::legend(const GisLayer& layer) const {
    std::vector<LegendEntry> out;
    const LayerStyle& s = layer.style;
    const auto entry = [&](const QString& label, const QColor& c) {
        LegendEntry e;
        e.label = label;
        e.type = layer.data.geomType;
        e.shape = s.symbol.shape;
        if (layer.data.geomType == gis::GeomType::Line) {
            e.stroke = c;
            e.fill = Qt::transparent;
        } else if (layer.data.geomType == gis::GeomType::Point) {
            e.fill = c;
            e.stroke = s.symbol.stroke;
        } else {
            QColor fill = c;
            fill.setAlpha(s.symbol.fill.alpha());
            e.fill = fill;
            e.stroke = s.renderer == RendererKind::Single ? s.symbol.stroke : c;
        }
        out.push_back(e);
    };
    switch (s.renderer) {
        case RendererKind::Single:
        case RendererKind::FieldColour:
            entry(layer.name, layer.data.geomType == gis::GeomType::Line ? s.symbol.stroke : s.symbol.fill);
            break;
        case RendererKind::Categories:
            for (const auto& [value, colour] : s.categories) {
                entry(value.isEmpty() ? QStringLiteral("(no value)") : value, colour);
            }
            break;
        case RendererKind::Graduated: {
            const std::vector<gis::Rgb> ramp = gis::ramp(s.ramp.toStdString(), static_cast<int>(s.breaks.size()));
            const int field = layer.data.fieldIndex(s.field.toStdString());
            const gis::FieldStats stats = gis::fieldStats(layer.data, field);
            double lo = stats.min.value_or(0.0);
            for (std::size_t i = 0; i < s.breaks.size(); ++i) {
                const gis::Rgb& rgb = ramp[i];
                entry(QStringLiteral("%1 – %2").arg(lo, 0, 'g', 6).arg(s.breaks[i], 0, 'g', 6), QColor(rgb.r, rgb.g, rgb.b));
                lo = s.breaks[i];
            }
            break;
        }
    }
    return out;
}

QImage GisMap::shapeImage(PointShape shape, const QColor& fill, const QColor& stroke, double sizePx, double ratio) {
    const double r = std::max(sizePx, 4.0) / 2.0;
    const int side = static_cast<int>(std::ceil((r * 2.0 + 4.0) * ratio));
    QImage img(side, side, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(ratio, ratio);
    p.translate(side / ratio / 2.0, side / ratio / 2.0);
    const QPainterPath path = shapePath(shape, r);
    p.setPen(QPen(stroke.alpha() > 0 ? stroke : QColor(0, 0, 0, 0), 1.6));
    p.setBrush(fill);
    p.drawPath(path);
    if (shape == PointShape::Pin) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(255, 255, 255, 230));
        const double head = r * 0.62;
        p.drawEllipse(QPointF(0, -r + head), head * 0.38, head * 0.38);
    }
    p.end();
    return img;
}

QImage GisMap::barbImage(int rounded, bool calm, const QColor& colour, double ratio) {
    constexpr int kSide = 44;
    QImage img(static_cast<int>(kSide * ratio), static_cast<int>(kSide * ratio), QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(ratio, ratio);
    const double cx = kSide / 2.0;
    const double cy = kSide / 2.0;
    const auto stroke = [&](const QColor& c, double width) {
        QPen pen(c, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        p.setPen(pen);
    };
    const auto draw = [&](const QColor& c, double width, bool fillPennant) {
        stroke(c, width);
        if (calm) {
            p.setBrush(Qt::NoBrush);
            p.drawEllipse(QPointF(cx, cy), 4.5, 4.5);
            return;
        }
        const double tip = 6.0;
        p.drawLine(QPointF(cx, cy), QPointF(cx, tip));
        const gis::Barb b = gis::barbComposition(rounded);
        constexpr double kBarb = 11.0;
        constexpr double kStep = 4.5;
        double y = tip;
        for (int i = 0; i < b.pennants; ++i) {
            QPolygonF pennant;
            pennant << QPointF(cx, y) << QPointF(cx - kBarb, y + kStep * 0.9) << QPointF(cx, y + kStep * 1.8);
            p.setBrush(fillPennant ? QBrush(c) : QBrush(Qt::NoBrush));
            p.drawPolygon(pennant);
            y += kStep * 2.1;
        }
        if (b.pennants > 0 && (b.fulls > 0 || b.halves > 0)) {
            y += 2.0;
        }
        for (int i = 0; i < b.fulls; ++i) {
            p.drawLine(QPointF(cx, y), QPointF(cx - kBarb, y - 3.0));
            y += kStep;
        }
        for (int i = 0; i < b.halves; ++i) {
            p.drawLine(QPointF(cx, y), QPointF(cx - kBarb * 0.55, y - 1.7));
            y += kStep;
        }
    };
    draw(QColor(0, 0, 0, 170), 4.0, true);
    draw(colour, 2.0, true);
    p.end();
    return img;
}

QImage GisMap::symbolImage(const Symbol& symbol, gis::GeomType type, int size) {

    QImage img(size * 2, size * 2, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    img.setDevicePixelRatio(2.0);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF box(2, 2, size - 4, size - 4);
    switch (type) {
        case gis::GeomType::Point: {
            const QImage shape = shapeImage(symbol.shape, symbol.fill, symbol.stroke, std::min<double>(size - 2, symbol.size), 2.0);
            p.drawImage(QRectF(box.center().x() - shape.width() / 4.0, box.center().y() - shape.height() / 4.0,
                               shape.width() / 2.0, shape.height() / 2.0),
                        shape);
            break;
        }
        case gis::GeomType::Line: {
            QPainterPath path;
            path.moveTo(box.left(), box.bottom() - box.height() * 0.25);
            path.cubicTo(box.left() + box.width() * 0.35, box.top(), box.left() + box.width() * 0.6, box.bottom(),
                         box.right(), box.top() + box.height() * 0.25);
            p.setPen(QPen(symbol.stroke, std::clamp(symbol.width, 1.0, 5.0), Qt::SolidLine, Qt::RoundCap));
            p.drawPath(path);
            break;
        }
        case gis::GeomType::Polygon:
            p.setPen(QPen(symbol.stroke, std::clamp(symbol.width, 1.0, 3.0)));
            p.setBrush(symbol.fill);
            p.drawRoundedRect(box, 2, 2);
            break;
        case gis::GeomType::None:
            break;
    }
    p.end();
    return img;
}

int GisMap::marker(PointShape shape, const QColor& fill, const QColor& stroke, double size, double value) {
    const QString key = QStringLiteral("%1|%2|%3|%4|%5")
                            .arg(static_cast<int>(shape))
                            .arg(colourName(fill), colourName(stroke))
                            .arg(size, 0, 'f', 1)
                            .arg(shape == PointShape::WindBarb ? value : 0.0, 0, 'f', 0);
    const auto it = markers_.find(key);
    if (it != markers_.end()) {
        return it->second;
    }
    constexpr double kRatio = 2.0;
    if (shape == PointShape::WindBarb) {
        const gis::Barb barb = gis::barbComposition(value);
        const int id = globe_->engine().defineMarker(toMarker(barbImage(barb.rounded, barb.calm, fill, kRatio), kRatio, 0.5, 0.5));
        markers_[key] = id;
        return id;
    }
    const QImage img = shapeImage(shape, fill, stroke, size, kRatio);
    const double anchorY = shape == PointShape::Pin ? (img.height() / kRatio / 2.0 + size / 2.0) / (img.height() / kRatio) : 0.5;
    const int id = globe_->engine().defineMarker(toMarker(img, kRatio, 0.5, anchorY));
    markers_[key] = id;
    return id;
}

int GisMap::label(const QString& text, const LayerStyle& style, double clearance, map::MarkerScale scale, bool above) {
    const QString key = QStringList{text,
                                    QString::number(style.labelSize),
                                    colourName(style.labelColour),
                                    QString::number(style.labelHalo ? 1 : 0),
                                    QString::number(style.labelPlate ? 1 : 0),
                                    QString::number(clearance, 'f', 1),
                                    QString::number(static_cast<int>(scale)),
                                    style.labelHaloColour.name(QColor::HexArgb),
                                    QString::number(style.labelHaloWidth, 'f', 2),
                                    above ? QStringLiteral("up") : QString()}
                            .join(QLatin1Char('|'));
    const auto it = labels_.find(key);
    if (it != labels_.end()) {
        return it->second;
    }
    const double ratio = std::max(globe_->devicePixelRatioF(), 1.0);
    const auto draw = [&](int px, double gap) {
        const QFont font = theme::ui(px, QFont::Bold);
        const QFontMetricsF metrics(font);
        const double padX = style.labelPlate ? 4.0 : 2.0;
        const double padY = style.labelPlate ? 1.0 : 2.0;
        const double w = std::ceil(metrics.horizontalAdvance(text) + 2.0 * padX);
        const double h = std::ceil(metrics.height() + 2.0 * padY);
        QImage img(static_cast<int>(std::ceil(w * ratio)), static_cast<int>(std::ceil(h * ratio)),
                   QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.setRenderHint(QPainter::TextAntialiasing);
        p.scale(ratio, ratio);
        const QPointF baseline(padX, padY + metrics.ascent());
        if (style.labelPlate) {
            const double radius = std::min(3.0, h / 2.0);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(10, 12, 15, 214));
            p.drawRoundedRect(QRectF(0.0, 0.0, w, h), radius, radius);
            p.setPen(QPen(QColor(255, 255, 255, 61), 0.75));
            p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(QRectF(0.375, 0.375, w - 0.75, h - 0.75), radius - 0.375, radius - 0.375);
        } else if (style.labelHalo) {
            QPainterPath path;
            path.addText(baseline, font, text);
            p.setPen(QPen(style.labelHaloColour, style.labelHaloWidth * 2.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
            p.setBrush(Qt::NoBrush);
            p.drawPath(path);
        }
        p.setFont(font);
        p.setPen(style.labelColour);
        p.drawText(baseline, text);
        p.end();
        if (above && gap >= 0.0) {
            return toMarker(img, ratio, 0.5, 1.0 + gap / h);
        }
        return toMarker(img, ratio, 0.5, gap >= 0.0 ? -gap / h : 0.5);
    };
    map::MarkerImage m = draw(style.labelSize, clearance);
    m.scale = scale;
    if (scale == map::MarkerScale::PoiLabel) {
        for (std::size_t k = 0; k < kPoiLabelStepPx.size(); ++k) {
            m.zoomSteps.push_back(draw(kPoiLabelStepPx[k], kPoiIconStepPx[k] / 2.0 + 1.0));
        }
    }
    const int id = globe_->engine().defineMarker(m);
    labels_[key] = id;
    return id;
}

int GisMap::symbolMarker(const QString& symbol, const QColor& colour, double size) {
    const QString key = QStringLiteral("sym:%1:%2:%3")
                            .arg(symbol, markersymbols::isPointSymbol(symbol) ? colour.name(QColor::HexRgb) : QString())
                            .arg(size, 0, 'f', 1);
    if (const auto it = markers_.find(key); it != markers_.end()) {
        return it->second;
    }
    const double dpr = std::max(globe_->devicePixelRatioF(), 1.0);
    const double scale = size / 65.0;
    const QImage img = markersymbols::render(symbol, colour, scale * dpr);
    const int marker = globe_->engine().defineMarker(toMarker(img, dpr, 0.5, markersymbols::anchorY(symbol)));
    markers_[key] = marker;
    return marker;
}

int GisMap::tacticalLabelFor(const QString& text, const LayerStyle& style, double clearance) {
    LayerStyle big = style;
    big.labelSize = 18;
    big.labelColour = Qt::white;
    big.labelHalo = true;
    big.labelHaloColour = QColor(0, 0, 0, 230);
    big.labelHaloWidth = 2.0;
    big.labelPlate = false;
    return label(text, big, clearance, map::MarkerScale::Fixed, true);
}

int GisMap::tacticalMarker(const QString& symbol, double px) {
    const QString key = QStringLiteral("tac:%1:%2").arg(symbol).arg(px, 0, 'f', 1);
    if (const auto it = markers_.find(key); it != markers_.end()) {
        return it->second;
    }
    const double dpr = std::max(globe_->devicePixelRatioF(), 1.0);
    const QImage img = tactical::symbolImage(symbol, px, dpr);
    if (img.isNull()) {
        return -1;
    }
    const int marker = globe_->engine().defineMarker(toMarker(img, img.devicePixelRatio(), 0.5, 0.5));
    markers_[key] = marker;
    return marker;
}

int GisMap::iconMarker(const QString& id) {
    const auto it = markers_.find(id);
    if (it != markers_.end()) {
        return it->second;
    }
    if (tactical::isSymbol(id)) {
        return tacticalMarker(id, kTacticalPx);
    }
    if (id == QLatin1String("casevac") || id == QLatin1String("emergency")) {
        const double dpr = std::max(globe_->devicePixelRatioF(), 1.0);
        constexpr double kPx = 30.0;
        const int side = static_cast<int>(std::ceil(kPx * dpr));
        QImage img(side, side, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(side / 24.0, side / 24.0);
        if (id == QLatin1String("casevac")) {
            p.setPen(QPen(Qt::white, 1.6));
            p.setBrush(QColor(0xE0, 0x10, 0x1A));
            p.drawEllipse(QPointF(12.0, 12.0), 10.2, 10.2);
            p.setPen(Qt::NoPen);
            p.setBrush(Qt::white);
            p.drawRect(QRectF(10.2, 5.5, 3.6, 13.0));
            p.drawRect(QRectF(5.5, 10.2, 13.0, 3.6));
        } else {
            QPainterPath tri;
            tri.moveTo(12.0, 1.5);
            tri.lineTo(23.0, 21.5);
            tri.lineTo(1.0, 21.5);
            tri.closeSubpath();
            p.setPen(QPen(Qt::white, 1.6));
            p.setBrush(QColor(0xFF, 0x2D, 0x2D));
            p.drawPath(tri);
            p.setPen(QPen(Qt::white, 2.6, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(12.0, 8.5), QPointF(12.0, 14.5));
            p.drawPoint(QPointF(12.0, 18.0));
        }
        p.end();
        const int marker = globe_->engine().defineMarker(toMarker(img, dpr, 0.5, 0.5));
        markers_[id] = marker;
        return marker;
    }
    const double dpr = std::max(globe_->devicePixelRatioF(), 1.0);
    if (id.startsWith(QLatin1String("dp:")) || id == QLatin1String("red-x") || id.startsWith(QLatin1String("report:"))) {
        const bool pointer = id.startsWith(QLatin1String("dp:"));
        const int side = static_cast<int>(std::ceil((pointer ? 34.0 : 26.0) * dpr));
        const QColor ink(id.section(QLatin1Char(':'), 1));
        const QImage img = pointer ? glyphs::pointer(id.section(QLatin1Char(':'), 1).toInt(), side, Qt::white)
                           : id == QLatin1String("red-x") ? glyphs::redX(side)
                                                          : glyphs::report(side, ink.isValid() ? ink : QColor(Qt::white));
        const double anchor = pointer ? 14.0 / 32.0 : 0.5;
        const int marker = globe_->engine().defineMarker(toMarker(img, dpr, anchor, anchor));
        markers_[id] = marker;
        return marker;
    }
    if (id.startsWith(QLatin1String("uas"))) {
        QColor base(id.section(QLatin1Char(':'), 1));
        if (!base.isValid()) {
            base = QColor(0xF9, 0x73, 0x16);
        }
        const QString kind = id.section(QLatin1Char(':'), 0, 0);
        const double px = kind == QLatin1String("uas") ? 30.0 : 22.0;
        const int side = static_cast<int>(std::ceil(px * dpr));
        QImage img(side, side, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(side / 24.0, side / 24.0);
        if (kind == QLatin1String("uas")) {
            p.setPen(QPen(Qt::black, 2.6, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(6.0, 6.0), QPointF(18.0, 18.0));
            p.drawLine(QPointF(18.0, 6.0), QPointF(6.0, 18.0));
            p.setPen(QPen(base, 1.4, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(6.0, 6.0), QPointF(18.0, 18.0));
            p.drawLine(QPointF(18.0, 6.0), QPointF(6.0, 18.0));
            p.setPen(QPen(Qt::black, 1.2));
            p.setBrush(QColor(base.red(), base.green(), base.blue(), 110));
            for (const QPointF c : {QPointF(5.5, 5.5), QPointF(18.5, 5.5), QPointF(5.5, 18.5), QPointF(18.5, 18.5)}) {
                p.drawEllipse(c, 3.6, 3.6);
            }
            QPainterPath nose;
            nose.moveTo(12.0, 2.5);
            nose.lineTo(15.2, 9.5);
            nose.lineTo(12.0, 8.2);
            nose.lineTo(8.8, 9.5);
            nose.closeSubpath();
            p.setBrush(base);
            p.drawPath(nose);
            p.setBrush(base);
            p.drawEllipse(QPointF(12.0, 12.0), 3.2, 3.2);
        } else if (kind == QLatin1String("uas-home")) {
            p.setPen(QPen(Qt::black, 1.6));
            p.setBrush(base);
            p.drawEllipse(QPointF(12.0, 12.0), 9.0, 9.0);
            p.setPen(QPen(Qt::white, 2.2, Qt::SolidLine, Qt::RoundCap));
            p.drawLine(QPointF(8.5, 7.5), QPointF(8.5, 16.5));
            p.drawLine(QPointF(15.5, 7.5), QPointF(15.5, 16.5));
            p.drawLine(QPointF(8.5, 12.0), QPointF(15.5, 12.0));
        } else {
            p.setBrush(Qt::NoBrush);
            p.setPen(QPen(Qt::black, 3.4));
            p.drawEllipse(QPointF(12.0, 12.0), 7.0, 7.0);
            p.setPen(QPen(base, 1.8));
            p.drawEllipse(QPointF(12.0, 12.0), 7.0, 7.0);
            for (const auto& [a, b] : {std::pair{QPointF(12.0, 1.0), QPointF(12.0, 7.0)}, std::pair{QPointF(12.0, 17.0), QPointF(12.0, 23.0)},
                                       std::pair{QPointF(1.0, 12.0), QPointF(7.0, 12.0)}, std::pair{QPointF(17.0, 12.0), QPointF(23.0, 12.0)}}) {
                p.setPen(QPen(Qt::black, 3.4, Qt::SolidLine, Qt::FlatCap));
                p.drawLine(a, b);
                p.setPen(QPen(base, 1.8, Qt::SolidLine, Qt::FlatCap));
                p.drawLine(a, b);
            }
        }
        p.end();
        const int marker = globe_->engine().defineMarker(toMarker(img, dpr, 0.5, 0.5));
        markers_[id] = marker;
        return marker;
    }
    if (id.startsWith(QLatin1String("tak-ball"))) {
        const bool withBar = id.startsWith(QLatin1String("tak-ball-bar"));
        QColor base(id.section(QLatin1Char(':'), 1));
        if (!base.isValid()) {
            base = QColor(0, 255, 255);
        }
        constexpr double kPx = 20.0;
        const int side = static_cast<int>(std::ceil(kPx * dpr));
        QImage img(side, side, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::transparent);
        QPainter p(&img);
        p.setRenderHint(QPainter::Antialiasing);
        p.scale(side / 24.0, side / 24.0);
        const auto mix = [](const QColor& a, const QColor& b, float t) {
            const auto lerp = [t](float x, float y) { return x + (y - x) * t; };
            return QColor::fromRgbF(lerp(a.redF(), b.redF()), lerp(a.greenF(), b.greenF()), lerp(a.blueF(), b.blueF()));
        };
        QRadialGradient g(QPointF(10.0, 9.2), 14.4);
        g.setColorAt(0.0, mix(base, Qt::white, 0.45f));
        g.setColorAt(0.6, base);
        g.setColorAt(1.0, mix(base, Qt::black, 0.35f));
        p.setBrush(g);
        p.setPen(QPen(Qt::black, 1.8));
        p.drawEllipse(QPointF(12.0, 12.0), 10.0, 10.0);
        if (withBar) {
            p.setPen(QPen(QColor(255, 255, 255, 153), 1.3, Qt::SolidLine, Qt::FlatCap));
            p.drawLine(QPointF(12.0, 3.0), QPointF(12.0, 21.0));
            p.setPen(Qt::NoPen);
            p.setBrush(Qt::black);
            p.drawRect(QRectF(10.7, 1.6, 2.6, 3.6));
            p.drawRect(QRectF(10.7, 18.8, 2.6, 3.6));
        }
        p.end();
        auto m = toMarker(img, dpr, 0.5, 0.5);
        const int marker = globe_->engine().defineMarker(m);
        markers_[id] = marker;
        return marker;
    }
    if (id.startsWith(QLatin1String("vehicle-"))) {
        const int marker = globe_->engine().defineMarker(toMarker(vehicleicons::image(id, 26.0, dpr), dpr, 0.5, 0.5));
        markers_[id] = marker;
        return marker;
    }
    return -1;
}

std::vector<map::MapFeature> GisMap::render(GisLayer& layer) {
    std::vector<map::MapFeature> out;
    const gis::FeatureSet& set = layer.data;
    out.reserve(set.features.size());
    if (layer.style.renderer == RendererKind::Graduated && layer.style.breaks.empty() && !layer.style.field.isEmpty()) {
        layer.style.breaks = gis::classBreaks(gis::numericValues(set, set.fieldIndex(layer.style.field.toStdString())),
                                               std::max(layer.style.classes, 1), layer.style.method);
    }
    const LayerStyle& s = layer.style;
    const int labelField = s.labelField.isEmpty() ? -1 : set.fieldIndex(s.labelField.toStdString());
    const int rotationField = s.rotationField.isEmpty() ? -1 : set.fieldIndex(s.rotationField.toStdString());
    const int valueField = s.valueField.isEmpty() ? -1 : set.fieldIndex(s.valueField.toStdString());
    const int iconField = s.iconField.isEmpty() ? -1 : set.fieldIndex(s.iconField.toStdString());
    const int symbolField = set.fieldIndex("symbol");
    const bool mapItems = mapitems::isItemsLayer(layer);
    std::size_t labelled = 0;
    for (const gis::Feature& f : set.features) {
        map::MapFeature mf;
        mf.geometries = toMap(f.geometry);
        if (mf.geometries.empty()) {
            continue;
        }
        const QColor c = colourOf(layer, f);
        map::FeatureStyle& fs = mf.style;
        double clearance = -1.0;
        bool tacticalLabel = false;
        map::MarkerScale scale = map::MarkerScale::Fixed;
        switch (set.geomType) {
            case gis::GeomType::Point:
                fs.fill = rgba(c);
                fs.stroke = rgba(s.symbol.stroke);
                fs.pointRadiusPx = s.symbol.size / 2.0;
                clearance = s.symbol.size > 2.0
                                ? (s.symbol.shape == PointShape::Pin ? 2.0 : s.symbol.size / 2.0 + 2.0)
                                : -1.0;
                fs.marker = marker(s.symbol.shape, c, s.symbol.stroke, s.symbol.size,
                                   valueField >= 0 && static_cast<std::size_t>(valueField) < f.values.size()
                                       ? gis::toNumber(f.values[static_cast<std::size_t>(valueField)]).value_or(0.0)
                                       : 0.0);
                if (mapItems) {
                    QString symbol;
                    if (symbolField >= 0 && static_cast<std::size_t>(symbolField) < f.values.size()) {
                        symbol = QString::fromStdString(gis::toText(f.values[static_cast<std::size_t>(symbolField)])).trimmed();
                    }
                    if (const int tac = tactical::isSymbol(symbol) ? tacticalMarker(symbol, kTacticalPx) : -1; tac >= 0) {
                        fs.marker = tac;
                        clearance = kTacticalPx / 2.0 - 4.0;
                        tacticalLabel = true;
                    } else {
                        if (!markersymbols::known(symbol)) {
                            symbol = QString::fromLatin1(markersymbols::kDefault);
                        }
                        const double size = std::max(s.symbol.size, 16.0);
                        fs.marker = symbolMarker(symbol, c, size);
                        clearance = markersymbols::isPointSymbol(symbol) ? 16.0 * size / 65.0 + 2.0 : 2.0;
                    }
                }
                if (iconField >= 0 && static_cast<std::size_t>(iconField) < f.values.size()) {
                    const QString id = QString::fromStdString(gis::toText(f.values[static_cast<std::size_t>(iconField)]));
                    if (const int icon = id.isEmpty() ? -1 : iconMarker(id); icon >= 0) {
                        fs.marker = icon;
                        clearance = id.startsWith(QLatin1String("dp:"))       ? 17.0
                                    : id.startsWith(QLatin1String("report:")) ? 14.0
                                                                              : kPoiIconPx / 2.0 + 1.0;
                        scale = map::MarkerScale::PoiLabel;
                    }
                }
                if (rotationField >= 0 && static_cast<std::size_t>(rotationField) < f.values.size()) {
                    fs.rotationDeg = gis::toNumber(f.values[static_cast<std::size_t>(rotationField)]).value_or(0.0);
                }
                break;
            case gis::GeomType::Line:
                fs.stroke = rgba(c);
                fs.strokeWidthPx = s.symbol.width;
                fs.fill = map::Rgba{0, 0, 0, 0};
                break;
            case gis::GeomType::Polygon: {
                QColor fill = c;
                if (s.renderer != RendererKind::Single) {
                    fill.setAlpha(s.symbol.fill.alpha());
                }
                fs.fill = rgba(fill);
                fs.stroke = rgba(s.renderer == RendererKind::Single ? s.symbol.stroke : c.darker(115));
                fs.strokeWidthPx = s.symbol.width;
                break;
            }
            case gis::GeomType::None:
                break;
        }
        if (labelField >= 0 && labelled < kMaxLabels && static_cast<std::size_t>(labelField) < f.values.size()) {
            const QString text = QString::fromStdString(gis::toText(f.values[static_cast<std::size_t>(labelField)], 6)).trimmed();
            if (!text.isEmpty()) {
                if (const auto at = gis::labelPoint(f.geometry)) {
                    mf.label = map::MapLabel{map::GeoPoint{at->lat, at->lon, std::nullopt},
                                             tacticalLabel ? tacticalLabelFor(text.left(80), s, clearance)
                                                           : label(text.left(80), s, clearance, scale)};
                    ++labelled;
                }
            }
        }
        out.push_back(std::move(mf));
    }
    return out;
}

}
