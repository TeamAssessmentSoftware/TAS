#include "ImageryCatalog.h"

#include <QComboBox>
#include <QDialogButtonBox>
#include <QFile>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QSet>
#include <QTreeWidget>
#include <QUrl>
#include <QUrlQuery>
#include <QVBoxLayout>

#include <algorithm>

#include "GisDocument.h"
#include "Icons.h"

namespace sa::app {

namespace {

constexpr int kShown = 600;

QString categoryLabel(const QString& category) {
    if (category == QLatin1String("photo")) {
        return QStringLiteral("Aerial imagery");
    }
    if (category == QLatin1String("historicphoto")) {
        return QStringLiteral("Historic imagery");
    }
    if (category == QLatin1String("historicmap")) {
        return QStringLiteral("Historic maps");
    }
    if (category == QLatin1String("elevation")) {
        return QStringLiteral("Elevation");
    }
    if (category == QLatin1String("map")) {
        return QStringLiteral("Maps");
    }
    if (category == QLatin1String("osmbasedmap")) {
        return QStringLiteral("OSM-based maps");
    }
    if (category == QLatin1String("qa")) {
        return QStringLiteral("Quality assurance");
    }
    if (category.isEmpty()) {
        return QStringLiteral("Other");
    }
    QString out = category;
    out[0] = out[0].toUpper();
    return out;
}

}

const std::vector<CatalogEntry>& imageryCatalog() {
    static const std::vector<CatalogEntry> entries = [] {
        std::vector<CatalogEntry> out;
        QFile file(QStringLiteral(":/data/imagery.json"));
        if (!file.open(QIODevice::ReadOnly)) {
            return out;
        }
        const QJsonArray array = QJsonDocument::fromJson(file.readAll()).array();
        out.reserve(static_cast<std::size_t>(array.size()));
        for (const QJsonValue& v : array) {
            const QJsonObject o = v.toObject();
            CatalogEntry e;
            e.id = o.value(QStringLiteral("id")).toString();
            e.name = o.value(QStringLiteral("name")).toString(e.id);
            e.type = o.value(QStringLiteral("type")).toString();
            e.category = o.value(QStringLiteral("category")).toString();
            e.description = o.value(QStringLiteral("description")).toString();
            e.templateUrl = o.value(QStringLiteral("template")).toString();
            const QJsonArray zoom = o.value(QStringLiteral("zoomExtent")).toArray();
            if (zoom.size() == 2) {
                e.minZoom = zoom.at(0).toInt();
                e.maxZoom = zoom.at(1).toInt(19);
            }
            e.best = o.value(QStringLiteral("best")).toBool();
            e.overlay = o.value(QStringLiteral("overlay")).toBool();
            if (!e.templateUrl.isEmpty() && (e.type == QLatin1String("tms") || e.type == QLatin1String("wms"))) {
                out.push_back(std::move(e));
            }
        }
        std::stable_sort(out.begin(), out.end(), [](const CatalogEntry& a, const CatalogEntry& b) {
            if (a.best != b.best) {
                return a.best;
            }
            return QString::compare(a.name, b.name, Qt::CaseInsensitive) < 0;
        });
        return out;
    }();
    return entries;
}

std::optional<GisLayer> layerForEntry(const CatalogEntry& entry, QString* error) {
    GisLayer layer;
    layer.name = entry.name;
    layer.opacity = entry.overlay ? 0.7 : 1.0;
    if (entry.type == QLatin1String("tms")) {
        QString url = entry.templateUrl;
        url.replace(QStringLiteral("{zoom}"), QStringLiteral("{z}"));
        static const QRegularExpression switchRe(QStringLiteral("\\{switch:([^,}]+)[^}]*\\}"));
        url.replace(switchRe, QStringLiteral("\\1"));
        if (!url.contains(QLatin1String("{z}")) || !url.contains(QLatin1String("{x}"))) {
            if (error != nullptr) {
                *error = QStringLiteral("%1 uses a tile address the map cannot read.").arg(entry.name);
            }
            return std::nullopt;
        }
        layer.service = ServiceInfo{QStringLiteral("xyz"), url, QString(), std::clamp(entry.maxZoom, 1, 24)};
        return layer;
    }
    const QUrl url(entry.templateUrl);
    if (!url.isValid() || url.host().isEmpty()) {
        if (error != nullptr) {
            *error = QStringLiteral("%1 has no usable service address.").arg(entry.name);
        }
        return std::nullopt;
    }
    QString layers;
    for (const auto& [key, value] : QUrlQuery(url).queryItems(QUrl::FullyDecoded)) {
        if (key.compare(QLatin1String("layers"), Qt::CaseInsensitive) == 0) {
            layers = value;
        }
    }
    if (layers.isEmpty()) {
        if (error != nullptr) {
            *error = QStringLiteral("%1 does not name a WMS layer.").arg(entry.name);
        }
        return std::nullopt;
    }
    QUrl base = url;
    base.setQuery(QString());
    layer.service = ServiceInfo{QStringLiteral("wms"), base.toString(), layers, std::clamp(entry.maxZoom, 1, 22)};
    return layer;
}

ImageryCatalog::ImageryCatalog(QWidget* parent) : QDialog(parent) {
    setWindowTitle(QStringLiteral("Imagery Catalog"));
    resize(760, 560);
    auto* column = new QVBoxLayout(this);
    auto* filters = new QHBoxLayout;
    search_ = new QLineEdit;
    search_->setPlaceholderText(QStringLiteral("Search by name, place or description"));
    search_->setClearButtonEnabled(true);
    filters->addWidget(search_, 1);
    type_ = new QComboBox;
    type_->addItem(QStringLiteral("All services"), QString());
    type_->addItem(QStringLiteral("Tile services"), QStringLiteral("tms"));
    type_->addItem(QStringLiteral("WMS"), QStringLiteral("wms"));
    filters->addWidget(type_);
    category_ = new QComboBox;
    category_->addItem(QStringLiteral("All categories"), QString());
    QSet<QString> seen;
    for (const CatalogEntry& e : imageryCatalog()) {
        seen.insert(e.category);
    }
    QStringList categories(seen.begin(), seen.end());
    std::sort(categories.begin(), categories.end(),
              [](const QString& a, const QString& b) { return categoryLabel(a) < categoryLabel(b); });
    for (const QString& c : categories) {
        category_->addItem(categoryLabel(c), c.isEmpty() ? QStringLiteral("-") : c);
    }
    filters->addWidget(category_);
    column->addLayout(filters);

    list_ = new QTreeWidget;
    list_->setRootIsDecorated(false);
    list_->setUniformRowHeights(true);
    list_->setAlternatingRowColors(true);
    list_->setHeaderLabels({QStringLiteral("Name"), QStringLiteral("Service"), QStringLiteral("Category"),
                            QStringLiteral("Zoom")});
    list_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    list_->header()->setStretchLastSection(false);
    for (int c = 1; c < 4; ++c) {
        list_->header()->setSectionResizeMode(c, QHeaderView::ResizeToContents);
    }
    column->addWidget(list_, 1);

    auto* bottom = new QHBoxLayout;
    count_ = new QLabel;
    count_->setProperty("role", "hint");
    bottom->addWidget(count_, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    QPushButton* add = buttons->addButton(QStringLiteral("Add to Map"), QDialogButtonBox::AcceptRole);
    add->setIcon(icons::icon(QStringLiteral("add")));
    add->setDefault(true);
    bottom->addWidget(buttons);
    column->addLayout(bottom);

    connect(buttons, &QDialogButtonBox::rejected, this, &QDialog::reject);
    connect(add, &QPushButton::clicked, this, &ImageryCatalog::addCurrent);
    connect(list_, &QTreeWidget::itemDoubleClicked, this, &ImageryCatalog::addCurrent);
    connect(search_, &QLineEdit::textChanged, this, &ImageryCatalog::refill);
    connect(type_, &QComboBox::currentIndexChanged, this, &ImageryCatalog::refill);
    connect(category_, &QComboBox::currentIndexChanged, this, &ImageryCatalog::refill);
    refill();
}

void ImageryCatalog::refill() {
    list_->clear();
    const QString needle = search_->text().trimmed();
    const QString type = type_->currentData().toString();
    const QString category = category_->currentData().toString();
    const auto& entries = imageryCatalog();
    int matches = 0;
    QList<QTreeWidgetItem*> items;
    for (std::size_t i = 0; i < entries.size(); ++i) {
        const CatalogEntry& e = entries[i];
        if (!type.isEmpty() && e.type != type) {
            continue;
        }
        if (!category.isEmpty() && e.category != (category == QLatin1String("-") ? QString() : category)) {
            continue;
        }
        if (!needle.isEmpty() && !e.name.contains(needle, Qt::CaseInsensitive) &&
            !e.description.contains(needle, Qt::CaseInsensitive) && !e.id.contains(needle, Qt::CaseInsensitive)) {
            continue;
        }
        ++matches;
        if (items.size() >= kShown) {
            continue;
        }
        auto* item = new QTreeWidgetItem({e.name, e.type == QLatin1String("tms") ? QStringLiteral("Tiles") : QStringLiteral("WMS"),
                                          categoryLabel(e.category),
                                          QStringLiteral("%1–%2").arg(e.minZoom).arg(e.maxZoom)});
        item->setData(0, Qt::UserRole, static_cast<qulonglong>(i));
        item->setToolTip(0, e.description.isEmpty() ? e.name : e.name + QStringLiteral("\n\n") + e.description);
        if (e.best) {
            item->setIcon(0, icons::icon(QStringLiteral("star")));
        }
        items << item;
    }
    list_->addTopLevelItems(items);
    if (!items.isEmpty()) {
        list_->setCurrentItem(items.front());
    }
    count_->setText(matches > kShown ? QStringLiteral("%1 sources match; the first %2 are listed. Narrow the search to see the rest.")
                                           .arg(matches)
                                           .arg(kShown)
                                     : QStringLiteral("%1 of %2 sources").arg(matches).arg(entries.size()));
}

void ImageryCatalog::addCurrent() {
    QTreeWidgetItem* item = list_->currentItem();
    if (item == nullptr || !onAdd) {
        return;
    }
    const auto index = item->data(0, Qt::UserRole).toULongLong();
    const auto& entries = imageryCatalog();
    if (index < entries.size()) {
        onAdd(entries[index]);
    }
}

}
