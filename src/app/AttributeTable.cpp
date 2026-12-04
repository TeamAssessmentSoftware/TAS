#include "AttributeTable.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QInputDialog>
#include <QItemSelectionModel>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMenu>
#include <QMessageBox>
#include <QSortFilterProxyModel>
#include <QTableView>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <set>

#include "GisDocument.h"
#include "Icons.h"
#include "Theme.h"
#include "sa/gis/Geoprocess.h"
#include "sa/js/Number.h"

namespace sa::app {
namespace {

QToolButton* barButton(const QString& icon, const QString& text, const QString& tip) {
    auto* b = new QToolButton;
    b->setProperty("role", "barTool");
    b->setToolButtonStyle(text.isEmpty() ? Qt::ToolButtonIconOnly : Qt::ToolButtonTextBesideIcon);
    b->setIcon(icons::icon(icon, theme::kIconInk, theme::kText, theme::kAccent));
    b->setIconSize(QSize(theme::kIcon, theme::kIcon));
    b->setText(text);
    b->setToolTip(tip);
    b->setFont(theme::ui(12));
    b->setFixedHeight(26);
    b->setFocusPolicy(Qt::TabFocus);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

gis::Value parseValue(const QString& text, gis::FieldType type) {
    const QString t = text.trimmed();
    if (t.isEmpty()) {
        return {};
    }
    switch (type) {
        case gis::FieldType::Integer: {
            bool ok = false;
            const qlonglong n = t.toLongLong(&ok);
            if (ok) {
                return static_cast<std::int64_t>(n);
            }
            const double d = js::numberFromString(t.toStdString());
            return std::isfinite(d) ? gis::Value(static_cast<std::int64_t>(std::llround(d))) : gis::Value{};
        }
        case gis::FieldType::Real: {
            const double d = js::numberFromString(t.toStdString());
            return std::isfinite(d) ? gis::Value(d) : gis::Value{};
        }
        case gis::FieldType::Boolean:
            return t.compare(QLatin1String("true"), Qt::CaseInsensitive) == 0 || t == QLatin1String("1") ||
                   t.compare(QLatin1String("yes"), Qt::CaseInsensitive) == 0;
        default:
            return t.toStdString();
    }
}

}

AttributeModel::AttributeModel(GisDocument* document, QObject* parent) : QAbstractTableModel(parent), document_(document) {}

GisLayer* AttributeModel::layer() const { return document_->layer(layer_); }

void AttributeModel::setLayer(std::uint64_t id) {
    beginResetModel();
    layer_ = id;
    filtered_ = false;
    rows_.clear();
    if (GisLayer* l = layer()) {
        rows_.resize(l->data.features.size());
        for (std::size_t i = 0; i < rows_.size(); ++i) {
            rows_[i] = i;
        }
    }
    endResetModel();
}

void AttributeModel::setRows(std::vector<std::size_t> rows) {
    beginResetModel();
    rows_ = std::move(rows);
    filtered_ = true;
    endResetModel();
}

void AttributeModel::showAll() { setLayer(layer_); }

void AttributeModel::reset() {
    if (!filtered_) {
        setLayer(layer_);
        return;
    }
    beginResetModel();
    if (GisLayer* l = layer()) {
        rows_.erase(std::remove_if(rows_.begin(), rows_.end(), [l](std::size_t i) { return i >= l->data.features.size(); }),
                    rows_.end());
    } else {
        rows_.clear();
    }
    endResetModel();
}

std::size_t AttributeModel::featureAt(int row) const {
    return row >= 0 && static_cast<std::size_t>(row) < rows_.size() ? rows_[static_cast<std::size_t>(row)] : static_cast<std::size_t>(-1);
}

int AttributeModel::rowOf(std::size_t feature) const {
    const auto it = std::find(rows_.begin(), rows_.end(), feature);
    return it == rows_.end() ? -1 : static_cast<int>(it - rows_.begin());
}

int AttributeModel::rowCount(const QModelIndex& parent) const {
    return parent.isValid() ? 0 : static_cast<int>(rows_.size());
}

int AttributeModel::columnCount(const QModelIndex& parent) const {
    const GisLayer* l = layer();
    return parent.isValid() || l == nullptr ? 0 : static_cast<int>(l->data.fields.size()) + 1;
}

QVariant AttributeModel::data(const QModelIndex& index, int role) const {
    const GisLayer* l = layer();
    if (l == nullptr || !index.isValid()) {
        return {};
    }
    const std::size_t f = featureAt(index.row());
    if (f >= l->data.features.size()) {
        return {};
    }
    const gis::Feature& feature = l->data.features[f];
    if (index.column() == 0) {
        if (role == Qt::DisplayRole || role == Qt::UserRole) {
            return static_cast<qlonglong>(feature.id);
        }
        if (role == Qt::ForegroundRole) {
            return theme::kTextMuted;
        }
        return {};
    }
    const auto field = static_cast<std::size_t>(index.column() - 1);
    const gis::Value v = field < feature.values.size() ? feature.values[field] : gis::Value{};
    switch (role) {
        case Qt::DisplayRole:
        case Qt::EditRole: {
            if (gis::isNull(v)) {
                return role == Qt::DisplayRole ? QVariant(QStringLiteral("<null>")) : QVariant(QString());
            }
            return QString::fromStdString(gis::toText(v));
        }
        case Qt::UserRole: {
            if (const auto n = gis::toNumber(v); n && !std::holds_alternative<std::string>(v)) {
                return *n;
            }
            return QString::fromStdString(gis::toText(v));
        }
        case Qt::ForegroundRole:
            return gis::isNull(v) ? QVariant(theme::kTextMuted) : QVariant();
        case Qt::TextAlignmentRole:
            if (std::holds_alternative<double>(v) || std::holds_alternative<std::int64_t>(v)) {
                return QVariant(Qt::AlignRight | Qt::AlignVCenter);
            }
            return QVariant(Qt::AlignLeft | Qt::AlignVCenter);
        default:
            return {};
    }
}

QVariant AttributeModel::headerData(int section, Qt::Orientation orientation, int role) const {
    const GisLayer* l = layer();
    if (l == nullptr || orientation != Qt::Horizontal) {
        return {};
    }
    if (role == Qt::DisplayRole) {
        if (section == 0) {
            return QStringLiteral("FID");
        }
        return QString::fromStdString(l->data.fields[static_cast<std::size_t>(section - 1)].name);
    }
    if (role == Qt::ToolTipRole && section > 0) {
        const gis::Field& f = l->data.fields[static_cast<std::size_t>(section - 1)];
        return QStringLiteral("%1  ·  %2").arg(QString::fromStdString(f.name), QString::fromLatin1(gis::fieldTypeName(f.type)));
    }
    return {};
}

Qt::ItemFlags AttributeModel::flags(const QModelIndex& index) const {
    Qt::ItemFlags f = QAbstractTableModel::flags(index);
    if (index.column() > 0) {
        f |= Qt::ItemIsEditable;
    }
    return f;
}

bool AttributeModel::setData(const QModelIndex& index, const QVariant& value, int role) {
    GisLayer* l = layer();
    if (l == nullptr || role != Qt::EditRole || index.column() <= 0) {
        return false;
    }
    const std::size_t f = featureAt(index.row());
    if (f >= l->data.features.size()) {
        return false;
    }
    const auto field = static_cast<std::size_t>(index.column() - 1);
    gis::Feature& feature = l->data.features[f];
    feature.values.resize(l->data.fields.size());
    feature.values[field] = parseValue(value.toString(), l->data.fields[field].type);
    emit dataChanged(index, index);
    document_->touch(layer_);
    return true;
}

AttributeTable::AttributeTable(GisDocument* document, QWidget* parent) : QWidget(parent), document_(document) {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);

