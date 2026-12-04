#include "GnssLink.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QSerialPort>
#include <QSerialPortInfo>
#include <QTimer>

#include <string_view>

#include "sa/nmea/Nmea.h"

namespace sa::app {

namespace {

std::string_view viewOf(const QByteArray& b) {
    return {b.constData(), static_cast<std::size_t>(b.size())};
}

// The time-of-day field of a sentence that carries one, or empty.
QByteArray epochKey(const QByteArray& line) {
    const auto p = nmea::parseSentence(viewOf(line), false);
    if (!p) {
        return {};
    }
    std::size_t field = 0;
    if (p->type == "GGA" || p->type == "RMC" || p->type == "GNS" || p->type == "ZDA") {
        field = 1;
    } else if (p->type == "GLL") {
        field = 5;
    }
    if (field == 0 || field >= p->fields.size()) {
        return {};
    }
    return QByteArray::fromStdString(p->fields[field]);
}

}  // namespace

GnssLink::GnssLink(QObject* parent) : QObject(parent) {
    watchdog_ = new QTimer(this);
    watchdog_->setInterval(static_cast<int>(gnss::kWatchdogIntervalMs));
    connect(watchdog_, &QTimer::timeout, this, &GnssLink::onWatchdog);

    probeTimer_ = new QTimer(this);
    probeTimer_->setSingleShot(true);
    connect(probeTimer_, &QTimer::timeout, this, [this] {
        if (!sweep_ || !probe_) {
            return;
        }
        if (probePort_ != nullptr) {
            probePort_->close();
            probePort_->deleteLater();
            probePort_ = nullptr;
        }
        sweep_->record(probe_->sentences(), probe_->bytes());
        probe_.reset();
        probeNextRate();
    });

    replayTimer_ = new QTimer(this);
    replayTimer_->setInterval(1000);
    connect(replayTimer_, &QTimer::timeout, this, &GnssLink::replayNextEpoch);
}

GnssLink::~GnssLink() = default;

std::int64_t GnssLink::nowMs() { return QDateTime::currentMSecsSinceEpoch(); }

bool GnssLink::isBusy() const {
    return sweep_.has_value() || port_ != nullptr || replayTimer_->isActive() || feed_.isActive();
}

std::optional<std::int64_t> GnssLink::fixAgeMs() const {
    const auto at = feed_.lastFixAt();
    return at ? std::optional<std::int64_t>(nowMs() - *at) : std::nullopt;
}

QStringList GnssLink::availablePorts() {
    QStringList out;
    for (const QSerialPortInfo& info : QSerialPortInfo::availablePorts()) {
        QString desc = info.description();
        if (!info.manufacturer().isEmpty() && !desc.contains(info.manufacturer())) {
            desc += QStringLiteral(" (%1)").arg(info.manufacturer());
        }
        out << (desc.isEmpty() ? info.portName()
                               : QStringLiteral("%1  ·  %2").arg(info.portName(), desc));
    }
    return out;
}

// -- serial ------------------------------------------------------------------

void GnssLink::say(const QString& line) {
    if (!quiet_) {
        emit message(line);
    }
}

void GnssLink::connectSerial(const QString& portName, int baud) {
    disconnectLink();
    if (baud > 0) {
        openSerialAt(portName, baud);
        return;
    }
    sweepPort_ = portName;
    sweep_.emplace();
    say(QStringLiteral("Finding the baud rate on %1 — %2 rates, %3 s each.")
                     .arg(portName)
                     .arg(gnss::kCommonBaudRates.size())
                     .arg(static_cast<double>(gnss::kBaudProbeMs) / 1000.0));
    probeNextRate();
}

void GnssLink::openSerialAt(const QString& portName, int baud) {
    label_ = QStringLiteral("%1 @ %2 baud").arg(portName).arg(baud);
    feed_.beginConnect(nowMs());

    port_ = new QSerialPort(portName, this);
    port_->setBaudRate(baud);
    port_->setDataBits(QSerialPort::Data8);
    port_->setParity(QSerialPort::NoParity);
    port_->setStopBits(QSerialPort::OneStop);
    port_->setFlowControl(QSerialPort::NoFlowControl);

    if (!port_->open(QIODevice::ReadOnly)) {
        const QString why = port_->errorString();
        port_->deleteLater();
        port_ = nullptr;
        if (quiet_) {
            disconnectLink();
            emit stateChanged();
            return;
        }
        feed_.openFailed(why.toStdString());
        emit message(QStringLiteral("Could not open %1: %2").arg(portName, why));
        emit stateChanged();
        return;
    }

    connect(port_, &QSerialPort::readyRead, this, [this] {
        if (port_ != nullptr) {
            onBytes(port_->readAll());
        }
    });
    connect(port_, &QSerialPort::errorOccurred, this, [this](QSerialPort::SerialPortError e) {
        if (e == QSerialPort::NoError || port_ == nullptr) {
            return;
        }
        const QString why = port_->errorString();
        feed_.onTransportError(why.toStdString());
        emit message(QStringLiteral("Receiver: %1").arg(why));
        if (e == QSerialPort::ResourceError) {
            // The device was unplugged.
            port_->close();
            port_->deleteLater();
            port_ = nullptr;
            label_ += QStringLiteral(" (port lost)");
        }
        emit stateChanged();
    });

    feed_.opened(nowMs());
    watchdog_->start();
    quiet_ = false;
    emit message(QStringLiteral("Receiver connected: %1").arg(label_));
    emit stateChanged();
}

// -- the baud sweep ----------------------------------------------------------

void GnssLink::probeNextRate() {
    if (!sweep_) {
        return;
    }
    const auto rate = sweep_->nextRate();
    if (!rate) {
        finishSweep();
        return;
    }
    const auto tried = sweep_->result().tried.size();
    sweepStatus_ = QStringLiteral("Finding the baud rate: %1 (%2 of %3)")
                       .arg(*rate)
                       .arg(tried + 1)
                       .arg(gnss::kCommonBaudRates.size());
    emit stateChanged();

    probePort_ = new QSerialPort(sweepPort_, this);
    probePort_->setBaudRate(*rate);
    if (!probePort_->open(QIODevice::ReadOnly)) {
        say(QStringLiteral("  %1 baud: could not open (%2)").arg(*rate).arg(probePort_->errorString()));
        probePort_->deleteLater();
        probePort_ = nullptr;
        sweep_->recordFailure();
        QTimer::singleShot(0, this, &GnssLink::probeNextRate);
        return;
    }
    probe_.emplace();
    connect(probePort_, &QSerialPort::readyRead, this, [this, port = probePort_] {
        if (probe_ && port == probePort_) {
            probe_->onBytes(viewOf(port->readAll()));
        }
    });
    probeTimer_->start(static_cast<int>(gnss::kBaudProbeMs));
}

void GnssLink::finishSweep() {
    const gnss::BaudDetection d = sweep_->result();
    sweep_.reset();
    sweepStatus_.clear();
    for (const auto& t : d.tried) {
        if (!t.failed) {
            say(QStringLiteral("  %1 baud: %2 sentences in %3 bytes").arg(t.rate).arg(t.sentences).arg(t.bytes));
        }
    }

    switch (d.outcome) {
        case gnss::BaudOutcome::Found:
            emit message(QStringLiteral("Found NMEA at %1 baud.").arg(*d.rate));
            openSerialAt(sweepPort_, *d.rate);
            return;
        case gnss::BaudOutcome::Garbage:
            if (quiet_) {
                disconnectLink();
                emit stateChanged();
                return;
            }
            // Each outcome needs its own message.
            feed_.openFailed("bytes arrive but never parse as NMEA");
            emit message(QStringLiteral(
                "%1 is sending data, but it never parsed as NMEA at any common rate. The receiver "
                "may be set to another rate, or to a binary protocol (UBX, SiRF) — set it to NMEA "
                "output with the maker's tool.").arg(sweepPort_));
            break;
        case gnss::BaudOutcome::Silent:
            if (quiet_) {
                disconnectLink();
                emit stateChanged();
                return;
            }
            feed_.openFailed("no data at any rate");
            emit message(QStringLiteral(
                "Nothing arrived on %1 at any rate. Check that it is the receiver's port, that the "
                "receiver is powered, and — for Bluetooth — that it is paired and switched on.")
                             .arg(sweepPort_));
            break;
    }
    emit stateChanged();
}

// -- replay ------------------------------------------------------------------

bool GnssLink::startReplay(const QString& path, QString* error) {
    disconnectLink();

    QFile f(path);
    if (!f.open(QIODevice::ReadOnly)) {
        if (error != nullptr) {
            *error = f.errorString();
        }
        return false;
    }

    std::vector<QByteArray> epochs;
    QByteArray current;
    QByteArray currentKey;
    int sentences = 0;
    for (QByteArray line : f.readAll().split('\n')) {
        line = line.trimmed();
        if (line.isEmpty()) {
            continue;
        }
        const QByteArray key = epochKey(line);
        if (!key.isEmpty() && !currentKey.isEmpty() && key != currentKey && !current.isEmpty()) {
            epochs.push_back(current);
            current.clear();
        }
        if (!key.isEmpty()) {
            currentKey = key;
        }
        current += line + "\r\n";
        if (line.startsWith('$') || line.startsWith('!')) {
            ++sentences;
        }
    }
    if (!current.isEmpty()) {
        epochs.push_back(current);
    }
    if (sentences == 0) {
        if (error != nullptr) {
            *error = QStringLiteral("no NMEA sentence in the file");
        }
        return false;
    }

    epochs_ = std::move(epochs);
    nextEpoch_ = 0;
    label_ = QStringLiteral("replay: %1").arg(QFileInfo(path).fileName());
    feed_.beginConnect(nowMs());
    feed_.opened(nowMs());
    watchdog_->start();
    emit message(QStringLiteral("Replaying %1 — %2 epochs, one per second.")
                     .arg(QFileInfo(path).fileName())
                     .arg(epochs_.size()));
    replayNextEpoch();  // the first epoch now, not a second from now
    replayTimer_->start();
    emit stateChanged();
    return true;
}

void GnssLink::replayNextEpoch() {
    if (nextEpoch_ >= epochs_.size()) {
        replayTimer_->stop();
        // The feed stays open, so it goes stale like a receiver that stopped talking.
        emit message(QStringLiteral("Replay reached the end of the log."));
        emit stateChanged();
        return;
    }
    onBytes(epochs_[nextEpoch_++]);
}

// -- common ------------------------------------------------------------------

void GnssLink::onBytes(const QByteArray& bytes) {
    const auto before = feed_.state();
    if (auto pos = feed_.onBytes(viewOf(bytes), nowMs())) {
        last_ = std::move(pos);
        emit positionChanged();
    }
    if (feed_.state() != before) {
        emit stateChanged();
    }
}

void GnssLink::onWatchdog() {
    if (const auto alert = feed_.onTick(nowMs())) {
        emit message(QStringLiteral("%1 (%2 s without one).")
                         .arg(QString::fromStdString(alert->message))
                         .arg(alert->sinceMs.value_or(0) / 1000));
        emit stateChanged();
    }
}

void GnssLink::closeSource() {
    if (port_ != nullptr) {
        port_->close();
        port_->deleteLater();
        port_ = nullptr;
    }
    replayTimer_->stop();
    epochs_.clear();
    nextEpoch_ = 0;
}

void GnssLink::disconnectLink() {
    const bool wasBusy = isBusy();
    probeTimer_->stop();
    if (probePort_ != nullptr) {
        probePort_->close();
        probePort_->deleteLater();
        probePort_ = nullptr;
    }
    sweep_.reset();
    probe_.reset();
    sweepStatus_.clear();
    closeSource();
    watchdog_->stop();
    feed_.disconnect();
    last_.reset();
    label_.clear();
    if (wasBusy && !quiet_) {
        emit message(QStringLiteral("Receiver disconnected; its last fix is forgotten."));
    }
    emit stateChanged();
}

}  // namespace sa::app
