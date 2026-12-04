#include "PlaceNames.h"

#include <QFile>
#include <QPainter>
#include <QPainterPath>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>
#include <string>

#include "GlobeView.h"
#include "MapData.h"
#include "Theme.h"
#include "sa/offline/Mvt.h"
#include "sa/offline/TilePlan.h"

namespace sa::app {
namespace {

constexpr int kMaxNames = 140;
constexpr int kMaxTries = 900;
constexpr std::size_t kTileMemory = 256;
constexpr double kPeoplePerMetre = 150.0;
constexpr double kCountryFromPx = 42.0;
constexpr double kStateFromPx = 70.0;
constexpr double kRegionUpToPx = 2400.0;

double radians(double d) { return d * std::numbers::pi / 180.0; }

}  // namespace

PlaceNames::PlaceNames(GlobeView* globe) : QWidget(globe), globe_(globe) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    hide();
}

QString PlaceNames::dataPath() {
    return MapData::path(QStringLiteral("overlays.pmtiles"), QStringLiteral(SA_OVERLAYS_FILE));
}

void PlaceNames::reset() {
    file_.close();
    header_.reset();
    root_.clear();
    leaves_.clear();
    tiles_.clear();
    view_.clear();
    places_.clear();
    tried_ = false;
}

bool PlaceNames::open() {
    if (tried_) {
        return header_.has_value();
    }
    tried_ = true;
    file_.setFileName(dataPath());
    if (file_.open(QIODevice::ReadOnly)) {
        header_ = offline::parseHeader(bytesAt(0, 127));
    }
    if (header_) {
        root_ = offline::parseDirectory(bytesAt(header_->rootOffset, header_->rootLength), header_->internalCompression)
                    .value_or(std::vector<offline::DirectoryEntry>());
    } else {
        emit message(QStringLiteral("Place names are not downloaded yet."));
    }
    return header_.has_value();
}

std::string PlaceNames::bytesAt(std::uint64_t offset, std::uint64_t length) {
    if (!file_.seek(static_cast<qint64>(offset))) {
        return {};
    }
    return file_.read(static_cast<qint64>(length)).toStdString();
}

const std::vector<PlaceNames::Place>& PlaceNames::tile(const TileKey& key) {
    const auto known = tiles_.find(key);
    if (known != tiles_.end()) {
        return known->second;
    }
    std::vector<Place>& out = tiles_[key];
    const auto [z, x, y] = key;
    const std::uint64_t id = offline::tileId(z, x, y);
    auto entry = offline::findEntry(root_, id);
    for (int depth = 0; entry && entry->runLength == 0 && depth < 3; ++depth) {
        auto leaf = leaves_.find(entry->offset);
        if (leaf == leaves_.end()) {
            leaf = leaves_.emplace(entry->offset, offline::parseDirectory(bytesAt(header_->leafOffset + entry->offset, entry->length),
                                                                          header_->internalCompression)
                                                      .value_or(std::vector<offline::DirectoryEntry>()))
                       .first;
        }
        entry = offline::findEntry(leaf->second, id);
    }
    if (!entry || entry->runLength == 0) {
        return out;
    }
    const auto raw = offline::decompress(bytesAt(header_->tileDataOffset + entry->offset, entry->length), header_->tileCompression);
    const std::set<std::string> only{"names"};
    const auto layers = raw ? offline::decodeMvt(*raw, z, x, y, &only) : std::nullopt;
    if (!layers || layers->count("names") == 0) {
        return out;
    }
    const auto number = [](const offline::MvtFeature& f, const char* name) {
        const auto it = f.properties.find(name);
        const double* value = it != f.properties.end() ? std::get_if<double>(&it->second) : nullptr;
        return value != nullptr ? *value : 0.0;
    };
    for (const offline::MvtFeature& f : layers->at("names")) {
        for (const auto& part : f.parts) {
            for (const offline::GeoCoord& at : part) {
                const double lat = radians(at.lat);
                const double lon = radians(at.lon);
                out.push_back({at.lat, at.lon, number(f, "s"), static_cast<Kind>(static_cast<int>(number(f, "k"))),
                               QString::fromStdString(f.text("n")), std::cos(lat) * std::cos(lon), std::cos(lat) * std::sin(lon),
                               std::sin(lat)});
            }
        }
    }
    return out;
}

