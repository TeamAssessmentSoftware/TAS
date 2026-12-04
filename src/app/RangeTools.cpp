#include "RangeTools.h"
#include "Product.h"

#include <QAction>
#include <QComboBox>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QSignalBlocker>
#include <QStandardPaths>
#include <QUuid>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "GlobeView.h"
#include "Icons.h"
#include "MapInteraction.h"
#include "MapRadial.h"
#include "RangePanes.h"
#include "TacticalMarkers.h"
#include "Theme.h"
#include "sa/cot/Cot.h"
#include "sa/geo/Measure.h"
#include "sa/replay/Replay.h"

namespace sa::app {
namespace {

constexpr qint64 kTrailMs = 30000;
constexpr const char* kPrefsKey = "tools/bloodhound/";
constexpr const char* kReckonKey = "tools/deadReckoning/markers";
const std::vector<QString> kBullseyeColours{QStringLiteral("#00FF00"), QStringLiteral("#FF2D2D"), QStringLiteral("#FFFFFF"),
                                            QStringLiteral("#00FFFF"), QStringLiteral("#FFD700"), QStringLiteral("#FF00FF")};

QString qs(const std::string& s) { return QString::fromStdString(s); }

map::GeoPoint geo(nav::LatLon p) { return map::GeoPoint{p.lat, p.lon, std::nullopt}; }

QString fmtDistance(double metres, bool metric) { return qs(geo::formatDistance(metres, metric)); }

QString degreesText(double lat, double lon) {
    return QStringLiteral("%1 %2°  %3 %4°")
        .arg(lat >= 0 ? QStringLiteral("N") : QStringLiteral("S"))
        .arg(std::fabs(lat), 0, 'f', 5)
        .arg(lon >= 0 ? QStringLiteral("E") : QStringLiteral("W"))
        .arg(std::fabs(lon), 0, 'f', 5);
}

QPushButton* dialogButton(const QString& text) {
    auto* b = new QPushButton(text);
    b->setObjectName(QStringLiteral("MapDialogButton"));
    b->setMinimumSize(132, 30);
    b->setAutoDefault(false);
    return b;
}

QJsonObject refJson(const RangeRef& r) {
    return QJsonObject{{QStringLiteral("kind"), static_cast<int>(r.kind)},
                       {QStringLiteral("id"), qs(r.id)},
                       {QStringLiteral("layer"), r.layer},
                       {QStringLiteral("name"), r.name},
                       {QStringLiteral("symbol"), r.symbol},
                       {QStringLiteral("colour"), r.colour},
                       {QStringLiteral("lat"), r.lat},
                       {QStringLiteral("lon"), r.lon}};
}

RangeRef refFrom(const QJsonObject& o) {
    RangeRef r;
    r.kind = static_cast<RangeRef::Kind>(std::clamp(o.value(QStringLiteral("kind")).toInt(), 0, 3));
    r.id = o.value(QStringLiteral("id")).toString().toStdString();
    r.layer = o.value(QStringLiteral("layer")).toString();
    r.name = o.value(QStringLiteral("name")).toString();
    r.symbol = o.value(QStringLiteral("symbol")).toString();
    r.colour = o.value(QStringLiteral("colour")).toString();
    r.lat = o.value(QStringLiteral("lat")).toDouble();
    r.lon = o.value(QStringLiteral("lon")).toDouble();
    return r;
}

QJsonObject bullseyeJson(const nav::Bullseye& b) {
    return QJsonObject{{QStringLiteral("uid"), qs(b.uid)},
                       {QStringLiteral("title"), qs(b.title)},
                       {QStringLiteral("lat"), b.centre.lat},
                       {QStringLiteral("lon"), b.centre.lon},
                       {QStringLiteral("radius"), b.radiusM},
                       {QStringLiteral("edgeToCenter"), b.edgeToCenter},
                       {QStringLiteral("mils"), b.mils},
                       {QStringLiteral("hasRangeRings"), b.hasRangeRings},
                       {QStringLiteral("rangeRingVisible"), b.rangeRingVisible},
                       {QStringLiteral("ringDist"), b.ringDistM},
                       {QStringLiteral("ringNum"), b.ringNum},
                       {QStringLiteral("bullseyeUid"), qs(b.bullseyeUid)},
                       {QStringLiteral("bearingRef"), qs(nav::northSuffix(b.bearingRef))},
                       {QStringLiteral("remarks"), qs(b.remarks)},
                       {QStringLiteral("colour"), qs(b.colour)}};
}

nav::Bullseye bullseyeFrom(const QJsonObject& o) {
    nav::Bullseye b;
    b.uid = o.value(QStringLiteral("uid")).toString().toStdString();
    b.title = o.value(QStringLiteral("title")).toString().toStdString();
    b.centre = nav::LatLon{o.value(QStringLiteral("lat")).toDouble(), o.value(QStringLiteral("lon")).toDouble()};
    b.radiusM = o.value(QStringLiteral("radius")).toDouble();
    b.edgeToCenter = o.value(QStringLiteral("edgeToCenter")).toBool();
    b.mils = o.value(QStringLiteral("mils")).toBool();
    b.hasRangeRings = o.value(QStringLiteral("hasRangeRings")).toBool(true);
    b.rangeRingVisible = o.value(QStringLiteral("rangeRingVisible")).toBool();
    b.ringDistM = o.value(QStringLiteral("ringDist")).toDouble(100.0);
    b.ringNum = o.value(QStringLiteral("ringNum")).toInt(1);
    b.bullseyeUid = o.value(QStringLiteral("bullseyeUid")).toString().toStdString();
    const QString ref = o.value(QStringLiteral("bearingRef")).toString();
    b.bearingRef = ref == QLatin1String("T") ? nav::NorthRef::True : ref == QLatin1String("G") ? nav::NorthRef::Grid : nav::NorthRef::Magnetic;
    b.remarks = o.value(QStringLiteral("remarks")).toString().toStdString();
    b.colour = o.value(QStringLiteral("colour")).toString(QStringLiteral("#00FF00")).toStdString();
    return b;
}

QString bullseyePath() {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/Databases/bullseyes.json");
}

class BullseyeInteraction : public MapInteraction {
public:
    BullseyeInteraction(GlobeView* globe, std::function<void(nav::LatLon, double)> done, std::function<std::optional<nav::LatLon>()> manual,
                        std::function<void()> gone)
        : globe_(globe), done_(std::move(done)), manual_(std::move(manual)), gone_(std::move(gone)) {}
    ~BullseyeInteraction() override { clear(); }

    QString prompt() const override {
        if (!centre_) {
            return QStringLiteral("Left click the map to place Bullseye center. Right click the map to manually enter coordinates.");
        }
        return QStringLiteral("Click the outside edge of the Bullseye.");
    }

