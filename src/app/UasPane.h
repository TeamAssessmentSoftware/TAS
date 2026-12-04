#pragma once

#include <QColor>
#include <QElapsedTimer>
#include <QString>
#include <QTimer>
#include <QWidget>

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "LiveLayers.h"
#include "MavLink.h"
#include "sa/mavlink/Geometry.h"

class QAction;
class QComboBox;
class QDoubleSpinBox;
class QGridLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;

namespace sa::app {

using LatLonPath = std::vector<std::pair<double, double>>;

struct UasHooks {
    std::function<void(const QString& prompt, std::function<void(double lat, double lon)>)> pickPoint;
    std::function<void(bool area, std::function<void(LatLonPath)>)> pickPath;
    std::function<void(double lat, double lon)> goTo;
    std::function<void(const QString& layer, const std::vector<LivePoint>&)> showPoints;
    std::function<void(const QString& layer, const std::vector<LiveLine>&, const QColor&, double width)> showLines;
    std::function<void(const QString& layer)> clearLayer;
    std::function<void(LatLonPath points, double resolutionM, std::function<void(std::vector<double>)>)> elevations;
    std::function<bool(const std::string& xml)> shareCot;
    std::function<bool()> metric;
    std::function<void(const QString& name, const LatLonPath& path)> saveTrack;
    std::function<void(double lat, double lon, const QString& name)> addPoint;
    std::function<void(const QString&)> log;
    std::function<void(const QString&)> notify;
    std::function<void(const QString& title, const QString& text)> alert;
    std::function<void(const QString& url)> playVideo;
};

class UasPane : public QWidget {
    Q_OBJECT

public:
    static constexpr const char* kLayer = "UAS";
    static constexpr const char* kTrackLayer = "UAS Track";
    static constexpr const char* kFootprintLayer = "UAS Sensor Footprint";
    static constexpr const char* kRouteLayer = "UAS Route";
    static constexpr const char* kRoutePointsLayer = "UAS Route Points";
    static constexpr int kRefreshMs = 250;
    static constexpr int kSensorMs = 1000;
    static constexpr int kShareMs = 2000;
    static constexpr std::size_t kRaySamples = 160;
    static constexpr std::size_t kTrackMax = 20000;
    static constexpr double kTrackStepM = 3.0;

    explicit UasPane(UasHooks hooks, QWidget* parent = nullptr);
    ~UasPane() override;

    MavLink* link() const { return link_; }
    bool connected() const { return link_->ready(); }
    bool connectTo(const QString& spec);
    std::optional<mavlink::GroundHit> spi() const { return spi_; }
    QString aircraftName() const { return callsign(); }

    QAction* actPane = nullptr;
    QAction* actConnect = nullptr;
    QAction* actTakeoff = nullptr;
    QAction* actHold = nullptr;
    QAction* actGoHere = nullptr;
    QAction* actOrbit = nullptr;
    QAction* actReturn = nullptr;
    QAction* actLand = nullptr;
    QAction* actDrawRoute = nullptr;
    QAction* actSurvey = nullptr;
    QAction* actSendRoute = nullptr;
    QAction* actStartRoute = nullptr;
    QAction* actLookHere = nullptr;
    QAction* actPhoto = nullptr;
    QAction* actMarkSpi = nullptr;
    QAction* actVideo = nullptr;

signals:
    void openRequested();
    void overlayChanged(const QStringList& topLeft, const QStringList& bottomLeft);

private:
    void buildActions();
    QWidget* buildLinkSection();
    QWidget* buildFlightSection();
    QWidget* buildRouteSection();
    QWidget* buildSensorSection();
    QWidget* buildShareSection();

    void toggleConnection();
    void onState();
    void onTelemetry();
    void refresh();
    void refreshActions();
    void refreshMap();
    void refreshRoute();
    void updateSensor();
    void share();
    void withdraw();
    void command(std::vector<mavlink::Outgoing> sequence, const QString& what);
    bool confirm(const QString& title, const QString& text);

    void takeoff();
    void goHere();
    void orbit();
    void land();
    void startRoute();
    void sendRoute();
    void drawRoute();
    void surveyArea();
    void buildSurvey();
    void lookHere();
    void markSpi();
    void watchVideo();
    void saveTrack();
    void pushOverlay();

    QString distance(double metres) const;
    QString altitude(double metres) const;
    QString speed(double mps) const;
    QString coordText(double lat, double lon) const;
    QString callsign() const;
    QString uid() const;
    std::string cotType() const;
    double targetAltitude() const;

    UasHooks hooks_;
    MavLink* link_ = nullptr;
    QTimer refreshTimer_;
    QTimer sensorTimer_;
    QTimer shareTimer_;
    bool refreshQueued_ = false;
    bool sensorBusy_ = false;
    bool shared_ = false;
    std::optional<mavlink::GroundHit> spi_;
    std::vector<mavlink::LatLon> footprint_;
    std::optional<double> groundUnder_;
    double sensorAzimuth_ = 0.0;
    double sensorElevation_ = -45.0;
    LatLonPath track_;
    LatLonPath route_;
    LatLonPath surveyArea_;
    bool routeIsSurvey_ = false;
    std::optional<int> reachedSeq_;
    QString lastStatus_;

    QComboBox* linkKind_ = nullptr;
    QLineEdit* host_ = nullptr;
    QSpinBox* port_ = nullptr;
    QComboBox* baud_ = nullptr;
    QPushButton* connectButton_ = nullptr;
    QLabel* linkStatus_ = nullptr;
    QGridLayout* linkRows_ = nullptr;

    QLabel* aircraft_ = nullptr;
    QLabel* mode_ = nullptr;
    QLabel* armed_ = nullptr;
    QLabel* alt_ = nullptr;
    QLabel* speed_ = nullptr;
    QLabel* heading_ = nullptr;
    QLabel* battery_ = nullptr;
    QLabel* gps_ = nullptr;
    QLabel* home_ = nullptr;
    QLabel* flightTime_ = nullptr;
    QLabel* position_ = nullptr;
    QLabel* message_ = nullptr;
    QComboBox* modes_ = nullptr;
    QPushButton* setMode_ = nullptr;
    QPushButton* arm_ = nullptr;
    QDoubleSpinBox* takeoffAlt_ = nullptr;
    QDoubleSpinBox* goAlt_ = nullptr;
    QDoubleSpinBox* orbitRadius_ = nullptr;
    QDoubleSpinBox* speedSet_ = nullptr;
    QPushButton* applySpeed_ = nullptr;

    QDoubleSpinBox* routeAlt_ = nullptr;
    QComboBox* routeRef_ = nullptr;
    QDoubleSpinBox* routeSpeed_ = nullptr;
    QComboBox* routeEnd_ = nullptr;
    QSpinBox* overlap_ = nullptr;
    QSpinBox* lineAngle_ = nullptr;
    QLabel* routeSummary_ = nullptr;
    QLabel* routeStatus_ = nullptr;

    QDoubleSpinBox* hfov_ = nullptr;
    QDoubleSpinBox* vfov_ = nullptr;
    QDoubleSpinBox* fixedTilt_ = nullptr;
    QLabel* spiText_ = nullptr;

    QLineEdit* callsign_ = nullptr;
    QLineEdit* videoUrl_ = nullptr;
    QLabel* shareStatus_ = nullptr;
    QLabel* trackStatus_ = nullptr;
};

}
