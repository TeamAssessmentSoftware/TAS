#include "TakMesh.h"

#include <QNetworkDatagram>
#include <QRegularExpression>
#include <QStringList>
#include <QTcpServer>
#include <QTcpSocket>
#include <QUdpSocket>

#include <algorithm>
#include <memory>
#include <optional>

#ifdef Q_OS_WIN
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <tlhelp32.h>
#endif

namespace sa::app {
namespace {

constexpr unsigned char kMagic = 0xbf;
constexpr int kMaxShift = 49;

bool virtualName(const QString& name) {
    static const QRegularExpression pattern(
        QStringLiteral("vethernet|virtualbox|vmware|vbox|docker|^br-|virbr|hyper-v|loopback|tailscale|zerotier|wsl|utun|tun|tap"),
        QRegularExpression::CaseInsensitiveOption);
    return pattern.match(name).hasMatch();
}

unsigned char byteAt(const QByteArray& bytes, qsizetype i) { return static_cast<unsigned char>(bytes.at(i)); }

bool meshFramed(const QByteArray& bytes) {
    return bytes.size() >= 3 && byteAt(bytes, 0) == kMagic && (byteAt(bytes, 1) & 0x80) == 0 && byteAt(bytes, 2) == kMagic;
}

std::optional<qsizetype> frameEnd(const QByteArray& bytes, qsizetype pos) {
    quint64 length = 0;
    int shift = 0;
    qsizetype i = pos + 1;
    bool complete = false;
    while (!complete && i < bytes.size() && shift < kMaxShift) {
        const unsigned char v = byteAt(bytes, i++);
        length |= static_cast<quint64>(v & 0x7fu) << shift;
        complete = (v & 0x80u) == 0;
        shift += 7;
    }
    if (!complete || length > static_cast<quint64>(bytes.size() - i)) {
        return std::nullopt;
    }
    return i + static_cast<qsizetype>(length);
}

std::optional<qsizetype> streamFrameAt(const QByteArray& bytes, qsizetype pos) {
    if (pos >= bytes.size() || byteAt(bytes, pos) != kMagic) {
        return std::nullopt;
    }
    return frameEnd(bytes, pos);
}

}  // namespace

TakMesh::TakMesh(QObject* parent) : QObject(parent) {
    watchTimer_.setInterval(kWatchMs);
    networkTimer_.setInterval(kNetworkMs);
    rejoinTimer_.setSingleShot(true);
    connect(&watchTimer_, &QTimer::timeout, this, &TakMesh::watchTakApps);
    connect(&networkTimer_, &QTimer::timeout, this, &TakMesh::watchNetwork);
    connect(&rejoinTimer_, &QTimer::timeout, this, &TakMesh::open);
}

TakMesh::~TakMesh() { closeAll(); }

void TakMesh::start() {
    if (running_) {
        return;
    }
    running_ = true;
    takAppSeen_ = takAppRunning();
    open();
    networkTimer_.start();
#ifdef Q_OS_WIN
    watchTimer_.start();
#endif
}

void TakMesh::stop() {
    if (!running_) {
        return;
    }
    running_ = false;
    watchTimer_.stop();
    networkTimer_.stop();
    rejoinTimer_.stop();
    closeAll();
    interfaces_.clear();
    signature_.clear();
    setState(State::Off);
}

QString TakMesh::address() const { return interfaces_.empty() ? QString() : interfaces_.front().address.toString(); }

QString TakMesh::endpoint() const {
    const QString at = address();
    if (at.isEmpty() || directPort_ == 0) {
        return QString();
    }
    return QStringLiteral("%1:%2:tcp").arg(at).arg(directPort_);
}

bool TakMesh::sendSa(const QByteArray& xml) {
    return running_ && send(QHostAddress(QString::fromLatin1(kSaGroup)), kSaPort, xml);
}

bool TakMesh::sendChat(const QByteArray& xml) {
    return running_ && send(QHostAddress(QString::fromLatin1(kChatGroup)), kChatPort, xml);
}

bool TakMesh::sendDirect(const QString& endpoint, const QByteArray& xml) {
    const QStringList parts = endpoint.split(QLatin1Char(':'));
    const QString host = parts.value(0).trimmed();
    if (!running_ || host.isEmpty() || host == QStringLiteral("*")) {
        return false;
    }
    if (parts.size() > 2 && parts.at(2) != QStringLiteral("tcp")) {
        return false;
    }
    bool ok = false;
    const int port = parts.value(1).toInt(&ok);
    auto* socket = new QTcpSocket(this);
    connect(socket, &QTcpSocket::connected, socket, [socket, xml] {
        socket->write(xml);
        socket->disconnectFromHost();
    });
    connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
    connect(socket, &QTcpSocket::errorOccurred, socket, [socket](QAbstractSocket::SocketError) { socket->deleteLater(); });
    QTimer::singleShot(kDirectConnectMs, socket, [socket] {
        if (socket->state() != QAbstractSocket::ConnectedState) {
            socket->abort();
            socket->deleteLater();
        }
    });
    socket->connectToHost(host, static_cast<quint16>(ok && port > 0 ? port : kDirectPort));
    return true;
}

std::vector<MeshInterface> TakMesh::lanInterfaces() {
    std::vector<MeshInterface> out;
    for (const QNetworkInterface& iface : QNetworkInterface::allInterfaces()) {
        const QNetworkInterface::InterfaceFlags flags = iface.flags();
        if (!flags.testFlag(QNetworkInterface::IsUp) || !flags.testFlag(QNetworkInterface::IsRunning) ||
            flags.testFlag(QNetworkInterface::IsLoopBack)) {
            continue;
        }
        for (const QNetworkAddressEntry& entry : iface.addressEntries()) {
            const QHostAddress ip = entry.ip();
            if (ip.protocol() != QAbstractSocket::IPv4Protocol || ip.isLoopback() || ip.isLinkLocal()) {
                continue;
            }
            const bool isVirtual = iface.type() == QNetworkInterface::Virtual || virtualName(iface.humanReadableName()) ||
                                   virtualName(iface.name());
            out.push_back(MeshInterface{iface, ip, isVirtual});
            break;
        }
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const MeshInterface& a, const MeshInterface& b) { return !a.isVirtual && b.isVirtual; });
    return out;
}

