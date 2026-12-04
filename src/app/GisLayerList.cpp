#include "GisLayerList.h"

#include <QCheckBox>
#include <QContextMenuEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QLocale>
#include <QMouseEvent>
#include <QPixmap>
#include <QToolButton>
#include <QVBoxLayout>

#include "GisDocument.h"
#include "GisMap.h"
#include "Icons.h"
#include "PanelKit.h"
#include "Theme.h"

namespace sa::app {
namespace {

class LayerRow : public QFrame {
public:
    LayerRow() {
        setObjectName(QStringLiteral("ArchiveRow"));
        setAttribute(Qt::WA_Hover);
        setCursor(Qt::PointingHandCursor);
    }

    std::function<void()> onPress;
    std::function<void()> onDouble;
    std::function<void(const QPoint&)> onMenu;

protected:
    void mousePressEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton && onPress) {
            onPress();
        }
        QFrame::mousePressEvent(e);
    }
    void mouseDoubleClickEvent(QMouseEvent* e) override {
        if (e->button() == Qt::LeftButton && onDouble) {
            onDouble();
        }
    }
    void contextMenuEvent(QContextMenuEvent* e) override {
        if (onPress) {
            onPress();
        }
        if (onMenu) {
            onMenu(e->globalPos());
        }
    }
};

QPixmap swatch(const GisMap* map, const GisLayer& layer) {
    if (layer.service) {
        return icons::pixmap(QStringLiteral("language"), 18, theme::kTextDim);
    }
    if (layer.raster) {
        return icons::pixmap(QStringLiteral("gradient"), 18, theme::kTextDim);
    }
    Symbol symbol = layer.style.symbol;
    const std::vector<LegendEntry> entries = map->legend(layer);
    if (layer.style.renderer != RendererKind::Single && !entries.empty()) {
        symbol.fill = entries.front().fill;
        symbol.stroke = entries.front().stroke;
    }
    if (layer.data.geomType == gis::GeomType::None) {
        return icons::pixmap(QStringLiteral("table"), 18, theme::kTextDim);
    }
    return QPixmap::fromImage(GisMap::symbolImage(symbol, layer.data.geomType, 18));
}

}

GisLayerList::GisLayerList(GisDocument* document, GisMap* map, QWidget* parent)
    : QWidget(parent), document_(document), map_(map) {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(6, 0, 6, 0);
    column->setSpacing(0);
    rows_ = new QVBoxLayout;
    rows_->setSpacing(1);
    column->addLayout(rows_);
    empty_ = kit::hint(QStringLiteral("Add data from Offline ▸ Add Data, or draw on the map."));
    empty_->setContentsMargins(8, 2, 8, 6);
    column->addWidget(empty_);
    connect(document_, &GisDocument::layersChanged, this, &GisLayerList::rebuild);
    connect(document_, &GisDocument::layerChanged, this, &GisLayerList::rebuild);
    connect(document_, &GisDocument::styleChanged, this, &GisLayerList::rebuild);
    connect(document_, &GisDocument::activeChanged, this, &GisLayerList::rebuild);
    connect(document_, &GisDocument::selectionChanged, this, &GisLayerList::rebuild);
    rebuild();
}

