#include "Alerts.h"

#include <QDateTime>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLayoutItem>
#include <QPushButton>
#include <QSettings>
#include <QTimer>
#include <QVBoxLayout>

#include "CasevacPane.h"
#include "EmergencyPane.h"
#include "Icons.h"
#include "Theme.h"
#include "sa/tak/Proto.h"

namespace sa::app {
namespace {

constexpr int kCheckMs = 2000;
constexpr qint64 kForgetMs = 30LL * 60 * 1000;
constexpr const char* kStoreKey = "alerts/store";

QJsonObject casevacJson(const tak::Casevac& c, const QString& self) {
    const tak::Event e = tak::casevacEvent(c, self.toStdString(), std::string(), 0);
    return QJsonObject{{QStringLiteral("xml"), QString::fromStdString(e.xml())}};
}

std::optional<tak::Event> eventOf(const QByteArray& bytes) {
    const std::string_view view(bytes.constData(), static_cast<std::size_t>(bytes.size()));
    const std::int64_t now = QDateTime::currentMSecsSinceEpoch();
    if (!bytes.isEmpty() && static_cast<unsigned char>(bytes.front()) == 0xbf) {
        if (const auto mesh = tak::parseMesh(view)) {
            return tak::decodeEvent(*mesh, now);
        }
        return std::nullopt;
    }
    const qsizetype at = bytes.indexOf("<event");
    if (at < 0) {
        return std::nullopt;
    }
    return tak::parseEvent(view.substr(static_cast<std::size_t>(at)), now);
}

}  // namespace

Alerts::Alerts(AlertsHooks hooks, QObject* parent) : QObject(parent), hooks_(std::move(hooks)) {
    emergency_ = new EmergencyPane;
    emergency_->send = [this](tak::EmergencyType type, bool cancel) { return sendEmergency(type, cancel); };
    emergency_->goTo = [this](double lat, double lon) {
        if (hooks_.goTo) {
            hooks_.goTo(lat, lon);
        }
    };
    connect(emergency_, &EmergencyPane::activeChanged, this, [this](bool on) {
        refreshEmergencyLayer();
        announceOwnEmergency(on);
        emit emergencyChanged(on, static_cast<int>(emergencies_.size()));
    });

    casevac_ = new CasevacPane;
    casevac_->formatLocation = hooks_.formatLocation;
    casevac_->pickZone = hooks_.pickPoint;
    casevac_->goTo = [this](const tak::Casevac& c) {
        if (hooks_.goTo) {
            hooks_.goTo(c.lat, c.lon);
        }
    };
    casevac_->changed = [this](const tak::Casevac& c) {
        casevacs_[QString::fromStdString(c.uid)] = c;
        refreshCasevacLayer();
        save();
    };
    casevac_->send = [this](const tak::Casevac& c) {
        casevacs_[QString::fromStdString(c.uid)] = c;
        save();
        const tak::Event e = tak::casevacEvent(c, hooks_.selfUid().toStdString(), hooks_.callsign().toStdString(),
                                               QDateTime::currentMSecsSinceEpoch());
        const bool sent = hooks_.send && hooks_.send(e.xml());
        if (sent) {
            sentCasevacs_.insert(QString::fromStdString(c.uid));
            save();
        }
        if (hooks_.notify) {
            hooks_.notify(sent ? QStringLiteral("Sent CASEVAC %1").arg(QString::fromStdString(c.title))
                               : QStringLiteral("CASEVAC %1 saved; nobody is connected to send it to.").arg(QString::fromStdString(c.title)));
        }
        return sent;
    };

    fencesPane_ = new QWidget;
    auto* column = new QVBoxLayout(fencesPane_);
    column->setContentsMargins(8, 8, 8, 8);
    column->setSpacing(4);
    auto* holder = new QWidget;
    fenceRows_ = new QVBoxLayout(holder);
    fenceRows_->setContentsMargins(0, 0, 0, 0);
    fenceRows_->setSpacing(2);
    column->addWidget(holder);
    column->addStretch(1);

    checkTimer_ = new QTimer(this);
    checkTimer_->setInterval(kCheckMs);
    connect(checkTimer_, &QTimer::timeout, this, &Alerts::check);
    checkTimer_->start();
    load();
    rebuildFencesPane();
    QTimer::singleShot(0, this, [this] {
        refreshCasevacLayer();
        refreshFenceLayer();
    });
}

bool Alerts::emergencyActive() const { return emergency_->active(); }

void Alerts::ownPositionChanged() {
    if (emergency_->active()) {
        refreshEmergencyLayer();
    }
}

void Alerts::announceOwnEmergency(bool on) {
    const QString title = on ? QStringLiteral("EMERGENCY: %1").arg(QString::fromLatin1(tak::emergencyLabel(emergency_->type()).data()))
                             : QStringLiteral("Emergency cancelled");
    const QString who = hooks_.callsign ? hooks_.callsign() : QString();
    const auto here = hooks_.selfPosition ? hooks_.selfPosition() : std::nullopt;
    if (here && hooks_.alertAt) {
        hooks_.alertAt(title, who, here->first, here->second);
    } else if (hooks_.alert) {
        hooks_.alert(title, on ? QStringLiteral("Set your location to show this emergency on the map.") : who);
    }
}

bool Alerts::sendEmergency(tak::EmergencyType type, bool cancel) {
    tak::Emergency e;
    e.senderUid = hooks_.selfUid().toStdString();
    e.callsign = hooks_.callsign().toStdString();
    if (e.callsign.empty()) {
        e.callsign = e.senderUid;
    }
    e.type = type;
    e.cancelled = cancel;
    if (const auto here = hooks_.selfPosition ? hooks_.selfPosition() : std::nullopt) {
        e.lat = here->first;
        e.lon = here->second;
    }
    const tak::Event event = tak::emergencyEvent(e, QDateTime::currentMSecsSinceEpoch());
    const bool sent = hooks_.send && hooks_.send(event.xml());
    if (hooks_.log) {
        hooks_.log(cancel ? QStringLiteral("Emergency cancelled") : QStringLiteral("Emergency sent: %1").arg(QString::fromLatin1(tak::emergencyLabel(type).data())));
    }
    return sent;
}

void Alerts::received(const QByteArray& bytes) {
    const auto event = eventOf(bytes);
    if (!event) {
        return;
    }
    const QString self = hooks_.selfUid ? hooks_.selfUid() : QString();
    if (const auto e = tak::emergencyFrom(*event)) {
        if (QString::fromStdString(e->senderUid) != self) {
            onEmergency(*e);
        }
        return;
    }
    if (const auto c = tak::casevacFrom(*event)) {
        onCasevac(*c, false);
        return;
    }
    if (event->type == "t-x-d-d") {
        if (const tak::Node* link = event->detail.child("link")) {
            const QString uid = QString::fromStdString(link->attrOr("uid"));
            if (casevacs_.erase(uid) > 0) {
                refreshCasevacLayer();
                save();
            }
        }
        return;
    }
    if (event->type.rfind("a-", 0) == 0 && event->uid != self.toStdString()) {
        Entry& entry = tracked_[event->uid];
        entry.item.uid = event->uid;
        entry.item.callsign = event->callsign().empty() ? event->uid : event->callsign();
        entry.item.cotType = event->type;
        entry.item.lat = event->point.lat;
        entry.item.lon = event->point.lon;
        entry.item.hae = event->point.hae;
        entry.item.takUser = event->detail.child("takv") != nullptr || !event->endpoint().empty();
        entry.seenMs = QDateTime::currentMSecsSinceEpoch();
    }
}

void Alerts::onEmergency(const tak::Emergency& e) {
    const bool known = emergencies_.count(e.uid) > 0;
    if (e.cancelled) {
        emergencies_.erase(e.uid);
    } else {
        emergencies_[e.uid] = e;
    }
    emergency_->received(e);
    refreshEmergencyLayer();
    emit emergencyChanged(emergency_->active(), static_cast<int>(emergencies_.size()));
    const QString who = QString::fromStdString(e.callsign);
    if (e.cancelled) {
        if (known && hooks_.alertAt) {
            hooks_.alertAt(QStringLiteral("Emergency cancelled"), who, e.lat, e.lon);
        }
        return;
    }
    if (!known && hooks_.alertAt) {
        hooks_.alertAt(QStringLiteral("EMERGENCY: %1").arg(QString::fromLatin1(tak::emergencyLabel(e.type).data())), who, e.lat, e.lon);
    }
}

void Alerts::onCasevac(const tak::Casevac& c, bool mine) {
    const QString uid = QString::fromStdString(c.uid);
    const bool fresh = casevacs_.count(uid) == 0;
    casevacs_[uid] = c;
    refreshCasevacLayer();
    save();
    if (casevac_->uid() == uid && !mine) {
        casevac_->edit(c, false);
    }
    if (fresh && !mine && hooks_.alertAt) {
        hooks_.alertAt(QStringLiteral("CASEVAC %1").arg(QString::fromStdString(c.title)), QString::fromStdString(tak::casevacSummary(c)), c.lat, c.lon);
    }
}

void Alerts::newCasevac(double lat, double lon) {
    tak::Casevac c;
    c.uid = tak::newUid();
    const QDateTime now = QDateTime::currentDateTime();
    c.title = tak::casevacTitle(static_cast<std::int64_t>(now.time().msecsSinceStartOfDay()), now.date().day());
    c.lat = lat;
    c.lon = lon;
    c.callsignLine = hooks_.callsign ? hooks_.callsign().toStdString() : std::string();
    casevacs_[QString::fromStdString(c.uid)] = c;
    refreshCasevacLayer();
    save();
    casevac_->edit(c, true);
    if (hooks_.openPane) {
        hooks_.openPane(casevac_);
    }
    if (hooks_.log) {
        hooks_.log(QStringLiteral("CASEVAC %1 placed").arg(QString::fromStdString(c.title)));
    }
}

void Alerts::openCasevac(const QString& uid) {
    const auto it = casevacs_.find(uid);
    if (it == casevacs_.end()) {
        return;
    }
    casevac_->edit(it->second, true);
    if (hooks_.openPane) {
        hooks_.openPane(casevac_);
    }
}

bool Alerts::removeCasevac(const QString& uid) {
    if (casevacs_.erase(uid) == 0) {
        return false;
    }
    if (sentCasevacs_.erase(uid) == 0) {
        refreshCasevacLayer();
        save();
        return true;
    }
    tak::Event del = tak::makeEvent(tak::newUid(), "t-x-d-d", "h-g-i-g-o", QDateTime::currentMSecsSinceEpoch(), 20000);
    del.detail.addNew("link", {{"uid", uid.toStdString()}, {"relation", "none"}, {"type", "b-r-f-h-c"}});
    del.detail.addNew("__forcedelete");
    if (hooks_.send) {
        hooks_.send(del.xml());
    }
    refreshCasevacLayer();
    save();
    return true;
}

std::optional<tak::Casevac> Alerts::casevacAt(const QString& uid) const {
    const auto it = casevacs_.find(uid);
    if (it == casevacs_.end()) {
        return std::nullopt;
    }
    return it->second;
}

std::vector<tak::Casevac> Alerts::casevacs() const {
    std::vector<tak::Casevac> out;
    for (const auto& [uid, c] : casevacs_) {
        out.push_back(c);
    }
    return out;
}

void Alerts::refreshCasevacLayer() {
    if (!hooks_.showPoints) {
        return;
    }
    std::vector<LivePoint> points;
    for (const auto& [uid, c] : casevacs_) {
        LivePoint p;
        p.lat = c.lat;
        p.lon = c.lon;
        p.name = QString::fromStdString(c.title);
        p.description = QString::fromStdString(tak::casevacSummary(c));
        p.colour = QStringLiteral("#ffffff");
        p.icon = QStringLiteral("casevac");
        points.push_back(p);
    }
    hooks_.showPoints(QString::fromLatin1(kCasevacLayer), points);
}

void Alerts::refreshEmergencyLayer() {
    if (!hooks_.showPoints) {
        return;
    }
    std::vector<LivePoint> points;
    for (const auto& [uid, e] : emergencies_) {
        LivePoint p;
        p.lat = e.lat;
        p.lon = e.lon;
        p.name = QStringLiteral("%1-Alert").arg(QString::fromStdString(e.callsign));
        p.description = QString::fromLatin1(tak::emergencyLabel(e.type).data());
        p.colour = QStringLiteral("#ff2d2d");
        p.icon = QStringLiteral("emergency");
        points.push_back(p);
    }
    if (emergency_->active()) {
        if (const auto here = hooks_.selfPosition ? hooks_.selfPosition() : std::nullopt) {
            LivePoint p;
            p.lat = here->first;
            p.lon = here->second;
            p.name = QStringLiteral("%1-Alert").arg(hooks_.callsign ? hooks_.callsign() : QString());
            p.description = QString::fromLatin1(tak::emergencyLabel(emergency_->type()).data());
            p.colour = QStringLiteral("#ff2d2d");
            p.icon = QStringLiteral("emergency");
            points.push_back(p);
        }
    }
    hooks_.showPoints(QString::fromLatin1(kEmergencyLayer), points);
    if (hooks_.pulse) {
        std::vector<std::pair<double, double>> places;
        for (const LivePoint& p : points) {
            places.emplace_back(p.lat, p.lon);
        }
        hooks_.pulse(places);
    }
}

std::optional<tak::Geofence> Alerts::fence(const QString& key) const {
    const auto it = fences_.find(key);
    if (it == fences_.end()) {
        return std::nullopt;
    }
    return it->second.fence;
}

void Alerts::setFence(const QString& key, const QString& syncId, tak::Geofence f, bool share) {
    f.shapeUid = key.toStdString();
    fences_[key] = FenceRecord{syncId, f};
    watch_.forget(f.shapeUid);
    save();
    refreshFenceLayer();
    rebuildFencesPane();
    emit fencesChanged();
    if (hooks_.log) {
        hooks_.log(QStringLiteral("Geo Fence %1: %2 of %3, %4")
                       .arg(QString::fromStdString(f.name), QString::fromLatin1(tak::triggerLabel(f.trigger).data()),
                            QString::fromLatin1(tak::monitorLabel(f.monitor).data()),
                            f.enabled ? QStringLiteral("tracking") : QStringLiteral("paused")));
    }
    if (share && hooks_.shareShapes) {
        hooks_.shareShapes();
    }
}

void Alerts::removeFence(const QString& key) {
    if (fences_.erase(key) == 0) {
        return;
    }
    watch_.forget(key.toStdString());
    save();
    refreshFenceLayer();
    rebuildFencesPane();
    emit fencesChanged();
}

std::string Alerts::fenceDetail(const std::string& syncId) const {
    for (const auto& [key, record] : fences_) {
        if (!record.syncId.isEmpty() && record.syncId.toStdString() == syncId) {
            return tak::geofenceNode(record.fence).xml();
        }
    }
    return {};
}

int Alerts::tracking(const QString& key) const { return static_cast<int>(watch_.tracking(key.toStdString())); }

void Alerts::refreshFenceLayer() {
    if (!hooks_.showShapes) {
        return;
    }
    std::vector<LiveShape> shapes;
    for (const auto& [key, record] : fences_) {
        if (record.fence.ring.size() < 3 || !record.fence.enabled) {
            continue;
        }
        LiveShape s;
        std::vector<std::pair<double, double>> ring;
        for (const auto& [lat, lon] : record.fence.ring) {
            ring.emplace_back(lon, lat);
        }
        ring.push_back(ring.front());
        s.parts.push_back(std::move(ring));
        s.colour = QStringLiteral("#ff2d2d");
        shapes.push_back(std::move(s));
    }
    LiveShapeStyle style;
    style.colour = QStringLiteral("#ff2d2d");
    style.width = 7.0;
    style.fillOpacity = 0.0;
    hooks_.showShapes(QString::fromLatin1(kFenceLayer), LiveShapeKind::Line, shapes, style);
}

void Alerts::rebuildFencesPane() {
    while (QLayoutItem* item = fenceRows_->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->deleteLater();
        }
        delete item;
    }
    if (fences_.empty()) {
        auto* none = new QLabel(QStringLiteral("No Geo Fences found. Enable via shape radial menu"));
        none->setWordWrap(true);
        none->setProperty("role", "hint");
        fenceRows_->addWidget(none);
        return;
    }
    for (const auto& [key, record] : fences_) {
        const tak::Geofence& f = record.fence;
        auto* row = new QWidget;
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(0, 4, 0, 4);
        line->setSpacing(8);
        auto* glyph = new QLabel;
        glyph->setPixmap(icons::pixmap(QStringLiteral("fence"), 26, f.enabled ? theme::kDanger : theme::kTextDisabled));
        auto* text = new QLabel(QStringLiteral("%1\n%2 · %3 · tracking %4")
                                    .arg(QString::fromStdString(f.name), QString::fromLatin1(tak::triggerLabel(f.trigger).data()),
                                         QString::fromLatin1(tak::monitorLabel(f.monitor).data()))
                                    .arg(tracking(key)));
        text->setFont(theme::ui(12));
        auto* go = new QPushButton(icons::icon(QStringLiteral("center_focus_strong")), QString());
        go->setToolTip(QStringLiteral("Centre the map on the fence"));
        auto* stop = new QPushButton(icons::icon(QStringLiteral("delete"), theme::kDanger, theme::kDanger, theme::kDanger), QString());
        stop->setToolTip(QStringLiteral("Stop monitoring and remove the fence"));
        line->addWidget(glyph);
        line->addWidget(text, 1);
        line->addWidget(go);
        line->addWidget(stop);
        double lat = 0.0;
        double lon = 0.0;
        for (const auto& [a, b] : f.ring) {
            lat += a / static_cast<double>(f.ring.size());
            lon += b / static_cast<double>(f.ring.size());
        }
        connect(go, &QPushButton::clicked, this, [this, lat, lon] {
            if (hooks_.goTo) {
                hooks_.goTo(lat, lon);
            }
        });
        const QString k = key;
        connect(stop, &QPushButton::clicked, this, [this, k] { removeFence(k); });
        fenceRows_->addWidget(row);
    }
}

