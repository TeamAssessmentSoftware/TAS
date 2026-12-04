#include "OverlayItems.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QLayoutItem>
#include <QMouseEvent>
#include <QPainter>
#include <QPushButton>
#include <QRegularExpression>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <map>
#include <vector>

#include "GisDocument.h"
#include "Icons.h"
#include "MapItems.h"
#include "TacticalMarkers.h"
#include "Theme.h"
#include "sa/geo/Format.h"
#include "sa/geo/Geodesy.h"
#include "sa/geo/Measure.h"
#include "sa/geo/Utm.h"
#include "sa/gis/Analysis.h"

namespace sa::app {
namespace {

constexpr const char* kTeamLayer = "TAK Contacts";
constexpr const char* kObjectLayer = "TAK Objects";

QPixmap dot(bool on) {
    constexpr int kSide = 22;
    QPixmap pixmap(QSize(kSide, kSide) * 2);
    pixmap.setDevicePixelRatio(2.0);
    pixmap.fill(Qt::transparent);
    QPainter p(&pixmap);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(on ? QColor(0x5F, 0x87, 0x3D) : QColor(0xA6, 0xA6, 0xA6), 1.6));
    p.setBrush(on ? theme::kOk : QColor(Qt::transparent));
    p.drawEllipse(QRectF(2.0, 2.0, kSide - 4.0, kSide - 4.0));
    return pixmap;
}

QString textOf(const GisLayer& layer, const gis::Feature& f, const char* field) {
    const int i = layer.data.fieldIndex(field);
    if (i < 0 || static_cast<std::size_t>(i) >= f.values.size()) {
        return {};
    }
    return QString::fromStdString(gis::toText(f.values[static_cast<std::size_t>(i)])).trimmed();
}

QString spaced(double lat, double lon) {
    QString mgrs = QString::fromStdString(geo::toMgrs(lat, lon));
    static const QRegularExpression square(QStringLiteral("^(\\d{1,2}[C-X])([A-Z]{2})\\s*"));
    mgrs.replace(square, QStringLiteral("\\1 \\2 "));
    return mgrs;
}

class ClickRow : public QWidget {
public:
    std::function<void()> clicked;

protected:
    void mouseReleaseEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton && rect().contains(e->position().toPoint()) && clicked) {
            clicked();
        }
    }
};

}  // namespace

OverlayItems::OverlayItems(GisDocument* document, QWidget* parent) : QWidget(parent), document_(document) {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(6, 0, 6, 4);
    column->setSpacing(0);
    rows_ = new QVBoxLayout;
    rows_->setContentsMargins(0, 0, 0, 0);
    rows_->setSpacing(0);
    column->addLayout(rows_);
    timer_ = new QTimer(this);
    timer_->setSingleShot(true);
    timer_->setInterval(250);
    connect(timer_, &QTimer::timeout, this, &OverlayItems::rebuild);
    connect(document_, &GisDocument::layersChanged, this, &OverlayItems::refreshSoon);
    connect(document_, &GisDocument::layerChanged, this, &OverlayItems::refreshSoon);
    connect(document_, &GisDocument::displayChanged, this, &OverlayItems::refreshSoon);
    rebuild();
}

void OverlayItems::showEvent(QShowEvent* e) {
    QWidget::showEvent(e);
    rebuild();
}

void OverlayItems::refreshSoon() {
    if (isVisible()) {
        timer_->start();
    }
}

std::optional<OverlayItems::Category> OverlayItems::categoryOf(const GisLayer& layer) const {
    if (layer.isRaster()) {
        return std::nullopt;
    }
    if (layer.live && (layer.name == QLatin1String(kTeamLayer))) {
        return Category::Team;
    }
    if (layer.live && (layer.name == QLatin1String(kObjectLayer) || layer.name == QLatin1String("CASEVAC") ||
                       layer.name == QLatin1String("Emergencies"))) {
        return Category::Markers;
    }
    if (layer.live && layer.name.startsWith(QLatin1String(kObjectLayer))) {
        return Category::Shapes;
    }
    if (layer.live || !layer.editable || !layer.source.isEmpty()) {
        return std::nullopt;
    }
    if (layer.name == QLatin1String("Range & Bearing")) {
        return Category::RangeBearing;
    }
    return layer.data.geomType == gis::GeomType::Point ? Category::Markers : Category::Shapes;
}

