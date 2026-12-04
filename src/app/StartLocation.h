#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>

#include <functional>
#include <optional>

class QNetworkAccessManager;

namespace sa::app {

// Where the map opens on a first launch, before the user has a saved view.
struct StartPlace {
    double lat = 0.0;
    double lon = 0.0;
    double rangeM = 0.0;
    QString label;
};

// The user's approximate location, without asking them or the operating system for permission.
class StartLocation : public QObject {
    Q_OBJECT

public:
    static constexpr double kNetworkRangeM = 150000.0;
    static constexpr double kTimeZoneRangeM = 1500000.0;

    explicit StartLocation(QObject* parent = nullptr);

    void locate(std::function<void(std::optional<StartPlace>)> done, int timeoutMs = 4000);

    static std::optional<StartPlace> fromWhereAmI(const QByteArray& json);
    static std::optional<StartPlace> fromTimeZone(const QByteArray& ianaId);
    static std::optional<StartPlace> fromSystemTimeZone();

private:
    QNetworkAccessManager* network_;
};

}  // namespace sa::app