void PlaceNames::gather(double metresPerPixel) {
    const double lat = std::clamp(globe_->centreLat(), -85.0, 85.0);
    const double across = 156543.0 * std::cos(radians(lat));
    const int zoom = static_cast<int>(std::ceil(std::log2(across / metresPerPixel))) - 2;
    std::vector<TileKey> view;
    // Coarser tiles carry the larger places seen far off in a tilted view.
    for (int z = std::clamp(zoom, 0, header_->maxZoom); z >= 0; z -= 2) {
        const int n = 1 << z;
        const int cx = offline::lonToTileX(globe_->centreLon(), z);
        const int cy = offline::latToTileY(lat, z);
        const int reach = z == zoom ? 3 : 1;
        for (int y = std::max(cy - reach, 0); y <= std::min(cy + reach, n - 1); ++y) {
            for (int dx = -reach; dx <= reach; ++dx) {
                view.emplace_back(z, ((cx + dx) % n + n) % n, y);
            }
        }
    }
    std::sort(view.begin(), view.end());
    view.erase(std::unique(view.begin(), view.end()), view.end());
    if (view == view_) {
        return;
    }
    if (tiles_.size() > kTileMemory) {
        tiles_.clear();
    }
    places_.clear();
    for (const TileKey& key : view) {
        const std::vector<Place>& found = tile(key);
        places_.insert(places_.end(), found.begin(), found.end());
    }
    const auto rank = [](const Place& p) { return p.kind == Kind::Country ? 0 : p.kind == Kind::State ? 1 : 2; };
    std::stable_sort(places_.begin(), places_.end(), [&rank](const Place& a, const Place& b) {
        return rank(a) != rank(b) ? rank(a) < rank(b) : a.size != b.size ? a.size > b.size : a.name < b.name;
    });
    // The same place comes from tiles of several zooms.
    places_.erase(std::unique(places_.begin(), places_.end(), [](const Place& a, const Place& b) {
        return a.kind == b.kind && a.size == b.size && a.name == b.name && std::abs(a.lat - b.lat) < 0.2;
    }), places_.end());
    view_ = std::move(view);
}

void PlaceNames::showCities(bool on) {
    cities_ = on && open();
    refresh();
}

void PlaceNames::showRegions(bool on) {
    regions_ = on && open();
    refresh();
}

void PlaceNames::refresh() {
    setVisible(cities_ || regions_);
    viewChanged();
}

void PlaceNames::viewChanged() {
    if (!cities_ && !regions_) {
        return;
    }
    setGeometry(globe_->rect());
    lower();
    update();
}

void PlaceNames::paintEvent(QPaintEvent*) {
    const double mpp = globe_->metresPerPixel();
    if (!(mpp > 0.0) || !header_) {
        return;
    }
    gather(mpp);
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);

    std::vector<QRectF> taken;
    for (const QWidget* w : globe_->findChildren<QWidget*>(Qt::FindDirectChildrenOnly)) {
        if (w->isVisible() && !w->testAttribute(Qt::WA_TransparentForMouseEvents)) {
            taken.emplace_back(w->geometry());
        }
    }
    const double lat = radians(globe_->centreLat());
    const double lon = radians(globe_->centreLon());
    const double cx = std::cos(lat) * std::cos(lon);
    const double cy = std::cos(lat) * std::sin(lon);
    const double cz = std::sin(lat);
    // A tilted view reaches well past the middle of the map.
    const double nearest = std::cos(std::min(mpp * std::hypot(width(), height()) * 4.0 / 6371000.0, std::numbers::pi / 2.0));
    int names = 0;
    int tries = 0;
    for (const Place& place : places_) {
        const bool city = place.kind == Kind::City;
        if (city ? !cities_ : !regions_) {
            continue;
        }
        if (city && (place.size < mpp * kPeoplePerMetre || tries >= kMaxTries || names >= kMaxNames)) {
            break;
        }
        const double side = place.size / mpp;
        if (!city && (side < (place.kind == Kind::Country ? kCountryFromPx : kStateFromPx) || side > kRegionUpToPx)) {
            continue;
        }
        if (place.x * cx + place.y * cy + place.z * cz < nearest) {
            continue;
        }
        tries += city ? 1 : 0;
        const auto at = globe_->screenOf(place.lat, place.lon);
        if (!at || !rect().contains(at->toPoint())) {
            continue;
        }
        QFont font = theme::ui(place.size >= 1000000.0 ? 14 : place.size >= 100000.0 ? 13 : 12, QFont::DemiBold);
        QColor ink = Qt::white;
        QString name = place.name;
        if (place.kind == Kind::Country) {
            font = theme::ui(16, QFont::Bold);
            font.setLetterSpacing(QFont::AbsoluteSpacing, 2.0);
            ink = QColor(0xFF, 0xE0, 0x7A);
            name = name.toUpper();
        } else if (place.kind == Kind::State) {
            font = theme::ui(13, QFont::Medium);
            font.setLetterSpacing(QFont::AbsoluteSpacing, 1.0);
            ink = QColor(0xBF, 0xE3, 0xFF);
        }
        const QFontMetricsF metrics(font);
        const double width = metrics.horizontalAdvance(name);
        const double top = city ? at->y() - metrics.height() - 4.0 : at->y() - metrics.height() / 2.0;
        const QRectF box(at->x() - width / 2.0, top, width, metrics.height() + (city ? 8.0 : 0.0));
        const QRectF padded = box.adjusted(-6.0, -2.0, 6.0, 2.0);
        if (std::any_of(taken.begin(), taken.end(), [&padded](const QRectF& r) { return r.intersects(padded); })) {
            continue;
        }
        taken.push_back(box);
        QPainterPath text;
        text.addText(box.left(), box.top() + metrics.ascent(), font, name);
        p.strokePath(text, QPen(QColor(0, 0, 0, 210), 3.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
        p.fillPath(text, ink);
        if (city) {
            ++names;
            p.setPen(QPen(QColor(0, 0, 0, 210), 1.2));
            p.setBrush(Qt::white);
            p.drawEllipse(*at, 2.6, 2.6);
        }
    }
}

}  // namespace sa::app
