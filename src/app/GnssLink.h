// An external GNSS receiver, connected.

#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

#include <cstdint>
#include <optional>
#include <vector>

#include "sa/gnss/BaudSweep.h"
#include "sa/gnss/ExternalFeed.h"

class QSerialPort;
class QTimer;

namespace sa::app {

class GnssLink : public QObject {
    Q_OBJECT

public:
    explicit GnssLink(QObject* parent = nullptr);
    ~GnssLink() override;

    // Open a serial receiver.
    void connectSerial(const QString& portName, int baud);

    // Replay a recorded NMEA log through the same feed, one epoch per second.
    bool startReplay(const QString& path, QString* error = nullptr);

    // Close whatever is open and forget the fix.
    void disconnectLink();

    void setQuiet(bool on) { quiet_ = on; }
    bool quiet() const { return quiet_; }

    // A source is open, opening, or being swept.
    bool isBusy() const;

    const gnss::ExternalFeed& feed() const { return feed_; }

    // The last fix handed on, if the feed is still open.
    const std::optional<nmea::Position>& lastPosition() const { return last_; }

    // Where the position comes from.
    QString sourceLabel() const { return label_; }

    // Sweep progress while one runs, otherwise empty.
    QString sweepStatus() const { return sweepStatus_; }

    // Epoch milliseconds from `lastFixAt` to now, or empty.
    std::optional<std::int64_t> fixAgeMs() const;

    // "COM3 · u-blox GNSS receiver" per port, for a chooser.
    static QStringList availablePorts();

signals:
    // A new fix.
    void positionChanged();
    // The feed's state, the source, or the sweep's progress changed.
    void stateChanged();
    // A line for the message log.
    void message(const QString& line);

private:
    static std::int64_t nowMs();

    void openSerialAt(const QString& portName, int baud);
    void say(const QString& line);
    void onBytes(const QByteArray& bytes);
    void onWatchdog();
    void closeSource();

    void probeNextRate();
    void finishSweep();

    void replayNextEpoch();

    gnss::ExternalFeed feed_{true};
    bool quiet_ = false;
    std::optional<nmea::Position> last_;
    QString label_;

    QTimer* watchdog_ = nullptr;

    QSerialPort* port_ = nullptr;

    // sweep
    std::optional<gnss::BaudSweep> sweep_;
    std::optional<gnss::ProbeCounter> probe_;
    QSerialPort* probePort_ = nullptr;
    QTimer* probeTimer_ = nullptr;
    QString sweepPort_;
    QString sweepStatus_;

    // replay
    QTimer* replayTimer_ = nullptr;
    std::vector<QByteArray> epochs_;
    std::size_t nextEpoch_ = 0;
};

}  // namespace sa::app
