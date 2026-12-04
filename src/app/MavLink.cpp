#include "MavLink.h"

#include <QDateTime>
#include <QHostInfo>
#include <QNetworkDatagram>
#include <QSerialPort>
#include <QSerialPortInfo>
#include <QTcpSocket>
#include <QUdpSocket>

#include <variant>

namespace sa::app {

namespace mv = sa::mavlink;

MavLink::MavLink(QObject* parent) : QObject(parent) {
    clock_.start();
    heartbeat_.setInterval(kHeartbeatMs);
    connect(&heartbeat_, &QTimer::timeout, this, &MavLink::sendHeartbeat);
    watchdog_.setInterval(500);
    connect(&watchdog_, &QTimer::timeout, this, &MavLink::watchdog);
    retry_.setSingleShot(true);
    connect(&retry_, &QTimer::timeout, this, [this] {
        if (queue_.empty()) {
            return;
        }
        if (inProgress_ || tries_ >= kRetries) {
            const QString what = what_;
            queue_.clear();
            inProgress_ = false;
            emit commandFinished(what, false, QStringLiteral("The aircraft did not answer."));
            return;
        }
        ++tries_;
        mv::Outgoing& head = queue_.front();
        if (head.msgid == mv::msg::CommandLong && head.payload.size() > 32) {
            head.payload[32] = static_cast<std::uint8_t>(tries_ - 1);
        }
        send(head);
        retry_.start(kRetryMs);
    });
    missionRetry_.setSingleShot(true);
    connect(&missionRetry_, &QTimer::timeout, this, [this] {
        if (const auto again = upload_.resend()) {
            send(*again);
            missionRetry_.start(kMissionRetryMs);
        } else if (upload_.state() == mv::MissionUpload::State::Failed) {
            emit routeFinished(false, QString::fromStdString(upload_.error()));
        }
    });
}

MavLink::~MavLink() { close(); }

QStringList MavLink::serialPorts() {
    QStringList out;
    for (const QSerialPortInfo& info : QSerialPortInfo::availablePorts()) {
        const QString what = info.description().isEmpty() ? info.manufacturer() : info.description();
        out << (what.isEmpty() ? info.portName() : QStringLiteral("%1 — %2").arg(info.portName(), what));
    }
    return out;
}

void MavLink::openUdpListen(quint16 port) {
    close();
    kind_ = Kind::UdpListen;
    udp_ = new QUdpSocket(this);
    where_ = QStringLiteral("UDP %1").arg(port);
    if (!udp_->bind(QHostAddress::AnyIPv4, port, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint)) {
        fail(QStringLiteral("Could not listen on UDP %1: %2").arg(port).arg(udp_->errorString()));
        return;
    }
    connect(udp_, &QUdpSocket::readyRead, this, &MavLink::onUdp);
    begin(nullptr);
}

void MavLink::openUdpPeer(const QString& host, quint16 port) {
    close();
    kind_ = Kind::UdpPeer;
    udp_ = new QUdpSocket(this);
    where_ = QStringLiteral("%1:%2").arg(host).arg(port);
    peerPort_ = port;
    if (!udp_->bind(QHostAddress::AnyIPv4, 0)) {
        fail(QStringLiteral("Could not open a UDP socket: %1").arg(udp_->errorString()));
        return;
    }
    connect(udp_, &QUdpSocket::readyRead, this, &MavLink::onUdp);
    begin(nullptr);
    const QHostAddress literal(host);
    if (!literal.isNull()) {
        peer_ = literal;
        peerKnown_ = true;
        sendHeartbeat();
        return;
    }
    QHostInfo::lookupHost(host, this, [this, host](const QHostInfo& info) {
        if (udp_ == nullptr) {
            return;
        }
        for (const QHostAddress& a : info.addresses()) {
            if (a.protocol() == QAbstractSocket::IPv4Protocol) {
                peer_ = a;
                peerKnown_ = true;
                sendHeartbeat();
                return;
            }
        }
        fail(QStringLiteral("Could not find %1 on the network.").arg(host));
    });
}

void MavLink::openTcp(const QString& host, quint16 port) {
    close();
    kind_ = Kind::Tcp;
    tcp_ = new QTcpSocket(this);
    where_ = QStringLiteral("%1:%2").arg(host).arg(port);
    setState(State::Waiting);
    connect(tcp_, &QTcpSocket::connected, this, [this] { begin(tcp_); });
    connect(tcp_, &QTcpSocket::errorOccurred, this,
            [this](QAbstractSocket::SocketError) { fail(QStringLiteral("%1: %2").arg(where_, tcp_->errorString())); });
    connect(tcp_, &QTcpSocket::disconnected, this, [this] {
        if (state_ != State::Off) {
            fail(QStringLiteral("%1 closed the connection.").arg(where_));
        }
    });
    tcp_->connectToHost(host, port);
}

void MavLink::openSerial(const QString& portName, qint32 baud) {
    close();
    kind_ = Kind::Serial;
    serial_ = new QSerialPort(this);
    serial_->setPortName(portName.section(QLatin1Char(' '), 0, 0));
    serial_->setBaudRate(baud);
    serial_->setDataBits(QSerialPort::Data8);
    serial_->setParity(QSerialPort::NoParity);
    serial_->setStopBits(QSerialPort::OneStop);
    serial_->setFlowControl(QSerialPort::NoFlowControl);
    where_ = QStringLiteral("%1 at %2").arg(serial_->portName()).arg(baud);
    setState(State::Waiting);
    if (!serial_->open(QIODevice::ReadWrite)) {
        fail(QStringLiteral("Could not open %1: %2").arg(serial_->portName(), serial_->errorString()));
        return;
    }
    connect(serial_, &QSerialPort::errorOccurred, this, [this](QSerialPort::SerialPortError e) {
        if (e == QSerialPort::ResourceError || e == QSerialPort::PermissionError) {
            fail(QStringLiteral("The link on %1 went away.").arg(where_));
        }
    });
    begin(serial_);
}

void MavLink::begin(QIODevice* io) {
    io_ = io;
    if (io_ != nullptr) {
        connect(io_, &QIODevice::readyRead, this, [this] {
            if (io_ != nullptr) {
                onBytes(io_->readAll());
            }
        });
    }
    parser_ = mv::Parser{};
    encoder_ = mv::Encoder{};
    vehicle_ = mv::VehicleState{};
    haveVehicle_ = false;
    heardMs_ = -1;
    error_.clear();
    setState(State::Waiting);
    heartbeat_.start();
    watchdog_.start();
    sendHeartbeat();
}

void MavLink::close() {
    heartbeat_.stop();
    watchdog_.stop();
    retry_.stop();
    missionRetry_.stop();
    queue_.clear();
    inProgress_ = false;
    upload_.cancel();
    io_ = nullptr;
    peerKnown_ = false;
    if (udp_ != nullptr) {
        udp_->disconnect(this);
        udp_->close();
        udp_->deleteLater();
        udp_ = nullptr;
    }
    if (tcp_ != nullptr) {
        tcp_->disconnect(this);
        tcp_->abort();
        tcp_->deleteLater();
        tcp_ = nullptr;
    }
    if (serial_ != nullptr) {
        serial_->disconnect(this);
        serial_->close();
        serial_->deleteLater();
        serial_ = nullptr;
    }
    haveVehicle_ = false;
    vehicle_ = mv::VehicleState{};
    setState(State::Off);
}

void MavLink::fail(const QString& why) {
    close();
    error_ = why;
    emit stateChanged();
}

void MavLink::setState(State s) {
    if (s == state_) {
        return;
    }
    state_ = s;
    emit stateChanged();
}

void MavLink::onUdp() {
    while (udp_ != nullptr && udp_->hasPendingDatagrams()) {
        const QNetworkDatagram d = udp_->receiveDatagram();
        if (kind_ == Kind::UdpListen) {
            peer_ = d.senderAddress();
            peerPort_ = static_cast<quint16>(d.senderPort());
            peerKnown_ = true;
        }
        onBytes(d.data());
    }
}

void MavLink::onBytes(const QByteArray& bytes) {
    parser_.feed(reinterpret_cast<const std::uint8_t*>(bytes.constData()), static_cast<std::size_t>(bytes.size()));
    bool changed = false;
    for (const mv::Frame& f : parser_.take()) {
        const auto m = mv::decode(f);
        if (!m) {
            continue;
        }
        if (const auto* h = std::get_if<mv::Heartbeat>(&*m)) {
            if (!mv::isVehicle(h->type, h->autopilot)) {
                continue;
            }
            if (haveVehicle_ && (f.sysid != vehicle_.sys || f.compid != vehicle_.comp)) {
                continue;
            }
            const bool first = !haveVehicle_;
            haveVehicle_ = true;
            heardMs_ = clock_.elapsed();
            vehicle_.apply(f, *m, QDateTime::currentMSecsSinceEpoch());
            changed = true;
            if (state_ != State::Connected) {
                setState(State::Connected);
            }
            if (first) {
                for (const mv::Outgoing& o : mv::streamRequests(vehicle_.target())) {
                    send(o);
                }
            }
            continue;
        }
        if (!haveVehicle_ || f.sysid != vehicle_.sys) {
            continue;
        }
        const bool gimbal = std::holds_alternative<mv::GimbalAttitude>(*m) || std::holds_alternative<mv::MountOrientation>(*m);
        if (!gimbal && f.compid != vehicle_.comp) {
            continue;
        }
        if (const auto* ack = std::get_if<mv::CommandAck>(&*m)) {
            onCommandAck(*ack);
        } else if (const auto* req = std::get_if<mv::MissionRequest>(&*m)) {
            if (const auto out = upload_.onRequest(*req)) {
                send(*out);
                missionRetry_.start(kMissionRetryMs);
                emit routeProgress(static_cast<int>(upload_.sent()), static_cast<int>(upload_.total()));
            }
        } else if (const auto* mack = std::get_if<mv::MissionAck>(&*m)) {
            const bool was = uploading();
            upload_.onAck(*mack);
            if (was && !uploading()) {
                missionRetry_.stop();
                const bool ok = upload_.state() == mv::MissionUpload::State::Done;
                emit routeFinished(ok, ok ? QString() : QString::fromStdString(upload_.error()));
            }
        } else if (const auto* reached = std::get_if<mv::MissionItemReached>(&*m)) {
            emit missionReached(reached->seq);
        } else if (const auto* text = std::get_if<mv::StatusText>(&*m)) {
            emit statusText(text->severity, QString::fromStdString(text->text));
        }
        changed = vehicle_.apply(f, *m, QDateTime::currentMSecsSinceEpoch()) || changed;
    }
    if (changed) {
        emit telemetry();
    }
}

void MavLink::write(const mv::Bytes& bytes) {
    const QByteArray data(reinterpret_cast<const char*>(bytes.data()), static_cast<qsizetype>(bytes.size()));
    if (udp_ != nullptr) {
        if (peerKnown_) {
            udp_->writeDatagram(data, peer_, peerPort_);
        }
    } else if (io_ != nullptr && io_->isOpen()) {
        io_->write(data);
    }
}

void MavLink::send(const mv::Outgoing& out) { write(encoder_.encode(out.msgid, out.payload)); }

void MavLink::sendHeartbeat() { write(encoder_.encode(mv::msg::Heartbeat, mv::heartbeatPayload())); }

void MavLink::watchdog() {
    if (state_ == State::Connected && heardMs_ >= 0 && clock_.elapsed() - heardMs_ > kLostMs) {
        setState(State::Lost);
    }
}

bool MavLink::run(std::vector<mv::Outgoing> sequence, const QString& what) {
    if (!ready() || sequence.empty()) {
        return false;
    }
    retry_.stop();
    queue_.assign(std::make_move_iterator(sequence.begin()), std::make_move_iterator(sequence.end()));
    what_ = what;
    sendHead();
    return true;
}

void MavLink::cancelCommands() {
    retry_.stop();
    queue_.clear();
    inProgress_ = false;
}

void MavLink::sendHead() {
    inProgress_ = false;
    if (queue_.empty()) {
        emit commandFinished(what_, true, QString());
        return;
    }
    const mv::Outgoing& head = queue_.front();
    send(head);
    if (head.ackCommand) {
        tries_ = 1;
        retry_.start(kRetryMs);
        return;
    }
    QTimer::singleShot(60, this, &MavLink::advance);
}

void MavLink::advance() {
    if (queue_.empty() || queue_.front().ackCommand) {
        return;
    }
    queue_.pop_front();
    sendHead();
}

void MavLink::onCommandAck(const mv::CommandAck& ack) {
    if (queue_.empty() || queue_.front().ackCommand != ack.command) {
        return;
    }
    if (ack.result == static_cast<std::uint8_t>(mv::Result::InProgress)) {
        inProgress_ = true;
        retry_.start(kInProgressMs);
        return;
    }
    retry_.stop();
    if (ack.result == static_cast<std::uint8_t>(mv::Result::Accepted)) {
        queue_.pop_front();
        sendHead();
        return;
    }
    const QString what = what_;
    queue_.clear();
    inProgress_ = false;
    emit commandFinished(what, false, QStringLiteral("The aircraft said: %1.").arg(QString::fromStdString(mv::resultText(ack.result))));
}

bool MavLink::uploadRoute(std::vector<mv::MissionItem> items) {
    if (!ready() || uploading()) {
        return false;
    }
    const auto first = upload_.start(vehicle_.target(), std::move(items));
    if (!first) {
        emit routeFinished(false, QString::fromStdString(upload_.error()));
        return false;
    }
    send(*first);
    missionRetry_.start(kMissionRetryMs);
    emit routeProgress(0, static_cast<int>(upload_.total()));
    return true;
}

void MavLink::cancelUpload() {
    if (!uploading()) {
        return;
    }
    upload_.cancel();
    missionRetry_.stop();
    emit routeFinished(false, QStringLiteral("Cancelled."));
}

}
