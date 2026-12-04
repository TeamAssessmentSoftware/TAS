#include "GeoprocessingPane.h"

#include <QCheckBox>
#include <QCoreApplication>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QElapsedTimer>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QSpinBox>
#include <QStackedWidget>
#include <QThreadPool>
#include <QToolButton>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <memory>

#include "GisDocument.h"
#include "Icons.h"
#include "PanelKit.h"
#include "Theme.h"

namespace sa::app {
namespace {

constexpr int kToolRole = Qt::UserRole + 1;

bool accepts(const ToolParam& p, gis::GeomType t) {
    return p.accepts.empty() || std::find(p.accepts.begin(), p.accepts.end(), t) != p.accepts.end();
}

}

GeoprocessingPane::GeoprocessingPane(GisDocument* document, QWidget* parent) : QWidget(parent), document_(document) {
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(0, 0, 0, 0);
    stack_ = new QStackedWidget;
    outer->addWidget(stack_);

    auto* listPage = new QWidget;
    auto* listColumn = new QVBoxLayout(listPage);
    listColumn->setContentsMargins(10, 10, 10, 10);
    listColumn->setSpacing(8);
    search_ = new QLineEdit;
    search_->setPlaceholderText(QStringLiteral("Find a tool"));
    search_->setClearButtonEnabled(true);
    search_->addAction(icons::icon(QStringLiteral("search"), theme::kTextDim, theme::kTextDim, theme::kTextDim),
                       QLineEdit::LeadingPosition);
    listColumn->addWidget(search_);
    list_ = new QTreeWidget;
    list_->setHeaderHidden(true);
    list_->setRootIsDecorated(false);
    list_->setIndentation(8);
    list_->setIconSize(QSize(theme::kIcon, theme::kIcon));
    list_->setFont(theme::ui(12));
    listColumn->addWidget(list_, 1);
    stack_->addWidget(listPage);

    auto* toolPage = new QWidget;
    auto* toolColumn = new QVBoxLayout(toolPage);
    toolColumn->setContentsMargins(0, 0, 0, 0);
    toolColumn->setSpacing(0);
    auto* back = new QToolButton;
    back->setProperty("role", "barTool");
    back->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    back->setIcon(icons::icon(QStringLiteral("chevron_left")));
    back->setText(QStringLiteral("All tools"));
    back->setFont(theme::ui(12));
    back->setCursor(Qt::PointingHandCursor);
    auto* backRow = new QHBoxLayout;
    backRow->setContentsMargins(8, 8, 8, 0);
    backRow->addWidget(back);
    backRow->addStretch(1);
    toolColumn->addLayout(backRow);
    title_ = new QLabel;
    title_->setFont(theme::ui(12, QFont::DemiBold));
    title_->setContentsMargins(14, 6, 14, 2);
    toolColumn->addWidget(title_);
    description_ = kit::hint(QString());
    description_->setContentsMargins(14, 0, 14, 8);
    toolColumn->addWidget(description_);
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    formHost_ = new QWidget;
    scroll->setWidget(formHost_);
    toolColumn->addWidget(scroll, 1);
    auto* runRow = new QHBoxLayout;
    runRow->setContentsMargins(14, 8, 14, 6);
    status_ = kit::caption(QString());
    status_->setWordWrap(true);
    runRow->addWidget(status_, 1);
    run_ = new QPushButton(QStringLiteral("Run"));
    run_->setProperty("role", "primary");
    run_->setIcon(icons::icon(QStringLiteral("check"), theme::kAccentInk, theme::kAccentInk, theme::kAccentInk));
    run_->setCursor(Qt::PointingHandCursor);
    runRow->addWidget(run_);
    toolColumn->addLayout(runRow);
    report_ = new QPlainTextEdit;
    report_->setReadOnly(true);
    report_->setFont(theme::mono(11));
    report_->setMaximumHeight(120);
    report_->hide();
    toolColumn->addWidget(report_);
    stack_->addWidget(toolPage);

    connect(search_, &QLineEdit::textChanged, this, &GeoprocessingPane::fillList);
    connect(list_, &QTreeWidget::itemClicked, this, [this](QTreeWidgetItem* item) {
        const QString id = item->data(0, kToolRole).toString();
        if (!id.isEmpty()) {
            openTool(id);
        }
    });
    connect(search_, &QLineEdit::returnPressed, this, [this] {
        for (int g = 0; g < list_->topLevelItemCount(); ++g) {
            QTreeWidgetItem* group = list_->topLevelItem(g);
            if (group->childCount() > 0) {
                openTool(group->child(0)->data(0, kToolRole).toString());
                return;
            }
        }
    });
    connect(back, &QToolButton::clicked, this, &GeoprocessingPane::showList);
    connect(run_, &QPushButton::clicked, this, &GeoprocessingPane::run);
    connect(document_, &GisDocument::layersChanged, this, &GeoprocessingPane::refreshLayers);
    fillList(QString());
}

void GeoprocessingPane::showList() {
    stack_->setCurrentIndex(0);
    search_->setFocus();
}

void GeoprocessingPane::fillList(const QString& filter) {
    list_->clear();
    std::map<QString, QTreeWidgetItem*> groups;
    const QStringList order{QStringLiteral("Overlay"), QStringLiteral("Geometry"), QStringLiteral("Create"),
                            QStringLiteral("Terrain"), QStringLiteral("Density"), QStringLiteral("Selection")};
    for (const QString& g : order) {
        auto* item = new QTreeWidgetItem(list_, QStringList{g});
        item->setFlags(Qt::ItemIsEnabled);
        item->setFont(0, theme::ui(13, QFont::DemiBold));
        item->setForeground(0, theme::kText);
        item->setBackground(0, theme::kBgTitle);
        groups[g] = item;
    }
    for (const ToolSpec& t : toolRegistry()) {
        if (!filter.isEmpty() && !t.name.contains(filter, Qt::CaseInsensitive) &&
            !t.description.contains(filter, Qt::CaseInsensitive) && !t.group.contains(filter, Qt::CaseInsensitive)) {
            continue;
        }
        QTreeWidgetItem* parent = groups[t.group];
        auto* item = new QTreeWidgetItem(parent, QStringList{t.name});
        item->setIcon(0, icons::icon(t.icon));
        item->setData(0, kToolRole, t.id);
        item->setToolTip(0, t.description);
    }
    for (auto& [name, item] : groups) {
        item->setHidden(item->childCount() == 0);
        item->setExpanded(true);
    }
}

void GeoprocessingPane::openTool(const QString& id) {
    const ToolSpec* tool = findTool(id);
    if (tool == nullptr) {
        return;
    }
    tool_ = tool;
    buildForm(*tool);
    stack_->setCurrentIndex(1);
}

void GeoprocessingPane::buildForm(const ToolSpec& tool) {
    title_->setText(tool.name);
    description_->setText(tool.description + (tool.usesElevation ? QStringLiteral("  Heights come from the terrain the globe stands on.") : QString()));
    status_->clear();
    report_->clear();
    report_->hide();
    editors_.clear();
    delete formHost_->layout();
    for (QWidget* w : formHost_->findChildren<QWidget*>(Qt::FindDirectChildrenOnly)) {
        w->deleteLater();
    }
    form_ = new QFormLayout(formHost_);
    form_->setContentsMargins(14, 4, 14, 8);
    form_->setHorizontalSpacing(12);
    form_->setVerticalSpacing(10);
    form_->setRowWrapPolicy(QFormLayout::WrapLongRows);
    for (const ToolParam& p : tool.params) {
        QWidget* editor = nullptr;
        switch (p.kind) {
            case ParamKind::Layer: {
                auto* box = new QComboBox;
                editor = box;
                connect(box, &QComboBox::currentIndexChanged, this, [this, key = p.key] { refreshFields(key); });
                break;
            }
            case ParamKind::Field:
                editor = new QComboBox;
                break;
            case ParamKind::Number: {
                auto* spin = new QDoubleSpinBox;
                spin->setRange(p.min, p.max);
                spin->setDecimals(p.decimals);
                spin->setValue(p.value);
                spin->setSuffix(p.suffix);
                spin->setAccelerated(true);
                editor = spin;
                break;
            }
            case ParamKind::Integer: {
                auto* spin = new QSpinBox;
                spin->setRange(static_cast<int>(p.min), static_cast<int>(p.max));
                spin->setValue(static_cast<int>(p.value));
                editor = spin;
                break;
            }
            case ParamKind::Choice: {
                auto* box = new QComboBox;
                box->addItems(p.choices);
                box->setCurrentIndex(static_cast<int>(p.value));
                editor = box;
                break;
            }
            case ParamKind::Bool: {
                auto* check = new QCheckBox(p.label);
                check->setIcon(icons::icon(QStringLiteral("tune")));
                check->setChecked(p.flag);
                editor = check;
                break;
            }
            case ParamKind::Text: {
                auto* line = new QLineEdit(p.text);
                line->setPlaceholderText(p.help);
                editor = line;
                break;
            }
            case ParamKind::Point: {
                auto* holder = new QWidget;
                auto* h = new QHBoxLayout(holder);
                h->setContentsMargins(0, 0, 0, 0);
                h->setSpacing(4);
                auto* line = new QLineEdit;
                line->setObjectName(QStringLiteral("value"));
                line->setPlaceholderText(QStringLiteral("lat, lon · UTM · MGRS"));
                line->setFont(theme::mono(12));
                auto* pick = new QToolButton;
                pick->setProperty("role", "barTool");
                pick->setIcon(icons::icon(QStringLiteral("my_location")));
                pick->setToolTip(QStringLiteral("Pick the point on the map"));
                pick->setCursor(Qt::PointingHandCursor);
                connect(pick, &QToolButton::clicked, this, [this, line, label = p.label] {
                    if (pickPoint) {
                        QPointer<QLineEdit> target(line);
                        pickPoint(QStringLiteral("%1: click the map").arg(label), [target](const gis::Coord& c) {
                            if (target) {
                                target->setText(QStringLiteral("%1, %2").arg(c.lat, 0, 'f', 6).arg(c.lon, 0, 'f', 6));
                            }
                        });
                    }
                });
                h->addWidget(line, 1);
                h->addWidget(pick);
                editor = holder;
                break;
            }
        }
        editor->setToolTip(p.help);
        editors_[p.key] = editor;
        if (p.kind == ParamKind::Bool) {
            form_->addRow(editor);
        } else {
            form_->addRow(kit::caption(p.label), editor);
        }
    }
    refreshLayers();
}

void GeoprocessingPane::refreshLayers() {
    if (tool_ == nullptr) {
        return;
    }
    for (const ToolParam& p : tool_->params) {
        if (p.kind != ParamKind::Layer) {
            continue;
        }
        auto* box = qobject_cast<QComboBox*>(editors_[p.key]);
        if (box == nullptr) {
            continue;
        }
        const auto current = box->currentData().toULongLong();
        const QSignalBlocker block(box);
        box->clear();
        if (p.optional) {
            box->addItem(p.noneText.isEmpty() ? QStringLiteral("(none)") : p.noneText, QVariant::fromValue<qulonglong>(0));
        }
        for (const GisLayer* l : document_->topFirst()) {
            if (l->isRaster() || !accepts(p, l->data.geomType)) {
                continue;
            }
            QString label = l->name;
            if (!l->selection.empty()) {
                label += QStringLiteral("  (%1 selected)").arg(l->selection.size());
            }
            box->addItem(icons::icon(geometryIcon(l->data.geomType)), label, QVariant::fromValue<qulonglong>(l->id));
        }
        int index = box->findData(QVariant::fromValue<qulonglong>(current));
        if (index < 0 && !p.optional) {
            index = box->findData(QVariant::fromValue<qulonglong>(document_->active()));
        }
        box->setCurrentIndex(std::max(index, 0));
    }
    for (const ToolParam& p : tool_->params) {
        if (p.kind == ParamKind::Layer) {
            refreshFields(p.key);
        }
    }
    bool ready = true;
    for (const ToolParam& p : tool_->params) {
        if (p.kind == ParamKind::Layer && !p.optional) {
            auto* box = qobject_cast<QComboBox*>(editors_[p.key]);
            ready = ready && box != nullptr && box->count() > 0;
        }
    }
    run_->setEnabled(ready && !running_);
    if (!ready) {
        status_->setText(QStringLiteral("Add a layer of the kind this tool needs first."));
    }
}

void GeoprocessingPane::refreshFields(const QString& layerKey) {
    if (tool_ == nullptr) {
        return;
    }
    auto* layerBox = qobject_cast<QComboBox*>(editors_[layerKey]);
    const GisLayer* l = layerBox != nullptr ? document_->layer(layerBox->currentData().toULongLong()) : nullptr;
    for (const ToolParam& p : tool_->params) {
        if (p.kind != ParamKind::Field || p.fieldOf != layerKey) {
            continue;
        }
        auto* box = qobject_cast<QComboBox*>(editors_[p.key]);
        if (box == nullptr) {
            continue;
        }
        const QString current = box->currentText();
        box->clear();
        if (p.optional) {
            box->addItem(QStringLiteral("(none)"), QString());
        }
        if (l != nullptr) {
            for (const gis::Field& f : l->data.fields) {
                if (p.numericField && f.type != gis::FieldType::Integer && f.type != gis::FieldType::Real) {
                    continue;
                }
                const QString name = QString::fromStdString(f.name);
                box->addItem(name, name);
            }
        }
        const int index = box->findText(current);
        box->setCurrentIndex(std::max(index, 0));
    }
}

void GeoprocessingPane::run() {
    if (tool_ == nullptr || running_) {
        return;
    }
    auto input = std::make_shared<ToolInput>();
    auto copies = std::make_shared<std::vector<std::unique_ptr<gis::FeatureSet>>>();
    for (const ToolParam& p : tool_->params) {
        QWidget* editor = editors_[p.key];
        switch (p.kind) {
            case ParamKind::Layer: {
                const auto id = qobject_cast<QComboBox*>(editor)->currentData().toULongLong();
                const GisLayer* l = document_->layer(id);
                if (l == nullptr) {
                    if (!p.optional) {
                        status_->setText(QStringLiteral("Choose the %1.").arg(p.label.toLower()));
                        return;
                    }
                    break;
                }
                copies->push_back(std::make_unique<gis::FeatureSet>(l->data));
                input->layers[p.key] = copies->back().get();
                input->layerIds[p.key] = l->id;
                input->selections[p.key] = l->selection;
                break;
            }
            case ParamKind::Field: {
                const QString name = qobject_cast<QComboBox*>(editor)->currentData().toString();
                if (name.isEmpty() && !p.optional) {
                    status_->setText(QStringLiteral("Choose the %1.").arg(p.label.toLower()));
                    return;
                }
                input->values[p.key] = name;
                break;
            }
            case ParamKind::Number:
                input->values[p.key] = qobject_cast<QDoubleSpinBox*>(editor)->value();
                break;
            case ParamKind::Integer:
                input->values[p.key] = qobject_cast<QSpinBox*>(editor)->value();
                break;
            case ParamKind::Choice:
                input->values[p.key] = qobject_cast<QComboBox*>(editor)->currentIndex();
                break;
            case ParamKind::Bool:
                input->values[p.key] = qobject_cast<QCheckBox*>(editor)->isChecked();
                break;
            case ParamKind::Text:
                input->values[p.key] = qobject_cast<QLineEdit*>(editor)->text();
                break;
            case ParamKind::Point:
                input->values[p.key] = editor->findChild<QLineEdit*>(QStringLiteral("value"))->text();
                break;
        }
    }
    if (viewBounds) {
        input->view = viewBounds();
    }
    input->engine = engine;
    input->metric = metric;
    running_ = true;
    run_->setEnabled(false);
    status_->setText(QStringLiteral("Running %1…").arg(tool_->name));
    const ToolSpec* tool = tool_;
    QPointer<GeoprocessingPane> self(this);
    QThreadPool::globalInstance()->start([self, tool, input, copies] {
        QElapsedTimer clock;
        clock.start();
        ToolOutput out;
        try {
            out = tool->run(*input);
        } catch (const std::exception& e) {
            out.error = QString::fromUtf8(e.what());
        }
        out.selectionLayers = input->layerIds;
        const qint64 ms = clock.elapsed();
        QMetaObject::invokeMethod(
            QCoreApplication::instance(),
            [self, tool, out = std::move(out), ms]() mutable {
                if (!self) {
                    return;
                }
                self->running_ = false;
                self->run_->setEnabled(true);
                if (!out.error.isEmpty()) {
                    self->status_->setText(QStringLiteral("<span style='color:%1'>%2</span>")
                                               .arg(theme::kDanger.name(), out.error.toHtmlEscaped()));
                    return;
                }
                std::size_t features = 0;
                for (const gis::FeatureSet& s : out.layers) {
                    features += s.features.size();
                }
                QString done = QStringLiteral("Done in %1 s").arg(static_cast<double>(ms) / 1000.0, 0, 'f', 1);
                if (!out.layers.empty()) {
                    done += QStringLiteral("  ·  %1 features").arg(features);
                }
                self->status_->setText(done);
                if (!out.report.trimmed().isEmpty()) {
                    self->report_->setPlainText(out.report.trimmed());
                    self->report_->show();
                }
                if (self->onDone) {
                    self->onDone(*tool, std::move(out));
                }
            },
            Qt::QueuedConnection);
    });
}

}
