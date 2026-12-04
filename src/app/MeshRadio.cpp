#include "MeshRadio.h"

#include <QRandomGenerator>
#include <QSerialPort>
#include <QSerialPortInfo>
#include <QTcpSocket>

#include <variant>

namespace sa::app {

namespace mt = sa::meshtastic;

MeshRadio::MeshRadio(QObject* parent) : QObject(parent) {
    heartbeat_.setInterval(kHeartbeatMs);
    connect(&heartbeat_, &QTimer::timeout, this, [this] { write(mt::heartbeatFrame()); });
    syncTimeout_.setSingleShot(true);
    syncTimeout_.setInterval(kSyncTimeoutMs);
    connect(&syncTimeout_, &QTimer::timeout, this,
            [this] { fail(QStringLiteral("No reply from the radio. Is it a Meshtastic device, and is another app using it?")); });
}

MeshRadio::~MeshRadio() { close(); }

QStringList MeshRadio::serialPorts() {
    QStringList out;
    for (const QSerialPortInfo& info : QSerialPortInfo::availablePorts()) {
        const QString what = info.description().isEmpty() ? info.manufacturer() : info.description();
        out << (what.isEmpty() ? info.portName() : QStringLiteral("%1 — %2").arg(info.portName(), what));
    }
    return out;
}

void MeshRadio::openSerial(const QString& portName) {
    close();
    serial_ = new QSerialPort(this);
    serial_->setPortName(portName.section(QLatin1Char(' '), 0, 0));
    serial_->setBaudRate(QSerialPort::Baud115200);
    serial_->setDataBits(QSerialPort::Data8);
    serial_->setParity(QSerialPort::NoParity);
    serial_->setStopBits(QSerialPort::OneStop);
    serial_->setFlowControl(QSerialPort::NoFlowControl);
    where_ = serial_->portName();
    setState(State::Connecting);
    if (!serial_->open(QIODevice::ReadWrite)) {
        fail(QStringLiteral("Could not open %1: %2").arg(where_, serial_->errorString()));
        return;
    }
    connect(serial_, &QSerialPort::errorOccurred, this, [this](QSerialPort::SerialPortError e) {
        if (e == QSerialPort::ResourceError || e == QSerialPort::PermissionError) {
            fail(QStringLiteral("The radio on %1 went away.").arg(where_));
        }
    });
    begin(serial_);
}

void MeshRadio::openTcp(const QString& host, quint16 port) {
    close();
    tcp_ = new QTcpSocket(this);
    where_ = QStringLiteral("%1:%2").arg(host).arg(port);
    setState(State::Connecting);
    connect(tcp_, &QTcpSocket::connected, this, [this] { begin(tcp_); });
    connect(tcp_, &QTcpSocket::errorOccurred, this,
            [this](QAbstractSocket::SocketError) { fail(QStringLiteral("%1: %2").arg(where_, tcp_->errorString())); });
    connect(tcp_, &QTcpSocket::disconnected, this, [this] {
        if (state_ != State::Off) {
            fail(QStringLiteral("The radio at %1 closed the connection.").arg(where_));
        }
    });
    tcp_->connectToHost(host, port);
}

void MeshRadio::begin(QIODevice* io) {
    io_ = io;
    connect(io_, &QIODevice::readyRead, this, &MeshRadio::onReadable);
    decoder_ = mt::StreamDecoder{};
    names_.clear();
    myNode_ = 0;
    configId_ = QRandomGenerator::global()->bounded(1u, 0x7FFFFFFFu);
    setState(State::Syncing);
    write(mt::Bytes(32, 0xC3));
    QTimer::singleShot(100, this, [this] {
        if (state_ == State::Syncing) {
            write(mt::wantConfigFrame(configId_));
        }
    });
    syncTimeout_.start();
    heartbeat_.start();
}

void MeshRadio::close() {
    heartbeat_.stop();
    syncTimeout_.stop();
    io_ = nullptr;
    if (serial_ != nullptr) {
        serial_->disconnect(this);
        serial_->close();
        serial_->deleteLater();
        serial_ = nullptr;
    }
    if (tcp_ != nullptr) {
        tcp_->disconnect(this);
        tcp_->abort();
        tcp_->deleteLater();
        tcp_ = nullptr;
    }
    setState(State::Off);
}

void MeshRadio::fail(const QString& why) {
    error_ = why;
    close();
}

void MeshRadio::setState(State s) {
    if (s == state_) {
        return;
    }
    if (s != State::Off) {
        error_.clear();
    }
    state_ = s;
    emit stateChanged();
}

QString MeshRadio::nodeName(std::uint32_t nodeNum) const {
    const auto it = names_.find(nodeNum);
    if (it != names_.end()) {
        if (!it->second.longName.empty()) {
            return QString::fromStdString(it->second.longName);
        }
        if (!it->second.shortName.empty()) {
            return QString::fromStdString(it->second.shortName);
        }
    }
    return QString::fromStdString(mt::nodeId(nodeNum));
}

bool MeshRadio::send(mt::Port port, const mt::Bytes& payload) {
    if (state_ != State::Ready || payload.empty() || payload.size() > 220) {
        return false;
    }
    write(mt::toRadioFrame(port, payload));
    return true;
}

void MeshRadio::write(const mt::Bytes& bytes) {
    if (io_ != nullptr && io_->isOpen()) {
        io_->write(reinterpret_cast<const char*>(bytes.data()), static_cast<qint64>(bytes.size()));
    }
}

void MeshRadio::onReadable() {
    if (io_ == nullptr) {
        return;
    }
    const QByteArray bytes = io_->readAll();
    decoder_.feed(reinterpret_cast<const std::uint8_t*>(bytes.constData()), static_cast<std::size_t>(bytes.size()));
    for (const mt::Event& e : decoder_.take()) {
        handle(e);
    }
}

void MeshRadio::handle(const mt::Event& e) {
    if (const auto* my = std::get_if<mt::MyInfo>(&e)) {
        myNode_ = my->nodeNum;
    } else if (const auto* node = std::get_if<mt::NodeInfo>(&e)) {
        if (node->user) {
            names_[node->nodeNum] = *node->user;
        }
    } else if (const auto* user = std::get_if<mt::UserEvent>(&e)) {
        names_[user->meta.from] = user->user;
    } else if (const auto* done = std::get_if<mt::ConfigComplete>(&e)) {
        if (done->id == configId_) {
            syncTimeout_.stop();
            setState(State::Ready);
        }
    }
    if (onEvent) {
        onEvent(e);
    }
}

}  // namespace sa::app