std::pair<std::vector<QByteArray>, QByteArray> TakMesh::split(const QByteArray& buffer) {
    std::vector<QByteArray> frames;
    if (buffer.isEmpty() || meshFramed(buffer)) {
        return {frames, buffer};
    }
    if (byteAt(buffer, 0) == kMagic) {
        qsizetype pos = 0;
        std::optional<qsizetype> end = streamFrameAt(buffer, pos);
        while (end) {
            frames.push_back(buffer.mid(pos, *end - pos));
            pos = *end;
            end = streamFrameAt(buffer, pos);
        }
        return {frames, buffer.mid(pos)};
    }
    static const QByteArray kEndTag("</event>");
    qsizetype consumed = 0;
    qsizetype end = buffer.indexOf(kEndTag, consumed);
    while (end >= 0) {
        const qsizetype stop = end + kEndTag.size();
        const qsizetype tagStart = buffer.indexOf('<', consumed);
        const qsizetype begin = tagStart >= consumed && tagStart <= end ? tagStart : consumed;
        frames.push_back(buffer.mid(begin, stop - begin));
        consumed = stop;
        end = buffer.indexOf(kEndTag, consumed);
    }
    return {frames, buffer.mid(consumed)};
}

QByteArray TakMesh::withEndpointHost(const QByteArray& bytes, const QHostAddress& address) {
    if (address.isNull() || address == QHostAddress(QHostAddress::AnyIPv4) || !bytes.contains("endpoint=\"")) {
        return bytes;
    }
    static const QRegularExpression pattern(
        QStringLiteral(R"re((<contact\b[^>]*?\bendpoint=")(\d{1,3}(?:\.\d{1,3}){3})(:\d+:(?:tcp|srctcp)"))re"));
    QString text = QString::fromUtf8(bytes);
    const QRegularExpressionMatch match = pattern.match(text);
    if (!match.hasMatch()) {
        return bytes;
    }
    text.replace(match.capturedStart(2), match.capturedLength(2), address.toString());
    return text.toUtf8();
}

bool TakMesh::takAppRunning() {
#ifdef Q_OS_WIN
    HANDLE snapshot = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snapshot == INVALID_HANDLE_VALUE) {
        return false;
    }
    PROCESSENTRY32W entry{};
    entry.dwSize = static_cast<DWORD>(sizeof(entry));
    bool found = false;
    for (BOOL more = Process32FirstW(snapshot, &entry); more && !found; more = Process32NextW(snapshot, &entry)) {
        found = lstrcmpiW(entry.szExeFile, L"WinTAK.exe") == 0;
    }
    CloseHandle(snapshot);
    return found;
#else
    return false;
#endif
}

void TakMesh::open() {
    if (!running_) {
        return;
    }
    closeAll();
    interfaces_ = lanInterfaces();
    signature_ = signatureOf(interfaces_);
    if (interfaces_.empty()) {
        setState(State::NoNetwork);
        return;
    }
    openSenders();
    sa_ = openGroup(QHostAddress(QString::fromLatin1(kSaGroup)), kSaPort);
    chat_ = openGroup(QHostAddress(QString::fromLatin1(kChatGroup)), kChatPort);
    openDirect();
    settle();
}

void TakMesh::settle() {
    if (senders_.empty()) {
        setState(State::NoNetwork);
        return;
    }
    setState(receiving() ? State::Open : State::SendOnly);
}

