#pragma once

#include <QColor>
#include <QObject>
#include <QPixmap>
#include <QString>

#include <functional>
#include <optional>
#include <string>

#include "sa/gis/Conditions.h"

class QNetworkAccessManager;
class QTimer;

namespace sa::app {

QPixmap weatherGlyph(const std::string& glyph, int px, const QColor& colour);

class WeatherFeed : public QObject {
    Q_OBJECT

public:
    explicit WeatherFeed(QObject* parent = nullptr);

    void follow(double lat, double lon);
    void refresh();
    const std::optional<gis::CurrentWeather>& current() const { return current_; }
    bool unavailable() const { return unavailable_; }

signals:
    void updated();

private:
    void settle();
    void fetch(double lat, double lon);
    void get(const QString& url, int timeoutMs, std::function<void(const QByteArray&)> done);
    static QString keyOf(double lat, double lon);

    QNetworkAccessManager* network_;
    QTimer* debounce_;
    QTimer* periodic_;
    std::optional<std::pair<double, double>> target_;
    std::optional<gis::CurrentWeather> current_;
    QString key_;
    qint64 atMs_ = 0;
    qint64 retryAtMs_ = 0;
    qint64 backoffMs_ = 0;
    quint64 generation_ = 0;
    bool unavailable_ = false;
};

}  // namespace sa::app
