#include "Reports.h"
#include "Product.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QStandardPaths>
#include <QUuid>

#include <algorithm>
#include <set>

#include "ReportPanes.h"
#include "ServerApi.h"
#include "sa/tak/Event.h"

namespace sa::app {
namespace {

QString qs(const std::string& s) { return QString::fromStdString(s); }

QJsonObject summaryJson(const reports::Report& r) {
    return QJsonObject{{QStringLiteral("id"), qs(r.id)},
                       {QStringLiteral("title"), qs(r.title)},
                       {QStringLiteral("type"), qs(r.type)},
                       {QStringLiteral("userCallsign"), qs(r.userCallsign)},
                       {QStringLiteral("location"), qs(r.location)},
                       {QStringLiteral("eventScale"), qs(r.eventScale)},
                       {QStringLiteral("status"), qs(r.status)},
                       {QStringLiteral("importance"), qs(r.importance)},
                       {QStringLiteral("dateTime"), qs(r.dateTime)},
                       {QStringLiteral("dateTimeDescription"), qs(r.dateTimeDescription)},
                       {QStringLiteral("userDescription"), qs(r.userDescription)},
                       {QStringLiteral("locationDescription"), qs(r.locationDescription)},
                       {QStringLiteral("scaleDescription"), qs(r.scaleDescription)}};
}

reports::Report summaryFrom(const QJsonObject& o) {
    const auto text = [&o](const char* key) { return o.value(QLatin1String(key)).toString().toStdString(); };
    reports::Report r;
    r.id = text("id");
    r.title = text("title");
    r.type = text("type");
    r.userCallsign = text("userCallsign");
    r.location = text("location");
    r.eventScale = text("eventScale");
    r.status = text("status");
    r.importance = text("importance");
    r.dateTime = text("dateTime");
    r.dateTimeDescription = text("dateTimeDescription");
    r.userDescription = text("userDescription");
    r.locationDescription = text("locationDescription");
    r.scaleDescription = text("scaleDescription");
    return r;
}

bool sameSummary(const reports::Report& a, const reports::Report& b) {
    return a.title == b.title && a.type == b.type && a.location == b.location && a.eventScale == b.eventScale && a.status == b.status &&
           a.importance == b.importance && a.dateTime == b.dateTime && a.dateTimeDescription == b.dateTimeDescription &&
           a.userDescription == b.userDescription && a.locationDescription == b.locationDescription;
}

QString colourFor(const std::string& importance) {
    if (importance == "Immediate") {
        return QStringLiteral("#FF2D2D");
    }
    if (importance == "Priority") {
        return QStringLiteral("#F2C811");
    }
    return QStringLiteral("#FFFFFF");
}

}  // namespace

Reports::Reports(ReportsHooks hooks, QObject* parent) : QObject(parent), hooks_(std::move(hooks)) {
    folder_ = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/Reports");
    QDir().mkpath(folder_);
    loadTemplates();
    load();
    list_ = new ReportsPane(this);
    details_ = new ReportDetailsPane(this);
    dashboard_ = new ReportDashboard(this);
    connect(this, &Reports::changed, list_, &ReportsPane::rebuild);
    connect(this, &Reports::changed, dashboard_, &ReportDashboard::refresh);
    connect(this, &Reports::changed, details_, &ReportDetailsPane::refreshButtons);
    connect(this, &Reports::changed, this, &Reports::refreshMap);
    refreshTimer_.setInterval(kRefreshMs);
    connect(&refreshTimer_, &QTimer::timeout, this, &Reports::refresh);
    refreshTimer_.start();
    soonTimer_.setSingleShot(true);
    soonTimer_.setInterval(1500);
    connect(&soonTimer_, &QTimer::timeout, this, &Reports::refresh);
    QTimer::singleShot(0, this, [this] {
        refreshMap();
        list_->rebuild();
        dashboard_->refresh();
    });
}

void Reports::loadTemplates() {
    QFile own(folder_ + QStringLiteral("/ReportTemplates.xml"));
    QFile builtIn(QStringLiteral(":/data/report-templates.xml"));
    for (QFile* f : {&own, &builtIn}) {
        if (f->exists() && f->open(QIODevice::ReadOnly)) {
            templates_ = reports::parseTemplates(f->readAll().toStdString());
            if (!templates_.empty()) {
                if (f == &own && hooks_.log) {
                    hooks_.log(QStringLiteral("Report templates loaded from %1").arg(own.fileName()));
                }
                return;
            }
        }
    }
}

void Reports::load() {
    QFile f(folder_ + QStringLiteral("/index.json"));
    if (!f.open(QIODevice::ReadOnly)) {
        return;
    }
    for (const QJsonValue& v : QJsonDocument::fromJson(f.readAll()).array()) {
        const QJsonObject o = v.toObject();
        Entry e;
        e.report = summaryFrom(o.value(QStringLiteral("summary")).toObject());
        if (e.report.id.empty()) {
            continue;
        }
        e.draft = o.value(QStringLiteral("draft")).toBool();
        e.published = o.value(QStringLiteral("published")).toBool();
        e.local = o.value(QStringLiteral("local")).toBool();
        QFile zip(folder_ + QLatin1Char('/') + qs(e.report.id) + QStringLiteral(".zip"));
        if (zip.open(QIODevice::ReadOnly)) {
            std::vector<reports::Attachment> files;
            if (auto full = reports::reportFromZip(zip.readAll().toStdString(), &files)) {
                e.report = std::move(*full);
                e.attachments = std::move(files);
                e.full = true;
            }
        }
        entries_[e.report.id] = std::move(e);
    }
}

void Reports::saveIndex() const {
    QJsonArray list;
    for (const auto& [id, e] : entries_) {
        list.append(QJsonObject{{QStringLiteral("summary"), summaryJson(e.report)},
                                {QStringLiteral("draft"), e.draft},
                                {QStringLiteral("published"), e.published},
                                {QStringLiteral("local"), e.local}});
    }
    QSaveFile f(folder_ + QStringLiteral("/index.json"));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(list).toJson(QJsonDocument::Compact));
        f.commit();
    }
}

