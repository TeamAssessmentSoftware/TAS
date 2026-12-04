#include "MainWindow.h"
#include "Product.h"

#include <QAction>
#include <QCoreApplication>
#include <QInputDialog>
#include <QJsonObject>
#include <QMenu>
#include <QMessageBox>
#include <QPointer>
#include <QThreadPool>
#include <QTimer>
#include <QVBoxLayout>

#include <cmath>
#include <numbers>

#include "GisDocument.h"
#include "GisInteractions.h"
#include "GisWorkbench.h"
#include "GlobeView.h"
#include "GnssLink.h"
#include "Icons.h"
#include "MapItems.h"
#include "PluginManager.h"
#include "PluginsPane.h"
#include "Ribbon.h"
#include "SidePanel.h"
#include "TeamPane.h"
#include "Theme.h"
#include "UasVideo.h"
#include "WorkbenchKit.h"

namespace sa::app {

namespace {

constexpr double kEquatorM = 40075016.686;
constexpr double kTilePx = 512.0;
constexpr int kMoveEndMs = 300;
constexpr int kItemsSettleMs = 250;
constexpr std::int64_t kSystemFixMs = 30 * 60 * 1000;

double metresPerPixelAtZoom(double lat, double zoom) {
    return kEquatorM * std::max(std::cos(lat * std::numbers::pi / 180.0), 1e-6) / (kTilePx * std::pow(2.0, zoom));
}

}

void MainWindow::buildPlugins() {
    if (plugins_ != nullptr) {
        return;
    }
    PluginHost host;
    host.addRibbonGroup = [this](const QString& name) -> QWidget* {
        return ribbon_ != nullptr ? ribbon_->addGroupToTab(QStringLiteral("Plugins"), name) : nullptr;
    };
    host.addRibbonAction = [](QWidget* group, QAction* action) {
        if (auto* g = qobject_cast<RibbonGroup*>(group)) {
            g->add(action);
        }
    };
    host.removeRibbonGroup = [this](QWidget* group) {
        if (ribbon_ != nullptr) {
            ribbon_->removeGroup(group);
        }
    };
    host.acquirePane = [this](const QString& title, const QString& icon) -> QWidget* {
        PluginSlot* slot = nullptr;
        for (PluginSlot& s : pluginSlots_) {
            if (s.inner.isNull()) {
                slot = &s;
                break;
            }
        }
        if (slot == nullptr) {
            auto* container = new QWidget;
            auto* column = new QVBoxLayout(container);
            column->setContentsMargins(0, 0, 0, 0);
            column->setSpacing(0);
            pluginSlots_.push_back(PluginSlot{tasks_->addPage(title, container, icon), container, nullptr});
            slot = &pluginSlots_.back();
        } else {
            tasks_->setPageTitle(slot->page, title, icon);
        }
        auto* inner = new QWidget;
        slot->container->layout()->addWidget(inner);
        slot->inner = inner;
        return inner;
    };
    host.retitlePane = [this](QWidget* pane, const QString& title, const QString& icon) {
        for (const PluginSlot& s : pluginSlots_) {
            if (s.inner == pane) {
                tasks_->setPageTitle(s.page, title, icon);
            }
        }
    };
    host.showPane = [this](QWidget* pane) {
        for (const PluginSlot& s : pluginSlots_) {
            if (s.inner == pane) {
                openTaskPane(s.page);
            }
        }
    };
    host.releasePane = [this](QWidget* pane) {
        for (PluginSlot& s : pluginSlots_) {
            if (s.inner == pane) {
                closeTaskPage(s.page);
                s.inner->deleteLater();
                s.inner = nullptr;
            }
        }
    };
    host.showPoints = [this](const QString& layer, const std::vector<LivePoint>& points) { gis_->setLivePoints(layer, points); };
    host.showLines = [this](const QString& layer, const std::vector<LiveLine>& lines, const QColor& colour, double width) {
        gis_->setLiveLines(layer, lines, colour, width);
    };
    host.showShapes = [this](const QString& layer, LiveShapeKind kind, const std::vector<LiveShape>& shapes,
                             const LiveShapeStyle& style) { gis_->setLiveShapes(layer, kind, shapes, style); };
    host.showTiles = [this](const QString& layer, const QString& url, int maxZoom, double opacity) {
        gis_->setLiveTiles(layer, url, maxZoom, opacity);
    };
    host.removeLayer = [this](const QString& layer) { gis_->removeLiveLayer(layer); };
    host.playVideo = [this](const QString& url, const QString& title) {
        if (uasVideo_ == nullptr) {
            return false;
        }
        showBottomPanel(uasVideo_);
        uasVideo_->play(url, title.isEmpty() ? QStringLiteral("Video") : title, false);
        uasVideo_->setOverlay(title.isEmpty() ? QStringList{} : QStringList{title}, {});
        return true;
    };
    host.pickPoint = [this](const QString& prompt, std::function<void(double, double)> done) {
        canvas_->setInteraction(std::make_shared<PickPointInteraction>(prompt, [done](const gis::Coord& c) { done(c.lat, c.lon); }));
    };
    host.goTo = [this](double lat, double lon, std::optional<double> zoom) {
        if (!zoom) {
            canvas_->goTo(lat, lon);
            return;
        }
        const double mpp = canvas_->metresPerPixel();
        const double ratio = mpp > 0.0 ? canvas_->rangeM() / mpp
                                       : std::max(canvas_->height(), 1) / (2.0 * std::tan(std::numbers::pi / 6.0));
        canvas_->flyTo(lat, lon, metresPerPixelAtZoom(lat, std::clamp(*zoom, 0.0, 22.0)) * ratio);
    };
    host.view = [this]() -> std::optional<PluginMapView> {
        PluginMapView v;
        v.lat = canvas_->centreLat();
        v.lon = canvas_->centreLon();
        double mpp = canvas_->metresPerPixel();
        if (mpp <= 0.0) {
            mpp = canvas_->rangeM() * 2.0 * std::tan(std::numbers::pi / 6.0) / std::max(canvas_->height(), 1);
        }
        v.zoom = std::clamp(std::log2(kEquatorM * std::max(std::cos(v.lat * std::numbers::pi / 180.0), 1e-6) / (kTilePx * mpp)), 0.0, 24.0);
        v.bearing = std::fmod(std::fmod(canvas_->headingDeg(), 360.0) + 360.0, 360.0);
        v.pitch = std::clamp(90.0 + canvas_->pitchDeg(), 0.0, 90.0);
        if (const auto box = canvas_->viewBox()) {
            v.north = box->north;
            v.south = box->south;
            v.east = box->east;
            v.west = box->west;
        } else {
            v.north = v.south = v.lat;
            v.east = v.west = v.lon;
        }
        return v;
    };
    host.elevations = [this](std::vector<std::pair<double, double>> points, double resolutionM,
                             std::function<void(std::vector<double>)> done) {
        const map::MapFacade* engine = &canvas_->engine();
        QPointer<MainWindow> self(this);
        QThreadPool::globalInstance()->start([self, engine, points = std::move(points), resolutionM, done = std::move(done)] {
            std::vector<map::GeoPoint> pts;
            pts.reserve(points.size());
            for (const auto& [lat, lon] : points) {
                pts.push_back(map::GeoPoint{lat, lon, std::nullopt});
            }
            std::vector<double> h = engine->elevationsAt(pts, resolutionM);
            QMetaObject::invokeMethod(QCoreApplication::instance(), [self, h = std::move(h), done] {
                if (self) {
                    done(h);
                }
            });
        });
    };
    host.addPoint = [this](double lat, double lon, const QString& name) { gis_->addPoint(lat, lon, name); };
    host.openData = [this](const QString& path) { openData(path); };
    host.itemsList = [this] {
        std::vector<nlohmann::json> out;
        for (const MapItem& item : mapitems::list(gis_->document())) {
            out.push_back(mapitems::withStamp(item));
        }
        return out;
    };
    host.itemApply = [this](const nlohmann::json& object) { return mapitems::apply(gis_->document(), object); };
    host.itemRemove = [this](const std::string& id) { return mapitems::remove(gis_->document(), id); };
    host.sendCot = [this](const std::string& xml) { return teamPane_ != nullptr && teamPane_->shareCot(xml); };
    host.cotConnected = [this] { return teamPane_ != nullptr && (teamPane_->connected() || teamPane_->nearbyOn()); };
    host.injectCot = [this](const std::string& xml, const QString& via, bool relay) {
        return teamPane_ != nullptr && teamPane_->injectCot(xml, via, relay);
    };
    host.self = [this] { return teamPane_ != nullptr ? teamPane_->selfInfo() : QJsonObject(); };
    host.setLink = [this](const QString& key, const QString& name, bool connected, const QString& detail) {
        if (teamPane_ != nullptr) {
            teamPane_->setPluginLink(key, name, connected);
        }
        if (connected) {
            log(detail.isEmpty() ? QStringLiteral("TAK: %1 connected").arg(name)
                                 : QStringLiteral("TAK: %1 connected (%2)").arg(name, detail));
        }
    };
    host.position = [this]() -> std::optional<PluginPosition> {
        PluginPosition at;
        if (gnss_ != nullptr && gnss_->feed().state() == gnss::FeedState::Live && gnss_->lastPosition()) {
            const auto& p = *gnss_->lastPosition();
            at.lat = p.latitude;
            at.lon = p.longitude;
            at.altitude = p.altitude;
            at.accuracy = p.accuracy;
            at.heading = p.heading;
            at.speed = p.speed;
            at.source = "receiver";
            return at;
        }
        const auto fix = teamPane_ != nullptr ? teamPane_->currentPosition() : gis_->selfPosition(kSystemFixMs);
        if (!fix) {
            return std::nullopt;
        }
        at.lat = fix->first;
        at.lon = fix->second;
        at.source = "device";
        return at;
    };
    host.metric = [this] { return canvas_->metricUnits(); };
    host.notify = [this](const QString& line) { notify(line); };
    host.alert = [this](const QString& title, const QString& text) { alert(title, text); };
    host.log = [this](const QString& line) { log(line); };
    host.confirm = [this](const QString& title, const QString& text) {
        return QMessageBox::question(this, title, text, QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes;
    };
    host.prompt = [this](const QString& title, const QString& text, const QString& value) -> std::optional<QString> {
        bool ok = false;
        const QString answer = QInputDialog::getText(this, title, text, QLineEdit::Normal, value, &ok);
        return ok ? std::optional<QString>(answer) : std::nullopt;
    };
    host.window = [this]() -> QWidget* { return this; };
    plugins_ = new PluginManager(std::move(host), this);
    pluginsPane_ = new PluginsPane(plugins_);

    actPlugins_ = makeAction(this, QStringLiteral("&Plugins…"), "extension", QStringLiteral("Plugins"),
                             QStringLiteral("Install, turn on and off, and write plugins"));
    connect(actPlugins_, &QAction::triggered, this, [this] { openTaskPane(pluginsPage_); });
    actInstallPlugin_ = makeAction(this, QStringLiteral("&Install Plugin…"), "download", QStringLiteral("Install"),
                                   QStringLiteral("Install a plugin from a " SA_PACKAGE_SUFFIX " file"));
    connect(actInstallPlugin_, &QAction::triggered, this, [this] {
        openTaskPane(pluginsPage_);
        pluginsPane_->installFromDialog();
    });
    actGetPlugins_ = makeAction(this, QStringLiteral("&Get Plugins…"), "extension", QStringLiteral("Get Plugins"),
                                QStringLiteral("Install plugins from the plugin catalog"));
    connect(actGetPlugins_, &QAction::triggered, this, [this] {
        openTaskPane(pluginsPage_);
        pluginsPane_->getPlugins();
    });
    actNewPlugin_ = makeAction(this, QStringLiteral("&New Plugin…"), "add", QStringLiteral("New Plugin"),
                               QStringLiteral("Make a working plugin to start from, and open its folder"));
    connect(actNewPlugin_, &QAction::triggered, this, [this] {
        openTaskPane(pluginsPage_);
        pluginsPane_->createFromDialog();
    });
}

void MainWindow::startPlugins() {
    if (plugins_ == nullptr) {
        return;
    }
    if (teamPane_ != nullptr) {
        connect(teamPane_, &TeamPane::cotReceived, plugins_, &PluginManager::deliverCot, Qt::UniqueConnection);
        connect(teamPane_, &TeamPane::ownTraffic, plugins_, &PluginManager::deliverOutgoing, Qt::UniqueConnection);
    }
    connect(canvas_, &GlobeView::mapClicked, plugins_, [this](double lat, double lon, const QPoint&) {
        if (plugins_->wantsMapEvent(QStringLiteral("click"))) {
            plugins_->deliverMapEvent(QStringLiteral("click"), QJsonObject{{QStringLiteral("lat"), lat}, {QStringLiteral("lon"), lon}});
        }
    });
    auto* moved = new QTimer(plugins_);
    moved->setSingleShot(true);
    moved->setInterval(kMoveEndMs);
    connect(canvas_, &GlobeView::viewChanged, moved, qOverload<>(&QTimer::start));
    connect(moved, &QTimer::timeout, plugins_, [this] {
        if (plugins_->wantsMapEvent(QStringLiteral("moveend")) && plugins_->host()->view) {
            if (const auto v = plugins_->host()->view()) {
                plugins_->deliverMapEvent(QStringLiteral("moveend"), viewJson(*v));
            }
        }
    });
    auto* items = new QTimer(plugins_);
    items->setSingleShot(true);
    items->setInterval(kItemsSettleMs);
    connect(gis_->document(), &GisDocument::layersChanged, items, qOverload<>(&QTimer::start));
    connect(gis_->document(), &GisDocument::layerChanged, items, [items](std::uint64_t) { items->start(); });
    connect(items, &QTimer::timeout, plugins_, &PluginManager::itemsChanged);
    plugins_->loadAll();
}

void MainWindow::addPluginMenu(QMenu* menu, double lat, double lon) {
    if (plugins_ == nullptr) {
        return;
    }
    if (plugins_->wantsMapEvent(QStringLiteral("longpress"))) {
        plugins_->deliverMapEvent(QStringLiteral("longpress"), QJsonObject{{QStringLiteral("lat"), lat}, {QStringLiteral("lon"), lon}});
    }
    const std::vector<PluginMenuEntry> entries = plugins_->menuEntries();
    if (entries.empty()) {
        return;
    }
    menu->addSeparator();
    for (const PluginMenuEntry& entry : entries) {
        QPointer<PluginRuntime> runtime = entry.runtime;
        const int handle = entry.handle;
        menu->addAction(entry.icon, entry.label, this, [runtime, handle, lat, lon] {
            if (!runtime.isNull() && runtime->running()) {
                runtime->selectMenu(handle, lat, lon);
            }
        });
    }
}

void MainWindow::allowPluginForThisRun(const QString& id) {
    if (plugins_ != nullptr) {
        plugins_->allowForThisRun(id);
    }
}

bool MainWindow::installPlugin(const QString& path) {
    if (plugins_ == nullptr) {
        return false;
    }
    QString error;
    const bool ok = plugins_->install(path, &error);
    if (!ok) {
        QMessageBox::warning(this, QStringLiteral("Install plugin"), error);
    } else {
        openTaskPane(pluginsPage_);
    }
    return ok;
}

}
