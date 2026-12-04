#include "TakLink.h"

#include <QDateTime>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QWebSocket>

#include "sa/tak/Event.h"

#include <algorithm>
#include <cmath>

namespace sa::app {

TakLink::TakLink(QObject* parent) : QObject(parent) {
    retry_.setSingleShot(true);
    timeout_.setSingleShot(true);
    connect(&retry_, &QTimer::timeout, this, &TakLink::open);
    connect(&timeout_, &QTimer::timeout, this, [this] {
        if (socket_ != nullptr && status_ != Status::Open) {
            socket_->abort();
        }
    });
}

TakLink::~TakLink() { stop(); }

QString TakLink::normaliseUrl(const QString& typed) {
    QString url = typed.trimmed();
    if (url.isEmpty()) {
        return url;
    }
    if (!url.contains(QRegularExpression(QStringLiteral("^wss?://"), QRegularExpression::CaseInsensitiveOption))) {
        url = QStringLiteral("ws://") + url;
    }
    if (!url.contains(QRegularExpression(QStringLiteral(":\\d+(/|$)")))) {
        while (url.endsWith(QLatin1Char('/'))) {
            url.chop(1);
        }
        url += QStringLiteral(":8090");
    }
    return url;
}

int TakLink::backoffDelay(int attempt, double random) {
    const double exponential = std::min(kBaseDelayMs * std::pow(2.0, attempt), static_cast<double>(kMaxDelayMs));
    const double jittered = exponential / 2.0 + random * (exponential / 2.0);
    return std::max(1, static_cast<int>(std::lround(jittered)));
}

void TakLink::start(const QUrl& url) {
    stop();
    stopping_ = false;
    url_ = url;
    attempt_ = 0;
    everOpened_ = false;
    open();
}

void TakLink::startStream(const TakServer& server, const QString& selfUid) {
    stop();
    stopping_ = false;
    url_ = QUrl(QStringLiteral("%1://%2:%3").arg(server.tls ? QStringLiteral("ssl") : QStringLiteral("tcp"), server.host)
                    .arg(server.port));
    attempt_ = 0;
    everOpened_ = false;
    stream_ = new TakStream(this);
    connect(stream_, &TakStream::stateChanged, this, &TakLink::onStreamState);
    connect(stream_, &TakStream::untrustedServer, this, &TakLink::untrustedServer);
    connect(stream_, &TakStream::received, this, [this](const tak::Event& event) {
        const std::string xml = event.xml();
        onBytes(QByteArray::fromStdString(xml));
    });
    setStatus(Status::Connecting);
    stream_->start(server, selfUid);
}

void TakLink::onStreamState(TakStream::State state) {
    switch (state) {
    case TakStream::State::Open:
        everOpened_ = true;
        setStatus(Status::Open);
        emit opened();
        break;
    case TakStream::State::Connecting:
        setStatus(everOpened_ ? Status::Reconnecting : Status::Connecting);
        break;
    case TakStream::State::Retrying:
        if (!everOpened_) {
            const QString reason = stream_ != nullptr ? stream_->lastError() : QString();
            stop();
            emit firstAttemptFailed(reason.isEmpty() ? QStringLiteral("the server did not answer") : reason);
            return;
        }
        setStatus(Status::Reconnecting);
        break;
    case TakStream::State::Failed: {
        const QString reason = stream_ != nullptr ? stream_->lastError() : QString();
        stop();
        emit firstAttemptFailed(reason.isEmpty() ? QStringLiteral("the connection failed") : reason);
        break;
    }
    case TakStream::State::Off:
        break;
    }
}

void TakLink::stop() {
    stopping_ = true;
    if (stream_ != nullptr) {
        stream_->disconnect(this);
        stream_->stop();
        stream_->deleteLater();
        stream_ = nullptr;
    }
    retry_.stop();
    timeout_.stop();
    if (socket_ != nullptr) {
        socket_->disconnect(this);
        socket_->abort();
        socket_->deleteLater();
        socket_ = nullptr;
    }
    setStatus(Status::Closed);
}

bool TakLink::send(const QString& xml) {
    if (stream_ != nullptr) {
        if (status_ != Status::Open) {
            return false;
        }
        const auto event = tak::parseEvent(xml.toStdString(), QDateTime::currentMSecsSinceEpoch());
        return event && stream_->send(*event);
    }
    if (socket_ == nullptr || status_ != Status::Open) {
        return false;
    }
    return socket_->sendTextMessage(xml) > 0;
}

void TakLink::open() {
    if (stopping_) {
        return;
    }
    if (socket_ != nullptr) {
        socket_->disconnect(this);
        socket_->deleteLater();
    }
    socket_ = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);
    setStatus(everOpened_ || attempt_ > 0 ? Status::Reconnecting : Status::Connecting);
    connect(socket_, &QWebSocket::connected, this, [this] {
        timeout_.stop();
        attempt_ = 0;
        everOpened_ = true;
        setStatus(Status::Open);
        emit opened();
    });
    connect(socket_, &QWebSocket::disconnected, this, [this] {
        timeout_.stop();
        if (stopping_) {
            return;
        }
        if (!everOpened_) {
            const QString reason = socket_ != nullptr ? socket_->errorString() : QString();
            stop();
            emit firstAttemptFailed(reason.isEmpty() ? QStringLiteral("the server did not answer") : reason);
            return;
        }
        scheduleRetry();
    });
    connect(socket_, &QWebSocket::binaryMessageReceived, this, &TakLink::onBytes);
    connect(socket_, &QWebSocket::textMessageReceived, this, [this](const QString& text) { onBytes(text.toUtf8()); });
    timeout_.start(kTimeoutMs);
    socket_->open(url_);
}

void TakLink::scheduleRetry() {
    setStatus(Status::Reconnecting);
    retry_.start(backoffDelay(attempt_++, QRandomGenerator::global()->generateDouble()));
}

void TakLink::onBytes(const QByteArray& bytes) {
    const std::string_view view(bytes.constData(), static_cast<std::size_t>(bytes.size()));
    if (cot::isOwnEcho(view)) {
        return;
    }
    emit raw(bytes);
    if (const auto event = cot::decodeFrame(view, QDateTime::currentMSecsSinceEpoch())) {
        emit received(*event);
    }
}

void TakLink::setStatus(Status status) {
    if (status_ == status) {
        return;
    }
    status_ = status;
    emit statusChanged(status);
}

}  // namespace sa::app