void Reports::saveEntry(const Entry& e) const {
    if (!e.full) {
        return;
    }
    QSaveFile f(folder_ + QLatin1Char('/') + qs(e.report.id) + QStringLiteral(".zip"));
    if (f.open(QIODevice::WriteOnly)) {
        const std::string zip = reports::reportZip(e.report, e.attachments, e.report.id);
        f.write(zip.data(), static_cast<qint64>(zip.size()));
        f.commit();
    }
}

void Reports::dropFile(const std::string& id) const { QFile::remove(folder_ + QLatin1Char('/') + qs(id) + QStringLiteral(".zip")); }

QString Reports::callsign() const {
    const QString c = hooks_.callsign ? hooks_.callsign() : QString();
    return c.isEmpty() ? QStringLiteral(SA_PRODUCT_SHORT) : c;
}

bool Reports::online() const { return hooks_.api != nullptr && hooks_.api->configured(); }

QStringList Reports::types() const {
    QStringList out;
    for (const reports::Template& t : templates_) {
        out << qs(t.type);
    }
    for (const auto& [id, e] : entries_) {
        if (!e.report.type.empty() && !out.contains(qs(e.report.type))) {
            out << qs(e.report.type);
        }
    }
    std::sort(out.begin(), out.end(), [](const QString& a, const QString& b) { return a.compare(b, Qt::CaseInsensitive) < 0; });
    return out;
}

QStringList Reports::callsigns() const {
    QStringList out;
    for (const auto& [id, e] : entries_) {
        if (!e.report.userCallsign.empty() && !out.contains(qs(e.report.userCallsign))) {
            out << qs(e.report.userCallsign);
        }
    }
    std::sort(out.begin(), out.end(), [](const QString& a, const QString& b) { return a.compare(b, Qt::CaseInsensitive) < 0; });
    return out;
}

std::vector<reports::Report> Reports::all() const {
    std::vector<reports::Report> out;
    out.reserve(entries_.size());
    for (const auto& [id, e] : entries_) {
        out.push_back(e.report);
    }
    return out;
}

const Reports::Entry* Reports::entry(const QString& id) const {
    const auto it = entries_.find(id.toStdString());
    return it == entries_.end() ? nullptr : &it->second;
}

