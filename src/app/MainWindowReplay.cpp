#include <QAction>
#include <QDateTime>
#include <QFileDialog>
#include <QFileInfo>
#include <QTabWidget>
#include <QTimer>

#include <cmath>
#include <map>
#include <string>

#include "GisDocument.h"
#include "GisWorkbench.h"
#include "GlobeView.h"
#include "MainWindow.h"
#include "MapItems.h"
#include "ReplayPanes.h"
#include "ServerApi.h"
#include "SidePanel.h"
#include "TakLink.h"
#include "TakReplay.h"
#include "TeamPane.h"
#include "sa/cot/Cot.h"

namespace sa::app {
namespace {

constexpr int kLocalDebounceMs = 400;

double spanMetres(double south, double west, double north, double east) {
    constexpr double kRad = 3.14159265358979323846 / 180.0;
    const double dLat = (north - south) * 111320.0;
    const double dLon = (east - west) * 111320.0 * std::cos((north + south) / 2.0 * kRad);
    return std::sqrt(dLat * dLat + dLon * dLon);
}

}  // namespace

void MainWindow::buildReplay() {
    if (replay_ != nullptr) {
        return;
    }
    ReplayHooks hooks;
    hooks.selfUid = [this] { return teamPane_ != nullptr ? teamPane_->localUid() : QString(); };
    hooks.callsign = [this] { return teamPane_ != nullptr ? teamPane_->callsign() : QString(); };
    hooks.viewBounds = [this]() -> std::optional<std::pair<ReplayPoint, ReplayPoint>> {
        const auto b = gis_->viewBounds();
        if (!b || !b->valid()) {
            return std::nullopt;
        }
        return std::make_pair(ReplayPoint{b->south, b->west}, ReplayPoint{b->north, b->east});
    };
    hooks.sketch = [this](bool rectangle, std::function<void(std::vector<ReplayPoint>)> done) {
        gis_->sketch(rectangle ? DrawKind::Rectangle : DrawKind::Polygon, [done](std::vector<gis::Coord> pts) {
            std::vector<ReplayPoint> out;
            out.reserve(pts.size());
            for (const gis::Coord& c : pts) {
                out.emplace_back(c.lat, c.lon);
            }
            if (out.size() >= 3) {
                done(std::move(out));
            }
        });
    };
    hooks.pickShape = [this](std::function<void(std::vector<ReplayPoint>)> done) {
        gis_->pickItem(QStringLiteral("Select Existing Shape"), [this, done](std::optional<MapHit> hit) {
            if (!hit || hit->kind == MapHit::Kind::Marker) {
                notify(QStringLiteral("Select a shape on the map"));
                return;
            }
            const GisLayer* layer = gis_->document()->layer(hit->layer);
            if (layer == nullptr || hit->index >= layer->data.features.size()) {
                return;
            }
            const gis::Geometry& g = layer->data.features[hit->index].geometry;
            const gis::Path* ring = nullptr;
            if (!g.polygons.empty() && !g.polygons.front().empty()) {
                ring = &g.polygons.front().front();
            } else if (!g.paths.empty()) {
                ring = &g.paths.front();
            }
            if (ring == nullptr || ring->size() < 3) {
                notify(QStringLiteral("Shape must be closed to use as a region"));
                return;
            }
            std::vector<ReplayPoint> out;
            for (const gis::Coord& c : *ring) {
                out.emplace_back(c.lat, c.lon);
            }
            done(std::move(out));
        });
    };
    hooks.show = [this](const std::vector<LivePoint>& points, const std::vector<LiveLine>& lines) {
        gis_->setLiveLines(QString::fromLatin1(TakReplay::kLayerName) + QStringLiteral(" Shapes"), lines,
                           QColor(QStringLiteral("#00e5ff")), 2.0, false);
        gis_->setLivePoints(QString::fromLatin1(TakReplay::kLayerName), points);
    };
    hooks.maskLive = [this](bool on) {
        GisDocument* document = gis_->document();
        const auto apply = [document] {
            for (GisLayer* l : document->topFirst()) {
                if (l->isRaster() || !l->listed || l->name.startsWith(QLatin1String(TakReplay::kLayerName))) {
                    continue;
                }
                document->setMasked(l->id, true);
            }
        };
        disconnect(replayMask_);
        if (on) {
            apply();
            replayMask_ = connect(document, &GisDocument::layersChanged, this, apply);
            return;
        }
        for (GisLayer* l : document->topFirst()) {
            document->setMasked(l->id, false);
        }
    };
    hooks.fit = [this](double south, double west, double north, double east) {
        canvas_->flyTo((south + north) / 2.0, (west + east) / 2.0, std::max(600.0, spanMetres(south, west, north, east) * 1.8));
    };
    hooks.openPane = [this](QWidget*) {
        if (replayPage_ >= 0) {
            openTaskPane(replayPage_);
        }
    };
    hooks.showTimeline = [this](QWidget* timeline, const QString& title) {
        QWidget* panel = replay_ != nullptr ? replay_->timeline() : timeline;
        if (timeline == nullptr) {
            const int at = bottom_->indexOf(panel);
            const bool current = bottom_->currentWidget() == panel;
            if (at >= 0) {
                bottom_->removeTab(at);
            }
            if (current) {
                showBottomPanel(nullptr);
            }
            return;
        }
        const int at = bottom_->indexOf(timeline);
        if (at < 0) {
            bottom_->addTab(timeline, title);
        } else {
            bottom_->setTabText(at, title);
        }
        showBottomPanel(timeline);
        tasks_->closePage(replayPage_);
    };
    hooks.serverName = [this]() -> QString {
        if (teamPane_ == nullptr) {
            return QString();
        }
        const QUrl url = teamPane_->link()->url();
        return url.isValid() ? QStringLiteral("%1://%2:%3").arg(url.scheme(), url.host()).arg(url.port()) : QString();
    };
    hooks.notify = [this](const QString& line) { notify(line); };
    hooks.log = [this](const QString& line) { log(line); };
    hooks.window = this;
    hooks.api = [this] { return serverApi_; };
    replay_ = new TakReplay(std::move(hooks), this);
    actImportReplay_ = new QAction(QStringLiteral("TAK Replay Recording…"), this);
    connect(actImportReplay_, &QAction::triggered, this, [this] {
        const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Import a TAK Replay recording"), QString(),
                                                          QStringLiteral("TAK Replay recordings (*.cpr)"));
        if (!path.isEmpty() && !replay_->import(path)) {
            notify(QStringLiteral("%1 is not a TAK Replay recording").arg(QFileInfo(path).fileName()));
        }
    });
}