    void click(const map::GeoPoint& at, const QPointF&, Qt::KeyboardModifiers) override {
        if (!centre_) {
            centre_ = nav::LatLon{at.lat, at.lon};
            notify();
            return;
        }
        const double radius = nav::distanceM(*centre_, nav::LatLon{at.lat, at.lon});
        if (radius < 1.0) {
            return;
        }
        clear();
        finished_ = true;
        done_(*centre_, radius);
        notify();
    }

    bool contextClick(const map::GeoPoint&) override {
        if (centre_ || !manual_) {
            return false;
        }
        if (const auto at = manual_()) {
            centre_ = at;
            notify();
        }
        return true;
    }

    void hover(const std::optional<map::GeoPoint>& at) override {
        if (!centre_ || !at) {
            return;
        }
        const double radius = nav::distanceM(*centre_, nav::LatLon{at->lat, at->lon});
        map::Sketch sketch;
        sketch.type = map::GeometryType::Line;
        for (const nav::LatLon& p : nav::circle(*centre_, radius, 72)) {
            sketch.points.push_back(geo(p));
        }
        sketch.colour = map::Rgba{0, 255, 0, 255};
        sketch.showVertices = false;
        globe_->engine().setSketch(sketch);
        globe_->update();
    }

    void cancel() override {
        clear();
        if (!finished_ && gone_) {
            gone_();
        }
    }
    bool finished() const override { return finished_; }

private:
    void clear() {
        globe_->engine().setSketch(std::nullopt);
        globe_->update();
    }

    GlobeView* globe_;
    std::function<void(nav::LatLon, double)> done_;
    std::function<std::optional<nav::LatLon>()> manual_;
    std::function<void()> gone_;
    std::optional<nav::LatLon> centre_;
    bool finished_ = false;
};

class DynamicMeasureInteraction : public MapInteraction {
public:
    DynamicMeasureInteraction(GlobeView* globe, std::function<void()> gone) : globe_(globe), gone_(std::move(gone)) {}
    ~DynamicMeasureInteraction() override { clear(); }

    QString prompt() const override {
        if (!anchor_ || !pointer_) {
            return QStringLiteral("Click and drag to measure.");
        }
        return QStringLiteral("%1     Click anywhere to reposition the anchor point.")
            .arg(tactical::rangeBearing(anchor_->lat, anchor_->lon, pointer_->lat, pointer_->lon, globe_->metricUnits()));
    }

    void click(const map::GeoPoint& at, const QPointF&, Qt::KeyboardModifiers) override {
        anchor_ = nav::LatLon{at.lat, at.lon};
        pointer_ = anchor_;
        draw();
        notify();
    }

    void hover(const std::optional<map::GeoPoint>& at) override {
        if (!anchor_ || !at || dragging_) {
            return;
        }
        pointer_ = nav::LatLon{at->lat, at->lon};
        draw();
        notify();
    }

    bool capturesDrag() const override { return true; }

    void drag(const QPointF& from, const QPointF& to, bool released, Qt::KeyboardModifiers) override {
        const auto a = globe_->engine().screenToGround(from.x(), from.y());
        const auto b = globe_->engine().screenToGround(to.x(), to.y());
        if (!a || !b) {
            return;
        }
        dragging_ = !released;
        anchor_ = nav::LatLon{a->lat, a->lon};
        pointer_ = nav::LatLon{b->lat, b->lon};
        draw();
        notify();
    }

    void cancel() override {
        clear();
        if (gone_) {
            gone_();
        }
    }

private:
    void draw() {
        if (!anchor_ || !pointer_) {
            return;
        }
        map::Sketch sketch;
        sketch.type = map::GeometryType::Line;
        sketch.points = {geo(*anchor_), geo(*pointer_)};
        sketch.colour = map::Rgba{255, 45, 45, 255};
        sketch.showVertices = true;
        globe_->engine().setSketch(sketch);
        globe_->update();
    }
    void clear() {
        globe_->engine().setSketch(std::nullopt);
        globe_->update();
    }

