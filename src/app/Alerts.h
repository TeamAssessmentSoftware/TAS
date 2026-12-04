#pragma once

#include <QObject>
#include <QString>

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "LiveLayers.h"
#include "sa/tak/Alerts.h"

class QTimer;
class QWidget;
class QVBoxLayout;

namespace sa::app {

class CasevacPane;
class EmergencyPane;

struct AlertsHooks {
    std::function<QString()> selfUid;
    std::function<QString()> callsign;
    std::function<std::optional<std::pair<double, double>>()> selfPosition;
    std::function<bool(const std::string& xml)> send;
    std::function<void(const QString& title, const QString& text, double lat, double lon)> alertAt;
    std::function<void(const QString& title, const QString& text)> alert;
    std::function<void(const std::vector<std::pair<double, double>>& places)> pulse;
    std::function<void(const QString& line)> log;
    std::function<void(const QString& line)> notify;
    std::function<void(const QString& layer, const std::vector<LivePoint>&)> showPoints;
    std::function<void(const QString& layer, LiveShapeKind kind, const std::vector<LiveShape>&, const LiveShapeStyle&)> showShapes;
    std::function<void(double lat, double lon)> goTo;
    std::function<void(QWidget* pane)> openPane;
    std::function<std::vector<tak::Tracked>()> localItems;
    std::function<std::vector<std::pair<double, double>>(const QString&)> shapeRing;
    std::function<void()> shareShapes;
    std::function<QString(double lat, double lon)> formatLocation;
    std::function<void(std::function<void(double lat, double lon)>)> pickPoint;
};

class Alerts : public QObject {
    Q_OBJECT

public:
    static constexpr const char* kEmergencyLayer = "Emergencies";
    static constexpr const char* kCasevacLayer = "CASEVAC";
    static constexpr const char* kFenceLayer = "Geo Fences";

    Alerts(AlertsHooks hooks, QObject* parent = nullptr);

    EmergencyPane* emergencyPane() const { return emergency_; }
    CasevacPane* casevacPane() const { return casevac_; }
    QWidget* fencesPane() const { return fencesPane_; }

    void received(const QByteArray& bytes);

    void newCasevac(double lat, double lon);
    void openCasevac(const QString& uid);
    bool removeCasevac(const QString& uid);
    std::optional<tak::Casevac> casevacAt(const QString& uid) const;
    std::vector<tak::Casevac> casevacs() const;

    std::optional<tak::Geofence> fence(const QString& key) const;
    void setFence(const QString& key, const QString& syncId, tak::Geofence fence, bool share);
    void removeFence(const QString& key);
    std::string fenceDetail(const std::string& syncId) const;
    int tracking(const QString& key) const;

    bool emergencyActive() const;
    void ownPositionChanged();

signals:
    void emergencyChanged(bool mineActive, int others);
    void fencesChanged();

private:
    struct Entry {
        tak::Tracked item;
        qint64 seenMs = 0;
    };
    struct FenceRecord {
        QString syncId;
        tak::Geofence fence;
    };
    bool sendEmergency(tak::EmergencyType type, bool cancel);
    void onEmergency(const tak::Emergency& emergency);
    void onCasevac(const tak::Casevac& casevac, bool mine);
    void refreshCasevacLayer();
    void refreshEmergencyLayer();
    void announceOwnEmergency(bool on);
    void refreshFenceLayer();
    void rebuildFencesPane();
    void check();
    void breach(const FenceRecord& fence, const tak::Tracked& item, tak::Crossing crossing);
    void load();
    void save() const;

    AlertsHooks hooks_;
    EmergencyPane* emergency_ = nullptr;
    CasevacPane* casevac_ = nullptr;
    QWidget* fencesPane_ = nullptr;
    QVBoxLayout* fenceRows_ = nullptr;
    QTimer* checkTimer_ = nullptr;
    std::map<std::string, Entry> tracked_;
    std::map<QString, FenceRecord> fences_;
    std::map<QString, tak::Casevac> casevacs_;
    std::set<QString> sentCasevacs_;
    std::map<std::string, tak::Emergency> emergencies_;
    tak::FenceWatch watch_;
    bool checkedOnce_ = false;
};

}  // namespace sa::app
