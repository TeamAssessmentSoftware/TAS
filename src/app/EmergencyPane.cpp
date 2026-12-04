#include "EmergencyPane.h"

#include <QComboBox>
#include <QDateTime>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayoutItem>
#include <QPainter>
#include <QPushButton>
#include <QSignalBlocker>
#include <QTimer>
#include <QVBoxLayout>

#include "Icons.h"
#include "Theme.h"

namespace sa::app {
namespace {

constexpr int kRepeatMs = 30000;

}  // namespace

SlideSwitch::SlideSwitch(QString onText, QWidget* parent) : QAbstractButton(parent), onText_(std::move(onText)) {
    setCheckable(true);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::TabFocus);
}

QSize SlideSwitch::sizeHint() const { return {114, 34}; }

void SlideSwitch::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
    p.setPen(QPen(QColor(0x9E, 0x9E, 0x9E), 1.4));
    p.setBrush(QColor(0x14, 0x14, 0x14));
    p.drawRoundedRect(r, 4, 4);
    const double half = r.width() / 2.0;
    const QRectF left(r.left(), r.top(), half, r.height());
    const QRectF right(r.left() + half, r.top(), half, r.height());
    p.setFont(theme::ui(12, QFont::Bold));
    if (isChecked()) {
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0x00, 0x8B, 0x80));
        p.drawRoundedRect(right.adjusted(1, 1, -1, -1), 3, 3);
        p.setPen(Qt::white);
        p.drawText(right, Qt::AlignCenter, onText_);
        p.setPen(QPen(QColor(0x9E, 0x9E, 0x9E), 1.4));
        p.setBrush(QColor(0x05, 0x05, 0x05));
        p.drawRoundedRect(left.adjusted(1, 1, -1, -1), 3, 3);
    } else {
        p.setPen(Qt::white);
        p.drawText(left, Qt::AlignCenter, QStringLiteral("OFF"));
        p.setPen(QPen(QColor(0x9E, 0x9E, 0x9E), 1.4));
        p.setBrush(QColor(0x05, 0x05, 0x05));
        p.drawRoundedRect(right.adjusted(1, 1, -1, -1), 3, 3);
    }
}

EmergencyPane::EmergencyPane(QWidget* parent) : QWidget(parent) {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(8, 8, 8, 8);
    column->setSpacing(8);
    auto* hint = new QLabel(QStringLiteral("Set both switches to initiate emergency beacon"));
    hint->setFont(theme::ui(13));
    hint->setWordWrap(true);
    column->addWidget(hint);
    first_ = new SlideSwitch(QStringLiteral("LOCKED"));
    second_ = new SlideSwitch(QStringLiteral("ARMED"));
    for (SlideSwitch* s : {first_, second_}) {
        s->setFixedSize(s->sizeHint());
        column->addWidget(s);
    }
    second_->setEnabled(false);
    auto* typeLabel = new QLabel(QStringLiteral("Select the type of emergency"));
    typeLabel->setFont(theme::ui(13));
    column->addWidget(typeLabel);
    type_ = new QComboBox;
    for (const tak::EmergencyType t : {tak::EmergencyType::Alert, tak::EmergencyType::RingTheBell,
                                       tak::EmergencyType::GeofenceBreached, tak::EmergencyType::InContact}) {
        type_->addItem(QString::fromLatin1(tak::emergencyLabel(t).data(), static_cast<int>(tak::emergencyLabel(t).size())),
                       static_cast<int>(t));
    }
    column->addWidget(type_);
    state_ = new QLabel;
    state_->setWordWrap(true);
    state_->setFont(theme::ui(13, QFont::Bold));
    column->addWidget(state_);

    auto* othersTitle = new QLabel(QStringLiteral("Active Emergencies"));
    othersTitle->setFont(theme::ui(15));
    column->addSpacing(8);
    column->addWidget(othersTitle);
    auto* holder = new QWidget;
    others_ = new QVBoxLayout(holder);
    others_->setContentsMargins(0, 0, 0, 0);
    others_->setSpacing(4);
    column->addWidget(holder);
    column->addStretch(1);

    repeat_ = new QTimer(this);
    repeat_->setInterval(kRepeatMs);
    connect(repeat_, &QTimer::timeout, this, [this] {
        if (active_ && send) {
            send(type(), false);
        }
    });
    connect(first_, &QAbstractButton::toggled, this, [this](bool on) {
        if (!on && second_->isChecked()) {
            const QSignalBlocker quiet(second_);
            second_->setChecked(false);
        }
        second_->setEnabled(on);
        refresh();
    });
    connect(second_, &QAbstractButton::toggled, this, [this] { refresh(); });
    connect(type_, QOverload<int>::of(&QComboBox::currentIndexChanged), this, [this] {
        if (active_ && send) {
            send(type(), false);
            emit activeChanged(true);
        }
        refresh();
    });
    refresh();
    rebuildOthers();
}