void Alerts::check() {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    for (auto it = tracked_.begin(); it != tracked_.end();) {
        if (now - it->second.seenMs > kForgetMs) {
            watch_.forgetItem(it->first);
            it = tracked_.erase(it);
        } else {
            ++it;
        }
    }
    if (fences_.empty()) {
        checkedOnce_ = true;
        return;
    }
    std::vector<tak::Tracked> items;
    for (const auto& [uid, entry] : tracked_) {
        items.push_back(entry.item);
    }
    if (hooks_.localItems) {
        for (const tak::Tracked& t : hooks_.localItems()) {
            items.push_back(t);
        }
    }
    if (const auto here = hooks_.selfPosition ? hooks_.selfPosition() : std::nullopt) {
        tak::Tracked me;
        me.uid = hooks_.selfUid().toStdString();
        me.callsign = hooks_.callsign().toStdString();
        me.cotType = "a-f-G-U-C";
        me.lat = here->first;
        me.lon = here->second;
        me.takUser = true;
        items.push_back(me);
    }
    bool moved = false;
    for (auto& [key, record] : fences_) {
        auto ring = hooks_.shapeRing ? hooks_.shapeRing(key) : std::vector<std::pair<double, double>>{};
        if (ring.size() >= 3 && ring != record.fence.ring) {
            record.fence.ring = std::move(ring);
            moved = true;
        }
    }
    if (moved) {
        save();
        refreshFenceLayer();
    }
    bool countsChanged = false;
    for (const auto& [key, record] : fences_) {
        if (!record.fence.enabled || record.fence.ring.size() < 3) {
            continue;
        }
        const std::size_t before = watch_.tracking(record.fence.shapeUid);
        for (const tak::Tracked& item : items) {
            if (!tak::monitors(record.fence, item)) {
                continue;
            }
            const tak::Crossing crossing = watch_.update(record.fence, item, !checkedOnce_);
            if (crossing != tak::Crossing::None) {
                breach(record, item, crossing);
            }
        }
        countsChanged = countsChanged || before != watch_.tracking(record.fence.shapeUid);
    }
    // Whatever is inside when the app starts raises no alert.
    checkedOnce_ = true;
    if (countsChanged) {
        rebuildFencesPane();
    }
}

