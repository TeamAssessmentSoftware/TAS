#include "FederalOverlays.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStringList>

#include "GlobeView.h"
#include "sa/basemaps/FederalLayers.h"

namespace sa::app {

namespace {

QHash<QString, QString> loadDrawing() {
    QString path = QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("data/federal-drawing.json"));
    if (!QFileInfo::exists(path)) {
        path = QStringLiteral(SA_FEDERAL_DRAWING_FILE);
    }
    QFile file(path);
    QHash<QString, QString> out;
    if (!file.open(QIODevice::ReadOnly)) {
        return out;
    }
    const QJsonObject root = QJsonDocument::fromJson(file.readAll()).object();
    for (auto it = root.begin(); it != root.end(); ++it) {
        const QJsonArray layers = it.value().toObject().value(QStringLiteral("dynamicLayers")).toArray();
        if (layers.isEmpty()) {
            continue;
        }
        out.insert(it.key(), QString::fromUtf8(QJsonDocument(layers).toJson(QJsonDocument::Compact)));
    }
    return out;
}

}  // namespace

FederalOverlays::FederalOverlays(GlobeView* globe, QObject* parent)
    : QObject(parent), globe_(globe), drawing_(loadDrawing()) {}

void FederalOverlays::setEnabled(const QString& key, bool on) {
    const std::string id = key.toStdString();
    const auto live = live_.find(id);

    if (!on) {
        if (live != live_.end()) {
            globe_->engine().removeLayer(live->second);
            live_.erase(live);
            emit attributionsChanged();
            globe_->update();
        }
        return;
    }
    if (live != live_.end()) {
        return;
    }

    const basemaps::FederalLayer* layer = basemaps::federalLayer(id);
    if (layer == nullptr) {
        emit message(QStringLiteral("No map service called \"%1\".").arg(key));
        return;
    }

    map::LayerOptions options;
    options.minZoom = layer->minZoom;
    options.maxZoom = layer->maxZoom;
    options.wms = layer->service == basemaps::FederalService::Wms;
    if (!layer->layers.empty()) {
        options.serviceLayers = std::string(layer->layers);
    }
    if (const auto found = drawing_.constFind(key); found != drawing_.constEnd()) {
        options.serviceDrawing = found->toStdString();
    }

    const bool tiles = layer->service == basemaps::FederalService::TileXyz;
    const bool templated = std::string(layer->serviceUrl).find("{z}") != std::string::npos;
    const std::string uri = tiles && !templated ? std::string(layer->serviceUrl) + "/{z}/{x}/{y}.png"
                                                : std::string(layer->serviceUrl);
    const map::LayerHandle handle = globe_->engine().addLayer(
        tiles ? map::LayerKind::Imagery : map::LayerKind::DynamicService, std::string(layer->label), uri, options);
    if (!handle.valid()) {
        return;
    }
    globe_->engine().setLayerOpacity(handle, layer->opacity);
    live_.emplace(id, handle);
    emit attributionsChanged();
    globe_->update();
}

QStringList FederalOverlays::attributions() const {
    QStringList out;
    for (const auto& [id, handle] : live_) {
        if (const basemaps::FederalLayer* layer = basemaps::federalLayer(id)) {
            const QString credit = QString::fromUtf8(layer->attribution.data(),
                                                     static_cast<int>(layer->attribution.size()));
            if (!credit.isEmpty() && !out.contains(credit)) {
                out << credit;
            }
        }
    }
    return out;
}

}  // namespace sa::app
