#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

#include <memory>
#include <optional>
#include <string_view>

#include "sa/pki/Pki.h"
#include "sa/tak/Event.h"
#include "sa/tak/Proto.h"

class QTcpSocket;
class QTimer;

namespace sa::pki {
class TlsSession;
}

namespace sa::app {

struct TakServer {
    QString name;
    QString host;
    quint16 port = 8089;
    bool tls = true;
    std::optional<pki::Identity> identity;
    QStringList trustedCaPems;
    QString pinnedSha256;
    bool verifyHostname = false;
    bool protobuf = true;
};

class TakStream : public QObject {
    Q_OBJECT

public:
    enum class State { Off, Connecting, Open, Retrying, Failed };

    explicit TakStream(QObject* parent = nullptr);
    ~TakStream() override;

    void start(const TakServer& server, const QString& selfUid);
    void stop();
    bool send(const tak::Event& event);

    State state() const { return state_; }
    bool usingProtobuf() const { return protobuf_; }
    QString lastError() const { return error_; }
    std::optional<pki::CertInfo> peerCertificate() const { return peer_; }
    const TakServer& server() const { return server_; }

    static constexpr int kPingMs = 15000;
    static constexpr int kSilenceMs = 60000;
    static constexpr int kSettleMs = 1000;

signals:
    void stateChanged(sa::app::TakStream::State state);
    void opened();
    void received(const sa::tak::Event& event);
    void protocolChanged(bool protobuf);
    void untrustedServer(const QString& sha256, const QString& subject);

private:
    void connectNow();
    void onConnected();
    void onReadyRead();
    void onClosed();
    void open();
    void retry(const QString& why);
    void failHard(const QString& why);
    void writeWire(std::string_view bytes);
    void flushTls();
    void deliver(std::string_view plain);
    void handle(const tak::Event& event);
    void setState(State state);

    QTcpSocket* socket_ = nullptr;
    QTimer* ping_ = nullptr;
    QTimer* retry_ = nullptr;
    QTimer* settle_ = nullptr;
    std::unique_ptr<pki::TlsSession> tls_;
    tak::StreamReader reader_;
    TakServer server_;
    QString selfUid_;
    State state_ = State::Off;
    QString error_;
    std::optional<pki::CertInfo> peer_;
    bool protobuf_ = false;
    bool requested_ = false;
    bool stopping_ = false;
    int attempts_ = 0;
    qint64 heardMs_ = 0;
};

}
