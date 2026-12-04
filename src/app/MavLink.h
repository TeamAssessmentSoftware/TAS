#pragma once

#include <QElapsedTimer>
#include <QHostAddress>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <deque>
#include <optional>
#include <vector>

#include "sa/mavlink/Mavlink.h"

class QIODevice;
class QSerialPort;
class QTcpSocket;
class QUdpSocket;

namespace sa::app {

class MavLink : public QObject {
    Q_OBJECT

public:
    enum class State { Off, Waiting, Connected, Lost };
    enum class Kind { UdpListen, UdpPeer, Tcp, Serial };

    static constexpr quint16 kUdpPort = 14550;
    static constexpr quint16 kTcpPort = 5760;
    static constexpr qint32 kSerialBaud = 57600;
    static constexpr int kHeartbeatMs = 1000;
    static constexpr int kLostMs = 5000;
    static constexpr int kRetryMs = 1500;
    static constexpr int kRetries = 3;
    static constexpr int kInProgressMs = 30000;
    static constexpr int kMissionRetryMs = 2500;

    explicit MavLink(QObject* parent = nullptr);
    ~MavLink() override;

    static QStringList serialPorts();

    void openUdpListen(quint16 port = kUdpPort);
    void openUdpPeer(const QString& host, quint16 port = kUdpPort);
    void openTcp(const QString& host, quint16 port = kTcpPort);
    void openSerial(const QString& portName, qint32 baud = kSerialBaud);
    void close();

    State state() const { return state_; }
    bool ready() const { return state_ == State::Connected; }
    bool open() const { return state_ != State::Off; }
    QString where() const { return where_; }
    QString lastError() const { return error_; }
    const mavlink::VehicleState& vehicle() const { return vehicle_; }
    qint64 lastHeardMs() const { return heardMs_; }
    std::size_t framesIn() const { return parser_.goodFrames(); }

    bool run(std::vector<mavlink::Outgoing> sequence, const QString& what);
    bool busy() const { return !queue_.empty(); }
    QString busyWith() const { return busy() ? what_ : QString(); }
    void cancelCommands();
    void send(const mavlink::Outgoing& out);

    bool uploadRoute(std::vector<mavlink::MissionItem> items);
    bool uploading() const { return upload_.state() == mavlink::MissionUpload::State::Sending; }
    void cancelUpload();

signals:
    void stateChanged();
    void telemetry();
    void statusText(int severity, const QString& text);
    void commandFinished(const QString& what, bool ok, const QString& detail);
    void routeProgress(int sent, int total);
    void routeFinished(bool ok, const QString& detail);
    void missionReached(int seq);

private:
    void begin(QIODevice* io);
    void setState(State s);
    void fail(const QString& why);
    void onBytes(const QByteArray& bytes);
    void onUdp();
    void handle(const mavlink::Frame& f);
    void write(const mavlink::Bytes& bytes);
    void sendHeartbeat();
    void sendHead();
    void advance();
    void onCommandAck(const mavlink::CommandAck& ack);
    void watchdog();

    QUdpSocket* udp_ = nullptr;
    QTcpSocket* tcp_ = nullptr;
    QSerialPort* serial_ = nullptr;
    QIODevice* io_ = nullptr;
    Kind kind_ = Kind::UdpListen;
    QHostAddress peer_;
    quint16 peerPort_ = 0;
    bool peerKnown_ = false;
    mavlink::Parser parser_;
    mavlink::Encoder encoder_;
    mavlink::VehicleState vehicle_;
    bool haveVehicle_ = false;
    QTimer heartbeat_;
    QTimer watchdog_;
    QTimer retry_;
    QTimer missionRetry_;
    QElapsedTimer clock_;
    qint64 heardMs_ = -1;
    State state_ = State::Off;
    QString where_;
    QString error_;
    std::deque<mavlink::Outgoing> queue_;
    QString what_;
    int tries_ = 0;
    bool inProgress_ = false;
    mavlink::MissionUpload upload_;
};

}