    GlobeView* globe_;
    std::function<void()> gone_;
    std::optional<nav::LatLon> anchor_;
    std::optional<nav::LatLon> pointer_;
    bool dragging_ = false;
};

void describe(QAction* a, const char* icon, const QString& name, const QString& tip) {
    a->setIcon(icons::icon(QString::fromLatin1(icon), theme::kIconInk, theme::kText, theme::kAccent));
    a->setText(name);
    a->setIconText(name);
    a->setToolTip(tip);
}

}  // namespace

RangeTools::RangeTools(RangeHooks hooks, QObject* parent) : QObject(parent), hooks_(std::move(hooks)) {
    loadPrefs();
    actBloodhound = new QAction(this);
    describe(actBloodhound, "pets", QStringLiteral("Setup Bloodhound"), QStringLiteral("Bloodhound from one map item to another"));
    actHounds = new QAction(this);
    describe(actHounds, "list", QStringLiteral("Bloodhounds"), QStringLiteral("The bloodhounds running now"));
    actCompass = new QAction(this);
    describe(actCompass, "explore", QStringLiteral("Compass"), QStringLiteral("Bloodhound compass"));
    actHoundPrefs = new QAction(this);
    describe(actHoundPrefs, "settings", QStringLiteral("Bloodhound Preferences"), QStringLiteral("Adjust Bloodhound Preferences"));
    actDynamic = new QAction(this);
    actDynamic->setCheckable(true);
    describe(actDynamic, "linear_scale", QStringLiteral("Dynamic Measure"), QStringLiteral("Dynamic R&B Line: click and drag to measure"));
    actBullseye = new QAction(this);
    actBullseye->setCheckable(true);
    describe(actBullseye, "brightness_empty", QStringLiteral("Bullseye"), QStringLiteral("Place a Bullseye"));
    actDeadReckoning = new QAction(this);
    describe(actDeadReckoning, "moving", QStringLiteral("Dead Reckoning"), QStringLiteral("Move your markers along a heading at a speed"));
    actResection = new QAction(this);
    describe(actResection, "my_location", QStringLiteral("Resection"), QStringLiteral("Find yourself from bearings to known points"));

    connect(actBloodhound, &QAction::triggered, this, &RangeTools::setupBloodhound);
    connect(actHounds, &QAction::triggered, this, [this] {
        if (hooks_.openPane) {
            hooks_.openPane(houndPane_);
        }
    });
    connect(actCompass, &QAction::triggered, this, [this] { openCompass(); });
    connect(actHoundPrefs, &QAction::triggered, this, [this] {
        houndPane_->showPrefs();
        if (hooks_.openPane) {
            hooks_.openPane(houndPane_);
        }
    });
    connect(actDynamic, &QAction::toggled, this, &RangeTools::armDynamic);
    connect(actBullseye, &QAction::triggered, this, [this](bool on) {
        if (on) {
            placeBullseye();
        } else if (hooks_.disarm) {
            hooks_.disarm();
        }
    });
    connect(actDeadReckoning, &QAction::triggered, this, [this] {
        if (hooks_.openPane) {
            hooks_.openPane(reckonPane_);
        }
    });
    connect(actResection, &QAction::triggered, this, [this] {
        if (hooks_.openPane) {
            hooks_.openPane(resectionPane_);
        }
    });

    tickTimer_.setInterval(kTickMs);
    connect(&tickTimer_, &QTimer::timeout, this, &RangeTools::tick);
    flashTimer_.setInterval(kFlashMs);
    connect(&flashTimer_, &QTimer::timeout, this, &RangeTools::flash);

    houndPane_ = new BloodhoundPane(this);
    reckonPane_ = new DeadReckoningPane(this);
    bullseyePane_ = new BullseyePane(this);
    resectionPane_ = new ResectionPane(this);
    if (hooks_.globe != nullptr) {
        widget_ = new BloodhoundWidget(hooks_.globe);
    }
    loadReckons();
    loadBullseyes();
    if (!reckons_.empty()) {
        tickTimer_.start();
    }
}

RangeTools::~RangeTools() {
    delete houndPane_;
    delete reckonPane_;
    delete bullseyePane_;
    delete resectionPane_;
    if (compass_ != nullptr) {
        compass_->deleteLater();
    }
}

void RangeTools::loadPrefs() {
    QSettings s;
    const QString k = QString::fromLatin1(kPrefsKey);
    prefs_.textWidget = s.value(k + QStringLiteral("textWidget"), prefs_.textWidget).toBool();
    prefs_.intercept = s.value(k + QStringLiteral("intercept"), prefs_.intercept).toBool();
    prefs_.flash = s.value(k + QStringLiteral("flash"), prefs_.flash).toBool();
    prefs_.autoZoom = s.value(k + QStringLiteral("autoZoom"), prefs_.autoZoom).toBool();
    prefs_.flashEtaS = s.value(k + QStringLiteral("flashEta"), prefs_.flashEtaS).toDouble();
    prefs_.outerMiddleS = s.value(k + QStringLiteral("outerMiddle"), prefs_.outerMiddleS).toDouble();
    prefs_.middleInnerS = s.value(k + QStringLiteral("middleInner"), prefs_.middleInnerS).toDouble();
    const auto colour = [&](const char* key, QColor& c) { c = QColor(s.value(k + QLatin1String(key), c.name()).toString()); };
    colour("outerColour", prefs_.outer);
    colour("middleColour", prefs_.middle);
    colour("innerColour", prefs_.inner);
    colour("lowSpeedColour", prefs_.lowSpeed);
    colour("flashColour", prefs_.flashColour);
}

void RangeTools::setPrefs(const HoundPrefs& prefs) {
    prefs_ = prefs;
    QSettings s;
    const QString k = QString::fromLatin1(kPrefsKey);
    s.setValue(k + QStringLiteral("textWidget"), prefs_.textWidget);
    s.setValue(k + QStringLiteral("intercept"), prefs_.intercept);
    s.setValue(k + QStringLiteral("flash"), prefs_.flash);
    s.setValue(k + QStringLiteral("autoZoom"), prefs_.autoZoom);
    s.setValue(k + QStringLiteral("flashEta"), prefs_.flashEtaS);
    s.setValue(k + QStringLiteral("outerMiddle"), prefs_.outerMiddleS);
    s.setValue(k + QStringLiteral("middleInner"), prefs_.middleInnerS);
    s.setValue(k + QStringLiteral("outerColour"), prefs_.outer.name());
    s.setValue(k + QStringLiteral("middleColour"), prefs_.middle.name());
    s.setValue(k + QStringLiteral("innerColour"), prefs_.inner.name());
    s.setValue(k + QStringLiteral("lowSpeedColour"), prefs_.lowSpeed.name());
    s.setValue(k + QStringLiteral("flashColour"), prefs_.flashColour.name());
    drawHounds();
}

QString RangeTools::refName(const RangeRef& ref) const {
    if (ref.kind == RangeRef::Kind::Self) {
        const QString name = hooks_.selfName ? hooks_.selfName() : QString();
        return name.isEmpty() ? QStringLiteral("You") : name;
    }
    return ref.name.isEmpty() ? QStringLiteral("Point") : ref.name;
}

void RangeTools::setupBloodhound() {
    houndPane_->showSetup();
    if (hooks_.openPane) {
        hooks_.openPane(houndPane_);
    }
}

void RangeTools::startHound(RangeRef from, RangeRef to) {
    if (from.kind == to.kind && from.kind != RangeRef::Kind::Point && from.id == to.id && from.layer == to.layer && from.name == to.name) {
        if (hooks_.notify) {
            hooks_.notify(QStringLiteral("Can't navigate to self."));
        }
        return;
    }
    Hound h;
    h.id = nextHound_++;
    h.from = std::move(from);
    h.to = std::move(to);
    hounds_.push_back(std::move(h));
    if (!tickTimer_.isActive()) {
        tickTimer_.start();
    }
    tick();
    if (prefs_.autoZoom) {
        zoomHound(hounds_.back().id);
    }
    emit houndsChanged();
    if (hooks_.log) {
        hooks_.log(QStringLiteral("Bloodhound: %1 to %2").arg(refName(hounds_.back().from), refName(hounds_.back().to)));
    }
}

void RangeTools::houndTo(const RangeRef& to) {
    if (!hooks_.self || !hooks_.self()) {
        if (hooks_.notify) {
            hooks_.notify(QStringLiteral("Self Marker does not exist. Please wait for GPS Lock"));
        }
        return;
    }
    RangeRef me;
    me.kind = RangeRef::Kind::Self;
    startHound(me, to);
    if (hooks_.openPane) {
        hooks_.openPane(houndPane_);
    }
}

void RangeTools::removeHound(int id) {
    hounds_.erase(std::remove_if(hounds_.begin(), hounds_.end(), [id](const Hound& h) { return h.id == id; }), hounds_.end());
    drawHounds();
    emit houndsChanged();
    if (compass_ != nullptr) {
        compass_->update();
    }
}

void RangeTools::swapHound(int id) {
    for (Hound& h : hounds_) {
        if (h.id == id) {
            std::swap(h.from, h.to);
            std::swap(h.fromTrail, h.toTrail);
            std::swap(h.fromAt, h.toAt);
        }
    }
    tick();
    emit houndsChanged();
}

void RangeTools::zoomHound(int id) {
    for (const Hound& h : hounds_) {
        if (h.id == id && h.fromAt && h.toAt && hooks_.fit) {
            hooks_.fit(std::min(h.fromAt->lat, h.toAt->lat), std::min(h.fromAt->lon, h.toAt->lon), std::max(h.fromAt->lat, h.toAt->lat),
                       std::max(h.fromAt->lon, h.toAt->lon));
        }
    }
}

void RangeTools::openCompass(int id) {
    if (id == 0 && !hounds_.empty()) {
        id = hounds_.back().id;
    }
    if (compass_ == nullptr) {
        compass_ = new CompassWindow(this, id, hooks_.window);
        compass_->setAttribute(Qt::WA_DeleteOnClose);
    } else {
        compass_->setHound(id);
    }
    compass_->show();
    compass_->raise();
}

std::optional<nav::Velocity> RangeTools::trailVelocity(std::deque<std::pair<qint64, nav::LatLon>>& trail, nav::LatLon at, qint64 now) {
    if (trail.empty() || trail.back().second.lat != at.lat || trail.back().second.lon != at.lon) {
        trail.emplace_back(now, at);
    }
    while (trail.size() > 2 && now - trail.front().first > kTrailMs) {
        trail.pop_front();
    }
    if (trail.size() < 2 || now - trail.back().first > kTrailMs) {
        return std::nullopt;
    }
    return nav::velocity(trail.front().second, trail.front().first, trail.back().second, trail.back().first);
}

QColor RangeTools::bandColour(const Hound& h) const {
    if (!h.reading) {
        return prefs_.outer;
    }
    switch (nav::band(*h.reading, prefs_.outerMiddleS, prefs_.middleInnerS)) {
        case nav::EtaBand::Inner: return prefs_.inner;
        case nav::EtaBand::Middle: return prefs_.middle;
        case nav::EtaBand::LowSpeed: return prefs_.lowSpeed;
        case nav::EtaBand::Outer: break;
    }
    return prefs_.outer;
}

QString RangeTools::readingText(const Hound& h) const {
    if (!h.reading || !h.fromAt) {
        return QStringLiteral("R&B: --");
    }
    const bool metric = hooks_.metric ? hooks_.metric() : false;
    const double magnetic = nav::fromTrue(h.reading->bearingTrueDeg, nav::AngleUnit::Degrees, nav::NorthRef::Magnetic, h.fromAt->lat,
                                          h.fromAt->lon);
    return QStringLiteral("%1 %2 %3°M  ETA: %4")
        .arg(qs(nav::compassPoint(h.reading->bearingTrueDeg)), fmtDistance(h.reading->rangeM, metric))
        .arg(std::lround(magnetic) % 360)
        .arg(qs(nav::etaText(h.reading->etaS)));
}

void RangeTools::tick() {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (Hound& h : hounds_) {
        h.fromAt = hooks_.locate ? hooks_.locate(h.from) : std::nullopt;
        h.toAt = hooks_.locate ? hooks_.locate(h.to) : std::nullopt;
        if (!h.fromAt || !h.toAt) {
            h.reading.reset();
            continue;
        }
        nav::Mover from{*h.fromAt, trailVelocity(h.fromTrail, *h.fromAt, now)};
        nav::Mover to{*h.toAt, trailVelocity(h.toTrail, *h.toAt, now)};
        h.reading = nav::bloodhound(from, to);
    }
    bool moved = false;
    for (auto it = reckons_.begin(); it != reckons_.end();) {
        Reckon& r = *it;
        const auto at = hooks_.locate ? hooks_.locate(r.item) : std::nullopt;
        if (!at) {
            it = reckons_.erase(it);
            moved = true;
            continue;
        }
        const double seconds = r.lastMs > 0 ? static_cast<double>(now - r.lastMs) / 1000.0 : 0.0;
        r.lastMs = now;
        if (seconds > 0.0 && seconds < 60.0) {
            const nav::LatLon next = nav::deadReckon(*at, r.courseTrue, nav::toMps(r.speed, r.speedUnit), seconds);
            if (hooks_.moveItem && hooks_.moveItem(r.item, next.lat, next.lon)) {
                r.at = next;
            }
        }
        ++it;
    }
    if (moved) {
        saveReckons();
        emit reckonsChanged();
    }
    drawHounds();
    emit readingsChanged();
    if (compass_ != nullptr) {
        compass_->update();
    }
    const bool anyFlash = prefs_.flash && std::any_of(hounds_.begin(), hounds_.end(), [this](const Hound& h) {
        return h.reading && nav::flashing(*h.reading, prefs_.flashEtaS);
    });
    if (anyFlash && !flashTimer_.isActive()) {
        flashTimer_.start();
    } else if (!anyFlash && flashTimer_.isActive()) {
        flashTimer_.stop();
        flashOn_ = false;
    }
    if (hounds_.empty() && reckons_.empty()) {
        tickTimer_.stop();
    }
}

void RangeTools::flash() {
    flashOn_ = !flashOn_;
    drawHounds();
}

void RangeTools::drawHounds() {
    if (!hooks_.shapes || !hooks_.points) {
        return;
    }
    std::vector<LiveShape> lines;
    std::vector<LiveShape> intercepts;
    std::vector<LivePoint> markers;
    const bool metric = hooks_.metric ? hooks_.metric() : false;
    for (const Hound& h : hounds_) {
        if (!h.fromAt || !h.toAt || !h.reading) {
            continue;
        }
        const bool flashing = prefs_.flash && flashOn_ && nav::flashing(*h.reading, prefs_.flashEtaS);
        const QColor colour = flashing ? prefs_.flashColour : bandColour(h);
        const double magnetic =
            nav::fromTrue(h.reading->bearingTrueDeg, nav::AngleUnit::Degrees, nav::NorthRef::Magnetic, h.fromAt->lat, h.fromAt->lon);
        LiveShape line;
        line.parts.push_back({{h.fromAt->lon, h.fromAt->lat}, {h.toAt->lon, h.toAt->lat}});
        line.name = QStringLiteral("%1 %2°M").arg(fmtDistance(h.reading->rangeM, metric)).arg(std::lround(magnetic) % 360);
        line.description = QStringLiteral("Bloodhound %1 to %2").arg(refName(h.from), refName(h.to));
        line.colour = colour.name();
        lines.push_back(std::move(line));
        if (prefs_.intercept && h.reading->intercept && h.reading->interceptS && *h.reading->interceptS > 1.0) {
            LiveShape dash;
            const nav::LatLon at = *h.reading->intercept;
            const int pieces = 16;
            for (int i = 0; i < pieces; i += 2) {
                const double a = static_cast<double>(i) / pieces;
                const double b = static_cast<double>(i + 1) / pieces;
                dash.parts.push_back({{h.fromAt->lon + (at.lon - h.fromAt->lon) * a, h.fromAt->lat + (at.lat - h.fromAt->lat) * a},
                                      {h.fromAt->lon + (at.lon - h.fromAt->lon) * b, h.fromAt->lat + (at.lat - h.fromAt->lat) * b}});
            }
            dash.colour = QStringLiteral("#B0FFFFFF");
            intercepts.push_back(std::move(dash));
            markers.push_back(LivePoint{at.lat, at.lon, QStringLiteral("%1 Intercept").arg(refName(h.to)),
                                        QStringLiteral("ETA %1").arg(qs(nav::etaText(h.reading->interceptS))), QStringLiteral("#80FFFFFF")});
        }
    }
    LiveShapeStyle style;
    style.colour = prefs_.outer.name();
    style.width = 3.0;
    hooks_.shapes(QString::fromLatin1(kHoundLayer), LiveShapeKind::Line, lines, style);
    LiveShapeStyle dashStyle;
    dashStyle.colour = QStringLiteral("#B0FFFFFF");
    dashStyle.width = 2.0;
    hooks_.shapes(QString::fromLatin1(kInterceptLayer) + QStringLiteral(" Line"), LiveShapeKind::Line, intercepts, dashStyle);
    hooks_.points(QString::fromLatin1(kInterceptLayer), markers, 14.0, 11, false);
    if (widget_ != nullptr) {
        const Hound* shown = nullptr;
        for (const Hound& h : hounds_) {
            if (h.reading) {
                shown = &h;
            }
        }
        if (!prefs_.textWidget || shown == nullptr || !shown->toAt) {
            widget_->showLines({}, false, QColor());
        } else {
            QStringList widgetLines{refName(shown->to), degreesText(shown->toAt->lat, shown->toAt->lon), readingText(*shown)};
            if (shown->reading->targetFasterMps) {
                const auto unit = metric ? nav::SpeedUnit::Kmph : nav::SpeedUnit::Mph;
                widgetLines << QStringLiteral("%1 faster by %2 %3")
                             .arg(refName(shown->to))
                             .arg(nav::fromMps(*shown->reading->targetFasterMps, unit), 0, 'f', 1)
                             .arg(qs(nav::speedName(unit)));
            }
            widget_->showLines(widgetLines, prefs_.flash && flashOn_ && nav::flashing(*shown->reading, prefs_.flashEtaS), prefs_.flashColour);
        }
    }
}

void RangeTools::addReckoning() {
    pickingReckon_ = true;
    emit reckonsChanged();
    if (!hooks_.pickRef) {
        return;
    }
    hooks_.pickRef(QStringLiteral("Select a marker to assign dead reckoning to it. Must be a marker that was placed by you previously."), true,
                   [this](std::optional<RangeRef> ref) {
                       pickingReckon_ = false;
                       emit reckonsChanged();
                       if (!ref) {
                           return;
                       }
                       if (ref->kind != RangeRef::Kind::Item) {
                           if (hooks_.notify) {
                               hooks_.notify(QStringLiteral("Must be a marker that was placed by you previously."));
                           }
                           return;
                       }
                       editReckoning(*ref);
                   });
}

void RangeTools::cancelReckoning() {
    pickingReckon_ = false;
    if (hooks_.disarm) {
        hooks_.disarm();
    }
    emit reckonsChanged();
}

bool RangeTools::editReckonDialog(Reckon& r) {
    QWidget* window = hooks_.window;
    QVBoxLayout* body = nullptr;
    QDialog* dialog = mapDialog(window, QStringLiteral("Edit Dead Reckoning"), body);
    auto* grid = new QGridLayout;
    grid->setContentsMargins(0, 10, 0, 0);
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(8);
    const auto label = [](const QString& text) {
        auto* l = new QLabel(text);
        l->setStyleSheet(QStringLiteral("color: #F2C811;"));
        return l;
    };
    grid->addWidget(label(QStringLiteral("Marker")), 0, 0, Qt::AlignRight);
    auto* markerRow = new QHBoxLayout;
    auto* icon = new QLabel;
    if (hooks_.iconOf) {
        icon->setPixmap(hooks_.iconOf(r.item).pixmap(26, 26));
    }
    markerRow->addWidget(icon);
    markerRow->addStretch(1);
    markerRow->addWidget(new QLabel(r.item.name));
    markerRow->addStretch(1);
    grid->addLayout(markerRow, 0, 1, 1, 3);
    grid->addWidget(label(QStringLiteral("Speed")), 1, 0, Qt::AlignRight);
    auto* speed = new QLineEdit(r.speed > 0.0 ? QString::number(r.speed) : QString());
    auto* speedUnit = new QComboBox;
    for (const nav::SpeedUnit u : {nav::SpeedUnit::Mph, nav::SpeedUnit::Kmph, nav::SpeedUnit::Kts, nav::SpeedUnit::Mps}) {
        speedUnit->addItem(qs(nav::speedName(u)), static_cast<int>(u));
    }
    speedUnit->setCurrentIndex(static_cast<int>(r.speedUnit));
    grid->addWidget(speed, 1, 1);
    grid->addWidget(speedUnit, 1, 2, 1, 2);
    grid->addWidget(label(QStringLiteral("Bearing")), 2, 0, Qt::AlignRight);
    auto* bearing = new QLineEdit(r.speed > 0.0 ? QString::number(r.bearing) : QString());
    auto* angle = new QComboBox;
    angle->addItems({QStringLiteral("Degrees"), QStringLiteral("Mils")});
    angle->setCurrentIndex(r.angleUnit == nav::AngleUnit::Mils ? 1 : 0);
    auto* north = new QComboBox;
    north->addItems({QStringLiteral("Magnetic"), QStringLiteral("True"), QStringLiteral("Grid")});
    north->setCurrentIndex(static_cast<int>(r.northRef));
    grid->addWidget(bearing, 2, 1);
    grid->addWidget(angle, 2, 2);
    grid->addWidget(north, 2, 3);
    grid->setColumnStretch(1, 1);
    body->addLayout(grid);
    auto* problem = new QLabel;
    problem->setStyleSheet(QStringLiteral("color: #FF483B;"));
    problem->hide();
    body->addWidget(problem);
    body->addSpacing(24);
    auto* buttons = new QHBoxLayout;
    auto* ok = dialogButton(QStringLiteral("OK"));
    auto* cancel = dialogButton(QStringLiteral("Cancel"));
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    body->addLayout(buttons);
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(ok, &QPushButton::clicked, dialog, [dialog, speed, bearing, problem] {
        bool speedOk = false;
        bool bearingOk = false;
        speed->text().trimmed().toDouble(&speedOk);
        bearing->text().trimmed().toDouble(&bearingOk);
        if (!speedOk) {
            problem->setText(QStringLiteral("The Speed textbox cannot be empty"));
            problem->show();
            return;
        }
        if (!bearingOk) {
            problem->setText(QStringLiteral("The Bearing textbox cannot be empty"));
            problem->show();
            return;
        }
        dialog->accept();
    });
    dialog->setFixedWidth(420);
    speed->setFocus();
    const bool accepted = runCentred(window, dialog) == QDialog::Accepted;
    if (accepted) {
        r.speed = std::max(0.0, speed->text().trimmed().toDouble());
        r.speedUnit = static_cast<nav::SpeedUnit>(speedUnit->currentData().toInt());
        r.bearing = bearing->text().trimmed().toDouble();
        r.angleUnit = angle->currentIndex() == 1 ? nav::AngleUnit::Mils : nav::AngleUnit::Degrees;
        r.northRef = static_cast<nav::NorthRef>(north->currentIndex());
    }
    dialog->deleteLater();
    return accepted;
}

void RangeTools::editReckoning(const RangeRef& item) {
    Reckon r;
    r.item = item;
    for (const Reckon& existing : reckons_) {
        if (existing.item.id == item.id) {
            r = existing;
        }
    }
    if (!editReckonDialog(r)) {
        return;
    }
    const auto at = hooks_.locate ? hooks_.locate(r.item) : std::nullopt;
    const nav::LatLon where = at.value_or(nav::LatLon{r.item.lat, r.item.lon});
    r.courseTrue = nav::toTrue(r.bearing, r.angleUnit, r.northRef, where.lat, where.lon);
    r.lastMs = QDateTime::currentMSecsSinceEpoch();
    bool replaced = false;
    for (Reckon& existing : reckons_) {
        if (existing.item.id == r.item.id) {
            existing = r;
            replaced = true;
        }
    }
    if (!replaced) {
        reckons_.push_back(r);
    }
    saveReckons();
    if (!tickTimer_.isActive()) {
        tickTimer_.start();
    }
    emit reckonsChanged();
}

void RangeTools::stopReckoning(const std::string& id) {
    reckons_.erase(std::remove_if(reckons_.begin(), reckons_.end(), [&id](const Reckon& r) { return r.item.id == id; }), reckons_.end());
    saveReckons();
    emit reckonsChanged();
}

void RangeTools::saveReckons() const {
    QJsonArray list;
    for (const Reckon& r : reckons_) {
        list.append(QJsonObject{{QStringLiteral("item"), refJson(r.item)},
                                {QStringLiteral("speed"), r.speed},
                                {QStringLiteral("speedUnit"), static_cast<int>(r.speedUnit)},
                                {QStringLiteral("bearing"), r.bearing},
                                {QStringLiteral("angleUnit"), static_cast<int>(r.angleUnit)},
                                {QStringLiteral("northRef"), static_cast<int>(r.northRef)},
                                {QStringLiteral("course"), r.courseTrue}});
    }
    QSettings().setValue(QString::fromLatin1(kReckonKey), QString::fromUtf8(QJsonDocument(list).toJson(QJsonDocument::Compact)));
}

void RangeTools::loadReckons() {
    const QJsonArray list = QJsonDocument::fromJson(QSettings().value(QString::fromLatin1(kReckonKey)).toString().toUtf8()).array();
    for (const QJsonValue& v : list) {
        const QJsonObject o = v.toObject();
        Reckon r;
        r.item = refFrom(o.value(QStringLiteral("item")).toObject());
        r.speed = o.value(QStringLiteral("speed")).toDouble();
        r.speedUnit = static_cast<nav::SpeedUnit>(std::clamp(o.value(QStringLiteral("speedUnit")).toInt(), 0, 3));
        r.bearing = o.value(QStringLiteral("bearing")).toDouble();
        r.angleUnit = o.value(QStringLiteral("angleUnit")).toInt() == 1 ? nav::AngleUnit::Mils : nav::AngleUnit::Degrees;
        r.northRef = static_cast<nav::NorthRef>(std::clamp(o.value(QStringLiteral("northRef")).toInt(), 0, 2));
        r.courseTrue = o.value(QStringLiteral("course")).toDouble();
        if (r.item.kind == RangeRef::Kind::Item && !r.item.id.empty()) {
            reckons_.push_back(std::move(r));
        }
    }
}

std::vector<nav::Bullseye> RangeTools::bullseyes() const {
    std::vector<nav::Bullseye> out = own_;
    for (const auto& [uid, b] : remote_) {
        out.push_back(b);
    }
    return out;
}

std::optional<nav::Bullseye> RangeTools::bullseye(const std::string& uid) const {
    for (const nav::Bullseye& b : own_) {
        if (b.uid == uid) {
            return b;
        }
    }
    const auto it = remote_.find(uid);
    if (it != remote_.end()) {
        return it->second;
    }
    return std::nullopt;
}

bool RangeTools::ownBullseye(const std::string& uid) const {
    return std::any_of(own_.begin(), own_.end(), [&uid](const nav::Bullseye& b) { return b.uid == uid; });
}

void RangeTools::placeBullseye() {
    if (!hooks_.arm || hooks_.globe == nullptr) {
        return;
    }
    auto manual = [this]() -> std::optional<nav::LatLon> {
        QVBoxLayout* body = nullptr;
        QDialog* dialog = mapDialog(hooks_.window, QStringLiteral("Bullseye Center"), body);
        auto* edit = new QLineEdit;
        edit->setPlaceholderText(QStringLiteral("MGRS, lat lon, UTM or DMS"));
        edit->setMinimumWidth(300);
        body->addSpacing(10);
        body->addWidget(edit);
        body->addSpacing(20);
        auto* buttons = new QHBoxLayout;
        auto* ok = dialogButton(QStringLiteral("OK"));
        auto* cancel = dialogButton(QStringLiteral("Cancel"));
        buttons->addWidget(ok);
        buttons->addWidget(cancel);
        body->addLayout(buttons);
        connect(ok, &QPushButton::clicked, dialog, &QDialog::accept);
        connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
        connect(edit, &QLineEdit::returnPressed, ok, &QPushButton::click);
        edit->setFocus();
        const bool accepted = runCentred(hooks_.window, dialog) == QDialog::Accepted;
        const QString text = edit->text();
        dialog->deleteLater();
        if (!accepted || !hooks_.parseCoordinate) {
            return std::nullopt;
        }
        const auto at = hooks_.parseCoordinate(text);
        if (!at && hooks_.notify) {
            hooks_.notify(QStringLiteral("That is not a coordinate " SA_PRODUCT_SHORT " can read"));
        }
        return at;
    };
    hooks_.arm(std::make_shared<BullseyeInteraction>(
        hooks_.globe,
        [this](nav::LatLon centre, double radius) {
            QSignalBlocker quiet(actBullseye);
            actBullseye->setChecked(false);
            createBullseye(centre, radius);
        },
        manual,
        [this] {
            QSignalBlocker quiet(actBullseye);
            actBullseye->setChecked(false);
        }));
}

void RangeTools::createBullseye(nav::LatLon centre, double radiusM) {
    nav::Bullseye b;
    b.uid = QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
    b.bullseyeUid = QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString();
    int n = 1;
    const auto taken = [this](const std::string& title) {
        const auto all = bullseyes();
        return std::any_of(all.begin(), all.end(), [&title](const nav::Bullseye& x) { return x.title == title; });
    };
    while (taken("Bullseye " + std::to_string(n))) {
        ++n;
    }
    b.title = "Bullseye " + std::to_string(n);
    b.centre = centre;
    b.radiusM = radiusM;
    b.ringDistM = 100.0;
    own_.push_back(b);
    saveBullseyes();
    drawBullseyes();
    emit bullseyesChanged();
}

void RangeTools::updateBullseye(const nav::Bullseye& b) {
    for (nav::Bullseye& existing : own_) {
        if (existing.uid == b.uid) {
            existing = b;
            saveBullseyes();
            drawBullseyes();
            emit bullseyesChanged();
            return;
        }
    }
    const auto it = remote_.find(b.uid);
    if (it != remote_.end()) {
        it->second = b;
        drawBullseyes();
        emit bullseyesChanged();
    }
}

void RangeTools::removeBullseye(const std::string& uid, bool ask) {
    const auto b = bullseye(uid);
    if (!b) {
        return;
    }
    if (ask && !confirmAction(hooks_.window, QStringLiteral("Are You Sure?"), QStringLiteral("Remove %1?").arg(qs(b->title)))) {
        return;
    }
    if (sent_[uid] && hooks_.send) {
        hooks_.send(cot::buildTakDeleteCot(uid, QDateTime::currentMSecsSinceEpoch()));
    }
    own_.erase(std::remove_if(own_.begin(), own_.end(), [&uid](const nav::Bullseye& x) { return x.uid == uid; }), own_.end());
    remote_.erase(uid);
    sent_.erase(uid);
    saveBullseyes();
    drawBullseyes();
    emit bullseyesChanged();
}

void RangeTools::sendBullseye(const std::string& uid) {
    const auto b = bullseye(uid);
    if (!b || !hooks_.send) {
        return;
    }
    if (hooks_.send(nav::bullseyeCot(*b, QDateTime::currentMSecsSinceEpoch()))) {
        sent_[uid] = true;
        saveBullseyes();
        if (hooks_.notify) {
            hooks_.notify(QStringLiteral("Sent %1").arg(qs(b->title)));
        }
    } else if (hooks_.notify) {
        hooks_.notify(QStringLiteral("Not connected: turn on Nearby TAK or connect to a TAK server to send"));
    }
}

void RangeTools::openBullseye(const std::string& uid) {
    bullseyePane_->edit(uid);
    if (hooks_.openPane) {
        hooks_.openPane(bullseyePane_);
    }
}

void RangeTools::moveBullseye(const std::string& uid) {
    const auto b = bullseye(uid);
    if (!b || !hooks_.pickPoint) {
        return;
    }
    hooks_.pickPoint(QStringLiteral("Click the new center for %1").arg(qs(b->title)), [this, uid](double lat, double lon) {
        if (auto moved = bullseye(uid)) {
            moved->centre = nav::LatLon{lat, lon};
            updateBullseye(*moved);
        }
    });
}

void RangeTools::toggleRings(const std::string& uid) {
    if (auto b = bullseye(uid)) {
        b->rangeRingVisible = !b->rangeRingVisible;
        b->hasRangeRings = true;
        updateBullseye(*b);
    }
}

void RangeTools::cycleBearingRef(const std::string& uid) {
    if (auto b = bullseye(uid)) {
        b->bearingRef = b->bearingRef == nav::NorthRef::Magnetic ? nav::NorthRef::True
                        : b->bearingRef == nav::NorthRef::True   ? nav::NorthRef::Grid
                                                                 : nav::NorthRef::Magnetic;
        updateBullseye(*b);
    }
}

void RangeTools::cycleColour(const std::string& uid) {
    if (auto b = bullseye(uid)) {
        const auto it = std::find(kBullseyeColours.begin(), kBullseyeColours.end(), qs(b->colour).toUpper());
        const std::size_t next = it == kBullseyeColours.end() ? 0 : static_cast<std::size_t>(it - kBullseyeColours.begin() + 1) % kBullseyeColours.size();
        b->colour = kBullseyeColours[next].toStdString();
        updateBullseye(*b);
    }
}

std::string RangeTools::bullseyeAt(std::size_t index) const { return index < centreUids_.size() ? centreUids_[index] : std::string(); }

void RangeTools::drawBullseyes() {
    if (!hooks_.shapes || !hooks_.points) {
        return;
    }
    std::vector<LiveShape> lines;
    std::vector<LivePoint> labels;
    std::vector<LivePoint> centres;
    centreUids_.clear();
    for (const nav::Bullseye& b : bullseyes()) {
        const QString colour = qs(b.colour);
        for (const nav::Spoke& s : nav::spokes(b)) {
            LiveShape spoke;
            spoke.parts.push_back({{b.centre.lon, b.centre.lat}, {s.end.lon, s.end.lat}});
            spoke.colour = colour;
            lines.push_back(std::move(spoke));
            labels.push_back(LivePoint{s.label.lat, s.label.lon, qs(s.text), QString(), colour});
        }
        LiveShape north;
        std::vector<std::pair<double, double>> part;
        for (const nav::LatLon& p : nav::chevron(b)) {
            part.emplace_back(p.lon, p.lat);
        }
        north.parts.push_back(std::move(part));
        north.colour = colour;
        lines.push_back(std::move(north));
        for (const auto& ring : nav::rings(b)) {
            LiveShape r;
            std::vector<std::pair<double, double>> ringPart;
            for (const nav::LatLon& p : ring) {
                ringPart.emplace_back(p.lon, p.lat);
            }
            r.parts.push_back(std::move(ringPart));
            r.colour = colour;
            lines.push_back(std::move(r));
        }
        centres.push_back(LivePoint{b.centre.lat, b.centre.lon, qs(b.title), qs(b.remarks), colour});
        centreUids_.push_back(b.uid);
    }
    LiveShapeStyle style;
    style.colour = QStringLiteral("#00FF00");
    style.width = 2.0;
    hooks_.shapes(QString::fromLatin1(kBullseyeLines), LiveShapeKind::Line, lines, style);
    hooks_.points(QString::fromLatin1(kBullseyeLabels), labels, 1.0, 13, false);
    hooks_.points(QString::fromLatin1(kBullseyeLayer), centres, 6.0, 1, true);
}

void RangeTools::saveBullseyes() const {
    QJsonArray list;
    for (const nav::Bullseye& b : own_) {
        QJsonObject o = bullseyeJson(b);
        const auto it = sent_.find(b.uid);
        o.insert(QStringLiteral("sent"), it != sent_.end() && it->second);
        list.append(o);
    }
    QDir().mkpath(QFileInfo(bullseyePath()).absolutePath());
    QFile f(bullseyePath());
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(QJsonDocument(list).toJson());
    }
}

