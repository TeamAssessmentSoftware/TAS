#include "Icons.h"
#include "SymbologyPane.h"

#include <QCheckBox>
#include <QColorDialog>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPushButton>
#include <QScrollArea>
#include <QSlider>
#include <QSpinBox>
#include <QVBoxLayout>

#include "ColourButton.h"
#include "GisDocument.h"
#include "GisMap.h"
#include "PanelKit.h"
#include "Theme.h"
#include "sa/gis/Analysis.h"

namespace sa::app {


namespace {

QWidget* row(QFormLayout* form, const QString& label, QWidget* field) {
    auto* caption = kit::caption(label);
    form->addRow(caption, field);
    return field;
}

}

SymbologyPane::SymbologyPane(GisDocument* document, GisMap* map, QWidget* parent)
    : QWidget(parent), document_(document), map_(map) {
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

    title_ = kit::value();
    title_->setFont(theme::ui(12, QFont::DemiBold));
    title_->setContentsMargins(14, 12, 14, 0);
    column->addWidget(title_);

    column->addWidget(kit::sectionHeading(QStringLiteral("Symbology")));
    auto* formBox = new QWidget;
    auto* form = new QFormLayout(formBox);
    form->setContentsMargins(14, 0, 14, 0);
    form->setHorizontalSpacing(12);
    form->setVerticalSpacing(8);
    form->setLabelAlignment(Qt::AlignLeft | Qt::AlignVCenter);
    renderer_ = new QComboBox;
    renderer_->addItem(QStringLiteral("Single symbol"), static_cast<int>(RendererKind::Single));
    renderer_->addItem(QStringLiteral("Unique values"), static_cast<int>(RendererKind::Categories));
    renderer_->addItem(QStringLiteral("Graduated colors"), static_cast<int>(RendererKind::Graduated));
    renderer_->addItem(QStringLiteral("Color from a field"), static_cast<int>(RendererKind::FieldColour));
    row(form, QStringLiteral("Draw with"), renderer_);
    field_ = new QComboBox;
    fieldRow_ = row(form, QStringLiteral("Field"), field_);
    fill_ = new ColourButton(true);
    fillRow_ = row(form, QStringLiteral("Fill"), fill_);
    fillAlpha_ = new QSlider(Qt::Horizontal);
    fillAlpha_->setRange(0, 255);
    row(form, QStringLiteral("Fill opacity"), fillAlpha_);
    stroke_ = new ColourButton(true);
    row(form, QStringLiteral("Outline"), stroke_);
    width_ = new QDoubleSpinBox;
    width_->setRange(0.0, 20.0);
    width_->setSingleStep(0.5);
    width_->setSuffix(QStringLiteral(" px"));
    row(form, QStringLiteral("Width"), width_);
    size_ = new QDoubleSpinBox;
    size_->setRange(4.0, 64.0);
    size_->setSingleStep(1.0);
    size_->setSuffix(QStringLiteral(" px"));
    sizeRow_ = row(form, QStringLiteral("Size"), size_);
    shape_ = new QComboBox;
    for (const auto& [name, shape] : std::initializer_list<std::pair<const char*, PointShape>>{
             {"Circle", PointShape::Circle}, {"Square", PointShape::Square}, {"Triangle", PointShape::Triangle},
             {"Diamond", PointShape::Diamond}, {"Star", PointShape::Star}, {"Pin", PointShape::Pin},
             {"Cross", PointShape::Cross}}) {
        shape_->addItem(QIcon(QPixmap::fromImage(GisMap::shapeImage(shape, theme::kAccent, Qt::white, 14, 2.0))),
                        QString::fromLatin1(name), static_cast<int>(shape));
    }
    shapeRow_ = row(form, QStringLiteral("Shape"), shape_);
    ramp_ = new QComboBox;
    {
        QImage strip(48, 12, QImage::Format_RGB32);
        for (int x = 0; x < 48; ++x) {
            const gis::Rgb c = gis::categoryColour(static_cast<std::size_t>(x / 6));
            for (int y = 0; y < 12; ++y) {
                strip.setPixelColor(x, y, QColor(c.r, c.g, c.b));
            }
        }
        ramp_->addItem(QIcon(QPixmap::fromImage(strip)), QStringLiteral("Categorical"));
    }
    for (const std::string& name : gis::rampNames()) {
        const std::vector<gis::Rgb> colours = gis::ramp(name, 24);
        QImage strip(48, 12, QImage::Format_RGB32);
        for (int x = 0; x < 48; ++x) {
            const gis::Rgb& c = colours[static_cast<std::size_t>(x / 2)];
            for (int y = 0; y < 12; ++y) {
                strip.setPixelColor(x, y, QColor(c.r, c.g, c.b));
            }
        }
        ramp_->addItem(QIcon(QPixmap::fromImage(strip)), QString::fromStdString(name));
    }
    ramp_->setIconSize(QSize(48, 12));
    rampRow_ = row(form, QStringLiteral("Colors"), ramp_);
    column->addWidget(formBox);

    classOptions_ = new QWidget;
    auto* classForm = new QFormLayout(classOptions_);
    classForm->setContentsMargins(14, 8, 14, 0);
    classForm->setHorizontalSpacing(12);
    classForm->setVerticalSpacing(8);
    method_ = new QComboBox;
    method_->addItem(QStringLiteral("Natural breaks (Jenks)"), static_cast<int>(gis::ClassMethod::NaturalBreaks));
    method_->addItem(QStringLiteral("Quantile"), static_cast<int>(gis::ClassMethod::Quantile));
    method_->addItem(QStringLiteral("Equal interval"), static_cast<int>(gis::ClassMethod::EqualInterval));
    method_->addItem(QStringLiteral("Standard deviation"), static_cast<int>(gis::ClassMethod::StandardDeviation));
    row(classForm, QStringLiteral("Method"), method_);
    classes_ = new QSpinBox;
    classes_->setRange(2, 12);
    row(classForm, QStringLiteral("Classes"), classes_);
    column->addWidget(classOptions_);

    auto* legendBox = new QWidget;
    legend_ = new QVBoxLayout(legendBox);
    legend_->setContentsMargins(14, 8, 14, 0);
    legend_->setSpacing(3);
    column->addWidget(legendBox);

    column->addWidget(kit::sectionHeading(QStringLiteral("Labels")));
    auto* labelBox = new QWidget;
    auto* labelForm = new QFormLayout(labelBox);
    labelForm->setContentsMargins(14, 0, 14, 0);
    labelForm->setHorizontalSpacing(12);
    labelForm->setVerticalSpacing(8);
    labelField_ = new QComboBox;
    row(labelForm, QStringLiteral("Label with"), labelField_);
    labelSize_ = new QSpinBox;
    labelSize_->setRange(8, 36);
    labelSize_->setSuffix(QStringLiteral(" px"));
    row(labelForm, QStringLiteral("Size"), labelSize_);
    labelColour_ = new ColourButton(false);
    row(labelForm, QStringLiteral("Color"), labelColour_);
    labelHalo_ = new QCheckBox(QStringLiteral("Dark halo"));
    labelHalo_->setIcon(icons::icon(QStringLiteral("contrast")));
    row(labelForm, QString(), labelHalo_);
    column->addWidget(labelBox);

    column->addWidget(kit::sectionHeading(QStringLiteral("Display")));
    auto* displayBox = new QWidget;
    auto* displayForm = new QFormLayout(displayBox);
    displayForm->setContentsMargins(14, 0, 14, 0);
    opacity_ = new QSlider(Qt::Horizontal);
    opacity_->setRange(0, 100);
    row(displayForm, QStringLiteral("Layer opacity"), opacity_);
    column->addWidget(displayBox);
    column->addStretch(1);

    const auto changed = [this] { apply(false); };
    connect(renderer_, &QComboBox::currentIndexChanged, this, [this] { apply(true); });
    connect(field_, &QComboBox::currentIndexChanged, this, [this] { apply(true); });
    connect(ramp_, &QComboBox::currentIndexChanged, this, [this] { apply(true); });
    connect(method_, &QComboBox::currentIndexChanged, this, [this] { apply(true); });
    connect(classes_, &QSpinBox::valueChanged, this, [this] { apply(true); });
    fill_->onChanged = changed;
    stroke_->onChanged = changed;
    labelColour_->onChanged = changed;
    connect(fillAlpha_, &QSlider::sliderReleased, this, changed);
    connect(width_, &QDoubleSpinBox::valueChanged, this, changed);
    connect(size_, &QDoubleSpinBox::valueChanged, this, changed);
    connect(shape_, &QComboBox::currentIndexChanged, this, changed);
    connect(labelField_, &QComboBox::currentIndexChanged, this, changed);
    connect(labelSize_, &QSpinBox::valueChanged, this, changed);
    connect(labelHalo_, &QCheckBox::toggled, this, changed);
    connect(opacity_, &QSlider::valueChanged, this, [this](int v) {
        if (!loading_ && layer_ != 0) {
            document_->setOpacity(layer_, v / 100.0);
        }
    });
    connect(document_, &GisDocument::activeChanged, this, [this](std::uint64_t id) {
        if (isVisible() && id != 0) {
            showLayer(id);
        }
    });
    connect(document_, &GisDocument::layersChanged, this, [this] {
        if (document_->layer(layer_) == nullptr) {
            layer_ = 0;
            load();
        }
    });
}

void SymbologyPane::showLayer(std::uint64_t id) {
    layer_ = id;
    load();
}

void SymbologyPane::load() {
    loading_ = true;
    const GisLayer* l = document_->layer(layer_);
    setEnabled(l != nullptr && !l->isRaster());
    title_->setText(l != nullptr ? l->name : QStringLiteral("Choose a layer in Contents"));
    if (l == nullptr || l->isRaster()) {
        loading_ = false;
        rebuildLegend();
        return;
    }
    const LayerStyle& s = l->style;
    renderer_->setCurrentIndex(renderer_->findData(static_cast<int>(s.renderer)));
    field_->clear();
    labelField_->clear();
    labelField_->addItem(QStringLiteral("(no labels)"), QString());
    for (const gis::Field& f : l->data.fields) {
        const QString name = QString::fromStdString(f.name);
        field_->addItem(name, name);
        labelField_->addItem(name, name);
    }
    field_->setCurrentIndex(std::max(field_->findData(s.field), 0));
    labelField_->setCurrentIndex(std::max(labelField_->findData(s.labelField), 0));
    fill_->setColour(QColor(s.symbol.fill.red(), s.symbol.fill.green(), s.symbol.fill.blue()));
    fillAlpha_->setValue(s.symbol.fill.alpha());
    stroke_->setColour(s.symbol.stroke);
    width_->setValue(s.symbol.width);
    size_->setValue(s.symbol.size);
    shape_->setCurrentIndex(shape_->findData(static_cast<int>(s.symbol.shape)));
    ramp_->setCurrentIndex(std::max(ramp_->findText(s.ramp), 0));
    method_->setCurrentIndex(std::max(method_->findData(static_cast<int>(s.method)), 0));
    classes_->setValue(s.classes);
    labelSize_->setValue(s.labelSize);
    labelColour_->setColour(s.labelColour);
    labelHalo_->setChecked(s.labelHalo);
    opacity_->setValue(static_cast<int>(std::lround(l->opacity * 100.0)));
    loading_ = false;
    refreshVisibility();
    rebuildLegend();
}

void SymbologyPane::refreshVisibility() {
    const GisLayer* l = document_->layer(layer_);
    if (l == nullptr) {
        return;
    }
    const auto kind = static_cast<RendererKind>(renderer_->currentData().toInt());
    const bool points = l->data.geomType == gis::GeomType::Point;
    const bool lines = l->data.geomType == gis::GeomType::Line;
    const auto setRowVisible = [](QWidget* field, bool on) {
        field->setVisible(on);
        if (auto* form = qobject_cast<QFormLayout*>(field->parentWidget()->layout())) {
            if (QWidget* label = form->labelForField(field)) {
                label->setVisible(on);
            }
        }
    };
    setRowVisible(fieldRow_, kind != RendererKind::Single);
    setRowVisible(fillRow_, !lines && kind == RendererKind::Single);
    setRowVisible(fillAlpha_, l->data.geomType == gis::GeomType::Polygon);
    setRowVisible(sizeRow_, points);
    setRowVisible(shapeRow_, points);
    setRowVisible(width_, !points);
    setRowVisible(rampRow_, kind == RendererKind::Categories || kind == RendererKind::Graduated);
    classOptions_->setVisible(kind == RendererKind::Graduated);
}

void SymbologyPane::apply(bool reclassify) {
    if (loading_) {
        return;
    }
    GisLayer* l = document_->layer(layer_);
    if (l == nullptr) {
        return;
    }
    LayerStyle& s = l->style;
    const auto kind = static_cast<RendererKind>(renderer_->currentData().toInt());
    const QString field = field_->currentData().toString();
    const QString ramp = ramp_->currentText();
    const auto method = static_cast<gis::ClassMethod>(method_->currentData().toInt());
    const bool changedClassing = s.renderer != kind || s.field != field || s.ramp != ramp || s.method != method ||
                                 s.classes != classes_->value();
    s.renderer = kind;
    s.field = field;
    s.ramp = ramp;
    s.method = method;
    s.classes = classes_->value();
    QColor fill = fill_->colour();
    fill.setAlpha(fillAlpha_->value());
    s.symbol.fill = fill;
    s.symbol.stroke = stroke_->colour();
    s.symbol.width = width_->value();
    s.symbol.size = size_->value();
    s.symbol.shape = static_cast<PointShape>(shape_->currentData().toInt());
    s.labelField = labelField_->currentData().toString();
    s.labelSize = labelSize_->value();
    s.labelColour = labelColour_->colour();
    s.labelHalo = labelHalo_->isChecked();
    if (reclassify || changedClassing) {
        app::reclassify(*l);
    }
    refreshVisibility();
    document_->touchStyle(l->id);
    rebuildLegend();
}

void SymbologyPane::rebuildLegend() {
    while (QLayoutItem* item = legend_->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->deleteLater();
        }
        delete item;
    }
    const GisLayer* l = document_->layer(layer_);
    if (l == nullptr || l->isRaster() || l->style.renderer == RendererKind::Single) {
        return;
    }
    const std::vector<LegendEntry> entries = map_->legend(*l);
    int shown = 0;
    for (const LegendEntry& e : entries) {
        if (++shown > 40) {
            legend_->addWidget(kit::hint(QStringLiteral("… and %1 more").arg(entries.size() - 40)));
            break;
        }
        auto* line = new QWidget;
        auto* h = new QHBoxLayout(line);
        h->setContentsMargins(0, 0, 0, 0);
        h->setSpacing(8);
        Symbol sym = l->style.symbol;
        sym.fill = e.fill;
        sym.stroke = e.stroke;
        auto* chip = new QLabel;
        chip->setPixmap(QPixmap::fromImage(GisMap::symbolImage(sym, l->data.geomType, 16)));
        chip->setFixedSize(16, 16);
        h->addWidget(chip);
        auto* text = new QLabel(e.label);
        text->setFont(theme::ui(12));
        h->addWidget(text, 1);
        legend_->addWidget(line);
    }
}

}