void Alerts::breach(const FenceRecord& record, const tak::Tracked& item, tak::Crossing crossing) {
    const QString what = crossing == tak::Crossing::Entered ? QStringLiteral("entered") : QStringLiteral("exited");
    const QString text = QStringLiteral("%1 %2 %3 at %4")
                             .arg(QString::fromStdString(item.callsign), what, QString::fromStdString(record.fence.name),
                                  QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")));
    if (hooks_.alertAt) {
        hooks_.alertAt(QStringLiteral("Geo Fence Breached"), text, item.lat, item.lon);
    }
    if (hooks_.log) {
        hooks_.log(QStringLiteral("Geo Fence Breached: %1").arg(text));
    }
}

void Alerts::load() {
    const QJsonObject root = QJsonDocument::fromJson(QSettings().value(QString::fromLatin1(kStoreKey)).toByteArray()).object();
    const std::int64_t now = QDateTime::currentMSecsSinceEpoch();
    for (const QJsonValue& v : root.value(QStringLiteral("casevac")).toArray()) {
        const QString xml = v.toObject().value(QStringLiteral("xml")).toString();
        if (const auto e = tak::parseEvent(xml.toStdString(), now)) {
            if (const auto c = tak::casevacFrom(*e)) {
                casevacs_[QString::fromStdString(c->uid)] = *c;
                if (v.toObject().value(QStringLiteral("sent")).toBool()) {
                    sentCasevacs_.insert(QString::fromStdString(c->uid));
                }
            }
        }
    }
    for (const QJsonValue& v : root.value(QStringLiteral("fences")).toArray()) {
        const QJsonObject o = v.toObject();
        tak::Geofence f;
        f.shapeUid = o.value(QStringLiteral("key")).toString().toStdString();
        f.name = o.value(QStringLiteral("name")).toString().toStdString();
        f.enabled = o.value(QStringLiteral("enabled")).toBool(true);
        f.trigger = static_cast<tak::FenceTrigger>(o.value(QStringLiteral("trigger")).toInt());
        f.monitor = static_cast<tak::FenceMonitor>(o.value(QStringLiteral("monitor")).toInt(static_cast<int>(tak::FenceMonitor::All)));
        f.elevationMonitored = o.value(QStringLiteral("elevation")).toBool();
        f.minElevationM = o.value(QStringLiteral("min")).toDouble();
        f.maxElevationM = o.value(QStringLiteral("max")).toDouble();
        for (const QJsonValue& p : o.value(QStringLiteral("ring")).toArray()) {
            const QJsonArray a = p.toArray();
            f.ring.emplace_back(a.at(0).toDouble(), a.at(1).toDouble());
        }
        fences_[QString::fromStdString(f.shapeUid)] = FenceRecord{o.value(QStringLiteral("sync")).toString(), f};
    }
}

void Alerts::save() const {
    QJsonArray casevacs;
    const QString self = hooks_.selfUid ? hooks_.selfUid() : QString();
    for (const auto& [uid, c] : casevacs_) {
        QJsonObject o = casevacJson(c, self);
        o.insert(QStringLiteral("sent"), sentCasevacs_.count(uid) > 0);
        casevacs.append(o);
    }
    QJsonArray fences;
    for (const auto& [key, record] : fences_) {
        const tak::Geofence& f = record.fence;
        QJsonArray ring;
        for (const auto& [lat, lon] : f.ring) {
            ring.append(QJsonArray{lat, lon});
        }
        fences.append(QJsonObject{{QStringLiteral("key"), key},
                                  {QStringLiteral("sync"), record.syncId},
                                  {QStringLiteral("name"), QString::fromStdString(f.name)},
                                  {QStringLiteral("enabled"), f.enabled},
                                  {QStringLiteral("trigger"), static_cast<int>(f.trigger)},
                                  {QStringLiteral("monitor"), static_cast<int>(f.monitor)},
                                  {QStringLiteral("elevation"), f.elevationMonitored},
                                  {QStringLiteral("min"), f.minElevationM},
                                  {QStringLiteral("max"), f.maxElevationM},
                                  {QStringLiteral("ring"), ring}});
    }
    QSettings().setValue(QString::fromLatin1(kStoreKey),
                         QJsonDocument(QJsonObject{{QStringLiteral("casevac"), casevacs}, {QStringLiteral("fences"), fences}})
                             .toJson(QJsonDocument::Compact));
}

}  // namespace sa::app