void RangeTools::loadBullseyes() {
    QFile f(bullseyePath());
    if (!f.open(QIODevice::ReadOnly)) {
        return;
    }
    for (const QJsonValue& v : QJsonDocument::fromJson(f.readAll()).array()) {
        const QJsonObject o = v.toObject();
        nav::Bullseye b = bullseyeFrom(o);
        if (b.uid.empty()) {
            continue;
        }
        sent_[b.uid] = o.value(QStringLiteral("sent")).toBool();
        own_.push_back(std::move(b));
    }
    QTimer::singleShot(0, this, &RangeTools::drawBullseyes);
}

void RangeTools::armDynamic(bool on) {
    if (!on) {
        if (hooks_.disarm) {
            hooks_.disarm();
        }
        return;
    }
    if (!hooks_.arm || hooks_.globe == nullptr) {
        return;
    }
    hooks_.arm(std::make_shared<DynamicMeasureInteraction>(hooks_.globe, [this] {
        QSignalBlocker quiet(actDynamic);
        actDynamic->setChecked(false);
    }));
}

std::optional<std::pair<double, nav::NorthRef>> RangeTools::askBearing(const QString& name, double initial, nav::NorthRef ref) {
    QVBoxLayout* body = nullptr;
    QDialog* dialog = mapDialog(hooks_.window, QStringLiteral("Bearing to %1").arg(name), body);
    auto* row = new QHBoxLayout;
    row->setContentsMargins(0, 10, 0, 0);
    auto* value = new QLineEdit(initial > 0.0 ? QString::number(initial) : QString());
    value->setPlaceholderText(QStringLiteral("Degrees, as read on your compass"));
    auto* north = new QComboBox;
    north->addItems({QStringLiteral("Magnetic"), QStringLiteral("True"), QStringLiteral("Grid")});
    north->setCurrentIndex(static_cast<int>(ref));
    row->addWidget(value, 1);
    row->addWidget(north);
    body->addLayout(row);
    body->addSpacing(20);
    auto* buttons = new QHBoxLayout;
    auto* ok = dialogButton(QStringLiteral("OK"));
    auto* cancel = dialogButton(QStringLiteral("Cancel"));
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    body->addLayout(buttons);
    connect(ok, &QPushButton::clicked, dialog, [dialog, value] {
        bool good = false;
        value->text().trimmed().toDouble(&good);
        if (good) {
            dialog->accept();
        }
    });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(value, &QLineEdit::returnPressed, ok, &QPushButton::click);
    dialog->setFixedWidth(380);
    value->setFocus();
    const bool accepted = runCentred(hooks_.window, dialog) == QDialog::Accepted;
    const double bearing = value->text().trimmed().toDouble();
    const auto chosen = static_cast<nav::NorthRef>(north->currentIndex());
    dialog->deleteLater();
    if (!accepted) {
        return std::nullopt;
    }
    return std::make_pair(nav::normalize(bearing), chosen);
}