void Reports::refresh() {
    if (!online() || fetching_) {
        return;
    }
    fetching_ = true;
    hooks_.api->setClientUid(hooks_.selfUid ? hooks_.selfUid() : QString());
    hooks_.api->reports([this](bool ok, const std::vector<reports::Report>& list, const QString& error) {
        fetching_ = false;
        if (!ok) {
            if (hooks_.log) {
                hooks_.log(QStringLiteral("Unable to get reports from the server: %1").arg(error));
            }
            return;
        }
        const QString me = callsign();
        std::set<std::string> seen;
        bool any = false;
        for (const reports::Report& s : list) {
            seen.insert(s.id);
            auto it = entries_.find(s.id);
            if (it == entries_.end()) {
                Entry e;
                e.report = s;
                e.published = true;
                entries_[s.id] = e;
                any = true;
                if (listed_ && qs(s.userCallsign) != me && hooks_.alert) {
                    const QString id = qs(s.id);
                    hooks_.alert(QStringLiteral("New Report"),
                                 QStringLiteral("New report submitted by %1").arg(s.userCallsign.empty() ? QStringLiteral("someone") : qs(s.userCallsign)),
                                 [this, id] { open(id); });
                }
                continue;
            }
            Entry& e = it->second;
            e.published = true;
            if (e.draft || sameSummary(e.report, s)) {
                continue;
            }
            e.report.title = s.title;
            e.report.type = s.type;
            e.report.location = s.location;
            e.report.eventScale = s.eventScale;
            e.report.status = s.status;
            e.report.importance = s.importance;
            e.report.dateTime = s.dateTime;
            e.report.dateTimeDescription = s.dateTimeDescription;
            e.report.userDescription = s.userDescription;
            e.report.locationDescription = s.locationDescription;
            e.full = false;
            dropFile(s.id);
            any = true;
            if (listed_ && qs(s.userCallsign) != me && hooks_.alert) {
                const QString id = qs(s.id);
                hooks_.alert(QStringLiteral("Report Updated"), QStringLiteral("Report %1 was recently updated").arg(qs(s.title)),
                             [this, id] { open(id); });
            }
        }
        for (auto it = entries_.begin(); it != entries_.end();) {
            if (it->second.published && !it->second.draft && seen.count(it->first) == 0) {
                dropFile(it->first);
                it = entries_.erase(it);
                any = true;
            } else {
                ++it;
            }
        }
        listed_ = true;
        if (any) {
            saveIndex();
            emit changed();
        }
    });
}

void Reports::create(const QString& type) {
    const auto t = std::find_if(templates_.begin(), templates_.end(), [&type](const reports::Template& x) { return qs(x.type) == type; });
    reports::Template tmpl;
    tmpl.type = type.toStdString();
    if (t != templates_.end()) {
        tmpl = *t;
    }
    Entry e;
    e.report = reports::fromTemplate(tmpl, QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString(), callsign().toStdString(),
                                     QDateTime::currentMSecsSinceEpoch());
    e.full = true;
    e.draft = true;
    e.local = true;
    const QString id = qs(e.report.id);
    saveEntry(e);
    entries_[e.report.id] = std::move(e);
    saveIndex();
    emit changed();
    open(id);
}

void Reports::open(const QString& id) {
    auto it = entries_.find(id.toStdString());
    if (it == entries_.end()) {
        return;
    }
    details_->showReport(id);
    if (hooks_.openPane) {
        hooks_.openPane(details_);
    }
    if (it->second.draft || !it->second.published || !online()) {
        return;
    }
    const bool had = it->second.full;
    hooks_.api->setClientUid(hooks_.selfUid ? hooks_.selfUid() : QString());
    hooks_.api->report(id, [this, id, had](bool ok, const QByteArray& zip, const QString& error) {
        auto it2 = entries_.find(id.toStdString());
        if (it2 == entries_.end()) {
            return;
        }
        std::vector<reports::Attachment> files;
        auto full = ok ? reports::reportFromZip(zip.toStdString(), &files) : std::nullopt;
        if (!full) {
            if (!had && hooks_.notify) {
                hooks_.notify(QStringLiteral("Unable to retrieve report from server%1").arg(error.isEmpty() ? QString() : QStringLiteral(": ") + error));
            }
            emit fetched(id);
            return;
        }
        Entry& e = it2->second;
        if (e.draft) {
            return;
        }
        full->id = id.toStdString();
        const bool same = e.full && reports::reportXml(e.report) == reports::reportXml(*full) && e.attachments.size() == files.size() &&
                          std::equal(e.attachments.begin(), e.attachments.end(), files.begin(),
                                     [](const reports::Attachment& a, const reports::Attachment& b) { return a.name == b.name && a.data == b.data; });
        if (same) {
            return;
        }
        e.report = std::move(*full);
        e.attachments = std::move(files);
        e.full = true;
        saveEntry(e);
        saveIndex();
        emit fetched(id);
        emit changed();
    });
}

void Reports::update(const reports::Report& report, const std::vector<reports::Attachment>& attachments) {
    auto it = entries_.find(report.id);
    if (it == entries_.end()) {
        return;
    }
    Entry& e = it->second;
    e.report = report;
    e.attachments = attachments;
    e.full = true;
    e.draft = true;
    saveEntry(e);
    saveIndex();
    emit changed();
}

