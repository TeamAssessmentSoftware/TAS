#include "GnssAutoSearch.h"

#include <QDateTime>
#include <QSerialPortInfo>
#include <QSettings>
#include <QTimer>

#include "GnssLink.h"

namespace sa::app {
namespace {

constexpr int kTickMs = 2000;
constexpr qint64 kCycleMs = 20000;
constexpr qint64 kBluetoothMs = 120000;

bool bluetooth(const QSerialPortInfo& info) {
    return info.description().contains(QStringLiteral("Bluetooth"), Qt::CaseInsensitive) ||
           info.systemLocation().contains(QStringLiteral("BthModem"), Qt::CaseInsensitive) ||
           info.manufacturer().contains(QStringLiteral("Bluetooth"), Qt::CaseInsensitive);
}

}  // namespace

GnssAutoSearch::GnssAutoSearch(GnssLink* link, QObject* parent) : QObject(parent), link_(link), timer_(new QTimer(this)) {
    timer_->setInterval(kTickMs);
    connect(timer_, &QTimer::timeout, this, &GnssAutoSearch::tick);
    connect(link_, &GnssLink::stateChanged, this, [this] {
        if (ours_ && !link_->isBusy()) {
            ours_ = false;
            trying_.clear();
            emit changed();
        }
    });
}

void GnssAutoSearch::setEnabled(bool on) {
    if (enabled_ == on) {
        return;
    }
    enabled_ = on;
    queue_.clear();
    nextCycleMs_ = 0;
    nextBluetoothMs_ = 0;
    if (on) {
        timer_->start();
        QTimer::singleShot(0, this, &GnssAutoSearch::tick);
    } else {
        timer_->stop();
        if (ours_) {
            ours_ = false;
            trying_.clear();
            link_->setQuiet(true);
            link_->disconnectLink();
            link_->setQuiet(false);
        }
    }
    emit changed();
}

QString GnssAutoSearch::status() const {
    if (!enabled_) {
        return QString();
    }
    if (ours_ && link_->lastPosition()) {
        return QStringLiteral("Receiver found on %1").arg(trying_);
    }
    if (ours_ && !trying_.isEmpty()) {
        return QStringLiteral("Searching for a GPS receiver on %1").arg(trying_);
    }
    return QStringLiteral("Searching for a GPS receiver");
}

QStringList GnssAutoSearch::candidates(qint64 now) {
    const QString remembered = QSettings().value(QStringLiteral("gnss/port")).toString().section(QLatin1Char(' '), 0, 0);
    QStringList wired;
    QStringList radio;
    for (const QSerialPortInfo& info : QSerialPortInfo::availablePorts()) {
        (bluetooth(info) ? radio : wired) << info.portName();
    }
    QStringList out;
    if (!remembered.isEmpty() && wired.contains(remembered)) {
        out << remembered;
    }
    for (const QString& p : wired) {
        if (!out.contains(p)) {
            out << p;
        }
    }
    if (!remembered.isEmpty() && radio.contains(remembered) && now >= nextBluetoothMs_) {
        out << remembered;
        nextBluetoothMs_ = now + kBluetoothMs;
    }
    return out;
}

void GnssAutoSearch::tick() {
    if (!enabled_) {
        return;
    }
    if (link_->isBusy()) {
        if (ours_ && link_->feed().state() == gnss::FeedState::Error) {
            ours_ = false;
            link_->setQuiet(true);
            link_->disconnectLink();
            link_->setQuiet(false);
            emit changed();
        }
        return;
    }
    ours_ = false;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (queue_.isEmpty()) {
        if (now < nextCycleMs_) {
            return;
        }
        nextCycleMs_ = now + kCycleMs;
        queue_ = candidates(now);
        if (queue_.isEmpty()) {
            return;
        }
    }
    trying_ = queue_.takeFirst();
    link_->setQuiet(true);
    link_->connectSerial(trying_, 0);
    ours_ = link_->isBusy();
    emit changed();
}

}  // namespace sa::app