void GisLayerList::rebuild() {
    while (QLayoutItem* item = rows_->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->deleteLater();
        }
        delete item;
    }
    std::vector<GisLayer*> layers;
    for (GisLayer* l : document_->topFirst()) {
        if (l->listed) {
            layers.push_back(l);
        }
    }
    empty_->setVisible(layers.empty());
    for (GisLayer* layer : layers) {
        const std::uint64_t id = layer->id;
        auto* row = new LayerRow;
        const bool active = document_->active() == id;
        if (active) {
            row->setStyleSheet(QStringLiteral("QFrame#ArchiveRow { background: %1; border-left: 2px solid %2; }")
                                   .arg(theme::kBgRow.name(), theme::kAccent.name()));
        }
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(6, 5, 4, 5);
        line->setSpacing(8);
        auto* box = new QCheckBox;
        box->setChecked(layer->visible);
        box->setFocusPolicy(Qt::TabFocus);
        box->setToolTip(QStringLiteral("Draw this layer"));
        connect(box, &QCheckBox::toggled, this, [this, id](bool on) { document_->setVisible(id, on); });
        line->addWidget(box);
        auto* icon = new QLabel;
        icon->setPixmap(swatch(map_, *layer));
        icon->setFixedSize(18, 18);
        line->addWidget(icon);
        auto* text = new QVBoxLayout;
        text->setSpacing(1);
        auto* name = new QLabel(layer->name);
        name->setFont(theme::ui(12, active ? QFont::DemiBold : QFont::Normal));
        name->setToolTip(layer->source.isEmpty() ? layer->name : layer->source);
        text->addWidget(name);
        QString detail;
        if (layer->service) {
            detail = QStringLiteral("%1 tile service").arg(layer->service->kind.toUpper());
        } else if (layer->raster) {
            detail = QStringLiteral("Raster  ·  %1 × %2").arg(layer->raster->image.width).arg(layer->raster->image.height);
        } else {
            detail = QStringLiteral("%1  ·  %2 features")
                         .arg(QString::fromLatin1(gis::geomTypeName(layer->data.geomType)),
                              QLocale().toString(static_cast<qulonglong>(layer->data.features.size())));
            if (!layer->selection.empty()) {
                detail += QStringLiteral("  ·  %1 selected").arg(layer->selection.size());
            }
            if (layer->editable) {
                detail += QStringLiteral("  ·  editable");
            }
        }
        auto* caption = new QLabel(detail);
        caption->setProperty("role", "caption");
        caption->setFont(theme::ui(11));
        text->addWidget(caption);
        line->addLayout(text, 1);
        auto* more = new QToolButton;
        more->setProperty("role", "rowAction");
        more->setIcon(icons::icon(QStringLiteral("tune")));
        more->setIconSize(QSize(theme::kIcon, theme::kIcon));
        more->setToolTip(QStringLiteral("Layer options"));
        more->setFocusPolicy(Qt::TabFocus);
        connect(more, &QToolButton::clicked, this, [this, id, more] {
            document_->setActive(id);
            if (onContextMenu) {
                onContextMenu(id, more->mapToGlobal(QPoint(0, more->height())));
            }
        });
        line->addWidget(more);
        row->onPress = [this, id] { document_->setActive(id); };
        row->onDouble = [this, id] {
            if (onOpen) {
                onOpen(id);
            }
        };
        row->onMenu = [this, id](const QPoint& at) {
            if (onContextMenu) {
                onContextMenu(id, at);
            }
        };
        rows_->addWidget(row);
        if (layer->style.renderer != RendererKind::Single && !layer->isRaster()) {
            const std::vector<LegendEntry> entries = map_->legend(*layer);
            std::size_t shown = 0;
            for (const LegendEntry& e : entries) {
                if (++shown > 12) {
                    auto* more2 = kit::hint(QStringLiteral("… %1 more").arg(entries.size() - 12));
                    more2->setContentsMargins(58, 0, 0, 2);
                    rows_->addWidget(more2);
                    break;
                }
                auto* entry = new QWidget;
                auto* el = new QHBoxLayout(entry);
                el->setContentsMargins(58, 0, 8, 0);
                el->setSpacing(6);
                Symbol s = layer->style.symbol;
                s.fill = e.fill;
                s.stroke = e.stroke;
                auto* sw = new QLabel;
                sw->setPixmap(QPixmap::fromImage(GisMap::symbolImage(s, layer->data.geomType, 14)));
                sw->setFixedSize(14, 14);
                el->addWidget(sw);
                auto* label = new QLabel(e.label);
                label->setFont(theme::ui(11));
                label->setProperty("role", "caption");
                el->addWidget(label, 1);
                rows_->addWidget(entry);
            }
        }
    }
}

}
