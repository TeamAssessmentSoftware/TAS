// The Point Info pane.

#pragma once

#include <QString>
#include <QWidget>

#include <functional>
#include <optional>

class QAction;
class QLabel;
class QNetworkAccessManager;
class QPushButton;

namespace sa::app {

class PointInfoPane : public QWidget {
    Q_OBJECT

public:
    // `pick` arms the tool.
    explicit PointInfoPane(QAction* pick, QWidget* parent = nullptr);

    // A point, shown at once.
    void showPoint(double lat, double lon);
    // The height at the point being shown, or empty where none could be read.
    void showElevation(double lat, double lon, std::optional<double> metres);

signals:
    void centreRequested(double lat, double lon);

private:
    void fetch(const QString& url, int timeoutMs, std::function<void(const QByteArray&)> done);
    void loadWeather(double lat, double lon, quint64 generation);
    void loadTide(double lat, double lon, quint64 generation);

private:
    QWidget* body_ = nullptr;   // everything about a point, hidden until there is one
    QLabel* empty_ = nullptr;   // what the pane is for, until then
    QLabel* dd_ = nullptr;
    QLabel* dms_ = nullptr;
    QLabel* ddm_ = nullptr;
    QLabel* utm_ = nullptr;
    QLabel* mgrs_ = nullptr;
    QLabel* declination_ = nullptr;
    QLabel* elevation_ = nullptr;
    QWidget* sunRows_ = nullptr;
    QLabel* polar_ = nullptr;
    QLabel* daylightLeft_ = nullptr;
    QLabel* sunrise_ = nullptr;
    QLabel* sunset_ = nullptr;
    QLabel* civil_ = nullptr;
    QLabel* dayLength_ = nullptr;
    QLabel* moon_ = nullptr;
    QLabel* moonIcon_ = nullptr;
    QLabel* moonLit_ = nullptr;
    QLabel* moonRiseSet_ = nullptr;
    QLabel* weather_ = nullptr;
    QLabel* weatherIcon_ = nullptr;
    QLabel* weatherTemp_ = nullptr;
    QWidget* tideHeading_ = nullptr;
    QWidget* tideRows_ = nullptr;
    QLabel* tideNow_ = nullptr;
    QLabel* tideHigh_ = nullptr;
    QLabel* tideLow_ = nullptr;
    QNetworkAccessManager* network_ = nullptr;
    quint64 generation_ = 0;
    double lat_ = 0.0;
    double lon_ = 0.0;
    bool hasPoint_ = false;
};

}  // namespace sa::app
