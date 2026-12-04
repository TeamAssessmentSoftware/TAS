#include "GisDocument.h"
#include "MapItems.h"

#include <QBuffer>
#include <QByteArray>
#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>

#include <algorithm>
#include <cstring>

#include "sa/gis/VectorIO.h"

namespace sa::app {
namespace {

const char* rendererName(RendererKind k) {
    switch (k) {
        case RendererKind::Single:
            return "single";
        case RendererKind::Categories:
            return "categories";
        case RendererKind::Graduated:
            return "graduated";
        case RendererKind::FieldColour:
            return "fieldColour";
    }
    return "single";
}

RendererKind rendererNamed(const QString& n) {
    if (n == QLatin1String("categories")) {
        return RendererKind::Categories;
    }
    if (n == QLatin1String("graduated")) {
        return RendererKind::Graduated;
    }
    if (n == QLatin1String("fieldColour")) {
        return RendererKind::FieldColour;
    }
    return RendererKind::Single;
}

QJsonObject styleJson(const LayerStyle& s) {
    QJsonObject o;
    o[QStringLiteral("renderer")] = QString::fromLatin1(rendererName(s.renderer));
    o[QStringLiteral("stroke")] = colourName(s.symbol.stroke);
    o[QStringLiteral("fill")] = colourName(s.symbol.fill);
    o[QStringLiteral("width")] = s.symbol.width;
    o[QStringLiteral("size")] = s.symbol.size;
    o[QStringLiteral("shape")] = static_cast<int>(s.symbol.shape);
    o[QStringLiteral("field")] = s.field;
    o[QStringLiteral("ramp")] = s.ramp;
    o[QStringLiteral("method")] = static_cast<int>(s.method);
    o[QStringLiteral("classes")] = s.classes;
    QJsonArray breaks;
    for (double b : s.breaks) {
        breaks.append(b);
    }
    o[QStringLiteral("breaks")] = breaks;
    QJsonArray cats;
    for (const auto& [value, colour] : s.categories) {
        cats.append(QJsonArray{value, colourName(colour)});
    }
    o[QStringLiteral("categories")] = cats;
    o[QStringLiteral("labelField")] = s.labelField;
    o[QStringLiteral("labelSize")] = s.labelSize;
    o[QStringLiteral("labelPlate")] = s.labelPlate;
    o[QStringLiteral("labelColour")] = colourName(s.labelColour);
    o[QStringLiteral("labelHalo")] = s.labelHalo;
    o[QStringLiteral("rotationField")] = s.rotationField;
    o[QStringLiteral("valueField")] = s.valueField;
    return o;
}

LayerStyle styleFrom(const QJsonObject& o, const LayerStyle& fallback) {
    LayerStyle s = fallback;
    s.renderer = rendererNamed(o.value(QStringLiteral("renderer")).toString());
    s.symbol.stroke = parseColour(o.value(QStringLiteral("stroke")).toString(), s.symbol.stroke);
    s.symbol.fill = parseColour(o.value(QStringLiteral("fill")).toString(), s.symbol.fill);
    s.symbol.width = o.value(QStringLiteral("width")).toDouble(s.symbol.width);
    s.symbol.size = o.value(QStringLiteral("size")).toDouble(s.symbol.size);
    s.symbol.shape = static_cast<PointShape>(std::clamp(o.value(QStringLiteral("shape")).toInt(0), 0, 7));
    s.field = o.value(QStringLiteral("field")).toString();
    s.ramp = o.value(QStringLiteral("ramp")).toString(s.ramp);
    s.method = static_cast<gis::ClassMethod>(std::clamp(o.value(QStringLiteral("method")).toInt(2), 0, 3));
    s.classes = o.value(QStringLiteral("classes")).toInt(s.classes);
    s.breaks.clear();
    for (const QJsonValue& b : o.value(QStringLiteral("breaks")).toArray()) {
        s.breaks.push_back(b.toDouble());
    }
    s.categories.clear();
    for (const QJsonValue& c : o.value(QStringLiteral("categories")).toArray()) {
        const QJsonArray pair = c.toArray();
        s.categories.emplace_back(pair.at(0).toString(), parseColour(pair.at(1).toString(), Qt::gray));
    }
    s.labelField = o.value(QStringLiteral("labelField")).toString();
    s.labelSize = o.value(QStringLiteral("labelSize")).toInt(s.labelSize);
    s.labelPlate = o.value(QStringLiteral("labelPlate")).toBool(s.labelPlate);
    s.labelColour = parseColour(o.value(QStringLiteral("labelColour")).toString(), s.labelColour);
    s.labelHalo = o.value(QStringLiteral("labelHalo")).toBool(true);
    s.rotationField = o.value(QStringLiteral("rotationField")).toString();
    s.valueField = o.value(QStringLiteral("valueField")).toString();
    return s;
}

}

bool GisLayer::selected(std::size_t index) const {
    return std::binary_search(selection.begin(), selection.end(), index);
}

GisDocument::GisDocument(QObject* parent) : QObject(parent) {}

std::uint64_t GisDocument::add(GisLayer layer) {
    layer.id = nextId_++;
    layer.name = uniqueName(layer.name.isEmpty() ? QStringLiteral("Layer") : layer.name);
    layer.data.name = layer.name.toStdString();
    const std::uint64_t id = layer.id;
    layers_.push_back(std::make_unique<GisLayer>(std::move(layer)));
    mapitems::ensureIdsFor(*layers_.back());
    active_ = id;
    emit layersChanged();
    emit activeChanged(id);
    return id;
}

void GisDocument::remove(std::uint64_t id) {
    const auto it = std::find_if(layers_.begin(), layers_.end(), [id](const auto& l) { return l->id == id; });
    if (it == layers_.end()) {
        return;
    }
    layers_.erase(it);
    if (active_ == id) {
        active_ = layers_.empty() ? 0 : layers_.back()->id;
        emit activeChanged(active_);
    }
    emit layersChanged();
}

void GisDocument::clear() {
    layers_.clear();
    periods_.clear();
    emit periodsChanged();

    active_ = 0;
    emit layersChanged();
    emit activeChanged(0);
}

GisLayer* GisDocument::layer(std::uint64_t id) {
    for (auto& l : layers_) {
        if (l->id == id) {
            return l.get();
        }
    }
    return nullptr;
}

const GisLayer* GisDocument::layer(std::uint64_t id) const {
    for (const auto& l : layers_) {
        if (l->id == id) {
            return l.get();
        }
    }
    return nullptr;
}

std::vector<GisLayer*> GisDocument::topFirst() {
    std::vector<GisLayer*> out;
    for (auto it = layers_.rbegin(); it != layers_.rend(); ++it) {
        out.push_back(it->get());
    }
    return out;
}

std::vector<const GisLayer*> GisDocument::topFirst() const {
    std::vector<const GisLayer*> out;
    for (auto it = layers_.rbegin(); it != layers_.rend(); ++it) {
        out.push_back(it->get());
    }
    return out;
}

GisLayer* GisDocument::find(const QString& name) {
    for (auto& l : layers_) {
        if (l->name == name) {
            return l.get();
        }
    }
    return nullptr;
}

QString GisDocument::uniqueName(const QString& wanted) const {
    const auto taken = [this](const QString& n) {
        return std::any_of(layers_.begin(), layers_.end(), [&](const auto& l) { return l->name == n; });
    };
    if (!taken(wanted)) {
        return wanted;
    }
    for (int i = 2;; ++i) {
        const QString candidate = QStringLiteral("%1 (%2)").arg(wanted).arg(i);
        if (!taken(candidate)) {
            return candidate;
        }
    }
}

void GisDocument::move(std::uint64_t id, int delta) {
    const auto it = std::find_if(layers_.begin(), layers_.end(), [id](const auto& l) { return l->id == id; });
    if (it == layers_.end()) {
        return;
    }
    const auto from = static_cast<long long>(it - layers_.begin());
    const long long to = std::clamp(from + delta, 0LL, static_cast<long long>(layers_.size()) - 1);
    if (to == from) {
        return;
    }
    auto owned = std::move(*it);
    layers_.erase(it);
    layers_.insert(layers_.begin() + to, std::move(owned));
    emit layersChanged();
}

void GisDocument::touch(std::uint64_t id) {
    if (GisLayer* l = layer(id); l != nullptr) {
        mapitems::ensureIdsFor(*l);
    }
    emit layerChanged(id);
}

void GisDocument::touchStyle(std::uint64_t id) { emit styleChanged(id); }

void GisDocument::setSelection(std::uint64_t id, std::vector<std::size_t> selection) {
    GisLayer* l = layer(id);
    if (l == nullptr) {
        return;
    }
    std::sort(selection.begin(), selection.end());
    selection.erase(std::unique(selection.begin(), selection.end()), selection.end());
    selection.erase(std::remove_if(selection.begin(), selection.end(),
                                   [l](std::size_t i) { return i >= l->data.features.size(); }),
                    selection.end());
    if (selection == l->selection) {
        return;
    }
    l->selection = std::move(selection);
    emit selectionChanged(id);
}

void GisDocument::clearSelections() {
    for (auto& l : layers_) {
        if (!l->selection.empty()) {
            l->selection.clear();
            emit selectionChanged(l->id);
        }
    }
}

void GisDocument::setVisible(std::uint64_t id, bool visible) {
    if (GisLayer* l = layer(id); l != nullptr && l->visible != visible) {
        l->visible = visible;
        emit displayChanged(id);
    }
}

void GisDocument::setMasked(std::uint64_t id, bool masked) {
    if (GisLayer* l = layer(id); l != nullptr && l->masked != masked) {
        l->masked = masked;
        emit displayChanged(id);
    }
}

void GisDocument::setOpacity(std::uint64_t id, double opacity) {
    if (GisLayer* l = layer(id)) {
        l->opacity = std::clamp(opacity, 0.0, 1.0);
        emit displayChanged(id);
    }
}

void GisDocument::rename(std::uint64_t id, const QString& name) {
    if (GisLayer* l = layer(id); l != nullptr && !name.trimmed().isEmpty() && l->name != name) {
        l->name = uniqueName(name.trimmed());
        l->data.name = l->name.toStdString();
        emit layersChanged();
    }
}

void GisDocument::setActive(std::uint64_t id) {
    if (active_ != id && (id == 0 || layer(id) != nullptr)) {
        active_ = id;
        emit activeChanged(id);
    }
}

GisLayer* GisDocument::itemsLayer(gis::GeomType type, bool create) {
    for (auto& l : layers_) {
        if (l->editable && l->data.geomType == type && l->source.isEmpty()) {
            return l.get();
        }
    }
    if (!create) {
        return nullptr;
    }
    GisLayer layer;
    switch (type) {
        case gis::GeomType::Point:
            layer.name = QStringLiteral("Map Items · Points");
            break;
        case gis::GeomType::Line:
            layer.name = QStringLiteral("Map Items · Lines");
            break;
        default:
            layer.name = QStringLiteral("Map Items · Areas");
            break;
    }
    layer.editable = true;
    layer.data.geomType = type;
    layer.data.fields = {gis::Field{"name", gis::FieldType::String}, gis::Field{"description", gis::FieldType::String},
                         gis::Field{"colour", gis::FieldType::String}, gis::Field{"created", gis::FieldType::String}};
    layer.style = defaultStyle(type, 0);
    layer.style.renderer = RendererKind::FieldColour;
    layer.style.field = QStringLiteral("colour");
    layer.style.labelField = QStringLiteral("name");
    if (type == gis::GeomType::Point) {
        layer.style.symbol.shape = PointShape::Pin;
        layer.style.symbol.size = 26.0;
    }
    const std::uint64_t id = add(std::move(layer));
    return this->layer(id);
}

GisLayer* GisDocument::ensureLayer(const QString& name, gis::GeomType type, const std::vector<gis::Field>& fields,
                                   const LayerStyle& style) {
    for (auto& l : layers_) {
        if (l->editable && l->name == name && l->data.geomType == type) {
            return l.get();
        }
    }
    GisLayer layer;
    layer.name = name;
    layer.editable = true;
    layer.data.geomType = type;
    layer.data.fields = fields;
    layer.style = style;
    const std::uint64_t id = add(std::move(layer));
    return this->layer(id);
}

void GisDocument::addSearchPeriod(const QString& name) {
    static const QColor colours[] = {QColor(0xEF, 0x44, 0x44), QColor(0x3B, 0x82, 0xF6), QColor(0x22, 0xC5, 0x5E),
                                     QColor(0xA8, 0x55, 0xF7), QColor(0xF5, 0x9E, 0x0B), QColor(0x06, 0xB6, 0xD4),
                                     QColor(0xEC, 0x48, 0x99), QColor(0x84, 0xCC, 0x16)};
    periods_.push_back(SearchPeriod{name, colours[periods_.size() % (sizeof colours / sizeof colours[0])]});
    emit periodsChanged();
}

std::optional<QColor> GisDocument::periodColour(const QString& name) const {
    for (const SearchPeriod& p : periods_) {
        if (p.name == name) {
            return p.colour;
        }
    }
    return std::nullopt;
}

QJsonObject GisDocument::toJson(bool embedAll) const {
    QJsonArray list;
    for (const auto& l : layers_) {
        if (l->live) {
            continue;
        }
        QJsonObject o;
        o[QStringLiteral("name")] = l->name;
        o[QStringLiteral("visible")] = l->visible;
        o[QStringLiteral("opacity")] = l->opacity;
        o[QStringLiteral("editable")] = l->editable;
        o[QStringLiteral("style")] = styleJson(l->style);
        if (l->service) {
            o[QStringLiteral("service")] = l->service->kind;
            o[QStringLiteral("url")] = l->service->url;
            o[QStringLiteral("serviceLayers")] = l->service->layers;
            o[QStringLiteral("maxZoom")] = l->service->maxZoom;
        } else if (l->raster) {
            const RasterInfo& r = *l->raster;
            QImage img(r.image.rgba.data(), r.image.width, r.image.height, QImage::Format_RGBA8888);
            QByteArray png;
            QBuffer buffer(&png);
            buffer.open(QIODevice::WriteOnly);
            img.save(&buffer, "PNG");
            o[QStringLiteral("raster")] = QString::fromLatin1(png.toBase64());
            o[QStringLiteral("bounds")] = QJsonArray{r.image.west, r.image.south, r.image.east, r.image.north};
            o[QStringLiteral("units")] = r.units;
            o[QStringLiteral("ramp")] = r.ramp;
            o[QStringLiteral("lo")] = r.lo;
            o[QStringLiteral("hi")] = r.hi;
        } else if (embedAll || l->source.isEmpty() || l->editable) {
            o[QStringLiteral("geojson")] = QString::fromStdString(gis::toGeoJson(l->data));
            o[QStringLiteral("geomType")] = static_cast<int>(l->data.geomType);
        } else {
            o[QStringLiteral("source")] = l->source;
            o[QStringLiteral("sublayer")] = QString::fromStdString(l->data.name);
            o[QStringLiteral("geomType")] = static_cast<int>(l->data.geomType);
        }
        list.append(o);
    }
    QJsonObject root;
    root[QStringLiteral("layers")] = list;
    QJsonArray periods;
    for (const SearchPeriod& p : periods_) {
        periods.append(QJsonArray{p.name, colourName(p.colour)});
    }
    root[QStringLiteral("periods")] = periods;
    return root;
}

void GisDocument::fromJson(const QJsonObject& json, const QString& projectDir) {
    periods_.clear();
    for (const QJsonValue& v : json.value(QStringLiteral("periods")).toArray()) {
        const QJsonArray pair = v.toArray();
        periods_.push_back(SearchPeriod{pair.at(0).toString(), parseColour(pair.at(1).toString(), Qt::red)});
    }
    emit periodsChanged();
    for (const QJsonValue& v : json.value(QStringLiteral("layers")).toArray()) {
        const QJsonObject o = v.toObject();
        GisLayer layer;
        layer.name = o.value(QStringLiteral("name")).toString();
        layer.visible = o.value(QStringLiteral("visible")).toBool(true);
        layer.opacity = o.value(QStringLiteral("opacity")).toDouble(1.0);
        layer.editable = o.value(QStringLiteral("editable")).toBool(false);
        const auto wantType = static_cast<gis::GeomType>(o.value(QStringLiteral("geomType")).toInt(0));
        if (o.contains(QStringLiteral("service"))) {
            ServiceInfo info;
            info.kind = o.value(QStringLiteral("service")).toString();
            info.url = o.value(QStringLiteral("url")).toString();
            info.layers = o.value(QStringLiteral("serviceLayers")).toString();
            info.maxZoom = o.value(QStringLiteral("maxZoom")).toInt(19);
            layer.service = info;
            add(std::move(layer));
            continue;
        }
        if (o.contains(QStringLiteral("raster"))) {
            const QByteArray png = QByteArray::fromBase64(o.value(QStringLiteral("raster")).toString().toLatin1());
            QImage img = QImage::fromData(png, "PNG").convertToFormat(QImage::Format_RGBA8888);
            const QJsonArray b = o.value(QStringLiteral("bounds")).toArray();
            if (img.isNull() || b.size() != 4) {
                continue;
            }
            RasterInfo r;
            r.image.width = img.width();
            r.image.height = img.height();
            r.image.west = b.at(0).toDouble();
            r.image.south = b.at(1).toDouble();
            r.image.east = b.at(2).toDouble();
            r.image.north = b.at(3).toDouble();
            r.image.rgba.resize(static_cast<std::size_t>(img.width()) * static_cast<std::size_t>(img.height()) * 4);
            for (int y = 0; y < img.height(); ++y) {
                std::memcpy(r.image.rgba.data() + static_cast<std::size_t>(y) * static_cast<std::size_t>(img.width()) * 4,
                            img.constScanLine(y), static_cast<std::size_t>(img.width()) * 4);
            }
            r.units = o.value(QStringLiteral("units")).toString();
            r.ramp = o.value(QStringLiteral("ramp")).toString();
            r.lo = o.value(QStringLiteral("lo")).toDouble();
            r.hi = o.value(QStringLiteral("hi")).toDouble();
            layer.raster = std::move(r);
            add(std::move(layer));
            continue;
        }
        gis::ReadResult read;
        if (o.contains(QStringLiteral("geojson"))) {
            read = gis::readVectorText(o.value(QStringLiteral("geojson")).toString().toStdString(), "layer.geojson");
        } else {
            QString path = o.value(QStringLiteral("source")).toString();
            if (QFileInfo(path).isRelative()) {
                path = QDir(projectDir).filePath(path);
            }
            layer.source = path;
            read = gis::readVector(QDir::toNativeSeparators(path).toStdString());
        }
        const std::string sub = o.value(QStringLiteral("sublayer")).toString().toStdString();
        const gis::FeatureSet* chosen = nullptr;
        for (const gis::FeatureSet& set : read.layers) {
            if (!sub.empty() && set.name == sub) {
                chosen = &set;
                break;
            }
        }
        for (const gis::FeatureSet& set : read.layers) {
            if (chosen == nullptr && (wantType == gis::GeomType::None || set.geomType == wantType)) {
                chosen = &set;
            }
        }
        if (chosen == nullptr) {
            continue;
        }
        layer.data = *chosen;
        if (wantType != gis::GeomType::None && layer.data.features.empty()) {
            layer.data.geomType = wantType;
        }
        layer.style = styleFrom(o.value(QStringLiteral("style")).toObject(), defaultStyle(layer.data.geomType, layers_.size()));
        add(std::move(layer));
    }
}

QString colourName(const QColor& c) {
    return c.alpha() == 255 ? c.name(QColor::HexRgb) : c.name(QColor::HexArgb);
}

QColor parseColour(const QString& text, const QColor& fallback) {
    const QColor c = QColor::fromString(text.trimmed());
    return c.isValid() ? c : fallback;
}

LayerStyle defaultStyle(gis::GeomType type, std::size_t index) {
    static const QColor palette[] = {QColor(0xF9, 0x73, 0x16), QColor(0x38, 0xBD, 0xF8), QColor(0xA3, 0xE6, 0x35),
                                     QColor(0xE8, 0x79, 0xF9), QColor(0xFA, 0xCC, 0x15), QColor(0x2D, 0xD4, 0xBF),
                                     QColor(0xF4, 0x3F, 0x5E), QColor(0x81, 0x8C, 0xF8)};
    const QColor base = palette[index % (sizeof palette / sizeof palette[0])];
    LayerStyle s;
    s.symbol.stroke = base;
    s.symbol.fill = base;
    switch (type) {
        case gis::GeomType::Point:
            s.symbol.fill.setAlpha(255);
            s.symbol.stroke = QColor(Qt::white);
            s.symbol.width = 1.5;
            s.symbol.size = 10.0;
            break;
        case gis::GeomType::Line:
            s.symbol.width = 2.5;
            break;
        case gis::GeomType::Polygon:
            s.symbol.fill.setAlpha(70);
            s.symbol.width = 2.0;
            break;
        case gis::GeomType::None:
            break;
    }
    return s;
}

void reclassify(GisLayer& layer) {
    LayerStyle& s = layer.style;
    const int f = layer.data.fieldIndex(s.field.toStdString());
    s.breaks.clear();
    s.categories.clear();
    if (s.renderer == RendererKind::Categories && f >= 0) {
        const auto values = gis::uniqueValues(layer.data, f, 256);
        const bool categorical = s.ramp == QLatin1String("Categorical");
        const std::vector<gis::Rgb> colours = gis::ramp(s.ramp.toStdString(), static_cast<int>(values.size()));
        for (std::size_t i = 0; i < values.size(); ++i) {
            const gis::Rgb c = categorical ? gis::categoryColour(i) : colours[i];
            s.categories.emplace_back(QString::fromStdString(gis::toText(values[i].first)), QColor(c.r, c.g, c.b));
        }
    }
    if (s.renderer == RendererKind::Graduated && f >= 0) {
        s.breaks = gis::classBreaks(gis::numericValues(layer.data, f), std::max(s.classes, 1), s.method);
    }
}

QString geometryIcon(gis::GeomType type) {
    switch (type) {
        case gis::GeomType::Point:
            return QStringLiteral("location_on");
        case gis::GeomType::Line:
            return QStringLiteral("timeline");
        case gis::GeomType::Polygon:
            return QStringLiteral("pentagon");
        case gis::GeomType::None:
            return QStringLiteral("table");
    }
    return QStringLiteral("table");
}

}
