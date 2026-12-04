#pragma once

#include <QColor>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "LiveLayers.h"
#include "sa/nav/Nav.h"

class QAction;
class QIcon;
class QWidget;

namespace sa::app {

class BloodhoundPane;
class BloodhoundWidget;
class BullseyePane;
class CompassWindow;
class DeadReckoningPane;
class GlobeView;
class MapInteraction;
class ResectionPane;

struct RangeRef {
    enum class Kind { Self, Item, Live, Point };
    Kind kind = Kind::Point;
    std::string id;
    QString layer;
    QString name;
    QString symbol;
    QString colour;
    double lat = 0.0;
    double lon = 0.0;
};

struct RangeHooks {
    std::function<std::optional<nav::LatLon>()> self;
    std::function<QString()> selfName;
    std::function<QString()> selfUid;
    std::function<std::optional<nav::LatLon>(const RangeRef&)> locate;
    std::function<void(const QString& prompt, bool ownOnly, std::function<void(std::optional<RangeRef>)>)> pickRef;
    std::function<void(const QString& prompt, std::function<void(double lat, double lon)>)> pickPoint;
    std::function<void(std::shared_ptr<MapInteraction>)> arm;
    std::function<void()> disarm;
    std::function<bool(const RangeRef&, double lat, double lon)> moveItem;
    std::function<QIcon(const RangeRef&)> iconOf;
    std::function<void(const QString& layer, LiveShapeKind, const std::vector<LiveShape>&, const LiveShapeStyle&)> shapes;
    std::function<void(const QString& layer, const std::vector<LivePoint>&, double size, int labelSize, bool listed)> points;
    std::function<bool(const std::string& xml)> send;
    std::function<void(QWidget* pane)> openPane;
    std::function<void(double south, double west, double north, double east)> fit;
    std::function<void(double lat, double lon)> goTo;
    std::function<bool()> metric;
    std::function<std::optional<nav::LatLon>(const QString& text)> parseCoordinate;
    std::function<QString(double lat, double lon)> formatCoordinate;
    std::function<void(double lat, double lon)> setLocation;
    std::function<void(double lat, double lon, const QString& name)> dropMarker;
    std::function<void(const QString& line)> notify;
    std::function<void(const QString& line)> log;
    GlobeView* globe = nullptr;
    QWidget* window = nullptr;
};

class RangeTools : public QObject {
    Q_OBJECT

public:
    static constexpr const char* kHoundLayer = "Bloodhound";
    static constexpr const char* kInterceptLayer = "Bloodhound Intercept";
    static constexpr const char* kBullseyeLayer = "Bullseye";
    static constexpr const char* kBullseyeLines = "Bullseye Lines";
    static constexpr const char* kBullseyeLabels = "Bullseye Labels";
    static constexpr const char* kResectionLayer = "Resection";
    static constexpr int kTickMs = 1000;
    static constexpr int kFlashMs = 500;

    struct Hound {
        int id = 0;
        RangeRef from;
        RangeRef to;
        std::deque<std::pair<qint64, nav::LatLon>> fromTrail;
        std::deque<std::pair<qint64, nav::LatLon>> toTrail;
        std::optional<nav::LatLon> fromAt;
        std::optional<nav::LatLon> toAt;
        std::optional<nav::Reading> reading;
    };

    struct Reckon {
        RangeRef item;
        double speed = 0.0;
        nav::SpeedUnit speedUnit = nav::SpeedUnit::Kmph;
        double bearing = 0.0;
        nav::AngleUnit angleUnit = nav::AngleUnit::Degrees;
        nav::NorthRef northRef = nav::NorthRef::Magnetic;
        double courseTrue = 0.0;
        qint64 lastMs = 0;
        std::optional<nav::LatLon> at;
    };

    struct HoundPrefs {
        bool textWidget = true;
        bool intercept = true;
        bool flash = true;
        bool autoZoom = true;
        double flashEtaS = 60.0;
        double outerMiddleS = 600.0;
        double middleInnerS = 300.0;
        QColor outer{0x00, 0xFF, 0x00};
        QColor middle{0xFF, 0xD7, 0x00};
        QColor inner{0xFF, 0x2D, 0x2D};
        QColor lowSpeed{0x00, 0xFF, 0x00};
        QColor flashColour{0xFF, 0x00, 0xFF};
    };

    struct Sight {
        RangeRef landmark;
        double bearing = 0.0;
        nav::NorthRef ref = nav::NorthRef::Magnetic;
    };