void TakMesh::closeReceivers() {
    for (QUdpSocket** socket : {&sa_, &chat_}) {
        if (*socket != nullptr) {
            (*socket)->close();
            (*socket)->deleteLater();
            *socket = nullptr;
        }
    }
    if (direct_ != nullptr) {
        direct_->close();
        direct_->deleteLater();
        direct_ = nullptr;
    }
    directPort_ = 0;
}

void TakMesh::closeAll() {
    closeReceivers();
    for (QUdpSocket* socket : senders_) {
        socket->close();
        socket->deleteLater();
    }
    senders_.clear();
}

QUdpSocket* TakMesh::openGroup(const QHostAddress& group, quint16 port) {
    auto* socket = new QUdpSocket(this);
    if (!socket->bind(QHostAddress::AnyIPv4, port, QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint)) {
        delete socket;
        return nullptr;
    }
    bool joined = false;
    for (const MeshInterface& i : interfaces_) {
        joined = socket->joinMulticastGroup(group, i.iface) || joined;
    }
    if (!joined) {
        delete socket;
        return nullptr;
    }
    connect(socket, &QUdpSocket::readyRead, this, [this, socket] {
        while (socket->hasPendingDatagrams()) {
            const QNetworkDatagram datagram = socket->receiveDatagram();
            if (!datagram.data().isEmpty()) {
                emit received(datagram.data());
            }
        }
    });
    return socket;
}

void TakMesh::openSenders() {
    for (const MeshInterface& i : interfaces_) {
        auto* socket = new QUdpSocket(this);
        if (!socket->bind(i.address, 0)) {
            delete socket;
            continue;
        }
        socket->setMulticastInterface(i.iface);
        socket->setSocketOption(QAbstractSocket::MulticastTtlOption, 1);
        socket->setSocketOption(QAbstractSocket::MulticastLoopbackOption, 1);
        senders_.push_back(socket);
    }
}

void TakMesh::openDirect() {
    for (const quint16 port : {kDirectPort, kFallbackPort}) {
        auto* server = new QTcpServer(this);
        if (server->listen(QHostAddress::AnyIPv4, port)) {
            direct_ = server;
            directPort_ = port;
            connect(server, &QTcpServer::newConnection, this, &TakMesh::acceptClients);
            return;
        }
        delete server;
    }
}

void TakMesh::acceptClients() {
    QTcpServer* server = direct_;
    if (server == nullptr) {
        return;
    }
    while (QTcpSocket* client = server->nextPendingConnection()) {
        auto pending = std::make_shared<QByteArray>();
        connect(client, &QTcpSocket::readyRead, this, [this, client, pending] {
            pending->append(client->readAll());
            if (pending->size() > kMaxStreamBytes) {
                pending->clear();
                client->abort();
                return;
            }
            auto [frames, rest] = split(*pending);
            for (const QByteArray& frame : frames) {
                emit received(frame);
            }
            *pending = rest;
        });
        connect(client, &QTcpSocket::disconnected, this, [this, client, pending] {
            if (!pending->trimmed().isEmpty()) {
                emit received(*pending);
            }
            pending->clear();
            client->deleteLater();
        });
        QTimer::singleShot(kClientMs, client, [client] { client->disconnectFromHost(); });
    }
}

bool TakMesh::send(const QHostAddress& group, quint16 port, const QByteArray& bytes) {
    bool sent = false;
    for (QUdpSocket* socket : senders_) {
        const QByteArray out = withEndpointHost(bytes, socket->localAddress());
        sent = socket->writeDatagram(out, group, port) == out.size() || sent;
    }
    return sent;
}

void TakMesh::watchTakApps() {
    const bool present = takAppRunning();
    if (present == takAppSeen_) {
        return;
    }
    takAppSeen_ = present;
    if (present) {
        closeReceivers();
        setState(State::Yielding);
        rejoinTimer_.start(kYieldMs);
    } else {
        rejoinTimer_.start(kRejoinMs);
    }
}

void TakMesh::watchNetwork() {
    if (state_ == State::Yielding || rejoinTimer_.isActive()) {
        return;
    }
    const bool changed = signatureOf(lanInterfaces()) != signature_;
    const bool retry = state_ == State::SendOnly && !takAppSeen_;
    if (changed || retry || state_ == State::NoNetwork) {
        open();
    }
}

void TakMesh::setState(State next) {
    state_ = next;
    emit stateChanged();
}

QString TakMesh::signatureOf(const std::vector<MeshInterface>& interfaces) {
    QStringList parts;
    for (const MeshInterface& i : interfaces) {
        parts << i.iface.name() + QLatin1Char('=') + i.address.toString();
    }
    return parts.join(QLatin1Char(';'));
}

}  // namespace sa::app
