#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <cstdint>
#include <functional>
#include <map>

#include "sa/meshtastic/Meshtastic.h"

class QIODevice;
class QSerialPort;
class QTcpSocket;

namespace sa::app {

class MeshRadio : public QObject {
    Q_OBJECT

public:
    enum class State { Off, Connecting, Syncing, Ready };

    static constexpr quint16 kTcpPort = 4403;
    static constexpr int kSyncTimeoutMs = 20000;
    static constexpr int kHeartbeatMs = 300000;

    explicit MeshRadio(QObject* parent = nullptr);
    ~MeshRadio() override;

    static QStringList serialPorts();

    void openSerial(const QString& portName);
    void openTcp(const QString& host, quint16 port = kTcpPort);
    void close();

    State state() const { return state_; }
    bool ready() const { return state_ == State::Ready; }
    QString where() const { return where_; }
    QString lastError() const { return error_; }
    std::uint32_t myNode() const { return myNode_; }
    int nodeCount() const { return static_cast<int>(names_.size()); }
    QString nodeName(std::uint32_t nodeNum) const;

    bool send(meshtastic::Port port, const meshtastic::Bytes& payload);

    std::function<void(const meshtastic::Event&)> onEvent;

signals:
    void stateChanged();

private:
    void begin(QIODevice* io);
    void setState(State s);
    void fail(const QString& why);
    void onReadable();
    void write(const meshtastic::Bytes& bytes);
    void handle(const meshtastic::Event& e);

    QSerialPort* serial_ = nullptr;
    QTcpSocket* tcp_ = nullptr;
    QIODevice* io_ = nullptr;
    meshtastic::StreamDecoder decoder_;
    QTimer heartbeat_;
    QTimer syncTimeout_;
    State state_ = State::Off;
    QString where_;
    QString error_;
    std::uint32_t configId_ = 0;
    std::uint32_t myNode_ = 0;
    std::map<std::uint32_t, meshtastic::User> names_;
};

}  // namespace sa::app
