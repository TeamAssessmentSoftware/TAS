#pragma once

#include <QColor>
#include <QJsonObject>
#include <QString>
#include <QWidget>

#include <functional>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include <nlohmann/json.hpp>

#include "LiveLayers.h"

class QAction;

namespace sa::app {

struct PluginMapView {
    double lat = 0.0;
    double lon = 0.0;
    double zoom = 0.0;
    double bearing = 0.0;
    double pitch = 0.0;
    double north = 0.0;
    double south = 0.0;
    double east = 0.0;
    double west = 0.0;
};

struct PluginPosition {
    double lat = 0.0;
    double lon = 0.0;
    std::optional<double> altitude;
    std::optional<double> accuracy;
    std::optional<double> heading;
    std::optional<double> speed;
    std::string source;
};

inline QJsonObject viewJson(const PluginMapView& v) {
    QJsonObject out;
    out.insert(QStringLiteral("lat"), v.lat);
    out.insert(QStringLiteral("lon"), v.lon);
    out.insert(QStringLiteral("zoom"), v.zoom);
    out.insert(QStringLiteral("bearing"), v.bearing);
    out.insert(QStringLiteral("pitch"), v.pitch);
    out.insert(QStringLiteral("bounds"), QJsonObject{{QStringLiteral("north"), v.north},
                                                     {QStringLiteral("south"), v.south},
                                                     {QStringLiteral("east"), v.east},
                                                     {QStringLiteral("west"), v.west}});
    return out;
}

inline QJsonObject positionJson(const PluginPosition& p) {
    QJsonObject o;
    o.insert(QStringLiteral("lat"), p.lat);
    o.insert(QStringLiteral("lon"), p.lon);
    if (p.altitude) {
        o.insert(QStringLiteral("altitude"), *p.altitude);
    }
    if (p.accuracy) {
        o.insert(QStringLiteral("accuracy"), *p.accuracy);
    }
    if (p.heading) {
        o.insert(QStringLiteral("heading"), *p.heading);
    }
    if (p.speed) {
        o.insert(QStringLiteral("speed"), *p.speed);
    }
    o.insert(QStringLiteral("source"), QString::fromStdString(p.source));
    return o;
}

struct PluginHost {
    std::function<QWidget*(const QString& pluginName)> addRibbonGroup;
    std::function<void(QWidget* group, QAction* action)> addRibbonAction;
    std::function<void(QWidget* group)> removeRibbonGroup;
    std::function<QWidget*(const QString& title, const QString& icon)> acquirePane;
    std::function<void(QWidget* pane, const QString& title, const QString& icon)> retitlePane;
    std::function<void(QWidget* pane)> showPane;
    std::function<void(QWidget* pane)> releasePane;
    std::function<void(const QString& layer, const std::vector<LivePoint>&)> showPoints;
    std::function<void(const QString& layer, const std::vector<LiveLine>&, const QColor&, double width)> showLines;
    std::function<void(const QString& layer, LiveShapeKind kind, const std::vector<LiveShape>&, const LiveShapeStyle&)> showShapes;
    std::function<void(const QString& layer, const QString& url, int maxZoom, double opacity)> showTiles;
    std::function<void(const QString& layer)> removeLayer;
    std::function<void(const QString& prompt, std::function<void(double lat, double lon)>)> pickPoint;
    std::function<void(double lat, double lon, std::optional<double> zoom)> goTo;
    std::function<std::optional<PluginMapView>()> view;
    std::function<void(std::vector<std::pair<double, double>> points, double resolutionM, std::function<void(std::vector<double>)>)>
        elevations;
    std::function<void(double lat, double lon, const QString& name)> addPoint;
    std::function<void(const QString& path)> openData;
    std::function<std::vector<nlohmann::json>()> itemsList;
    std::function<bool(const nlohmann::json& object)> itemApply;
    std::function<bool(const std::string& id)> itemRemove;
    std::function<bool(const std::string& xml)> sendCot;
    std::function<bool()> cotConnected;
    std::function<bool(const std::string& xml, const QString& via, bool relay)> injectCot;
    std::function<QJsonObject()> self;
    std::function<void(const QString& key, const QString& name, bool connected, const QString& detail)> setLink;
    std::function<std::optional<PluginPosition>()> position;
    std::function<bool()> metric;
    std::function<void(const QString&)> notify;
    std::function<void(const QString& title, const QString& text)> alert;
    std::function<bool(const QString& url, const QString& title)> playVideo;
    std::function<void(const QString&)> log;
    std::function<bool(const QString& title, const QString& text)> confirm;
    std::function<std::optional<QString>(const QString& title, const QString& text, const QString& value)> prompt;
    std::function<QWidget*()> window;
};

}
