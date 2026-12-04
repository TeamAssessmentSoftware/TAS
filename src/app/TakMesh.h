#pragma once

#include <QByteArray>
#include <QHostAddress>
#include <QNetworkInterface>
#include <QObject>
#include <QString>
#include <QTimer>

#include <utility>
#include <vector>

class QTcpServer;
class QUdpSocket;

namespace sa::app {

struct MeshInterface {
    QNetworkInterface iface;
    QHostAddress address;
    bool isVirtual = false;
};

class TakMesh : public QObject {
    Q_OBJECT

public:
    enum class State { Off, NoNetwork, Open, SendOnly, Yielding };

    static constexpr quint16 kSaPort = 6969;
    static constexpr quint16 kChatPort = 17012;
    static constexpr quint16 kDirectPort = 4242;
    static constexpr quint16 kFallbackPort = 4249;
    static constexpr const char* kSaGroup = "239.2.3.1";
    static constexpr const char* kChatGroup = "224.10.10.1";
    static constexpr int kYieldMs = 25000;
    static constexpr int kRejoinMs = 1500;
    static constexpr int kWatchMs = 3000;
    static constexpr int kNetworkMs = 15000;
    static constexpr int kClientMs = 30000;
    static constexpr qsizetype kMaxStreamBytes = 4 * 1024 * 1024;

    explicit TakMesh(QObject* parent = nullptr);
    ~TakMesh() override;

    void start();
    void stop();
    bool running() const { return running_; }
    State state() const { return state_; }
    bool receiving() const { return sa_ != nullptr || chat_ != nullptr; }
    QString address() const;
    quint16 directPort() const { return directPort_; }
    QString endpoint() const;
    bool sendSa(const QByteArray& xml);
    bool sendChat(const QByteArray& xml);
    bool sendDirect(const QString& endpoint, const QByteArray& xml);
    static constexpr int kDirectConnectMs = 4000;

    static std::vector<MeshInterface> lanInterfaces();
    static std::pair<std::vector<QByteArray>, QByteArray> split(const QByteArray& buffer);
    static QByteArray withEndpointHost(const QByteArray& bytes, const QHostAddress& address);
    static bool takAppRunning();

signals:
    void stateChanged();
    void received(const QByteArray& bytes);

private:
    void open();
    void closeReceivers();
    void closeAll();
    QUdpSocket* openGroup(const QHostAddress& group, quint16 port);
    void openSenders();
    void openDirect();
    void acceptClients();
    bool send(const QHostAddress& group, quint16 port, const QByteArray& bytes);
    void watchTakApps();
    void watchNetwork();
    void settle();
    void setState(State next);
    static QString signatureOf(const std::vector<MeshInterface>& interfaces);

    bool running_ = false;
    bool takAppSeen_ = false;
    State state_ = State::Off;
    std::vector<MeshInterface> interfaces_;
    QString signature_;
    QUdpSocket* sa_ = nullptr;
    QUdpSocket* chat_ = nullptr;
    std::vector<QUdpSocket*> senders_;
    QTcpServer* direct_ = nullptr;
    quint16 directPort_ = 0;
    QTimer watchTimer_;
    QTimer networkTimer_;
    QTimer rejoinTimer_;
};

}  // namespace sa::app
