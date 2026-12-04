#pragma once

#include <QObject>
#include <QString>
#include <QStringList>

class QTimer;

namespace sa::app {

class GnssLink;

class GnssAutoSearch : public QObject {
    Q_OBJECT

public:
    explicit GnssAutoSearch(GnssLink* link, QObject* parent = nullptr);

    void setEnabled(bool on);
    bool enabled() const { return enabled_; }
    bool opened() const { return ours_; }
    QString status() const;

signals:
    void changed();

private:
    void tick();
    QStringList candidates(qint64 now);

    GnssLink* link_;
    QTimer* timer_;
    bool enabled_ = false;
    bool ours_ = false;
    QString trying_;
    QStringList queue_;
    qint64 nextCycleMs_ = 0;
    qint64 nextBluetoothMs_ = 0;
};

}  // namespace sa::app
