#include "PackageServer.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QHostAddress>
#include <QPointer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUrl>
#include <QUrlQuery>

namespace sa::app {
namespace {

constexpr int kIdleMs = 30000;
constexpr qint64 kChunk = 256 * 1024;

QByteArray status(int code, const char* text, const QByteArray& body = {}) {
    QByteArray out = "HTTP/1.1 " + QByteArray::number(code) + ' ' + text + "\r\nContent-Type: text/plain\r\nContent-Length: " +
                     QByteArray::number(body.size()) + "\r\nConnection: close\r\n\r\n";
    return out + body;
}

}  // namespace

PackageServer::PackageServer(QObject* parent) : QObject(parent) {}

bool PackageServer::start() {
    if (server_ != nullptr && server_->isListening()) {
        return true;
    }
    for (const quint16 port : {kPort, kFallbackPort, quint16(0)}) {
        auto* server = new QTcpServer(this);
        if (server->listen(QHostAddress::AnyIPv4, port)) {
            server_ = server;
            port_ = server->serverPort();
            connect(server_, &QTcpServer::newConnection, this, &PackageServer::onConnection);
            return true;
        }
        server->deleteLater();
    }
    return false;
}

QString PackageServer::pathAndQuery(const QString& sha256, const QString& sender) {
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("file"), sha256);
    q.addQueryItem(QStringLiteral("sender"), sender);
    return QStringLiteral("/getfile?") + q.toString(QUrl::FullyEncoded);
}

QString PackageServer::offer(const QString& path, const QString& sha256) {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (auto it = offers_.begin(); it != offers_.end();) {
        it = it->second.untilMs < now ? offers_.erase(it) : std::next(it);
    }
    offers_[sha256.toLower()] = Offer{path, now + kOfferMs};
    return sha256.toLower();
}

QString PackageServer::urlFor(const QString& host, const QString& sha256, const QString& sender) const {
    return QStringLiteral("http://%1:%2%3").arg(host).arg(port_).arg(pathAndQuery(sha256.toLower(), sender));
}

void PackageServer::onConnection() {
    while (QTcpSocket* socket = server_->nextPendingConnection()) {
        auto* idle = new QTimer(socket);
        idle->setSingleShot(true);
        idle->start(kIdleMs);
        connect(idle, &QTimer::timeout, socket, &QTcpSocket::abort);
        connect(socket, &QTcpSocket::disconnected, socket, &QObject::deleteLater);
        connect(socket, &QTcpSocket::readyRead, this, [this, socket] {
            if (socket->property("answered").toBool()) {
                socket->readAll();
                return;
            }
            QByteArray head = socket->property("head").toByteArray() + socket->readAll();
            if (!head.contains("\r\n\r\n")) {
                if (head.size() > kMaxRequest) {
                    socket->write(status(431, "Request Header Fields Too Large"));
                    socket->disconnectFromHost();
                    return;
                }
                socket->setProperty("head", head);
                return;
            }
            socket->setProperty("answered", true);
            respond(socket, head);
        });
    }
}

void PackageServer::respond(QTcpSocket* socket, const QByteArray& head) {
    const QList<QByteArray> words = head.left(head.indexOf("\r\n")).split(' ');
    if (words.size() < 2 || (words[0] != "GET" && words[0] != "HEAD")) {
        socket->write(status(405, "Method Not Allowed"));
        socket->disconnectFromHost();
        return;
    }
    const QUrl url(QStringLiteral("http://x") + QString::fromLatin1(words[1]));
    const QString hash = QUrlQuery(url).queryItemValue(QStringLiteral("file")).toLower();
    const auto it = offers_.find(hash);
    if (url.path() != QLatin1String("/getfile") || it == offers_.end() || it->second.untilMs < QDateTime::currentMSecsSinceEpoch()) {
        socket->write(status(404, "Not Found", "File not found"));
        socket->disconnectFromHost();
        return;
    }
    auto* file = new QFile(it->second.path, socket);
    if (!file->open(QIODevice::ReadOnly)) {
        socket->write(status(404, "Not Found", "File not found"));
        socket->disconnectFromHost();
        return;
    }
    const QString name = QFileInfo(it->second.path).fileName();
    QByteArray out = "HTTP/1.1 200 OK\r\nContent-Type: application/x-zip-compressed\r\nContent-Length: " + QByteArray::number(file->size()) +
                     "\r\nContent-Disposition: attachment; filename=\"" + QUrl::toPercentEncoding(name, " ._-") +
                     "\"\r\nConnection: close\r\n\r\n";
    socket->write(out);
    if (words[0] == "HEAD") {
        socket->disconnectFromHost();
        return;
    }
    const QString peer = socket->peerAddress().toString();
    const auto pump = [this, socket, file, hash, peer] {
        if (auto* idle = socket->findChild<QTimer*>()) {
            idle->start(kIdleMs);
        }
        while (socket->bytesToWrite() < kChunk && !file->atEnd()) {
            const QByteArray chunk = file->read(kChunk);
            if (chunk.isEmpty()) {
                socket->abort();
                return;
            }
            socket->write(chunk);
        }
        if (file->atEnd() && socket->bytesToWrite() == 0 && !socket->property("done").toBool()) {
            socket->setProperty("done", true);
            emit served(hash, peer);
            socket->disconnectFromHost();
        }
    };
    connect(socket, &QTcpSocket::bytesWritten, socket, pump);
    pump();
}

}  // namespace sa::app
