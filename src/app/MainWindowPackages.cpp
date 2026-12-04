#include <QCheckBox>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollArea>
#include <QSettings>
#include <QUrl>
#include <QVBoxLayout>

#include <cmath>

#include "Alerts.h"
#include "DataPackagePane.h"
#include "DataSyncPane.h"
#include "GisDocument.h"
#include "GisWorkbench.h"
#include "GlobeView.h"
#include "MainWindow.h"
#include "MapItems.h"
#include "MapRadial.h"
#include "Product.h"
#include "ServerApi.h"
#include "SidePanel.h"
#include "TacticalMarkers.h"
#include "TakLink.h"
#include "TeamPane.h"
#include "Theme.h"
#include "sa/cot/Cot.h"

namespace sa::app {
namespace {

constexpr double kEarthM = 6371008.8;
constexpr double kPi = 3.14159265358979323846;

std::string importId(const std::string& uid) {
    const std::string safe = mapitems::cotSafe(uid);
    if (safe.size() <= 56) {
        return "tak:" + safe;
    }
    const QByteArray hash = QCryptographicHash::hash(QByteArray::fromStdString(uid), QCryptographicHash::Sha1).toHex().left(10);
    return "tak:" + safe.substr(0, 45) + "-" + hash.toStdString();
}

nlohmann::json point(double lat, double lon) { return {{"lat", lat}, {"lng", lon}}; }

}  // namespace

void MainWindow::buildPackages() {
    serverApi_ = new ServerApi(this);
    const auto itemFor = [this](const MapHit& hit) -> std::optional<PackageItem> {
        const auto object = mapitems::objectFor(gis_->document(), hit.layer, hit.index);
        if (!object || teamPane_ == nullptr) {
            return std::nullopt;
        }
        const auto cot = teamPane_->packageCot(*object);
        if (!cot) {
            return std::nullopt;
        }
        return PackageItem{cot->first, hit.name.isEmpty() ? QString::fromStdString(object->value("name", std::string())) : hit.name,
                           cot->second};
    };
    const auto itemsFor = [itemFor](const std::vector<MapHit>& hits) {
        std::vector<PackageItem> out;
        for (const MapHit& hit : hits) {
            if (auto item = itemFor(hit)) {
                out.push_back(std::move(*item));
            }
        }
        return out;
    };
    const auto pickItem = [this, itemFor](const QString& prompt, std::function<void(std::optional<PackageItem>)> done) {
        gis_->pickItem(prompt, [itemFor, done](std::optional<MapHit> hit) { done(hit ? itemFor(*hit) : std::nullopt); });
    };

    DataPackageHooks hooks;
    hooks.selfUid = [this] { return teamPane_ != nullptr ? teamPane_->localUid() : QString(); };
    hooks.callsign = [this] {
        const QString c = teamPane_ != nullptr ? teamPane_->callsign() : QString();
        return c.isEmpty() ? QStringLiteral(SA_PRODUCT_SHORT) : c;
    };
    hooks.lanAddress = [this] { return teamPane_ != nullptr ? teamPane_->lanAddress() : QStringLiteral("127.0.0.1"); };
    hooks.pickItem = [pickItem](std::function<void(std::optional<PackageItem>)> done) {
        pickItem(QStringLiteral("Click a map item for your Data Package"), std::move(done));
    };
    hooks.lassoItems = [this, itemsFor](std::function<void(std::vector<PackageItem>)> done) {
        gis_->lassoItems([itemsFor, done](std::vector<MapHit> hits) { done(itemsFor(hits)); });
    };
    hooks.chooseItems = [this, itemsFor](std::function<void(std::vector<PackageItem>)> done) {
        chooseOverlayItems([itemsFor, done](std::vector<MapHit> hits) { done(itemsFor(hits)); });
    };
    hooks.contacts = [this] {
        std::vector<PackageContact> out;
        if (teamPane_ == nullptr) {
            return out;
        }
        for (const TeamPerson& p : teamPane_->people()) {
            out.push_back(PackageContact{p.uid, p.callsign, p.via, teamPane_->reachableDirect(p.uid), teamPane_->addressFacing(p.uid)});
        }
        std::sort(out.begin(), out.end(), [](const PackageContact& a, const PackageContact& b) {
            return a.callsign.compare(b.callsign, Qt::CaseInsensitive) < 0;
        });
        return out;
    };
    hooks.sendTo = [this](const QString& uid, const std::string& xml) { return teamPane_ != nullptr && teamPane_->sendTo(uid, xml); };
    hooks.importCot = [this](const std::vector<std::string>& cot, const QString& from) { return importPackageCot(cot, from); };
    hooks.openFile = [this](const QString& path) {
        const QString ext = QFileInfo(path).suffix().toLower();
        if ((ext == QLatin1String("kml") || ext == QLatin1String("kmz") || ext == QLatin1String("gpx") || ext == QLatin1String("geojson")) &&
            gis_->openVector(path)) {
            return true;
        }
        return QDesktopServices::openUrl(QUrl::fromLocalFile(path));
    };
    hooks.goTo = [this](double lat, double lon) { canvas_->goTo(lat, lon); };
    hooks.notify = [this](const QString& line) { notify(line); };
    hooks.alert = [this](const QString& title, const QString& text) {
        alert(title, text, [this] { openTaskPane(packagesPage_); });
    };
    hooks.log = [this](const QString& line) { log(line); };
    hooks.api = serverApi_;
    packages_ = new DataPackagePane(std::move(hooks));
    packagesPage_ = tasks_->addPage(QStringLiteral("Data Packages"), packages_, QStringLiteral("package_2"));

    DataSyncHooks sync;
    sync.selfUid = [this] { return teamPane_ != nullptr ? teamPane_->localUid() : QString(); };
    sync.callsign = [this] { return teamPane_ != nullptr ? teamPane_->callsign() : QString(); };
    sync.serverHost = [this] {
        if (teamPane_ != nullptr && teamPane_->link()->status() != TakLink::Status::Closed) {
            return teamPane_->link()->url().host();
        }
        return QUrl(QSettings().value(QStringLiteral("team/ownUrl")).toString()).host();
    };
    sync.pickItem = [pickItem](std::function<void(std::optional<PackageItem>)> done) {
        pickItem(QStringLiteral("Click a map item to add to the feed"), std::move(done));
    };
    sync.myItems = [this] {
        std::vector<std::pair<std::string, std::string>> out;
        if (teamPane_ == nullptr) {
            return out;
        }
        for (const nlohmann::json& object : mapitems::shareable(gis_->document())) {
            if (object.value("id", std::string()).rfind("tak:", 0) == 0) {
                continue;
            }
            if (auto cot = teamPane_->packageCot(object)) {
                out.push_back(std::move(*cot));
            }
        }
        return out;
    };
    sync.shareCot = [this](const std::string& xml) { return teamPane_ != nullptr && teamPane_->shareCot(xml); };
    sync.streaming = [this] { return teamPane_ != nullptr && teamPane_->connected(); };
    sync.isLocal = [this](const std::string& uid) {
        return teamPane_ != nullptr && uid.rfind(teamPane_->localUid().toStdString() + ".obj.", 0) == 0;
    };
    sync.showItems = [this](const std::vector<LivePoint>& points, const std::vector<LiveLine>& lines) {
        gis_->setLivePoints(QString::fromLatin1(DataSyncPane::kLayerName), points);
        gis_->setLiveLines(QString::fromLatin1(DataSyncPane::kLayerName) + QStringLiteral(" Lines"), lines, QColor(QStringLiteral("#2DDAFF")),
                           2.0);
    };
    sync.goTo = [this](double lat, double lon) { canvas_->goTo(lat, lon); };
    sync.notify = [this](const QString& line) { notify(line); };
    sync.log = [this](const QString& line) { log(line); };
    sync.importPackage = [this](const QByteArray& zip, const QString& from, const QString& name) {
        return packages_->importData(zip, from, name);
    };
    dataSync_ = new DataSyncPane(std::move(sync), serverApi_);
    dataSyncPage_ = tasks_->addPage(QStringLiteral("Data Sync"), dataSync_, QStringLiteral("sync"));
    connect(dataSync_, &DataSyncPane::serverChanged, packages_, &DataPackagePane::refreshServer);
    packages_->refreshServer();
    if (teamPane_ != nullptr) {
        connect(teamPane_, &TeamPane::cotReceived, packages_, [this](const QByteArray& bytes, const QString&) {
            packages_->received(bytes);
            dataSync_->received(bytes);
        });
        connect(teamPane_->link(), &TakLink::opened, dataSync_, [this] {
            dataSync_->applyServer();
            dataSync_->refresh();
        });
    }
}

int MainWindow::importPackageCot(const std::vector<std::string>& cot, const QString& from) {
    int imported = 0;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const std::string mine = teamPane_ != nullptr ? teamPane_->localUid().toStdString() + ".obj." : std::string();
    for (const std::string& xml : cot) {
        const auto event = cot::decodeFrame(xml, now);
        const auto* d = event ? std::get_if<cot::Detection>(&*event) : nullptr;
        if (d != nullptr && (!d->hasPosition || (!mine.empty() && d->uid.rfind(mine, 0) == 0))) {
            continue;
        }
        const auto object = d != nullptr ? cot::takObjectFrom(*d) : std::nullopt;
        if (!object) {
            if (alerts_ != nullptr) {
                alerts_->received(QByteArray::fromStdString(xml));
            }
            continue;
        }
        nlohmann::json o;
        o["id"] = importId(object->uid.empty() ? d->uid : object->uid);
        o["takUid"] = object->uid.empty() ? d->uid : object->uid;
        o["takCallsign"] = from.toStdString();
        o["name"] = object->name.empty() ? d->uid : object->name;
        o["desc"] = object->remarks;
        o["color"] = object->colorHex.empty() ? std::string("#EF4444") : object->colorHex;
        o["updatedAt"] = static_cast<double>(now);
        if (!object->cotType.empty()) {
            o["cotType"] = object->cotType;
        }
        if (object->shape == cot::TakShape::Point && !object->points.empty()) {
            o["type"] = "marker";
            o["latlng"] = point(object->points.front().first, object->points.front().second);
            const QString type = QString::fromStdString(object->cotType.empty() ? d->cotType : object->cotType);
            if (tactical::affiliationOf(type)) {
                o["pinIcon"] = (QStringLiteral("cot_") + type).left(40).toStdString();
            }
        } else if (object->shape == cot::TakShape::Circle && !object->points.empty() && object->radius > 0.0) {
            const auto [lat, lon] = object->points.front();
            nlohmann::json ring = nlohmann::json::array();
            for (int i = 0; i < 64; ++i) {
                const double a = 2.0 * kPi * i / 64.0;
                const double dLat = object->radius * std::cos(a) / kEarthM * 180.0 / kPi;
                const double dLon = object->radius * std::sin(a) / (kEarthM * std::cos(lat * kPi / 180.0)) * 180.0 / kPi;
                ring.push_back(point(lat + dLat, lon + dLon));
            }
            o["type"] = "polygon";
            o["latlngs"] = std::move(ring);
        } else if (object->points.size() >= 2) {
            nlohmann::json path = nlohmann::json::array();
            for (const auto& [lat, lon] : object->points) {
                path.push_back(point(lat, lon));
            }
            o["type"] = object->shape == cot::TakShape::Polygon && object->points.size() >= 3 ? "polygon" : "line";
            o["latlngs"] = std::move(path);
        } else {
            continue;
        }
        if (mapitems::apply(gis_->document(), o)) {
            ++imported;
        }
    }
    if (imported > 0) {
        log(QStringLiteral("Imported %1 map items from a data package from %2").arg(imported).arg(from));
    }
    return imported;
}

void MainWindow::chooseOverlayItems(std::function<void(std::vector<MapHit>)> done) {
    const std::vector<MapHit> all = gis_->allItems();
    QVBoxLayout* body = nullptr;
    QDialog* dialog = mapDialog(this, QStringLiteral("Overlay Manager"), body);
    auto* filter = new QLineEdit;
    filter->setPlaceholderText(QStringLiteral("Search"));
    filter->setClearButtonEnabled(true);
    body->addSpacing(8);
    body->addWidget(filter);
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setMinimumHeight(320);
    auto* holder = new QWidget;
    auto* list = new QVBoxLayout(holder);
    list->setContentsMargins(0, 6, 0, 6);
    list->setSpacing(2);
    std::vector<QCheckBox*> boxes;
    QString lastLayer;
    for (const MapHit& hit : all) {
        if (hit.layerName != lastLayer) {
            lastLayer = hit.layerName;
            auto* heading = new QLabel(lastLayer);
            heading->setFont(theme::ui(11, QFont::DemiBold));
            heading->setContentsMargins(0, 6, 0, 2);
            list->addWidget(heading);
        }
        auto* box = new QCheckBox(hit.name.isEmpty() ? QStringLiteral("(unnamed)") : hit.name);
        if (tactical::affiliationOf(hit.symbol)) {
            box->setIcon(tactical::icon(*tactical::affiliationOf(hit.symbol), 20));
        }
        list->addWidget(box);
        boxes.push_back(box);
    }
    if (all.empty()) {
        auto* none = new QLabel(QStringLiteral("Nothing on the map to add yet."));
        none->setObjectName(QStringLiteral("MapDialogText"));
        list->addWidget(none);
    }
    list->addStretch(1);
    scroll->setWidget(holder);
    body->addWidget(scroll);
    connect(filter, &QLineEdit::textChanged, dialog, [boxes](const QString& text) {
        for (QCheckBox* b : boxes) {
            b->setVisible(text.isEmpty() || b->text().contains(text, Qt::CaseInsensitive));
        }
    });
    body->addSpacing(12);
    auto* buttons = new QHBoxLayout;
    auto* ok = new QPushButton(QStringLiteral("Add"));
    auto* cancel = new QPushButton(QStringLiteral("Cancel"));
    for (QPushButton* b : {ok, cancel}) {
        b->setObjectName(QStringLiteral("MapDialogButton"));
        b->setMinimumSize(150, 30);
        b->setAutoDefault(false);
        buttons->addWidget(b);
    }
    body->addLayout(buttons);
    connect(ok, &QPushButton::clicked, dialog, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    dialog->setFixedWidth(420);
    std::vector<MapHit> chosen;
    if (runCentred(this, dialog) == QDialog::Accepted) {
        for (std::size_t i = 0; i < boxes.size(); ++i) {
            if (boxes[i]->isChecked()) {
                chosen.push_back(all[i]);
            }
        }
    }
    dialog->deleteLater();
    if (!chosen.empty()) {
        done(chosen);
    }
}

}  // namespace sa::app
