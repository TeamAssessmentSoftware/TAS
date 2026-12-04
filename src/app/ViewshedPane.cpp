#include "Icons.h"
#include "ViewshedPane.h"

#include <QAction>
#include <QCheckBox>
#include <QComboBox>
#include <QGridLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include <initializer_list>
#include <utility>

#include "PanelKit.h"
#include "Theme.h"

namespace sa::app {
namespace {

QComboBox* choices(std::initializer_list<std::pair<QString, double>> options) {
    auto* box = new QComboBox;
    for (const auto& [text, value] : options) {
        box->addItem(text, value);
    }
    return box;
}

void choose(QComboBox* box, double value) {
    const int i = box->findData(value);
    box->setCurrentIndex(i < 0 ? 0 : i);
}

QWidget* inset(QWidget* w) {
    auto* box = new QWidget;
    auto* line = new QVBoxLayout(box);
    line->setContentsMargins(14, 0, 14, 0);
    line->addWidget(w);
    return box;
}

}  // namespace

ViewshedPane::ViewshedPane(QAction* pick, QAction* clear, QWidget* parent) : QWidget(parent) {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 14);
    column->setSpacing(0);

    column->addWidget(kit::sectionHeading(QStringLiteral("Observer")));
    column->addWidget(inset(kit::hint(QStringLiteral(
        "What can be seen from a point: ground in the observer's line of sight is shaded green."))));
    column->addSpacing(10);
    auto* place = new QPushButton(QStringLiteral("Place Observer on the Map"));
    place->setProperty("role", "primary");
    place->setCursor(Qt::PointingHandCursor);
    place->setToolTip(pick->toolTip());
    connect(place, &QPushButton::clicked, pick, &QAction::trigger);
    column->addWidget(inset(place));

    column->addWidget(kit::sectionHeading(QStringLiteral("Parameters")));
    radius_ = choices({{QStringLiteral("2 km"), 2000.0},
                       {QStringLiteral("4 km"), 4000.0},
                       {QStringLiteral("8 km"), 8000.0},
                       {QStringLiteral("16 km"), 16000.0}});
    eye_ = choices({{QStringLiteral("Ground (0 m)"), 0.0},
                    {QStringLiteral("Person (2 m)"), 2.0},
                    {QStringLiteral("Vehicle / mast (10 m)"), 10.0},
                    {QStringLiteral("Tower (30 m)"), 30.0}});
    target_ = choices({{QStringLiteral("Ground (0 m)"), 0.0},
                       {QStringLiteral("Person (2 m)"), 2.0},
                       {QStringLiteral("Antenna (10 m)"), 10.0}});
    radio_ = new QCheckBox(QStringLiteral("Radio line of sight (4/3 earth)"));
    radio_->setIcon(icons::icon(QStringLiteral("cell_tower")));
    auto* form = new QWidget;
    auto* rows = new QGridLayout(form);
    rows->setContentsMargins(14, 0, 14, 0);
    rows->setHorizontalSpacing(12);
    rows->setVerticalSpacing(8);
    rows->setColumnStretch(1, 1);
    rows->addWidget(kit::caption(QStringLiteral("Radius")), 0, 0);
    rows->addWidget(radius_, 0, 1);
    rows->addWidget(kit::caption(QStringLiteral("Observer height")), 1, 0);
    rows->addWidget(eye_, 1, 1);
    rows->addWidget(kit::caption(QStringLiteral("Target height")), 2, 0);
    rows->addWidget(target_, 2, 1);
    rows->addWidget(radio_, 3, 0, 1, 2);
    column->addWidget(form);
    for (QComboBox* box : {radius_, eye_, target_}) {
        connect(box, &QComboBox::currentIndexChanged, this, &ViewshedPane::emitSettings);
    }
    connect(radio_, &QCheckBox::toggled, this, &ViewshedPane::emitSettings);

    column->addWidget(kit::sectionHeading(QStringLiteral("Result")));
    summary_ = kit::value();
    column->addWidget(inset(summary_));
    column->addSpacing(10);
    auto* remove = new QPushButton(QStringLiteral("Clear Viewshed"));
    remove->setCursor(Qt::PointingHandCursor);
    connect(remove, &QPushButton::clicked, clear, &QAction::trigger);
    column->addWidget(inset(remove));
    column->addStretch(1);

    setSummary(QString());
}

void ViewshedPane::setSettings(const GlobeView::ViewshedSettings& settings) {
    quiet_ = true;
    choose(radius_, settings.radiusM);
    choose(eye_, settings.observerM);
    choose(target_, settings.targetM);
    radio_->setChecked(settings.radio);
    quiet_ = false;
}

void ViewshedPane::setSummary(const QString& text) {
    summary_->setText(text.isEmpty() ? QStringLiteral("No viewshed on the map.") : text);
    summary_->setProperty("role", text.isEmpty() ? "hint" : "value");
    summary_->setFont(text.isEmpty() ? theme::ui(12) : theme::mono(12));
    summary_->style()->unpolish(summary_);
    summary_->style()->polish(summary_);
}

void ViewshedPane::emitSettings() {
    if (quiet_) {
        return;
    }
    GlobeView::ViewshedSettings next;
    next.radiusM = radius_->currentData().toDouble();
    next.observerM = eye_->currentData().toDouble();
    next.targetM = target_->currentData().toDouble();
    next.radio = radio_->isChecked();
    emit settingsChanged(next);
}

}  // namespace sa::app
