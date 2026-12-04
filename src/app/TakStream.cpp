#include "TakStream.h"

#include <QDateTime>
#include <QTcpSocket>
#include <QTimer>

#include <algorithm>

#include "sa/pki/Tls.h"

namespace sa::app {
namespace {

qint64 nowMs() { return QDateTime::currentMSecsSinceEpoch(); }

}

TakStream::TakStream(QObject* parent)
    : QObject(parent), ping_(new QTimer(this)), retry_(new QTimer(this)), settle_(new QTimer(this)) {
    ping_->setInterval(kPingMs);
    connect(ping_, &QTimer::timeout, this, [this] {
        if (state_ != State::Open) {
            return;
        }
        if (nowMs() - heardMs_ > kSilenceMs) {
            retry(QStringLiteral("The server went quiet."));
            return;
        }
        send(tak::ping(selfUid_.toStdString(), nowMs()));
    });
    retry_->setSingleShot(true);
    connect(retry_, &QTimer::timeout, this, &TakStream::connectNow);
    // Waits for OpenTAKServer to set up the connection.
    settle_->setSingleShot(true);
    settle_->setInterval(kSettleMs);
    connect(settle_, &QTimer::timeout, this, [this] {
        ping_->start();
        setState(State::Open);
        emit opened();
    });
}

TakStream::~TakStream() { stop(); }

void TakStream::setState(State state) {
    if (state_ != state) {
        state_ = state;
        emit stateChanged(state);
    }
}

void TakStream::start(const TakServer& server, const QString& selfUid) {
    stop();
    server_ = server;
    selfUid_ = selfUid;
    stopping_ = false;
    attempts_ = 0;
    error_.clear();
    connectNow();
}

void TakStream::stop() {
    stopping_ = true;
    retry_->stop();
    ping_->stop();
    settle_->stop();
    if (socket_ != nullptr) {
        if (tls_ && tls_->state() == pki::TlsSession::State::Open) {
            tls_->close();
            flushTls();
        }
        socket_->disconnect(this);
        socket_->abort();
        socket_->deleteLater();
        socket_ = nullptr;
    }
    tls_.reset();
    protobuf_ = false;
    requested_ = false;
    setState(State::Off);
}

void TakStream::connectNow() {
    if (stopping_) {
        return;
    }
    if (socket_ != nullptr) {
        socket_->disconnect(this);
        socket_->abort();
        socket_->deleteLater();
    }
    tls_.reset();
    reader_ = tak::StreamReader();
    protobuf_ = false;
    requested_ = false;
    peer_.reset();
    setState(attempts_ == 0 ? State::Connecting : State::Retrying);
    socket_ = new QTcpSocket(this);
    socket_->setSocketOption(QAbstractSocket::LowDelayOption, 1);
    socket_->setSocketOption(QAbstractSocket::KeepAliveOption, 1);
    connect(socket_, &QTcpSocket::connected, this, &TakStream::onConnected);
    connect(socket_, &QTcpSocket::readyRead, this, &TakStream::onReadyRead);
    connect(socket_, &QTcpSocket::disconnected, this, &TakStream::onClosed);
    connect(socket_, &QTcpSocket::errorOccurred, this, [this](QAbstractSocket::SocketError) {
        if (socket_ != nullptr && socket_->state() != QAbstractSocket::ConnectedState) {
            retry(socket_->errorString());
        }
    });
    socket_->connectToHost(server_.host, server_.port);
}

void TakStream::onConnected() {
    if (!server_.tls) {
        open();
        return;
    }
    pki::TlsSession::Config config;
    config.role = pki::TlsSession::Role::Client;
    config.identity = server_.identity;
    for (const QString& pem : server_.trustedCaPems) {
        config.trustedCaPems.push_back(pem.toStdString());
    }
    config.serverName = server_.host.toStdString();
    config.verifyHostname = server_.verifyHostname;
    config.pinnedSha256 = server_.pinnedSha256.toStdString();
    tls_ = std::make_unique<pki::TlsSession>(std::move(config));
    if (!tls_->start()) {
        failHard(QString::fromStdString(tls_->error()));
        return;
    }
    flushTls();
}

void TakStream::flushTls() {
    if (!tls_ || socket_ == nullptr) {
        return;
    }
    const std::string out = tls_->takeOutgoing();
    if (!out.empty()) {
        socket_->write(out.data(), static_cast<qint64>(out.size()));
    }
}

void TakStream::writeWire(std::string_view bytes) {
    if (socket_ == nullptr) {
        return;
    }
    if (tls_) {
        tls_->send(bytes);
        flushTls();
    } else {
        socket_->write(bytes.data(), static_cast<qint64>(bytes.size()));
    }
}

void TakStream::onReadyRead() {
    if (socket_ == nullptr) {
        return;
    }
    const QByteArray bytes = socket_->readAll();
    heardMs_ = nowMs();
    if (!tls_) {
        deliver(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
        return;
    }
    const bool wasOpen = tls_->state() == pki::TlsSession::State::Open;
    tls_->receive(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
    flushTls();
    if (tls_->state() == pki::TlsSession::State::Failed) {
        peer_ = tls_->peer();
        const QString why = QString::fromStdString(tls_->error());
        if (why.contains(QLatin1String("not trusted")) || why.contains(QLatin1String("pinned"))) {
            if (peer_) {
                emit untrustedServer(QString::fromStdString(peer_->sha256), QString::fromStdString(peer_->subject));
            }
            failHard(why);
        } else {
            retry(why);
        }
        return;
    }
    if (!wasOpen && tls_->state() == pki::TlsSession::State::Open) {
        peer_ = tls_->peer();
        open();
    }
    const std::string plain = tls_->takeIncoming();
    if (!plain.empty()) {
        deliver(plain);
    }
    if (tls_ && tls_->state() == pki::TlsSession::State::Closed) {
        retry(QStringLiteral("The server closed the connection."));
    }
}

void TakStream::open() {
    attempts_ = 0;
    error_.clear();
    heardMs_ = nowMs();
    settle_->start();
}

void TakStream::deliver(std::string_view plain) {
    reader_.feed(plain);
    while (auto frame = reader_.next()) {
        std::optional<tak::Event> event;
        if (frame->proto) {
            event = tak::decodeEvent(frame->data, nowMs());
        } else {
            event = tak::parseEvent(frame->data, nowMs());
        }
        if (event) {
            handle(*event);
        }
    }
    if (reader_.error() != tak::StreamReader::Error::None) {
        retry(QStringLiteral("The server sent a message too large or malformed to read."));
    }
}

void TakStream::handle(const tak::Event& event) {
    if (event.type == tak::kProtocolSupport) {
        if (server_.protobuf && !requested_ && tak::offersProtocol(event)) {
            requested_ = true;
            const std::string request = tak::protocolRequest(tak::kProtocolVersion, nowMs()).xml();
            writeWire(request);
        }
        return;
    }
    if (event.type == tak::kProtocolResponse) {
        if (tak::protocolAccepted(event).value_or(false) && !protobuf_) {
            protobuf_ = true;
            emit protocolChanged(true);
        }
        return;
    }
    if (event.type == tak::kPong) {
        return;
    }
    emit received(event);
}

bool TakStream::send(const tak::Event& event) {
    if (state_ != State::Open || socket_ == nullptr) {
        return false;
    }
    if (protobuf_) {
        writeWire(tak::streamFrame(tak::encodeEvent(event)));
    } else {
        writeWire(event.xml());
    }
    return true;
}

void TakStream::onClosed() { retry(QStringLiteral("The connection closed.")); }

void TakStream::retry(const QString& why) {
    if (stopping_ || state_ == State::Failed) {
        return;
    }
    error_ = why;
    ping_->stop();
    settle_->stop();
    if (socket_ != nullptr) {
        socket_->disconnect(this);
        socket_->abort();
        socket_->deleteLater();
        socket_ = nullptr;
    }
    tls_.reset();
    ++attempts_;
    const int delay = std::min(60000, 1000 * (1 << std::min(attempts_, 6)));
    setState(State::Retrying);
    retry_->start(delay);
}

void TakStream::failHard(const QString& why) {
    error_ = why;
    ping_->stop();
    settle_->stop();
    retry_->stop();
    if (socket_ != nullptr) {
        socket_->disconnect(this);
        socket_->abort();
        socket_->deleteLater();
        socket_ = nullptr;
    }
    tls_.reset();
    setState(State::Failed);
}

}