void MainWindow::attachReplay() {
    buildReplay();
    replayPage_ = tasks_->addPage(QStringLiteral("TAK Replay"), replay_->pane(), QStringLiteral("replay"));
    connect(tasks_, &SidePanel::pageClosed, this, [this](int page) {
        if (page == replayPage_) {
            replay_->actRecordings->setChecked(false);
        }
    });
    if (teamPane_ != nullptr) {
        connect(teamPane_, &TeamPane::cotReceived, replay_, &TakReplay::incoming);
        connect(teamPane_, &TeamPane::cotSent, replay_, &TakReplay::outgoing);
    }
    auto* debounce = new QTimer(this);
    debounce->setSingleShot(true);
    debounce->setInterval(kLocalDebounceMs);
    auto snapshot = std::make_shared<std::map<std::string, std::string>>();
    const auto take = [this, snapshot] {
        snapshot->clear();
        if (teamPane_ == nullptr) {
            return;
        }
        for (const nlohmann::json& object : mapitems::shareable(gis_->document())) {
            if (const auto cot = teamPane_->packageCot(object)) {
                (*snapshot)[cot->first] = object.dump();
            }
        }
    };
    connect(replay_, &TakReplay::stateChanged, this, [this, take, snapshot] {
        if (replay_->state() == TakReplay::State::Idle) {
            snapshot->clear();
        } else if (snapshot->empty()) {
            take();
        }
    });
    connect(debounce, &QTimer::timeout, this, [this, snapshot] {
        if (replay_->state() != TakReplay::State::Recording || teamPane_ == nullptr) {
            return;
        }
        std::map<std::string, std::string> now;
        for (const nlohmann::json& object : mapitems::shareable(gis_->document())) {
            const auto cot = teamPane_->packageCot(object);
            if (!cot) {
                continue;
            }
            const std::string signature = object.dump();
            now[cot->first] = signature;
            const auto known = snapshot->find(cot->first);
            if (known == snapshot->end() || known->second != signature) {
                replay_->outgoing(QByteArray::fromStdString(cot->second));
            }
        }
        for (const auto& [uid, signature] : *snapshot) {
            if (now.count(uid) == 0) {
                replay_->outgoing(QByteArray::fromStdString(cot::buildTakDeleteCot(uid, QDateTime::currentMSecsSinceEpoch())));
            }
        }
        *snapshot = std::move(now);
    });
    const auto changed = [this, debounce] {
        if (replay_->state() == TakReplay::State::Recording) {
            debounce->start();
        }
    };
    connect(gis_->document(), &GisDocument::layersChanged, debounce, changed);
    connect(gis_->document(), &GisDocument::layerChanged, debounce, [changed](std::uint64_t) { changed(); });
    QTimer::singleShot(2000, replay_, &TakReplay::autoStart);
}

}  // namespace sa::app