void Reports::publish(const QString& id) {
    auto it = entries_.find(id.toStdString());
    if (it == entries_.end() || !online()) {
        if (hooks_.notify) {
            hooks_.notify(QStringLiteral("Connect to a TAK server to publish reports"));
        }
        return;
    }
    const std::string zip = reports::reportZip(it->second.report, it->second.attachments, QUuid::createUuid().toString(QUuid::WithoutBraces).toStdString());
    if (zip.size() > (60u << 20)) {
        if (hooks_.notify) {
            hooks_.notify(QStringLiteral("The report and its attachments are over 60 MB, too large to publish"));
        }
        return;
    }
    hooks_.api->setClientUid(hooks_.selfUid ? hooks_.selfUid() : QString());
    if (hooks_.notify) {
        hooks_.notify(QStringLiteral("Publishing Report"));
    }
    hooks_.api->publishReport(QByteArray(zip.data(), static_cast<qsizetype>(zip.size())), [this, id](bool ok, const QString& result) {
        auto it2 = entries_.find(id.toStdString());
        if (!ok) {
            if (hooks_.notify) {
                hooks_.notify(QStringLiteral("Unable to save report to the server: %1").arg(result));
            }
            if (hooks_.log) {
                hooks_.log(QStringLiteral("Unable to save report %1 to the server: %2").arg(id, result));
            }
            return;
        }
        if (it2 != entries_.end()) {
            it2->second.draft = false;
            it2->second.published = true;
            saveIndex();
            if (hooks_.notify) {
                hooks_.notify(QStringLiteral("Report %1 published").arg(qs(it2->second.report.title)));
            }
            if (hooks_.log) {
                hooks_.log(QStringLiteral("Published report %1").arg(qs(it2->second.report.title)));
            }
        }
        emit changed();
    });
}

void Reports::remove(const QString& id) {
    auto it = entries_.find(id.toStdString());
    if (it == entries_.end()) {
        return;
    }
    const auto drop = [this, id] {
        auto it2 = entries_.find(id.toStdString());
        if (it2 == entries_.end()) {
            return;
        }
        if (hooks_.log) {
            hooks_.log(QStringLiteral("Deleted report %1").arg(qs(it2->second.report.title)));
        }
        dropFile(it2->first);
        entries_.erase(it2);
        saveIndex();
        emit changed();
    };
    if (!it->second.published || !online()) {
        if (it->second.published && hooks_.notify) {
            hooks_.notify(QStringLiteral("Removed here only; connect to the TAK server to delete it there too"));
        }
        drop();
        return;
    }
    hooks_.api->setClientUid(hooks_.selfUid ? hooks_.selfUid() : QString());
    hooks_.api->deleteReport(id, [this, drop](bool ok, const QString& error) {
        if (!ok) {
            if (hooks_.notify) {
                hooks_.notify(QStringLiteral("Unable to delete report from server: %1").arg(error));
            }
            return;
        }
        drop();
    });
}

void Reports::received(const QByteArray& bytes) {
    if (!bytes.contains("t-x-m-c") || !bytes.contains("citrap") || !online()) {
        return;
    }
    soonTimer_.start();
}

QString Reports::idAt(std::size_t index) const { return index < mapIds_.size() ? qs(mapIds_[index]) : QString(); }

void Reports::refreshMap() {
    if (!hooks_.show) {
        return;
    }
    std::vector<LivePoint> points;
    std::vector<LiveLine> lines;
    mapIds_.clear();
    for (const auto& [id, e] : entries_) {
        const reports::Geometry g = reports::parseWkt(e.report.location);
        const auto at = reports::anchor(g);
        if (!at) {
            continue;
        }
        points.push_back(LivePoint{at->first, at->second, qs(e.report.title),
                                   QStringLiteral("%1 · %2").arg(qs(e.report.type), qs(e.report.userCallsign)), colourFor(e.report.importance),
                                   QStringLiteral("report:") + colourFor(e.report.importance)});
        mapIds_.push_back(id);
        if (g.shape != reports::Geometry::Shape::Point && g.points.size() >= 2) {
            LiveLine line;
            line.name = qs(e.report.title);
            std::vector<std::pair<double, double>> part;
            for (const auto& [lat, lon] : g.points) {
                part.emplace_back(lon, lat);
            }
            if (g.shape == reports::Geometry::Shape::Polygon) {
                part.push_back(part.front());
            }
            line.parts.push_back(std::move(part));
            lines.push_back(std::move(line));
        }
    }
    hooks_.show(points, lines);
}

}  // namespace sa::app
