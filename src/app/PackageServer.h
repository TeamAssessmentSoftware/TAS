#pragma once

#include <QObject>
#include <QString>

#include <map>

class QTcpServer;
class QTcpSocket;

namespace sa::app {

class PackageServer : public QObject {
    Q_OBJECT

public:
    static constexpr quint16 kPort = 8080;
    static constexpr quint16 kFallbackPort = 8081;
    static constexpr qint64 kOfferMs = 6LL * 60 * 60 * 1000;
    static constexpr qsizetype kMaxRequest = 8192;

    explicit PackageServer(QObject* parent = nullptr);

    bool start();
    quint16 port() const { return port_; }
    QString offer(const QString& path, const QString& sha256);
    QString urlFor(const QString& host, const QString& sha256, const QString& sender) const;
    static QString pathAndQuery(const QString& sha256, const QString& sender);

signals:
    void served(const QString& sha256, const QString& peer);

private:
    struct Offer {
        QString path;
        qint64 untilMs = 0;
    };
    void onConnection();
    void respond(QTcpSocket* socket, const QByteArray& head);

    QTcpServer* server_ = nullptr;
    quint16 port_ = 0;
    std::map<QString, Offer> offers_;
};

}  // namespace sa::app