void RangeTools::addSight() {
    if (!hooks_.pickRef) {
        return;
    }
    hooks_.pickRef(QStringLiteral("Click a known point you can see: a marker, a contact or the map"), false,
                   [this](std::optional<RangeRef> ref) {
                       if (!ref || ref->kind == RangeRef::Kind::Self) {
                           return;
                       }
                       const auto bearing = askBearing(refName(*ref), 0.0, nav::NorthRef::Magnetic);
                       if (!bearing) {
                           return;
                       }
                       if (const auto at = hooks_.locate ? hooks_.locate(*ref) : std::nullopt) {
                           ref->lat = at->lat;
                           ref->lon = at->lon;
                       }
                       sights_.push_back(Sight{*ref, bearing->first, bearing->second});
                       drawResection();
                       emit sightsChanged();
                   });
}

void RangeTools::setSightBearing(std::size_t index, double bearing, nav::NorthRef ref) {
    if (index < sights_.size()) {
        sights_[index].bearing = nav::normalize(bearing);
        sights_[index].ref = ref;
        drawResection();
        emit sightsChanged();
    }
}

void RangeTools::removeSight(std::size_t index) {
    if (index < sights_.size()) {
        sights_.erase(sights_.begin() + static_cast<std::ptrdiff_t>(index));
        drawResection();
        emit sightsChanged();
    }
}

