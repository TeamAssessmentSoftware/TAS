#include "IdentifyPane.h"

#include <QHeaderView>
#include <QLabel>
#include <QTreeWidget>
#include <QVBoxLayout>

#include "GisDocument.h"
#include "Icons.h"
#include "PanelKit.h"
#include "Theme.h"
#include "sa/geo/Format.h"
#include "sa/geo/Measure.h"
#include "sa/gis/Analysis.h"

namespace sa::app {

IdentifyPane::IdentifyPane(GisDocument* document, QWidget* parent) : QWidget(parent), document_(document) {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    where_ = kit::value(QStringLiteral("Click a feature with Identify."));
    where_->setContentsMargins(14, 12, 14, 8);
    column->addWidget(where_);
    tree_ = new QTreeWidget;
    tree_->setColumnCount(2);
    tree_->setHeaderLabels({QStringLiteral("Field"), QStringLiteral("Value")});
    tree_->header()->setSectionResizeMode(0, QHeaderView::ResizeToContents);
    tree_->header()->setStretchLastSection(true);
    tree_->setRootIsDecorated(true);
    tree_->setFont(theme::ui(12));
    tree_->setWordWrap(true);
    column->addWidget(tree_, 1);
    connect(tree_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) {
        QTreeWidgetItem* top = item;
        while (top->parent() != nullptr) {
            top = top->parent();
        }
        const auto layer = top->data(0, Qt::UserRole).toULongLong();
        const auto feature = top->data(0, Qt::UserRole + 1).toULongLong();
        if (onZoom && layer != 0) {
            onZoom(layer, static_cast<std::size_t>(feature));
        }
    });
}

void IdentifyPane::show(const map::GeoPoint& at, const std::vector<Hit>& hits, bool metric) {
    tree_->clear();
    const QString position = QStringLiteral("%1, %2").arg(at.lat, 0, 'f', 6).arg(at.lon, 0, 'f', 6);
    where_->setText(hits.empty() ? QStringLiteral("Nothing here  ·  %1").arg(position)
                                 : QStringLiteral("%1 found  ·  %2").arg(hits.size()).arg(position));
    for (const Hit& h : hits) {
        const GisLayer* l = document_->layer(h.layer);
        if (l == nullptr || h.feature >= l->data.features.size()) {
            continue;
        }
        const gis::Feature& f = l->data.features[h.feature];
        auto* top = new QTreeWidgetItem(tree_);
        QString title = l->name;
        const int nameField = l->data.fieldIndex("name");
        if (nameField >= 0 && static_cast<std::size_t>(nameField) < f.values.size() &&
            !gis::isNull(f.values[static_cast<std::size_t>(nameField)])) {
            title = QString::fromStdString(gis::toText(f.values[static_cast<std::size_t>(nameField)])) +
                    QStringLiteral("  ·  ") + l->name;
        }
        top->setText(0, title);
        top->setFirstColumnSpanned(true);
        top->setIcon(0, icons::icon(geometryIcon(l->data.geomType)));
        top->setFont(0, theme::ui(12, QFont::DemiBold));
        top->setData(0, Qt::UserRole, QVariant::fromValue<qulonglong>(l->id));
        top->setData(0, Qt::UserRole + 1, QVariant::fromValue<qulonglong>(h.feature));
        top->setToolTip(0, QStringLiteral("Double-click to zoom to it"));
        const auto add = [top](const QString& k, const QString& v, bool mono) {
            auto* item = new QTreeWidgetItem(top, QStringList{k, v});
            item->setForeground(0, theme::kTextDim);
            if (mono) {
                item->setFont(1, theme::mono(12));
            }
        };
        add(QStringLiteral("FID"), QString::number(f.id), true);
        for (std::size_t i = 0; i < l->data.fields.size(); ++i) {
            const gis::Value v = i < f.values.size() ? f.values[i] : gis::Value{};
            add(QString::fromStdString(l->data.fields[i].name),
                gis::isNull(v) ? QStringLiteral("<null>") : QString::fromStdString(gis::toText(v)),
                !std::holds_alternative<std::string>(v));
        }
        switch (l->data.geomType) {
            case gis::GeomType::Line:
                add(QStringLiteral("Length"), QString::fromStdString(geo::formatDistance(gis::lengthM(f.geometry), metric)), true);
                break;
            case gis::GeomType::Polygon:
                add(QStringLiteral("Area"), QString::fromStdString(geo::formatArea(gis::areaSqM(f.geometry), metric)), true);
                add(QStringLiteral("Perimeter"), QString::fromStdString(geo::formatDistance(gis::perimeterM(f.geometry), metric)), true);
                break;
            case gis::GeomType::Point:
                if (const auto c = gis::labelPoint(f.geometry)) {
                    add(QStringLiteral("Position"), QStringLiteral("%1, %2").arg(c->lat, 0, 'f', 6).arg(c->lon, 0, 'f', 6), true);
                }
                break;
            case gis::GeomType::None:
                break;
        }
        top->setExpanded(true);
    }
}

}