tak::EmergencyType EmergencyPane::type() const { return static_cast<tak::EmergencyType>(type_->currentData().toInt()); }

void EmergencyPane::refresh() {
    const bool on = first_->isChecked() && second_->isChecked();
    bool delivered = true;
    if (on != active_) {
        active_ = on;
        if (send) {
            delivered = send(type(), !on);
        }
        if (on) {
            repeat_->start();
        } else {
            repeat_->stop();
        }
        emit activeChanged(on);
    }
    if (active_) {
        state_->setText(delivered ? QStringLiteral("EMERGENCY BEACON ACTIVE — %1").arg(type_->currentText())
                                  : QStringLiteral("EMERGENCY BEACON ACTIVE — %1\nNobody is connected yet: it goes out as soon as the mesh or a TAK server is.")
                                        .arg(type_->currentText()));
        state_->setStyleSheet(QStringLiteral("color: #FF2D2D;"));
    } else {
        state_->setText(first_->isChecked() ? QStringLiteral("Set the second switch to send the beacon.") : QStringLiteral("Not sent. Set both switches to send this emergency."));
        state_->setStyleSheet(QString());
    }
}

void EmergencyPane::reset() {
    const QSignalBlocker a(first_);
    const QSignalBlocker b(second_);
    first_->setChecked(false);
    second_->setChecked(false);
    second_->setEnabled(false);
    refresh();
}

void EmergencyPane::received(const tak::Emergency& emergency) {
    if (emergency.cancelled) {
        received_.erase(emergency.uid);
    } else {
        received_[emergency.uid] = emergency;
    }
    rebuildOthers();
    emit othersChanged(static_cast<int>(received_.size()));
}

void EmergencyPane::rebuildOthers() {
    while (QLayoutItem* item = others_->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->deleteLater();
        }
        delete item;
    }
    if (received_.empty()) {
        auto* none = new QLabel(QStringLiteral("No emergencies from others."));
        none->setProperty("role", "hint");
        others_->addWidget(none);
        return;
    }
    for (const auto& [uid, e] : received_) {
        auto* row = new QPushButton(icons::icon(QStringLiteral("warning"), theme::kDanger, theme::kDanger, theme::kDanger),
                                    QStringLiteral("%1 — %2  ·  %3")
                                        .arg(QString::fromStdString(e.callsign),
                                             QString::fromLatin1(tak::emergencyLabel(e.type).data()),
                                             QDateTime::fromMSecsSinceEpoch(e.time).toString(QStringLiteral("HH:mm:ss"))));
        row->setObjectName(QStringLiteral("EmergencyRow"));
        row->setToolTip(QStringLiteral("Go to %1").arg(QString::fromStdString(e.callsign)));
        const double lat = e.lat;
        const double lon = e.lon;
        connect(row, &QPushButton::clicked, this, [this, lat, lon] {
            if (goTo) {
                goTo(lat, lon);
            }
        });
        others_->addWidget(row);
    }
}

}  // namespace sa::app