void RangeTools::clearSights() {
    sights_.clear();
    drawResection();
    emit sightsChanged();
}

std::optional<nav::Fix> RangeTools::resectionFix() const {
    std::vector<nav::Sighting> lines;
    for (const Sight& s : sights_) {
        const nav::LatLon at{s.landmark.lat, s.landmark.lon};
        const double toward = nav::toTrue(s.bearing, nav::AngleUnit::Degrees, s.ref, at.lat, at.lon);
        lines.push_back(nav::Sighting{at, toward});
    }
    return nav::resection(lines);
}

void RangeTools::drawResection() {
    if (!hooks_.shapes || !hooks_.points) {
        return;
    }
    std::vector<LiveShape> lines;
    std::vector<LivePoint> points;
    const auto fix = resectionFix();
    for (const Sight& s : sights_) {
        const nav::LatLon at{s.landmark.lat, s.landmark.lon};
        const double back = nav::normalize(nav::toTrue(s.bearing, nav::AngleUnit::Degrees, s.ref, at.lat, at.lon) + 180.0);
        const double length = fix ? std::max(200.0, nav::distanceM(at, fix->at) * 1.4) : 5000.0;
        const nav::LatLon end = nav::destination(at, back, length);
        LiveShape line;
        line.parts.push_back({{at.lon, at.lat}, {end.lon, end.lat}});
        line.colour = QStringLiteral("#FFD700");
        lines.push_back(std::move(line));
    }
    if (fix) {
        points.push_back(LivePoint{fix->at.lat, fix->at.lon, QStringLiteral("Resection"), QString(), QStringLiteral("#00FFFF")});
    }
    LiveShapeStyle style;
    style.colour = QStringLiteral("#FFD700");
    style.width = 2.0;
    hooks_.shapes(QString::fromLatin1(kResectionLayer) + QStringLiteral(" Lines"), LiveShapeKind::Line, lines, style);
    hooks_.points(QString::fromLatin1(kResectionLayer), points, 14.0, 12, false);
}

bool RangeTools::handles(const std::string& cotType) const { return cotType == nav::kBullseyeType; }

void RangeTools::received(const QByteArray& bytes) {
    const bool bull = bytes.contains("u-r-b-bullseye");
    const bool del = bytes.contains("t-x-d-d");
    if (!bull && !del) {
        return;
    }
    const auto xml = replay::eventXml(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())),
                                      QDateTime::currentMSecsSinceEpoch());
    if (!xml) {
        return;
    }
    if (del) {
        const std::string uid = replay::deletedUid(*xml);
        if (!uid.empty() && remote_.erase(uid) > 0) {
            drawBullseyes();
            emit bullseyesChanged();
        }
        return;
    }
    auto b = nav::parseBullseye(*xml);
    if (!b || ownBullseye(b->uid)) {
        return;
    }
    const auto known = remote_.find(b->uid);
    if (known != remote_.end()) {
        b->colour = known->second.colour;
    }
    remote_[b->uid] = *b;
    drawBullseyes();
    emit bullseyesChanged();
}

}  // namespace sa::app
