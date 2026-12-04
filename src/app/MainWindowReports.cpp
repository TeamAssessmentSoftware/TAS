#include <QTimer>

#include <memory>

#include "DataSyncPane.h"
#include "DigitalPointer.h"
#include "GisWorkbench.h"
#include "GlobeView.h"
#include "MainWindow.h"
#include "MapInteraction.h"
#include "ReportPanes.h"
#include "Reports.h"
#include "ServerApi.h"
#include "SidePanel.h"
#include "TacticalMarkers.h"
#include "TakLink.h"
#include "TeamPane.h"
#include "sa/geo/CoordParse.h"
#include "sa/geo/Utm.h"

namespace sa::app {
namespace {

constexpr std::int64_t kSelfAgeMs = 120000;

std::optional<std::pair<double, double>> parseCoordinate(const QString& text) {
    if (const auto parsed = geo::parseCoordinate(text.trimmed().toStdString())) {
        return std::make_pair(parsed->lat, parsed->lon);
    }
    return std::nullopt;
}

}  // namespace

void MainWindow::buildPointer() {
    PointerHooks hooks;
    hooks.selfUid = [this] { return teamPane_ != nullptr ? teamPane_->localUid() : QString(); };
    hooks.callsign = [this] { return teamPane_ != nullptr ? teamPane_->callsign() : QString(); };
    hooks.selfPosition = [this] { return gis_->selfPosition(kSelfAgeMs); };
    hooks.arm = [this](const QString& prompt, std::function<void(double, double)> click, std::function<void()> gone,
                       std::function<void()> rightClick) {
        canvas_->setInteraction(std::make_shared<DropInteraction>([click](const map::GeoPoint& at) { click(at.lat, at.lon); }, std::move(gone), prompt,
                                                                std::move(rightClick)));
    };
    hooks.disarm = [this] { canvas_->putToolAway(); };
    hooks.send = [this](const std::string& xml) {
        if (teamPane_ == nullptr) {
            return false;
        }
        teamPane_->sendEvent(xml);
        return true;
    };
    hooks.contactPosition = [this](const QString& uid) -> std::optional<std::pair<double, double>> {
        if (teamPane_ == nullptr) {
            return std::nullopt;
        }
        for (const TeamPerson& p : teamPane_->people()) {
            if (p.uid == uid && p.hasPosition) {
                return std::make_pair(p.lat, p.lon);
            }
        }
        return std::nullopt;
    };
    hooks.show = [this](const std::vector<LivePoint>& points, const std::vector<LiveLine>& lines) {
        gis_->setLiveLines(QString::fromLatin1(DigitalPointer::kLayerName) + QStringLiteral(" Lines"), lines, QColor(Qt::white), 1.6, false);
        gis_->setLivePoints(QString::fromLatin1(DigitalPointer::kLayerName), points, true, 34.0, 12);
    };
    hooks.dropRed = [this](double lat, double lon, const QString& name) { gis_->dropMarker(lat, lon, tactical::Affiliation::Hostile, name); };
    hooks.goTo = [this](double lat, double lon) { canvas_->goTo(lat, lon); };
    hooks.parseCoordinate = parseCoordinate;
    hooks.log = [this](const QString& line) { log(line); };
    hooks.window = this;
    pointer_ = new DigitalPointer(std::move(hooks), this);
}

void MainWindow::buildReports() {
    ReportsHooks hooks;
    hooks.selfUid = [this] { return teamPane_ != nullptr ? teamPane_->localUid() : QString(); };
    hooks.callsign = [this] { return teamPane_ != nullptr ? teamPane_->callsign() : QString(); };
    hooks.selfPosition = [this] { return gis_->selfPosition(kSelfAgeMs); };
    hooks.viewBounds = [this]() -> std::optional<ViewBox> {
        const auto b = gis_->viewBounds();
        if (!b || !b->valid()) {
            return std::nullopt;
        }
        return ViewBox{{b->south, b->west}, {b->north, b->east}};
    };
    hooks.pickPoint = [this](const QString& prompt, std::function<void(double, double)> done) {
        gis_->pickOnMap(prompt, [done](const gis::Coord& c) { done(c.lat, c.lon); });
    };
    hooks.sketch = [this](bool closed, std::function<void(std::vector<LatLon>)> done) {
        gis_->sketch(closed ? DrawKind::Polygon : DrawKind::Line, [done](std::vector<gis::Coord> pts) {
            std::vector<LatLon> out;
            out.reserve(pts.size());
            for (const gis::Coord& c : pts) {
                out.emplace_back(c.lat, c.lon);
            }
            done(std::move(out));
        });
    };
    hooks.parseCoordinate = parseCoordinate;
    hooks.formatLocation = [](double lat, double lon) {
        return QStringLiteral("%1\n%2°, %3°").arg(QString::fromStdString(geo::toMgrs(lat, lon))).arg(lat, 0, 'f', 5).arg(lon, 0, 'f', 5);
    };
    hooks.goTo = [this](double lat, double lon) { canvas_->goTo(lat, lon); };
    hooks.show = [this](const std::vector<LivePoint>& points, const std::vector<LiveLine>& lines) {
        gis_->setLiveLines(QString::fromLatin1(Reports::kLayerName) + QStringLiteral(" Areas"), lines, QColor(Qt::white), 2.0, false);
        gis_->setLivePoints(QString::fromLatin1(Reports::kLayerName), points, true, 26.0, 12);
    };
    hooks.openPane = [this](QWidget* pane) {
        if (reports_ != nullptr && pane == reports_->detailsPane()) {
            openTaskPane(reportDetailsPage_);
        }
    };
    hooks.alert = [this](const QString& title, const QString& text, std::function<void()> action) { alert(title, text, std::move(action)); };
    hooks.notify = [this](const QString& line) { notify(line); };
    hooks.log = [this](const QString& line) { log(line); };
    hooks.api = serverApi_;
    reports_ = new Reports(std::move(hooks), this);
    reportsPage_ = tasks_->addPage(QStringLiteral("Reports"), reports_->listPane(), QStringLiteral("description"));
    reportDetailsPage_ = tasks_->addPage(QStringLiteral("Report Details"), reports_->detailsPane(), QStringLiteral("article"));
    dashboardPage_ = tasks_->addPage(QStringLiteral("Report Dashboard"), reports_->dashboard(), QStringLiteral("dashboard"));
    connect(tasks_, &SidePanel::pageClosed, this, [this](int page) {
        if (page == reportDetailsPage_ && reports_ != nullptr) {
            reports_->detailsPane()->leave();
        }
    });
    if (dataSync_ != nullptr) {
        connect(dataSync_, &DataSyncPane::serverChanged, reports_, &Reports::refresh);
    }
    if (teamPane_ != nullptr) {
        connect(teamPane_, &TeamPane::cotReceived, reports_, [this](const QByteArray& bytes, const QString&) {
            reports_->received(bytes);
            if (pointer_ != nullptr) {
                pointer_->received(bytes);
            }
        });
        connect(teamPane_->link(), &TakLink::opened, reports_, [this] { QTimer::singleShot(1500, reports_, &Reports::refresh); });
    }
}

}  // namespace sa::app
