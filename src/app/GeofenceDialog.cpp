#include "GeofenceDialog.h"

#include <QCheckBox>
#include <QComboBox>
#include <QDoubleSpinBox>
#include <QFormLayout>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QToolButton>
#include <QVBoxLayout>

#include "EmergencyPane.h"
#include "Icons.h"
#include "Theme.h"

namespace sa::app {
namespace {

constexpr double kFoot = 0.3048;

}  // namespace

GeofenceDialog::GeofenceDialog(const tak::Geofence& fence, bool existing, int tracking, bool metric, QWidget* parent)
    : QDialog(parent, Qt::Dialog | Qt::FramelessWindowHint), fence_(fence), metric_(metric) {
    setObjectName(QStringLiteral("MapDialog"));
    setAttribute(Qt::WA_StyledBackground);
    setFixedWidth(500);
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 16);
    column->setSpacing(0);
    auto* head = new QWidget;
    auto* headRow = new QHBoxLayout(head);
    headRow->setContentsMargins(24, 14, 12, 0);
    auto* title = new QLabel(existing ? QStringLiteral("Edit Geo Fence") : QStringLiteral("Create Geo Fence"));
    title->setObjectName(QStringLiteral("MapDialogTitle"));
    title->setFont(theme::ui(20));
    headRow->addWidget(title, 1);
    auto* rule = new QFrame;
    rule->setObjectName(QStringLiteral("MapDialogRule"));
    rule->setFixedHeight(2);
    column->addWidget(head);
    column->addWidget(rule);

    auto* body = new QWidget;
    auto* form = new QFormLayout(body);
    form->setContentsMargins(36, 14, 36, 0);
    form->setHorizontalSpacing(10);
    form->setVerticalSpacing(12);
    form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    auto* name = new QLabel(QString::fromStdString(fence.name));
    form->addRow(QStringLiteral("Name"), name);
    enabled_ = new SlideSwitch(QStringLiteral("Tracking"));
    enabled_->setFixedSize(enabled_->sizeHint());
    enabled_->setChecked(fence.enabled);
    form->addRow(QStringLiteral("Enabled"), enabled_);
    trigger_ = new QComboBox;
    for (const tak::FenceTrigger t : {tak::FenceTrigger::Entry, tak::FenceTrigger::Exit, tak::FenceTrigger::Both}) {
        trigger_->addItem(QString::fromLatin1(tak::triggerLabel(t).data()), static_cast<int>(t));
    }
    trigger_->setCurrentIndex(static_cast<int>(fence.trigger));
    form->addRow(QStringLiteral("Trigger"), trigger_);
    monitor_ = new QComboBox;
    for (const tak::FenceMonitor m : {tak::FenceMonitor::TakUsers, tak::FenceMonitor::Friendly, tak::FenceMonitor::Hostile,
                                      tak::FenceMonitor::All}) {
        monitor_->addItem(QString::fromLatin1(tak::monitorLabel(m).data()), static_cast<int>(m));
    }
    monitor_->setCurrentIndex(std::max(0, monitor_->findData(static_cast<int>(fence.monitor))));
    form->addRow(QStringLiteral("Monitor"), monitor_);
    elevation_ = new QCheckBox(QStringLiteral("Specify elevation"));
    elevation_->setChecked(fence.elevationMonitored);
    form->addRow(QString(), elevation_);
    auto* range = new QHBoxLayout;
    min_ = new QDoubleSpinBox;
    max_ = new QDoubleSpinBox;
    for (QDoubleSpinBox* b : {min_, max_}) {
        b->setRange(-2000.0, 60000.0);
        b->setDecimals(0);
    }
    const double scale = metric ? 1.0 : 1.0 / kFoot;
    min_->setValue(fence.minElevationM * scale);
    max_->setValue(fence.elevationMonitored ? fence.maxElevationM * scale : (metric ? 3000.0 : 10000.0));
    range->addWidget(min_);
    range->addWidget(new QLabel(QStringLiteral("to")));
    range->addWidget(max_);
    range->addWidget(new QLabel(metric ? QStringLiteral("m MSL") : QStringLiteral("ft MSL")));
    form->addRow(QStringLiteral("Elevation"), range);
    const auto sync = [this] {
        min_->setEnabled(elevation_->isChecked());
        max_->setEnabled(elevation_->isChecked());
    };
    connect(elevation_, &QCheckBox::toggled, this, sync);
    sync();
    auto* line = new QFrame;
    line->setFixedHeight(2);
    line->setStyleSheet(QStringLiteral("background: #8B1A1A;"));
    form->addRow(line);
    form->addRow(QStringLiteral("Status"), new QLabel(QStringLiteral("# Tracking: %1").arg(tracking)));
    column->addWidget(body);

    auto* buttons = new QHBoxLayout;
    buttons->setContentsMargins(36, 16, 36, 0);
    buttons->setSpacing(6);
    auto* create = new QPushButton(existing ? QStringLiteral("Update") : QStringLiteral("Create"));
    auto* send = new QPushButton(QStringLiteral("Send"));
    auto* cancel = new QPushButton(QStringLiteral("Cancel"));
    send->setToolTip(QStringLiteral("Save the fence and share the shape with it to everyone connected"));
    for (QPushButton* b : {create, send, cancel}) {
        b->setObjectName(QStringLiteral("MapDialogButton"));
        b->setMinimumWidth(120);
        buttons->addWidget(b);
    }
    column->addLayout(buttons);
    connect(create, &QPushButton::clicked, this, [this] {
        result_ = Result::Create;
        accept();
    });
    connect(send, &QPushButton::clicked, this, [this] {
        result_ = Result::Send;
        accept();
    });
    connect(cancel, &QPushButton::clicked, this, &QDialog::reject);
}

tak::Geofence GeofenceDialog::fence() const {
    tak::Geofence f = fence_;
    f.enabled = enabled_->isChecked();
    f.trigger = static_cast<tak::FenceTrigger>(trigger_->currentData().toInt());
    f.monitor = static_cast<tak::FenceMonitor>(monitor_->currentData().toInt());
    f.elevationMonitored = elevation_->isChecked();
    const double scale = metric_ ? 1.0 : kFoot;
    f.minElevationM = min_->value() * scale;
    f.maxElevationM = max_->value() * scale;
    return f;
}

}  // namespace sa::app
