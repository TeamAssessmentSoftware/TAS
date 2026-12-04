#include "ReceiverPanel.h"

#include <QAction>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QVBoxLayout>

#include "PanelKit.h"
#include "Theme.h"

namespace sa::app {
namespace {

QPushButton* actionButton(QAction* action, const QString& text, bool primary) {
    auto* b = new QPushButton(text);
    if (primary) {
        b->setProperty("role", "primary");
    }
    b->setCursor(Qt::PointingHandCursor);
    QObject::connect(b, &QPushButton::clicked, action, &QAction::trigger);
    return b;
}

}  // namespace

ReceiverPanel::ReceiverPanel(QAction* connectAction, QAction* replayAction, QAction* disconnectAction,
                             QWidget* parent)
    : QWidget(parent) {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 14);
    column->setSpacing(0);

    column->addWidget(kit::sectionHeading(QStringLiteral("Status")));
    auto* status = new QWidget;
    auto* statusLines = new QVBoxLayout(status);
    statusLines->setContentsMargins(14, 0, 14, 0);
    statusLines->setSpacing(4);
    state_ = new QLabel;
    state_->setFont(theme::ui(12, QFont::DemiBold));
    state_->setTextFormat(Qt::RichText);
    source_ = kit::hint(QString());
    statusLines->addWidget(state_);
    statusLines->addWidget(source_);
    column->addWidget(status);

    // The fix as labels and values.
    fixBox_ = new QWidget;
    auto* fixColumn = new QVBoxLayout(fixBox_);
    fixColumn->setContentsMargins(0, 0, 0, 0);
    fixColumn->setSpacing(0);
    fixColumn->addWidget(kit::sectionHeading(QStringLiteral("Position")));
    auto* grid = new QWidget;
    auto* rows = new QGridLayout(grid);
    rows->setContentsMargins(14, 0, 14, 0);
    rows->setHorizontalSpacing(14);
    rows->setVerticalSpacing(7);
    rows->setColumnStretch(1, 1);
    int row = 0;
    const auto addRow = [rows, &row](const QString& name, QLabel*& out) {
        out = kit::value();
        rows->addWidget(kit::caption(name), row, 0, Qt::AlignLeft | Qt::AlignTop);
        rows->addWidget(out, row, 1);
        ++row;
    };
    addRow(QStringLiteral("Lat, lon"), position_);
    addRow(QStringLiteral("MGRS"), grid_);
    addRow(QStringLiteral("Altitude"), altitude_);
    addRow(QStringLiteral("Fix"), quality_);
    addRow(QStringLiteral("Time"), time_);
    fixColumn->addWidget(grid);
    column->addWidget(fixBox_);

    column->addSpacing(18);
    auto* buttons = new QWidget;
    auto* buttonLine = new QHBoxLayout(buttons);
    buttonLine->setContentsMargins(14, 0, 14, 0);
    buttonLine->setSpacing(8);
    connect_ = actionButton(connectAction, QStringLiteral("Connect Receiver…"), true);
    replay_ = actionButton(replayAction, QStringLiteral("Replay Log…"), false);
    disconnect_ = actionButton(disconnectAction, QStringLiteral("Disconnect"), false);
    buttonLine->addWidget(connect_);
    buttonLine->addWidget(replay_);
    buttonLine->addWidget(disconnect_);
    buttonLine->addStretch(1);
    column->addWidget(buttons);

    column->addSpacing(12);
    auto* help = kit::hint(QStringLiteral(
        "USB receivers and paired Bluetooth receivers both appear as serial ports. While one is connected, "
        "its position is drawn on the map, grayed when its feed goes quiet."));
    help->setContentsMargins(14, 0, 14, 0);
    column->addWidget(help);
    column->addStretch(1);

    showFix(std::nullopt);
    setBusy(false);
}

void ReceiverPanel::showState(const QString& state, const QColor& colour, const QString& source) {
    state_->setText(QStringLiteral("<span style='color:%1;'>●</span>&nbsp;&nbsp;%2")
                        .arg(colour.name(), state.toHtmlEscaped()));
    source_->setText(source);
    source_->setVisible(!source.isEmpty());
}

void ReceiverPanel::showFix(const std::optional<Fix>& fix) {
    fixBox_->setVisible(fix.has_value());
    if (!fix) {
        return;
    }
    position_->setText(fix->position);
    grid_->setText(fix->grid);
    altitude_->setText(fix->altitude);
    quality_->setText(fix->quality);
    time_->setText(fix->time);
}

void ReceiverPanel::setBusy(bool busy) {
    connect_->setVisible(!busy);
    replay_->setVisible(!busy);
    disconnect_->setVisible(busy);
}

}  // namespace sa::app