    auto* bar = new QWidget;
    bar->setObjectName(QStringLiteral("Ribbon"));
    bar->setAttribute(Qt::WA_StyledBackground);
    auto* row = new QHBoxLayout(bar);
    row->setContentsMargins(8, 4, 8, 4);
    row->setSpacing(4);
    layers_ = new QComboBox;
    layers_->setMinimumWidth(200);
    layers_->setToolTip(QStringLiteral("The layer whose attributes are shown"));
    row->addWidget(layers_);
    count_ = new QLabel;
    count_->setFont(theme::mono(11));
    count_->setProperty("role", "caption");
    row->addWidget(count_);
    row->addSpacing(8);
    filter_ = new QLineEdit;
    filter_->setPlaceholderText(QStringLiteral("Filter:  population > 1000 AND name LIKE 'A%'"));
    filter_->setClearButtonEnabled(true);
    filter_->setFont(theme::mono(11));
    filter_->setToolTip(QStringLiteral("An OGR SQL WHERE clause; Enter applies it, clearing it shows every row"));
    row->addWidget(filter_, 1);
    selectedOnly_ = barButton(QStringLiteral("filter_alt"), QStringLiteral("Selected"), QStringLiteral("Show only the selected rows"));
    selectedOnly_->setCheckable(true);
    row->addWidget(selectedOnly_);
    auto* selectAll = barButton(QStringLiteral("select_all"), QString(), QStringLiteral("Select every row shown"));
    auto* switchSel = barButton(QStringLiteral("swap_vert"), QString(), QStringLiteral("Switch the selection"));
    auto* clear = barButton(QStringLiteral("deselect"), QString(), QStringLiteral("Clear the selection"));
    auto* zoom = barButton(QStringLiteral("zoom_out_map"), QStringLiteral("Zoom To"), QStringLiteral("Zoom to the selected features, or all of them"));
    auto* stats = barButton(QStringLiteral("query_stats"), QStringLiteral("Statistics"), QStringLiteral("Summarize a field"));
    auto* field = barButton(QStringLiteral("add"), QStringLiteral("Field"), QStringLiteral("Add a field"));
    auto* calc = barButton(QStringLiteral("calculate"), QStringLiteral("Calculate"), QStringLiteral("Calculate a field's values"));
    delete_ = barButton(QStringLiteral("delete"), QString(), QStringLiteral("Delete the selected features"));
    auto* exportButton = barButton(QStringLiteral("upload_file"), QStringLiteral("Export"), QStringLiteral("Export the layer to a file"));
    for (QToolButton* b : {selectAll, switchSel, clear, zoom, stats, field, calc, delete_, exportButton}) {
        row->addWidget(b);
    }
    column->addWidget(bar);

