#include "ItemPane.h"

#include <QDateTime>
#include <QComboBox>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QImageReader>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QStandardItemModel>
#include <QUrl>
#include <QVBoxLayout>

#include <map>

#include "ColourButton.h"
#include "GisDocument.h"
#include "MapItems.h"
#include "MarkerSymbols.h"
#include "Icons.h"
#include "PanelKit.h"
#include "TacticalMarkers.h"
#include "Theme.h"
#include "sa/geo/Measure.h"
#include "sa/gis/Analysis.h"
#include "ExternalLinks.h"

namespace sa::app {
namespace {

const std::map<QString, QStringList>& choices() {
    static const std::map<QString, QStringList> table{
        {QStringLiteral("resource"),
         {QStringLiteral("Ground"), QStringLiteral("Air"), QStringLiteral("K9"), QStringLiteral("Mounted"),
          QStringLiteral("Watercraft"), QStringLiteral("ATV/UTV"), QStringLiteral("Equestrian"), QStringLiteral("Drone")}},
        {QStringLiteral("priority"),
         {QStringLiteral("Low"), QStringLiteral("Medium"), QStringLiteral("High"), QStringLiteral("Immediate")}},
        {QStringLiteral("status"),
         {QStringLiteral("Draft"), QStringLiteral("Prepared"), QStringLiteral("In Progress"), QStringLiteral("Completed")}},
        {QStringLiteral("podterrain"), {QStringLiteral("Low"), QStringLiteral("Medium"), QStringLiteral("High")}},
        {QStringLiteral("podveg"), {QStringLiteral("Low"), QStringLiteral("Medium"), QStringLiteral("High")}},
        {QStringLiteral("podresp"), {QStringLiteral("Low"), QStringLiteral("Medium"), QStringLiteral("High")}},
    };
    return table;
}

QString label(const QString& field) {
    static const std::map<QString, QString> names{
        {QStringLiteral("name"), QStringLiteral("Name")},
        {QStringLiteral("description"), QStringLiteral("Notes")},
        {QStringLiteral("colour"), QStringLiteral("Color")},
        {QStringLiteral("created"), QStringLiteral("Created")},
        {QStringLiteral("teamsize"), QStringLiteral("Team size")},
        {QStringLiteral("freq1"), QStringLiteral("Primary freq.")},
        {QStringLiteral("freq2"), QStringLiteral("Secondary freq.")},
        {QStringLiteral("prevefforts"), QStringLiteral("Previous efforts")},
        {QStringLiteral("podterrain"), QStringLiteral("POD terrain")},
        {QStringLiteral("podveg"), QStringLiteral("POD vegetation")},
        {QStringLiteral("podresp"), QStringLiteral("POD responsive")},
        {QStringLiteral("preparedby"), QStringLiteral("Prepared by")},
        {QStringLiteral("opperiod"), QStringLiteral("Search period")},
        {QStringLiteral("foundby"), QStringLiteral("Found by")},
    };
    const auto it = names.find(field.toLower());
    if (it != names.end()) {
        return it->second;
    }
    QString out = field;
    out.replace(QLatin1Char('_'), QLatin1Char(' '));
    if (!out.isEmpty()) {
        out[0] = out[0].toUpper();
    }
    return out;
}

}

ItemPane::ItemPane(GisDocument* document, QWidget* parent) : QWidget(parent), document_(document) {
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* body = new QWidget;
    auto* column = new QVBoxLayout(body);
    column->setContentsMargins(0, 0, 0, 12);
    column->setSpacing(0);
    scroll->setWidget(body);
    outer->addWidget(scroll);
    title_ = new QLabel;
    title_->setFont(theme::ui(12, QFont::DemiBold));
    title_->setContentsMargins(14, 12, 14, 0);
    title_->setWordWrap(true);
    column->addWidget(title_);
    detail_ = kit::hint(QString());
    detail_->setContentsMargins(14, 2, 14, 6);
    column->addWidget(detail_);
    empty_ = kit::hint(QStringLiteral("Select one feature, or draw one, to see and edit its properties."));
    empty_->setContentsMargins(14, 12, 14, 0);
    column->addWidget(empty_);
    photo_ = new QLabel;
    photo_->setAlignment(Qt::AlignCenter);
    photo_->setContentsMargins(14, 6, 14, 6);
    photo_->hide();
    column->addWidget(photo_);
    formHost_ = new QWidget;
    column->addWidget(formHost_);
    actions_ = new QWidget;
    auto* row = new QHBoxLayout(actions_);
    row->setContentsMargins(14, 12, 14, 0);
    auto* zoom = new QPushButton(icons::icon(QStringLiteral("zoom_out_map")), QStringLiteral("Zoom To"));
    auto* vertices = new QPushButton(icons::icon(QStringLiteral("edit")), QStringLiteral("Vertices"));
    auto* remove = new QPushButton(icons::icon(QStringLiteral("delete")), QStringLiteral("Delete"));
    row->addWidget(zoom);
    row->addWidget(vertices);
    row->addStretch(1);
    row->addWidget(remove);
    column->addWidget(actions_);
    column->addStretch(1);

    connect(zoom, &QPushButton::clicked, this, [this] {
        if (onZoom) {
            onZoom(layer_, feature_);
        }
    });
    connect(vertices, &QPushButton::clicked, this, [this] {
        if (onEditVertices) {
            onEditVertices();
        }
    });
    connect(remove, &QPushButton::clicked, this, [this] {
        GisLayer* l = layer();
        if (l == nullptr || feature_ >= l->data.features.size()) {
            return;
        }
        if (QMessageBox::question(this, QStringLiteral("Delete"), QStringLiteral("Delete this feature?")) != QMessageBox::Yes) {
            return;
        }
        l->data.features.erase(l->data.features.begin() + static_cast<std::ptrdiff_t>(feature_));
        l->selection.clear();
        emit document_->selectionChanged(l->id);
        document_->touch(l->id);
        layer_ = 0;
        rebuild();
    });
    connect(document_, &GisDocument::selectionChanged, this, [this] {
        if (isVisible()) {
            follow();
        }
    });
    connect(document_, &GisDocument::layerChanged, this, [this](std::uint64_t id) {
        if (id == layer_ && !writing_) {
            rebuild();
        }
    });
    connect(document_, &GisDocument::layersChanged, this, [this] {
        if (layer() == nullptr) {
            layer_ = 0;
            rebuild();
        }
    });
    rebuild();
}

GisLayer* ItemPane::layer() const { return document_->layer(layer_); }

void ItemPane::showFeature(std::uint64_t layer, std::size_t feature) {
    layer_ = layer;
    feature_ = feature;
    rebuild();
}

void ItemPane::follow() {
    GisLayer* chosen = nullptr;
    if (GisLayer* active = document_->layer(document_->active()); active != nullptr && active->selection.size() == 1) {
        chosen = active;
    }
    for (GisLayer* l : document_->topFirst()) {
        if (chosen == nullptr && l->selection.size() == 1 && !l->isRaster()) {
            chosen = l;
        }
    }
    if (chosen == nullptr) {
        layer_ = 0;
        rebuild();
        return;
    }
    showFeature(chosen->id, chosen->selection.front());
}

void ItemPane::setValue(std::size_t field, const QString& text) {
    GisLayer* l = layer();
    if (l == nullptr || feature_ >= l->data.features.size() || field >= l->data.fields.size()) {
        return;
    }
    gis::Feature& f = l->data.features[feature_];
    f.values.resize(l->data.fields.size());
    const gis::FieldType type = l->data.fields[field].type;
    const QString t = text.trimmed();
    if (t.isEmpty()) {
        f.values[field] = gis::Value{};
    } else if (type == gis::FieldType::Integer) {
        f.values[field] = static_cast<std::int64_t>(t.toLongLong());
    } else if (type == gis::FieldType::Real) {
        f.values[field] = t.toDouble();
    } else if (type == gis::FieldType::Boolean) {
        f.values[field] = t.compare(QLatin1String("true"), Qt::CaseInsensitive) == 0 || t == QLatin1String("1");
    } else {
        f.values[field] = t.toStdString();
    }
    writing_ = true;
    document_->touch(l->id);
    writing_ = false;
}

void ItemPane::rebuild() {
    delete formHost_->layout();
    for (QWidget* w : formHost_->findChildren<QWidget*>(Qt::FindDirectChildrenOnly)) {
        w->deleteLater();
    }
    GisLayer* l = layer();
    const bool has = l != nullptr && !l->isRaster() && feature_ < l->data.features.size();
    empty_->setVisible(!has);
    actions_->setVisible(has);
    title_->setVisible(has);
    detail_->setVisible(has);
    photo_->hide();
    if (!has) {
        return;
    }
    const gis::Feature& f = l->data.features[feature_];
    const int nameField = l->data.fieldIndex("name");
    QString name = nameField >= 0 && static_cast<std::size_t>(nameField) < f.values.size()
                       ? QString::fromStdString(gis::toText(f.values[static_cast<std::size_t>(nameField)]))
                       : QString();
    title_->setText(name.isEmpty() ? QStringLiteral("Feature %1").arg(f.id) : name);
    QString measure;
    switch (l->data.geomType) {
        case gis::GeomType::Line:
            measure = QString::fromStdString(geo::formatDistance(gis::lengthM(f.geometry), metric));
            break;
        case gis::GeomType::Polygon:
            measure = QStringLiteral("%1  ·  perimeter %2")
                          .arg(QString::fromStdString(geo::formatArea(gis::areaSqM(f.geometry), metric)),
                               QString::fromStdString(geo::formatDistance(gis::perimeterM(f.geometry), metric)));
            break;
        case gis::GeomType::Point:
            if (const auto c = gis::labelPoint(f.geometry)) {
                measure = QStringLiteral("%1, %2").arg(c->lat, 0, 'f', 6).arg(c->lon, 0, 'f', 6);
            }
            break;
        case gis::GeomType::None:
            break;
    }
    detail_->setText(QStringLiteral("%1  ·  %2").arg(l->name, measure));

    form_ = new QFormLayout(formHost_);
    form_->setContentsMargins(14, 8, 14, 0);
    form_->setHorizontalSpacing(12);
    form_->setVerticalSpacing(8);
    for (std::size_t i = 0; i < l->data.fields.size(); ++i) {
        const QString fieldName = QString::fromStdString(l->data.fields[i].name);
        const QString key = fieldName.toLower();
        if (key == QLatin1String("sync_id")) {
            continue;
        }
        const gis::Value v = i < f.values.size() ? f.values[i] : gis::Value{};
        const QString text = gis::isNull(v) ? QString() : QString::fromStdString(gis::toText(v));
        QWidget* editor = nullptr;
        if (key == QLatin1String("symbol") && tactical::isSymbol(text)) {
            auto* box = new QComboBox;
            box->setIconSize(QSize(22, 22));
            for (const tactical::Affiliation a : tactical::kAll) {
                box->addItem(tactical::icon(a, 22), tactical::label(a), static_cast<int>(a));
            }
            box->setCurrentIndex(std::max(0, box->findData(static_cast<int>(tactical::affiliationOf(text).value_or(tactical::Affiliation::Unknown)))));
            const int colourField = l->data.fieldIndex("colour");
            connect(box, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, i, box, colourField](int index) {
                const auto a = static_cast<tactical::Affiliation>(box->itemData(index).toInt());
                if (colourField >= 0) {
                    setValue(static_cast<std::size_t>(colourField), tactical::colour(a).name(QColor::HexRgb));
                }
                setValue(i, tactical::symbolId(a));
            });
            form_->addRow(kit::caption(QStringLiteral("Type")), box);
            continue;
        }
        if (key == QLatin1String("colour") && l->data.fieldIndex("symbol") >= 0 &&
            tactical::isSymbol(QString::fromStdString(gis::toText(
                static_cast<std::size_t>(l->data.fieldIndex("symbol")) < f.values.size()
                    ? f.values[static_cast<std::size_t>(l->data.fieldIndex("symbol"))]
                    : gis::Value{})))) {
            continue;
        }
        if (key == QLatin1String("symbol") && l->data.geomType == gis::GeomType::Point && mapitems::isItemsLayer(*l)) {
            const int colourField = l->data.fieldIndex("colour");
            const QColor tint = parseColour(colourField >= 0 && static_cast<std::size_t>(colourField) < f.values.size()
                                                ? QString::fromStdString(gis::toText(f.values[static_cast<std::size_t>(colourField)]))
                                                : QString(),
                                            QColor(0xEF, 0x44, 0x44));
            auto* box = new QComboBox;
            box->setIconSize(QSize(22, 22));
            auto* model = qobject_cast<QStandardItemModel*>(box->model());
            for (const markersymbols::Category& category : markersymbols::categories()) {
                box->addItem(category.label);
                if (model != nullptr) {
                    QStandardItem* header = model->item(box->count() - 1);
                    header->setFlags(header->flags() & ~(Qt::ItemIsSelectable | Qt::ItemIsEnabled));
                    QFont bold = header->font();
                    bold.setBold(true);
                    header->setFont(bold);
                }
                for (const markersymbols::Symbol& symbol : category.symbols) {
                    box->addItem(markersymbols::icon(symbol.id, tint), symbol.label, symbol.id);
                }
            }
            const QString current = markersymbols::known(text) ? text : QString::fromLatin1(markersymbols::kDefault);
            box->setCurrentIndex(std::max(0, box->findData(current)));
            connect(box, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this, i, box](int index) {
                const QString id = box->itemData(index).toString();
                if (!id.isEmpty()) {
                    setValue(i, id);
                }
            });
            editor = box;
        } else if (key == QLatin1String("colour")) {
            auto* button = new ColourButton(false);
            button->setColour(parseColour(text, theme::kAccent));
            button->onChanged = [this, i, button] { setValue(i, colourName(button->colour())); };
            editor = button;
        } else if (key == QLatin1String("description") || key == QLatin1String("instructions") ||
                   key == QLatin1String("prevefforts")) {
            auto* edit = new QPlainTextEdit(text);
            edit->setFixedHeight(72);
            edit->setStyleSheet(QStringLiteral("QPlainTextEdit { background: %1; color: %2; border: 1px solid %3; border-radius: 0px; }")
                                    .arg(theme::kBgRow.name(), theme::kText.name(), theme::kBorder.name()));
            connect(edit, &QPlainTextEdit::textChanged, this, [this, i, edit] { setValue(i, edit->toPlainText()); });
            editor = edit;
        } else if (key == QLatin1String("created")) {
            const QDateTime when = QDateTime::fromString(text, Qt::ISODate);
            editor = kit::value(when.isValid() ? when.toLocalTime().toString(QStringLiteral("d MMM yyyy HH:mm")) : text);
        } else if (key == QLatin1String("photo")) {
            QImageReader reader(text);
            reader.setAutoTransform(true);
            const QSize size = reader.size();
            if (size.isValid()) {
                reader.setScaledSize(size.scaled(300, 220, Qt::KeepAspectRatio));
                photo_->setPixmap(QPixmap::fromImage(reader.read()));
                photo_->show();
            }
            auto* open = new QPushButton(icons::icon(QStringLiteral("image")), QFileInfo(text).fileName());
            connect(open, &QPushButton::clicked, this, [text] { openExternal(QUrl::fromLocalFile(text)); });
            editor = open;
        } else if (choices().count(key) != 0 || key == QLatin1String("opperiod") || key == QLatin1String("assignment")) {
            auto* box = new QComboBox;
            box->setEditable(key != QLatin1String("opperiod") && key != QLatin1String("assignment"));
            box->addItem(QString());
            QStringList options;
            if (key == QLatin1String("opperiod")) {
                for (const GisDocument::SearchPeriod& p : document_->searchPeriods()) {
                    options << p.name;
                }
            } else if (key == QLatin1String("assignment")) {
                for (const GisLayer* other : document_->topFirst()) {
                    if (!other->name.startsWith(QLatin1String("Assignments"))) {
                        continue;
                    }
                    const int nf = other->data.fieldIndex("name");
                    for (const gis::Feature& a : other->data.features) {
                        if (nf >= 0 && static_cast<std::size_t>(nf) < a.values.size()) {
                            options << QString::fromStdString(gis::toText(a.values[static_cast<std::size_t>(nf)]));
                        }
                    }
                }
            } else {
                options = choices().at(key);
            }
            box->addItems(options);
            box->setCurrentText(text);
            connect(box, &QComboBox::currentTextChanged, this, [this, i, key, l](const QString& t) {
                setValue(i, t);
                if (key == QLatin1String("opperiod")) {
                    if (const auto c = document_->periodColour(t)) {
                        const int colourField = l->data.fieldIndex("colour");
                        if (colourField >= 0) {
                            setValue(static_cast<std::size_t>(colourField), colourName(*c));
                            rebuild();
                        }
                    }
                }
            });
            editor = box;
        } else {
            auto* line = new QLineEdit(text);
            connect(line, &QLineEdit::editingFinished, this, [this, i, line] { setValue(i, line->text()); });
            if (key == QLatin1String("name")) {
                connect(line, &QLineEdit::textEdited, this, [this](const QString& t) { title_->setText(t); });
            }
            editor = line;
        }
        form_->addRow(kit::caption(label(fieldName)), editor);
    }
}

}