void OverlayItems::rebuild() {
    while (QLayoutItem* item = rows_->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->deleteLater();
        }
        delete item;
    }
    struct Entry {
        std::uint64_t layer;
        std::size_t index;
        QString name;
        QString symbol;
        QColor colour;
        gis::GeomType type;
        double lat;
        double lon;
    };
    std::map<int, std::vector<Entry>> entries;
    std::map<int, std::vector<std::uint64_t>> layers;
    for (const GisLayer* layer : document_->topFirst()) {
        const auto category = categoryOf(*layer);
        if (!category) {
            continue;
        }
        const int key = static_cast<int>(*category);
        layers[key].push_back(layer->id);
        for (std::size_t i = 0; i < layer->data.features.size(); ++i) {
            const gis::Feature& f = layer->data.features[i];
            const auto at = gis::labelPoint(f.geometry);
            if (!at) {
                continue;
            }
            QString name = textOf(*layer, f, "name");
            if (name.isEmpty() && !layer->style.labelField.isEmpty()) {
                name = textOf(*layer, f, layer->style.labelField.toStdString().c_str());
            }
            QString symbol = textOf(*layer, f, "symbol");
            if (symbol.isEmpty() && !layer->style.iconField.isEmpty()) {
                symbol = textOf(*layer, f, layer->style.iconField.toStdString().c_str());
            }
            const QColor colour(textOf(*layer, f, "colour"));
            entries[key].push_back(Entry{layer->id, i, name.isEmpty() ? layer->name : name, symbol,
                                         colour.isValid() ? colour : layer->style.symbol.stroke, f.geometry.type, at->lat, at->lon});
        }
    }
    const std::pair<Category, QString> order[] = {{Category::Team, QStringLiteral("Team")},
                                                  {Category::Markers, QStringLiteral("Markers")},
                                                  {Category::Shapes, QStringLiteral("Shapes")},
                                                  {Category::RangeBearing, QStringLiteral("Range & Bearing")}};
    const char* glyphs[] = {"groups", "location_on", "pentagon", "open_in_full"};
    const auto me = self ? self() : std::nullopt;
    const bool useMetric = metric && metric();
    for (const auto& [category, title] : order) {
        const int key = static_cast<int>(category);
        const std::vector<Entry>& list = entries[key];
        const std::vector<std::uint64_t>& ids = layers[key];
        bool visible = !ids.empty();
        for (const std::uint64_t id : ids) {
            if (const GisLayer* l = document_->layer(id); l != nullptr && !l->visible) {
                visible = false;
            }
        }
        auto* header = new ClickRow;
        header->setObjectName(QStringLiteral("OverlayCategory"));
        header->setCursor(Qt::PointingHandCursor);
        auto* line = new QHBoxLayout(header);
        line->setContentsMargins(4, 6, 4, 6);
        line->setSpacing(8);
        auto* toggle = new QToolButton;
        toggle->setProperty("role", "rowAction");
        toggle->setIcon(QIcon(dot(visible)));
        toggle->setIconSize(QSize(22, 22));
        toggle->setEnabled(!ids.empty());
        toggle->setToolTip(visible ? QStringLiteral("Hide %1").arg(title) : QStringLiteral("Show %1").arg(title));
        connect(toggle, &QToolButton::clicked, this, [this, ids, visible] {
            for (const std::uint64_t id : ids) {
                document_->setVisible(id, !visible);
            }
            timer_->start();
        });
        auto* glyph = new QLabel;
        glyph->setPixmap(icons::pixmap(QString::fromLatin1(glyphs[key]), 22, theme::kIconInk));
        auto* text = new QLabel(QStringLiteral("%1\n%2 %3").arg(title).arg(list.size()).arg(list.size() == 1 ? QStringLiteral("Item") : QStringLiteral("Items")));
        text->setFont(theme::ui(14));
        auto* arrow = new QLabel(expanded_.count(key) ? QStringLiteral("▾") : QStringLiteral("▸"));
        line->addWidget(toggle);
        line->addWidget(glyph);
        line->addWidget(text, 1);
        line->addWidget(arrow);
        header->clicked = [this, key] {
            if (!expanded_.erase(key)) {
                expanded_.insert(key);
            }
            rebuild();
        };
        rows_->addWidget(header);
        if (!expanded_.count(key)) {
            continue;
        }
        for (const Entry& e : list) {
            auto* row = new ClickRow;
            row->setObjectName(QStringLiteral("OverlayItem"));
            row->setCursor(Qt::PointingHandCursor);
            auto* r = new QHBoxLayout(row);
            r->setContentsMargins(34, 4, 4, 4);
            r->setSpacing(8);
            auto* icon = new QLabel;
            if (const auto a = tactical::affiliationOf(e.symbol)) {
                icon->setPixmap(tactical::icon(*a, 20).pixmap(20, 20));
            } else if (e.symbol == QLatin1String("casevac") || e.symbol == QLatin1String("emergency")) {
                icon->setPixmap(icons::pixmap(e.symbol == QLatin1String("casevac") ? QStringLiteral("add_circle") : QStringLiteral("warning"),
                                              20, theme::kDanger));
            } else {
                const char* g = e.type == gis::GeomType::Point ? "location_on" : e.type == gis::GeomType::Line ? "polyline" : "pentagon";
                icon->setPixmap(icons::pixmap(QString::fromLatin1(g), 20, e.colour));
            }
            auto* name = new QLabel(QStringLiteral("%1\n%2").arg(e.name, spaced(e.lat, e.lon)));
            name->setFont(theme::ui(12));
            r->addWidget(icon);
            r->addWidget(name, 1);
            if (me) {
                const double metres = geo::distanceMeters(me->first, me->second, e.lat, e.lon);
                const long bearing = std::lround(tactical::magneticBearing(me->first, me->second, e.lat, e.lon)) % 360;
                auto* away = new QLabel(QStringLiteral("%1°M\n%2").arg(bearing).arg(QString::fromStdString(geo::formatDistance(metres, useMetric))));
                away->setFont(theme::ui(12));
                away->setProperty("role", "caption");
                away->setAlignment(Qt::AlignRight | Qt::AlignVCenter);
                r->addWidget(away);
            }
            const std::uint64_t layer = e.layer;
            const std::size_t index = e.index;
            row->clicked = [this, layer, index] {
                if (open) {
                    open(layer, index);
                }
            };
            rows_->addWidget(row);
        }
    }
}

}  // namespace sa::app