    explicit RangeTools(RangeHooks hooks, QObject* parent = nullptr);
    ~RangeTools() override;

    const RangeHooks& hooks() const { return hooks_; }

    QAction* actBloodhound = nullptr;
    QAction* actHounds = nullptr;
    QAction* actCompass = nullptr;
    QAction* actHoundPrefs = nullptr;
    QAction* actDynamic = nullptr;
    QAction* actBullseye = nullptr;
    QAction* actDeadReckoning = nullptr;
    QAction* actResection = nullptr;

    BloodhoundPane* houndPane() const { return houndPane_; }
    DeadReckoningPane* reckonPane() const { return reckonPane_; }
    BullseyePane* bullseyePane() const { return bullseyePane_; }
    ResectionPane* resectionPane() const { return resectionPane_; }

    const std::vector<Hound>& hounds() const { return hounds_; }
    const HoundPrefs& prefs() const { return prefs_; }
    void setPrefs(const HoundPrefs& prefs);
    void setupBloodhound();
    void startHound(RangeRef from, RangeRef to);
    void houndTo(const RangeRef& to);
    void removeHound(int id);
    void swapHound(int id);
    void zoomHound(int id);
    void openCompass(int id = 0);
    QString refName(const RangeRef& ref) const;
    QString readingText(const Hound& h) const;
    QColor bandColour(const Hound& h) const;

    const std::vector<Reckon>& reckons() const { return reckons_; }
    void addReckoning();
    void cancelReckoning();
    bool pickingReckon() const { return pickingReckon_; }
    void editReckoning(const RangeRef& item);
    void stopReckoning(const std::string& id);

    std::vector<nav::Bullseye> bullseyes() const;
    std::optional<nav::Bullseye> bullseye(const std::string& uid) const;
    bool ownBullseye(const std::string& uid) const;
    void placeBullseye();
    void createBullseye(nav::LatLon centre, double radiusM);
    void updateBullseye(const nav::Bullseye& b);
    void removeBullseye(const std::string& uid, bool ask);
    void sendBullseye(const std::string& uid);
    void openBullseye(const std::string& uid);
    void moveBullseye(const std::string& uid);
    void toggleRings(const std::string& uid);
    void cycleBearingRef(const std::string& uid);
    void cycleColour(const std::string& uid);
    std::string bullseyeAt(std::size_t index) const;

    void armDynamic(bool on);

    const std::vector<Sight>& sights() const { return sights_; }
    void addSight();
    void setSightBearing(std::size_t index, double bearing, nav::NorthRef ref);
    void removeSight(std::size_t index);
    void clearSights();
    std::optional<nav::Fix> resectionFix() const;

    void received(const QByteArray& bytes);
    bool handles(const std::string& cotType) const;

signals:
    void houndsChanged();
    void readingsChanged();
    void reckonsChanged();
    void bullseyesChanged();
    void sightsChanged();

private:
    void tick();
    void flash();
    void drawHounds();
    void drawBullseyes();
    void drawResection();
    void saveReckons() const;
    void loadReckons();
    void saveBullseyes() const;
    void loadBullseyes();
    void loadPrefs();
    std::optional<nav::Velocity> trailVelocity(std::deque<std::pair<qint64, nav::LatLon>>& trail, nav::LatLon at, qint64 now);
    std::optional<std::pair<double, nav::NorthRef>> askBearing(const QString& name, double initial, nav::NorthRef ref);
    bool editReckonDialog(Reckon& r);

    RangeHooks hooks_;
    HoundPrefs prefs_;
    std::vector<Hound> hounds_;
    int nextHound_ = 1;
    std::vector<Reckon> reckons_;
    bool pickingReckon_ = false;
    std::vector<nav::Bullseye> own_;
    std::map<std::string, nav::Bullseye> remote_;
    std::map<std::string, bool> sent_;
    std::vector<std::string> centreUids_;
    std::vector<Sight> sights_;
    QTimer tickTimer_;
    QTimer flashTimer_;
    bool flashOn_ = false;
    BloodhoundPane* houndPane_ = nullptr;
    DeadReckoningPane* reckonPane_ = nullptr;
    BullseyePane* bullseyePane_ = nullptr;
    ResectionPane* resectionPane_ = nullptr;
    BloodhoundWidget* widget_ = nullptr;
    QPointer<CompassWindow> compass_;
};

}  // namespace sa::app