    model_ = new AttributeModel(document_, this);
    proxy_ = new QSortFilterProxyModel(this);
    proxy_->setSourceModel(model_);
    proxy_->setSortRole(Qt::UserRole);
    view_ = new QTableView;
    view_->setModel(proxy_);
    view_->setSortingEnabled(true);
    view_->sortByColumn(0, Qt::AscendingOrder);
    view_->setSelectionBehavior(QAbstractItemView::SelectRows);
    view_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    view_->setEditTriggers(QAbstractItemView::DoubleClicked | QAbstractItemView::EditKeyPressed);
    view_->verticalHeader()->setVisible(false);
    view_->verticalHeader()->setDefaultSectionSize(24);
    view_->horizontalHeader()->setHighlightSections(false);
    view_->horizontalHeader()->setDefaultSectionSize(120);
    view_->horizontalHeader()->setStretchLastSection(true);
    view_->setFont(theme::ui(12));
    view_->setAlternatingRowColors(true);
    view_->setWordWrap(false);
    view_->setStyleSheet(QStringLiteral(
        "QTableView { background: %1; alternate-background-color: %2; gridline-color: %3; border: none; "
        "selection-background-color: %4; selection-color: %5; }"
        "QHeaderView::section { background: %6; color: %7; border: none; border-right: 1px solid %3; "
        "border-bottom: 1px solid %3; padding: 4px 6px; }")
                             .arg(theme::kBgPanel.name(), QColor(0x2C, 0x2C, 0x2F).name(), theme::kBorder.name(),
                                  theme::kAccentWash.name(), theme::kText.name(),
                                  theme::kBgTitle.name(), theme::kText.name()));
    column->addWidget(view_, 1);

