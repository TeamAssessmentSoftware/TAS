#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>

#include "TakStream.h"
#include "sa/net/Http.h"

class QTcpSocket;

namespace sa::app {

struct EnrollmentRequest {
    QString host;
    quint16 enrollPort = 8446;
    quint16 streamPort = 8089;
    QString username;
    QString password;
    QString selfUid;
    QString clientVersion;
    QStringList trustedCaPems;
    QString pinnedSha256;
};

class HttpsCall : public QObject {
    Q_OBJECT

public:
    struct Tls {
        QStringList trustedCaPems;
        QString pinnedSha256;
        std::optional<pki::Identity> identity;
    };

    HttpsCall(net::HttpRequest request, Tls tls, QObject* parent = nullptr);
    ~HttpsCall() override;
    void run();

signals:
    void done(const sa::net::HttpResponse& response);
    void failed(const QString& why, bool untrusted, const QString& sha256, const QString& subject);

private:
    void finish(const QString& why, bool untrusted);

    net::HttpRequest request_;
    Tls tls_;
    QTcpSocket* socket_ = nullptr;
    std::unique_ptr<pki::TlsSession> session_;
    net::ResponseParser parser_;
    bool finished_ = false;
};

class TakEnrollment : public QObject {
    Q_OBJECT

public:
    explicit TakEnrollment(QObject* parent = nullptr);
    void start(const EnrollmentRequest& request);

signals:
    void progress(const QString& step);
    void finished(const sa::app::TakServer& server);
    void failed(const QString& why);
    void untrustedServer(const QString& sha256, const QString& subject);

private:
    void call(net::HttpRequest request, std::function<void(const net::HttpResponse&)> next);
    void sign(const std::vector<std::pair<std::string, std::string>>& entries);

    EnrollmentRequest request_;
    std::string keyPem_;
};

}
