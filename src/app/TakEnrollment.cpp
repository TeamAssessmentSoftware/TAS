#include "TakEnrollment.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QTcpSocket>
#include <QTimer>

#include "sa/pki/Tls.h"
#include "sa/tak/Event.h"

namespace sa::app {

HttpsCall::HttpsCall(net::HttpRequest request, Tls tls, QObject* parent)
    : QObject(parent), request_(std::move(request)), tls_(std::move(tls)) {}

HttpsCall::~HttpsCall() = default;

void HttpsCall::run() {
    socket_ = new QTcpSocket(this);
    auto* timeout = new QTimer(this);
    timeout->setSingleShot(true);
    connect(timeout, &QTimer::timeout, this, [this] { finish(QStringLiteral("The server did not answer in time."), false); });
    timeout->start(30000);
    connect(socket_, &QTcpSocket::connected, this, [this] {
        const std::string wire = net::serialize(request_);
        if (!request_.tls) {
            socket_->write(wire.data(), static_cast<qint64>(wire.size()));
            return;
        }
        pki::TlsSession::Config config;
        config.role = pki::TlsSession::Role::Client;
        config.identity = tls_.identity;
        for (const QString& pem : tls_.trustedCaPems) {
            config.trustedCaPems.push_back(pem.toStdString());
        }
        config.pinnedSha256 = tls_.pinnedSha256.toStdString();
        config.serverName = request_.host;
        session_ = std::make_unique<pki::TlsSession>(std::move(config));
        if (!session_->start()) {
            finish(QString::fromStdString(session_->error()), false);
            return;
        }
        session_->send(wire);
        const std::string out = session_->takeOutgoing();
        socket_->write(out.data(), static_cast<qint64>(out.size()));
    });
    connect(socket_, &QTcpSocket::readyRead, this, [this] {
        const QByteArray bytes = socket_->readAll();
        const std::string_view in(bytes.constData(), static_cast<std::size_t>(bytes.size()));
        if (!session_) {
            parser_.feed(in);
        } else {
            session_->receive(in);
            const std::string out = session_->takeOutgoing();
            if (!out.empty()) {
                socket_->write(out.data(), static_cast<qint64>(out.size()));
            }
            if (session_->state() == pki::TlsSession::State::Failed) {
                const QString why = QString::fromStdString(session_->error());
                finish(why, why.contains(QLatin1String("not trusted")) || why.contains(QLatin1String("pinned")));
                return;
            }
            parser_.feed(session_->takeIncoming());
        }
        if (parser_.done()) {
            finish(QString(), false);
        } else if (parser_.failed()) {
            finish(QString::fromStdString(parser_.error()), false);
        }
    });
    connect(socket_, &QTcpSocket::disconnected, this, [this] {
        if (session_) {
            parser_.feed(session_->takeIncoming());
        }
        parser_.finish();
        finish(parser_.done() ? QString() : QString::fromStdString(parser_.error()), false);
    });
    connect(socket_, &QTcpSocket::errorOccurred, this, [this](QAbstractSocket::SocketError error) {
        if (error != QAbstractSocket::RemoteHostClosedError) {
            finish(socket_->errorString(), false);
        }
    });
    socket_->connectToHost(QString::fromStdString(request_.host), request_.port);
}

void HttpsCall::finish(const QString& why, bool untrusted) {
    if (finished_) {
        return;
    }
    finished_ = true;
    if (socket_ != nullptr) {
        socket_->disconnect(this);
        socket_->abort();
    }
    if (why.isEmpty() && parser_.done()) {
        emit done(parser_.response());
    } else {
        QString sha;
        QString subject;
        if (session_ && session_->peer()) {
            sha = QString::fromStdString(session_->peer()->sha256);
            subject = QString::fromStdString(session_->peer()->subject);
        }
        emit failed(why.isEmpty() ? QStringLiteral("The request failed.") : why, untrusted, sha, subject);
    }
    deleteLater();
}

TakEnrollment::TakEnrollment(QObject* parent) : QObject(parent) {}

void TakEnrollment::call(net::HttpRequest request, std::function<void(const net::HttpResponse&)> next) {
    HttpsCall::Tls tls;
    tls.trustedCaPems = request_.trustedCaPems;
    tls.pinnedSha256 = request_.pinnedSha256;
    auto* exchange = new HttpsCall(std::move(request), tls, this);
    connect(exchange, &HttpsCall::done, this, [next = std::move(next)](const net::HttpResponse& response) { next(response); });
    connect(exchange, &HttpsCall::failed, this, [this](const QString& why, bool untrusted, const QString& sha, const QString& subject) {
        if (untrusted && !sha.isEmpty()) {
            emit untrustedServer(sha, subject);
        }
        emit failed(why);
    });
    exchange->run();
}

void TakEnrollment::start(const EnrollmentRequest& request) {
    request_ = request;
    keyPem_.clear();
    emit progress(QStringLiteral("Asking %1 how to name the certificate").arg(request_.host));
    net::HttpRequest config;
    config.host = request_.host.toStdString();
    config.port = request_.enrollPort;
    config.target = "/Marti/api/tls/config";
    // TAK Server answers this only for a signed-in user on the enrollment port.
    config.headers = {{"Authorization", net::basicAuth(request_.username.toStdString(), request_.password.toStdString())},
                      {"Accept", "application/xml"}};
    call(std::move(config), [this](const net::HttpResponse& response) {
        if (response.status == 401 || response.status == 403) {
            emit failed(QStringLiteral("The server did not accept that user name and password."));
            return;
        }
        if (response.status == 404) {
            emit failed(QStringLiteral("The server does not offer certificate enrollment on port %1.").arg(request_.enrollPort));
            return;
        }
        if (response.status != 200) {
            emit failed(QStringLiteral("The server refused the certificate configuration request (HTTP %1).").arg(response.status));
            return;
        }
        // TAK Server wants every name entry it lists, in order, after the CN.
        std::vector<std::pair<std::string, std::string>> entries;
        if (const auto root = tak::parseXml(response.body)) {
            if (const tak::Node* list = root->child("nameEntries"); list != nullptr) {
                for (const tak::Node& entry : list->children) {
                    const std::string name = entry.attrOr("name");
                    if (!name.empty()) {
                        entries.emplace_back(name, entry.attrOr("value"));
                    }
                }
            }
        }
        sign(entries);
    });
}

void TakEnrollment::sign(const std::vector<std::pair<std::string, std::string>>& entries) {
    emit progress(QStringLiteral("Making a key and a certificate request"));
    const auto key = pki::generateKey(2048);
    if (!key) {
        emit failed(QStringLiteral("Could not make a key."));
        return;
    }
    keyPem_ = *key;
    pki::Subject subject;
    subject.commonName = request_.username.toStdString();
    subject.entries = entries;
    const auto csr = pki::makeCsr(keyPem_, subject);
    if (!csr) {
        emit failed(QStringLiteral("Could not make a certificate request for the names the server asked for."));
        return;
    }
    // The body is the bare base64 request without PEM banners.
    std::string body = *csr;
    for (const std::string_view banner : {std::string_view("-----BEGIN CERTIFICATE REQUEST-----"),
                                          std::string_view("-----END CERTIFICATE REQUEST-----")}) {
        if (const auto at = body.find(banner); at != std::string::npos) {
            body.erase(at, banner.size());
        }
    }
    // OpenTAKServer adds its own banners and cannot parse a blank line before the end banner.
    const auto first = body.find_first_not_of(" \r\n");
    const auto last = body.find_last_not_of(" \r\n");
    body = first == std::string::npos ? std::string() : body.substr(first, last - first + 1);
    emit progress(QStringLiteral("Asking %1 to sign the certificate").arg(request_.host));
    net::HttpRequest post;
    post.method = "POST";
    post.host = request_.host.toStdString();
    post.port = request_.enrollPort;
    post.target = "/Marti/api/tls/signClient/v2?clientUid=" + net::percentEncode(request_.selfUid.toStdString()) +
                  "&version=" + net::percentEncode(request_.clientVersion.toStdString());
    post.headers = {{"Authorization", net::basicAuth(request_.username.toStdString(), request_.password.toStdString())},
                    {"Accept", "application/json"},
                    {"Content-Type", "text/plain"}};
    post.body = body;
    call(std::move(post), [this](const net::HttpResponse& response) {
        if (response.status == 401 || response.status == 403) {
            emit failed(QStringLiteral("The server did not accept that user name and password."));
            return;
        }
        if (response.status != 200) {
            emit failed(QStringLiteral("The server refused to sign the certificate (HTTP %1): %2")
                            .arg(response.status)
                            .arg(QString::fromStdString(response.body).trimmed().left(200)));
            return;
        }
        const QJsonObject json = QJsonDocument::fromJson(QByteArray::fromStdString(response.body)).object();
        const QString signedCert = json.value(QStringLiteral("signedCert")).toString();
        if (signedCert.isEmpty()) {
            emit failed(QStringLiteral("The server's answer held no certificate."));
            return;
        }
        pki::Identity identity;
        identity.keyPem = keyPem_;
        identity.certPem = pki::pemFromBody(signedCert.toStdString());
        TakServer server;
        server.name = request_.host;
        server.host = request_.host;
        server.port = request_.streamPort;
        server.tls = true;
        for (int i = 0; i < 16; ++i) {
            const QString ca = json.value(QStringLiteral("ca%1").arg(i)).toString();
            if (ca.isEmpty()) {
                continue;
            }
            const std::string pem = pki::pemFromBody(ca.toStdString());
            identity.caPems.push_back(pem);
            server.trustedCaPems << QString::fromStdString(pem);
        }
        if (!pki::keyMatchesCert(identity.keyPem, identity.certPem)) {
            emit failed(QStringLiteral("The certificate the server returned does not match the key."));
            return;
        }
        server.identity = identity;
        emit progress(QStringLiteral("Enrolled"));
        emit finished(server);
    });
}

}