    connect(layers_, &QComboBox::currentIndexChanged, this, [this] {
        const auto id = layers_->currentData().toULongLong();
        if (id != model_->layerId()) {
            model_->setLayer(id);
            filter_->clear();
            selectedOnly_->setChecked(false);
            view_->resizeColumnsToContents();
            pullSelection();
            refreshCount();
        }
    });
    connect(document_, &GisDocument::layersChanged, this, &AttributeTable::refreshLayers);
    connect(document_, &GisDocument::layerChanged, this, [this](std::uint64_t id) {
        if (id == model_->layerId() && !syncing_) {
            model_->reset();
            pullSelection();
            refreshCount();
        }
    });
    connect(document_, &GisDocument::selectionChanged, this, [this](std::uint64_t id) {
        if (id == model_->layerId() && !syncing_) {
            if (selectedOnly_->isChecked()) {
                GisLayer* l = document_->layer(id);
                model_->setRows(l != nullptr ? l->selection : std::vector<std::size_t>{});
            }
            pullSelection();
            refreshCount();
        }
    });
    connect(view_->selectionModel(), &QItemSelectionModel::selectionChanged, this, [this] {
        if (!syncing_) {
            pushSelection();
        }
    });
    connect(filter_, &QLineEdit::returnPressed, this, &AttributeTable::applyFilter);
    connect(filter_, &QLineEdit::textChanged, this, [this](const QString& t) {
        if (t.isEmpty()) {
            applyFilter();
        }
    });
    connect(selectedOnly_, &QToolButton::toggled, this, [this](bool on) {
        GisLayer* l = document_->layer(model_->layerId());
        if (on && l != nullptr) {
            model_->setRows(l->selection);
        } else {
            model_->showAll();
        }
        pullSelection();
        refreshCount();
    });
    connect(selectAll, &QToolButton::clicked, this, [this] { view_->selectAll(); });
    connect(switchSel, &QToolButton::clicked, this, [this] {
        GisLayer* l = document_->layer(model_->layerId());
        if (l == nullptr) {
            return;
        }
        std::vector<std::size_t> flipped;
        for (std::size_t i = 0; i < l->data.features.size(); ++i) {
            if (!l->selected(i)) {
                flipped.push_back(i);
            }
        }
        document_->setSelection(l->id, flipped);
    });
    connect(clear, &QToolButton::clicked, this, [this] { document_->setSelection(model_->layerId(), {}); });
    connect(zoom, &QToolButton::clicked, this, [this] {
        GisLayer* l = document_->layer(model_->layerId());
        if (l != nullptr && onZoom) {
            onZoom(l->id, !l->selection.empty());
        }
    });
    connect(stats, &QToolButton::clicked, this, [this] {
        if (onStatistics && model_->layerId() != 0) {
            onStatistics(model_->layerId());
        }
    });
    connect(calc, &QToolButton::clicked, this, [this] {
        if (onCalculate && model_->layerId() != 0) {
            onCalculate(model_->layerId());
        }
    });
    connect(field, &QToolButton::clicked, this, &AttributeTable::addField);
    connect(delete_, &QToolButton::clicked, this, &AttributeTable::deleteSelected);
    connect(exportButton, &QToolButton::clicked, this, [this] {
        if (onExport && model_->layerId() != 0) {
            onExport(model_->layerId());
        }
    });
    refreshLayers();
}

void AttributeTable::showLayer(std::uint64_t id) {
    const int index = layers_->findData(QVariant::fromValue<qulonglong>(id));
    if (index >= 0) {
        layers_->setCurrentIndex(index);
    }
}

std::uint64_t AttributeTable::layerId() const { return model_->layerId(); }

void AttributeTable::refreshLayers() {
    const std::uint64_t current = model_->layerId();
    const QSignalBlocker block(layers_);
    layers_->clear();
    for (const GisLayer* l : document_->topFirst()) {
        if (l->isRaster()) {
            continue;
        }
        layers_->addItem(icons::icon(geometryIcon(l->data.geomType)), l->name, QVariant::fromValue<qulonglong>(l->id));
    }
    int index = layers_->findData(QVariant::fromValue<qulonglong>(current));
    if (index < 0 && layers_->count() > 0) {
        index = 0;
    }
    layers_->setCurrentIndex(index);
    const std::uint64_t now = index >= 0 ? layers_->itemData(index).toULongLong() : 0;
    if (now != current || document_->layer(current) == nullptr) {
        model_->setLayer(now);
        view_->resizeColumnsToContents();
    } else {
        model_->reset();
    }
    pullSelection();
    refreshCount();
}

void AttributeTable::refreshCount() {
    const GisLayer* l = document_->layer(model_->layerId());
    if (l == nullptr) {
        count_->setText(QString());
        delete_->setEnabled(false);
        return;
    }
    count_->setText(QStringLiteral("%1 of %2  ·  %3 selected")
                        .arg(QLocale().toString(model_->rowCount()),
                             QLocale().toString(static_cast<qulonglong>(l->data.features.size())),
                             QLocale().toString(static_cast<qulonglong>(l->selection.size()))));
    delete_->setEnabled(!l->selection.empty());
}

void AttributeTable::pullSelection() {
    const GisLayer* l = document_->layer(model_->layerId());
    syncing_ = true;
    QItemSelection selection;
    if (l != nullptr) {
        const int columns = model_->columnCount();
        for (std::size_t f : l->selection) {
            const int row = model_->rowOf(f);
            if (row >= 0) {
                selection.select(proxy_->mapFromSource(model_->index(row, 0)),
                                 proxy_->mapFromSource(model_->index(row, std::max(columns - 1, 0))));
            }
        }
    }
    view_->selectionModel()->select(selection, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    syncing_ = false;
}

void AttributeTable::pushSelection() {
    std::set<std::size_t> picked;
    for (const QModelIndex& index : view_->selectionModel()->selectedRows()) {
        picked.insert(model_->featureAt(proxy_->mapToSource(index).row()));
    }
    syncing_ = true;
    document_->setSelection(model_->layerId(), std::vector<std::size_t>(picked.begin(), picked.end()));
    syncing_ = false;
    refreshCount();
}

void AttributeTable::applyFilter() {
    GisLayer* l = document_->layer(model_->layerId());
    if (l == nullptr) {
        return;
    }
    const QString where = filter_->text().trimmed();
    if (where.isEmpty()) {
        selectedOnly_->setChecked(false);
        model_->showAll();
        pullSelection();
        refreshCount();
        return;
    }
    std::vector<std::size_t> rows;
    const gis::ToolResult r = gis::selectByAttribute(l->data, where.toStdString(), rows);
    if (!r.error.empty()) {
        filter_->setStyleSheet(QStringLiteral("border: 1px solid %1;").arg(theme::kDanger.name()));
        if (onMessage) {
            onMessage(QStringLiteral("Filter: %1").arg(QString::fromStdString(r.error)));
        }
        return;
    }
    filter_->setStyleSheet(QString());
    model_->setRows(std::move(rows));
    pullSelection();
    refreshCount();
}

void AttributeTable::addField() {
    GisLayer* l = document_->layer(model_->layerId());
    if (l == nullptr) {
        return;
    }
    bool ok = false;
    const QString name = QInputDialog::getText(this, QStringLiteral("Add Field"), QStringLiteral("Field name"),
                                               QLineEdit::Normal, QString(), &ok)
                             .trimmed();
    if (!ok || name.isEmpty()) {
        return;
    }
    const QStringList types{QStringLiteral("Text"), QStringLiteral("Integer"), QStringLiteral("Double"),
                            QStringLiteral("Boolean")};
    const QString type = QInputDialog::getItem(this, QStringLiteral("Add Field"), QStringLiteral("Type"), types, 0, false, &ok);
    if (!ok) {
        return;
    }
    gis::FieldType t = gis::FieldType::String;
    if (type == types[1]) {
        t = gis::FieldType::Integer;
    } else if (type == types[2]) {
        t = gis::FieldType::Real;
    } else if (type == types[3]) {
        t = gis::FieldType::Boolean;
    }
    if (l->data.fieldIndex(name.toStdString()) >= 0) {
        if (onMessage) {
            onMessage(QStringLiteral("The layer already has a field named %1.").arg(name));
        }
        return;
    }
    l->data.addField(name.toStdString(), t);
    model_->setLayer(l->id);
    document_->touch(l->id);
}

void AttributeTable::deleteSelected() {
    GisLayer* l = document_->layer(model_->layerId());
    if (l == nullptr || l->selection.empty()) {
        return;
    }
    if (!l->editable && QMessageBox::question(this, QStringLiteral("Delete Features"),
                                              QStringLiteral("Delete %1 features from %2? The file on disk is not changed.")
                                                  .arg(l->selection.size())
                                                  .arg(l->name)) != QMessageBox::Yes) {
        return;
    }
    std::vector<gis::Feature> kept;
    kept.reserve(l->data.features.size());
    for (std::size_t i = 0; i < l->data.features.size(); ++i) {
        if (!l->selected(i)) {
            kept.push_back(std::move(l->data.features[i]));
        }
    }
    l->data.features = std::move(kept);
    l->selection.clear();
    model_->setLayer(l->id);
    document_->touch(l->id);
    emit document_->selectionChanged(l->id);
}

}
