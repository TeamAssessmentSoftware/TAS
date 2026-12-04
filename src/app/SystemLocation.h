#pragma once

#include <QObject>
#include <QString>

#include <cstdint>
#include <memory>
#include <optional>

class QGeoPositionInfo;
class QGeoPositionInfoSource;

namespace sa::app {

struct SystemFix {
    double lat = 0.0;
    double lon = 0.0;
    std::optional<double> accuracyM;
    std::int64_t timestampMs = 0;
};

class SystemLocation : public QObject {
    Q_OBJECT

public:
    explicit SystemLocation(QObject* parent = nullptr);
    ~SystemLocation() override;

    bool available() const { return source_ != nullptr || native_ != nullptr; }

    bool following() const { return following_; }

    void requestOnce();

    void startFollowing();

    void stopFollowing();

    // Stops and drops the last fix.
    void forget();

    std::optional<SystemFix> last(std::int64_t maxAgeMs) const;

    void failedFromNative(int code);

signals:
    void positionChanged();
    void failed(const QString& why);

private:
    struct Native;

    void onUpdate(const QGeoPositionInfo& info);
    void onError(int code);
    void acceptFix(double lat, double lon, std::optional<double> accuracyM);

    QGeoPositionInfoSource* source_ = nullptr;
    std::unique_ptr<Native> native_;
    std::optional<SystemFix> last_;
    bool following_ = false;
};

}  // namespace sa::app
