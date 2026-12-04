#include "CountyOverlays.h"

#include <QColor>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

#include <algorithm>
#include <cmath>
#include <limits>

#include "GisWorkbench.h"
#include "GlobeView.h"
#include "MapData.h"

namespace sa::app {
namespace {

constexpr const char* kCasingLayer = "County / Provincial lines casing";
constexpr const char* kLineLayer = "County / Provincial lines";

void addRing(const QJsonArray& ring, std::vector<std::vector<std::pair<double, double>>>& rings, double& west,
             double& south, double& east, double& north) {
    std::vector<std::pair<double, double>> part;
    part.reserve(static_cast<std::size_t>(ring.size()));
    for (const QJsonValue& v : ring) {
        const QJsonArray c = v.toArray();
        if (c.size() < 2) {
            continue;
        }
        const double lon = c.at(0).toDouble();
        const double lat = c.at(1).toDouble();
        west = std::min(west, lon);
        east = std::max(east, lon);
        south = std::min(south, lat);
        north = std::max(north, lat);
        part.emplace_back(lon, lat);
    }
    if (part.size() >= 3) {
        rings.push_back(std::move(part));
    }
}

using Path = std::vector<std::pair<double, double>>;

constexpr double kDashPx = 6.0;
constexpr double kGapPx = 4.0;

void dashPath(const Path& path, double dashM, double gapM, double west, double south, double east, double north,
              std::vector<Path>& out) {
    constexpr double kMetresPerDegree = 111320.0;
    constexpr double kRad = 3.14159265358979 / 180.0;
    bool drawing = true;
    double left = dashM;
    Path current;
    const auto inView = [&](double lon, double lat) {
        return lon >= west && lon <= east && lat >= south && lat <= north;
    };
    const auto flush = [&]() {
        if (current.size() >= 2) {
            bool visible = false;
            for (const auto& [lon, lat] : current) {
                if (inView(lon, lat)) {
                    visible = true;
                    break;
                }
            }
            if (visible) {
                out.push_back(current);
            }
        }
        current.clear();
    };
    for (std::size_t k = 1; k < path.size(); ++k) {
        auto [x0, y0] = path[k - 1];
        const auto [x1, y1] = path[k];
        const double kx = kMetresPerDegree * std::cos(((y0 + y1) / 2.0) * kRad);
        double segment = std::hypot((x1 - x0) * kx, (y1 - y0) * kMetresPerDegree);
        if (segment <= 0.0) {
            continue;
        }
        if (drawing && current.empty()) {
            current.emplace_back(x0, y0);
        }
        while (segment > left) {
            const double t = left / segment;
            const double xm = x0 + (x1 - x0) * t;
            const double ym = y0 + (y1 - y0) * t;
            current.emplace_back(xm, ym);
            if (drawing) {
                flush();
            }
            drawing = !drawing;
            segment -= left;
            left = drawing ? dashM : gapM;
            x0 = xm;
            y0 = ym;
        }
        left -= segment;
        if (drawing) {
            current.emplace_back(x1, y1);
        } else {
            current.clear();
        }
    }
    if (drawing) {
        flush();
    }
}

}  // namespace

CountyOverlays::CountyOverlays(GisWorkbench* gis, GlobeView* globe, QObject* parent)
    : QObject(parent), gis_(gis), globe_(globe) {
    debounce_.setSingleShot(true);
    debounce_.setInterval(350);
    connect(&debounce_, &QTimer::timeout, this, &CountyOverlays::refresh);
}

QString CountyOverlays::dataPath() {
    return MapData::path(QStringLiteral("boundaries.geojson"), QStringLiteral(SA_BOUNDARIES_FILE));
}

void CountyOverlays::reset() {
    areas_.clear();
    loaded_ = false;
}

bool CountyOverlays::load() {
    if (loaded_) {
        return !areas_.empty();
    }
    loaded_ = true;
    QFile file(dataPath());
    if (!file.open(QIODevice::ReadOnly)) {
        emit message(QStringLiteral("County and provincial lines are not downloaded yet."));
        return false;
    }
    const QJsonArray features = QJsonDocument::fromJson(file.readAll()).object().value(QStringLiteral("features")).toArray();
    areas_.reserve(static_cast<std::size_t>(features.size()));
    for (const QJsonValue& fv : features) {
        const QJsonObject f = fv.toObject();
        const QJsonObject g = f.value(QStringLiteral("geometry")).toObject();
        const QString type = g.value(QStringLiteral("type")).toString();
        const QJsonArray coords = g.value(QStringLiteral("coordinates")).toArray();
        Area area;
        area.name = f.value(QStringLiteral("properties")).toObject().value(QStringLiteral("County")).toString();
        area.west = area.south = std::numeric_limits<double>::max();
        area.east = area.north = std::numeric_limits<double>::lowest();
        if (type == QLatin1String("Polygon")) {
            for (const QJsonValue& ring : coords) {
                addRing(ring.toArray(), area.rings, area.west, area.south, area.east, area.north);
            }
        } else if (type == QLatin1String("MultiPolygon")) {
            for (const QJsonValue& poly : coords) {
                for (const QJsonValue& ring : poly.toArray()) {
                    addRing(ring.toArray(), area.rings, area.west, area.south, area.east, area.north);
                }
            }
        }
        if (!area.rings.empty()) {
            areas_.push_back(std::move(area));
        }
    }
    return !areas_.empty();
}

void CountyOverlays::setEnabled(bool on) {
    enabled_ = on;
    if (!on) {
        clear();
        return;
    }
    if (!load()) {
        enabled_ = false;
        return;
    }
    refresh();
}

void CountyOverlays::viewChanged() {
    if (enabled_) {
        debounce_.start();
    }
}

void CountyOverlays::clear() {
    gis_->removeLiveLayer(QString::fromUtf8(kCasingLayer));
    gis_->removeLiveLayer(QString::fromUtf8(kLineLayer));
}

void CountyOverlays::refresh() {
    if (!enabled_) {
        return;
    }
    const double mpp = globe_->metresPerPixel();
    const double lat = globe_->centreLat();
    const auto box = globe_->viewBox();
    if (!(mpp > 0.0) || !box) {
        if (retries_ < kMaxRetries) {
            ++retries_;
            debounce_.start();
        }
        return;
    }
    retries_ = 0;
    const double viewZoom = std::log2(156543.03392 * std::cos(lat * 3.14159265358979 / 180.0) / mpp);
    if (viewZoom < kMinZoom) {
        clear();
        return;
    }
    const double padLon = (box->east - box->west) * 0.2;
    const double padLat = (box->north - box->south) * 0.2;
    std::vector<LiveLine> lines;
    std::vector<LiveLine> dashes;
    for (const Area& a : areas_) {
        if (a.east < box->west || a.west > box->east || a.north < box->south || a.south > box->north) {
            continue;
        }
        LiveLine line;
        line.name = a.name;
        LiveLine dashed;
        dashed.name = a.name;
        for (const auto& ring : a.rings) {
            auto part = ring;
            part.push_back(part.front());
            dashPath(part, kDashPx * mpp, kGapPx * mpp, box->west - padLon, box->south - padLat, box->east + padLon,
                     box->north + padLat, dashed.parts);
            line.parts.push_back(std::move(part));
        }
        lines.push_back(std::move(line));
        if (!dashed.parts.empty()) {
            dashes.push_back(std::move(dashed));
        }
    }
    gis_->setLiveLines(QString::fromUtf8(kCasingLayer), lines, QColor(QStringLiteral("#000000")), 2.2, false);
    gis_->setLiveLines(QString::fromUtf8(kLineLayer), dashes, QColor(QStringLiteral("#ffffff")), 1.0, false);
}

}  // namespace sa::app
