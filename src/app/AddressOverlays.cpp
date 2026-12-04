#include "AddressOverlays.h"
#include "Product.h"

#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>

#include <algorithm>
#include <cmath>

#include "GisWorkbench.h"
#include "GlobeView.h"
#include "sa/offline/TilePlan.h"

namespace sa::app {
namespace {

constexpr const char* kBucket = "https://overturemaps-extras-us-west-2.s3.us-west-2.amazonaws.com";
constexpr const char* kReleaseSetting = "overlays/addressesRelease";
constexpr const char* kCheckedSetting = "overlays/addressesChecked";
constexpr qint64 kRecheckSeconds = 7 * 24 * 3600;
constexpr int kSaveParallel = 6;
constexpr int kMaxSaveTiles = 40000;
constexpr std::size_t kTileMemory = 64;
constexpr double kPointPx = 7.0;
constexpr int kLabelPx = 10;
constexpr double kPi = 3.14159265358979;

QString urlFor(const QString& release) {
    return QStringLiteral("%1/tiles/%2/addresses.pmtiles").arg(QString::fromLatin1(kBucket), release);
}

QString levelsText(const std::string& raw, QString* region) {
    const QJsonDocument doc = QJsonDocument::fromJson(QByteArray::fromStdString(raw));
    QStringList values;
    if (doc.isArray()) {
        for (const QJsonValue& v : doc.array()) {
            const QString s = v.isObject() ? v.toObject().value(QStringLiteral("value")).toString() : v.toString();
            if (!s.trimmed().isEmpty()) {
                values << s.trimmed();
            }
        }
    }
    if (region != nullptr && !values.isEmpty()) {
        *region = values.first();
    }
    return values.size() > 1 ? values.last() : QString();
}

}  // namespace

QString AddressOverlays::formatAddress(const offline::MvtFeature& f, QString* title) {
    const QString number = QString::fromStdString(f.text("number")).trimmed();
    const QString street = QString::fromStdString(f.text("street")).trimmed();
    const QString unit = QString::fromStdString(f.text("unit")).trimmed();
    const QString postcode = QString::fromStdString(f.text("postcode")).trimmed();
    const QString country = QString::fromStdString(f.text("country")).trimmed();
    QString region;
    QString city = QString::fromStdString(f.text("postal_city")).trimmed();
    const QString levelCity = levelsText(f.text("address_levels"), &region);
    if (city.isEmpty()) {
        city = levelCity;
    }
    QString line1 = QStringList{number, street}.join(QLatin1Char(' ')).trimmed();
    if (!unit.isEmpty()) {
        const bool bare = !unit.contains(QLatin1Char(' ')) && !unit.startsWith(QLatin1Char('#'));
        line1 += (line1.isEmpty() ? QString() : QStringLiteral(", ")) + (bare ? QStringLiteral("Unit ") : QString()) + unit;
    }
    QString line2 = city;
    const QString regionPost = QStringList{region, postcode}.join(QLatin1Char(' ')).trimmed();
    if (!regionPost.isEmpty()) {
        line2 += (line2.isEmpty() ? QString() : QStringLiteral(", ")) + regionPost;
    }
    if (title != nullptr) {
        *title = line1.isEmpty() ? line2 : line1;
    }
    QStringList lines;
    for (const QString& l : {line1, line2, country}) {
        if (!l.isEmpty()) {
            lines << l;
        }
    }
    return lines.join(QLatin1Char('\n'));
}

AddressOverlays::AddressOverlays(GisWorkbench* gis, GlobeView* mapView, QObject* parent)
    : QObject(parent), gis_(gis), mapView_(mapView), network_(new QNetworkAccessManager(this)) {
    debounce_.setSingleShot(true);
    debounce_.setInterval(400);
    connect(&debounce_, &QTimer::timeout, this, &AddressOverlays::refresh);
    release_ = QSettings().value(QString::fromLatin1(kReleaseSetting)).toString();
}

QString AddressOverlays::cacheDir() const {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation))
        .filePath(QStringLiteral("address-cache"));
}

void AddressOverlays::setEnabled(bool on) {
    enabled_ = on;
    if (on) {
        refresh();
    } else {
        shown_.clear();
        gis_->removeLiveLayer(QString::fromLatin1(kLayerName));
    }
}

void AddressOverlays::viewChanged() {
    if (enabled_) {
        debounce_.start();
    }
}

double AddressOverlays::viewZoom() const {
    const double mpp = mapView_->metresPerPixel();
    if (!(mpp > 0.0)) {
        return 0.0;
    }
    return std::log2(156543.03392 * std::cos(mapView_->centreLat() * kPi / 180.0) / mpp);
}

std::vector<AddressOverlays::TileKey> AddressOverlays::tilesInView() const {
    std::vector<TileKey> out;
    if (viewZoom() < kMinViewZoom) {
        return out;
    }
    const auto box = mapView_->viewBox();
    if (!box) {
        return out;
    }
    const int n = 1 << kTileZoom;
    const int x0 = std::clamp(offline::lonToTileX(box->west, kTileZoom), 0, n - 1);
    const int x1 = std::clamp(offline::lonToTileX(box->east, kTileZoom), 0, n - 1);
    const int y0 = std::clamp(offline::latToTileY(box->north, kTileZoom), 0, n - 1);
    const int y1 = std::clamp(offline::latToTileY(box->south, kTileZoom), 0, n - 1);
    const double cx = (mapView_->centreLon() + 180.0) / 360.0 * n;
    const double cy = offline::latToTileY(mapView_->centreLat(), kTileZoom) + 0.5;
    for (int x = x0; x <= x1; ++x) {
        for (int y = y0; y <= y1; ++y) {
            out.push_back(TileKey{x, y});
        }
    }
    std::sort(out.begin(), out.end(), [&](const TileKey& a, const TileKey& b) {
        return std::hypot(a.x + 0.5 - cx, a.y + 0.5 - cy) < std::hypot(b.x + 0.5 - cx, b.y + 0.5 - cy);
    });
    if (out.size() > static_cast<std::size_t>(kMaxTiles)) {
        out.resize(kMaxTiles);
    }
    return out;
}

void AddressOverlays::refresh() {
    if (!enabled_) {
        return;
    }
    maybeRecheckRelease();
    view_ = tilesInView();
    if (view_.empty()) {
        redraw();
        return;
    }
    for (const TileKey& t : view_) {
        if (tiles_.count(t) == 0 && inFlight_.count(t) == 0 && missing_.count(t) == 0) {
            loadTile(t);
        }
    }
    redraw();
}

void AddressOverlays::fail(const QString& why) {
    if (!failed_) {
        failed_ = true;
        emit message(QStringLiteral("Address points are unavailable: %1").arg(why));
    }
}

void AddressOverlays::discover(std::function<void()> ready) {
    discovered_.push_back(std::move(ready));
    if (discovering_) {
        return;
    }
    discovering_ = true;
    QNetworkRequest request{QUrl(QStringLiteral("%1/?list-type=2&prefix=tiles/&delimiter=/").arg(QString::fromLatin1(kBucket)))};
    request.setTransferTimeout(20000);
    QNetworkReply* reply = network_->get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        discovering_ = false;
        const QString body = QString::fromUtf8(reply->readAll());
        QStringList releases;
        static const QRegularExpression prefix(QStringLiteral("<Prefix>tiles/([0-9]{4}-[0-9]{2}-[0-9]{2}\\.[0-9]+)/</Prefix>"));
        for (auto it = prefix.globalMatch(body); it.hasNext();) {
            releases << it.next().captured(1);
        }
        std::sort(releases.begin(), releases.end(), std::greater<>());
        if (!releases.isEmpty()) {
            release_ = releases.first();
            QSettings().setValue(QString::fromLatin1(kReleaseSetting), release_);
        }
        auto run = std::move(discovered_);
        discovered_.clear();
        if (release_.isEmpty()) {
            const QStringList cached =
                QDir(cacheDir()).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed);
            if (!cached.isEmpty()) {
                release_ = cached.first();
            }
        }
        if (release_.isEmpty()) {
            fail(QStringLiteral("the Overture Maps release list could not be read."));
            return;
        }
        for (auto& f : run) {
            f();
        }
    });
}

void AddressOverlays::readRange(std::uint64_t offset, std::uint64_t length, const QString& cacheName,
                                std::function<void(const QByteArray&)> done) {
    const QString path = cacheName.isEmpty() ? QString() : QDir(cacheDir()).filePath(release_ + QLatin1Char('/') + cacheName);
    if (!path.isEmpty()) {
        QFile cached(path);
        if (cached.open(QIODevice::ReadOnly)) {
            const QByteArray bytes = cached.readAll();
            if (static_cast<std::uint64_t>(bytes.size()) == length) {
                done(bytes);
                return;
            }
        }
    }
    QNetworkRequest request{QUrl(url_)};
    request.setRawHeader("Range", QStringLiteral("bytes=%1-%2").arg(offset).arg(offset + length - 1).toLatin1());
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral(SA_USER_AGENT));
    request.setTransferTimeout(20000);
    QNetworkReply* reply = network_->get(request);
    connect(reply, &QNetworkReply::finished, this, [reply, path, length, done = std::move(done)] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray bytes = reply->error() == QNetworkReply::NoError ? reply->readAll() : QByteArray();
        if (status != 206 || static_cast<std::uint64_t>(bytes.size()) != length) {
            done(QByteArray());
            return;
        }
        if (!path.isEmpty()) {
            QDir().mkpath(QFileInfo(path).absolutePath());
            QSaveFile f(path);
            if (f.open(QIODevice::WriteOnly)) {
                f.write(bytes);
                f.commit();
            }
        }
        done(bytes);
    });
}

void AddressOverlays::withDirectories(std::function<void()> ready) {
    if (!root_.empty()) {
        ready();
        return;
    }
    waiting_.push_back(std::move(ready));
    if (loadingDirectories_) {
        return;
    }
    loadingDirectories_ = true;
    const auto open = [this](bool retried, auto&& self) -> void {
        url_ = urlFor(release_);
        readRange(0, 16384, QStringLiteral("head.bin"), [this, retried, self](const QByteArray& head) {
            const std::string_view view(head.constData(), static_cast<std::size_t>(head.size()));
            const auto header = offline::parseHeader(view);
            std::optional<std::vector<offline::DirectoryEntry>> root;
            if (header && header->rootOffset + header->rootLength <= static_cast<std::uint64_t>(head.size())) {
                root = offline::parseDirectory(view.substr(header->rootOffset, header->rootLength),
                                               header->internalCompression);
            }
            if (!header || !root) {
                if (!retried) {
                    release_.clear();
                    discover([self] { self(true, self); });
                    return;
                }
                loadingDirectories_ = false;
                fail(QStringLiteral("the Overture Maps address archive could not be reached."));
                auto run = std::move(waiting_);
                waiting_.clear();
                for (auto& f : run) {
                    f();
                }
                return;
            }
            loadingDirectories_ = false;
            failed_ = false;
            header_ = header;
            root_ = std::move(*root);
            auto run = std::move(waiting_);
            waiting_.clear();
            for (auto& f : run) {
                f();
            }
        });
    };
    if (release_.isEmpty()) {
        discover([open] { open(true, open); });
    } else {
        open(false, open);
    }
}

QString AddressOverlays::cachedTile(const TileKey& tile, bool* empty) const {
    const QString rel = QStringLiteral("tiles/%1/%2").arg(tile.x).arg(tile.y);
    QStringList releases;
    if (!release_.isEmpty()) {
        releases << release_;
    }
    QStringList others = QDir(cacheDir()).entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name | QDir::Reversed);
    others.removeAll(release_);
    releases << others;
    for (const QString& r : releases) {
        const QString stem = QDir(cacheDir()).filePath(r + QLatin1Char('/') + rel);
        if (QFileInfo::exists(stem + QStringLiteral(".mvt"))) {
            *empty = false;
            return stem + QStringLiteral(".mvt");
        }
        if (QFileInfo::exists(stem + QStringLiteral(".none"))) {
            *empty = true;
            return stem + QStringLiteral(".none");
        }
    }
    return {};
}

void AddressOverlays::markEmpty(const TileKey& tile) const {
    const QString path =
        QDir(cacheDir()).filePath(QStringLiteral("%1/tiles/%2/%3.none").arg(release_).arg(tile.x).arg(tile.y));
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (f.open(QIODevice::WriteOnly)) {
        f.close();
    }
}

void AddressOverlays::resolveEntry(std::uint64_t id, const std::vector<offline::DirectoryEntry>& dir, int depth,
                                   std::function<void(std::optional<offline::DirectoryEntry>, bool reached)> done) {
    const auto entry = offline::findEntry(dir, id);
    if (!entry || depth > 3) {
        done(std::nullopt, true);
        return;
    }
    if (entry->runLength > 0) {
        done(entry, true);
        return;
    }
    const std::uint64_t leafAt = entry->offset;
    if (const auto known = leaves_.find(leafAt); known != leaves_.end()) {
        resolveEntry(id, known->second, depth + 1, std::move(done));
        return;
    }
    readRange(header_->leafOffset + leafAt, entry->length, QStringLiteral("leaves/%1.bin").arg(leafAt),
              [this, id, leafAt, depth, done = std::move(done)](const QByteArray& bytes) mutable {
                  const auto leaf = offline::parseDirectory(
                      std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())),
                      header_->internalCompression);
                  if (bytes.isEmpty() || !leaf) {
                      done(std::nullopt, false);
                      return;
                  }
                  leaves_[leafAt] = *leaf;
                  resolveEntry(id, leaves_[leafAt], depth + 1, std::move(done));
              });
}

void AddressOverlays::fetchTile(const TileKey& tile, std::function<void(const QByteArray&, bool empty)> done) {
    bool empty = false;
    if (const QString path = cachedTile(tile, &empty); !path.isEmpty()) {
        QFile f(path);
        done(empty || !f.open(QIODevice::ReadOnly) ? QByteArray() : f.readAll(), empty);
        return;
    }
    withDirectories([this, tile, done]() mutable {
        if (!header_ || root_.empty()) {
            done(QByteArray(), false);
            return;
        }
        resolveEntry(offline::tileId(kTileZoom, tile.x, tile.y), root_, 0,
                     [this, tile, done](std::optional<offline::DirectoryEntry> entry, bool reached) mutable {
                         if (!entry) {
                             if (reached) {
                                 markEmpty(tile);
                             }
                             done(QByteArray(), reached);
                             return;
                         }
                         readRange(header_->tileDataOffset + entry->offset, entry->length,
                                   QStringLiteral("tiles/%1/%2.mvt").arg(tile.x).arg(tile.y),
                                   [done](const QByteArray& gz) mutable { done(gz, false); });
                     });
    });
}

void AddressOverlays::loadTile(const TileKey& tile) {
    inFlight_.insert(tile);
    emit activity();
    fetchTile(tile, [this, tile](const QByteArray& gz, bool empty) {
        if (empty) {
            inFlight_.erase(tile);
            missing_.insert(tile);
            redraw();
            return;
        }
        landed(tile, gz);
    });
}

int AddressOverlays::areaTileCount(double south, double west, double north, double east) {
    const int n = 1 << kTileZoom;
    const int x0 = std::clamp(offline::lonToTileX(west, kTileZoom), 0, n - 1);
    const int x1 = std::clamp(offline::lonToTileX(east, kTileZoom), 0, n - 1);
    const int y0 = std::clamp(offline::latToTileY(north, kTileZoom), 0, n - 1);
    const int y1 = std::clamp(offline::latToTileY(south, kTileZoom), 0, n - 1);
    return (x1 - x0 + 1) * (y1 - y0 + 1);
}

void AddressOverlays::saveArea(double south, double west, double north, double east,
                               std::function<void(int, int)> progress,
                               std::function<void(int, int, const QString&)> done) {
    cancelSave();
    const int total = areaTileCount(south, west, north, east);
    if (total > kMaxSaveTiles) {
        done(0, total, QStringLiteral("the area is too large for address points (%1 tiles; the limit is %2)")
                           .arg(total)
                           .arg(kMaxSaveTiles));
        return;
    }
    const int n = 1 << kTileZoom;
    const int x0 = std::clamp(offline::lonToTileX(west, kTileZoom), 0, n - 1);
    const int x1 = std::clamp(offline::lonToTileX(east, kTileZoom), 0, n - 1);
    const int y0 = std::clamp(offline::latToTileY(north, kTileZoom), 0, n - 1);
    const int y1 = std::clamp(offline::latToTileY(south, kTileZoom), 0, n - 1);
    save_.active = true;
    save_.queue.clear();
    for (int x = x0; x <= x1; ++x) {
        for (int y = y0; y <= y1; ++y) {
            save_.queue.push_back(TileKey{x, y});
        }
    }
    save_.total = static_cast<int>(save_.queue.size());
    save_.finished = 0;
    save_.saved = 0;
    save_.running = 0;
    save_.progress = std::move(progress);
    save_.done = std::move(done);
    ++save_.generation;
    maybeRecheckRelease();
    pumpSave();
}

void AddressOverlays::cancelSave() {
    if (!save_.active) {
        return;
    }
    save_.active = false;
    save_.queue.clear();
    ++save_.generation;
}

void AddressOverlays::pumpSave() {
    if (!save_.active) {
        return;
    }
    if (save_.queue.empty() && save_.running == 0) {
        save_.active = false;
        const int missed = save_.total - save_.saved;
        if (save_.done) {
            save_.done(save_.saved, save_.total,
                       missed > 0 ? QStringLiteral("%1 tiles could not be fetched").arg(missed) : QString());
        }
        return;
    }
    while (save_.running < kSaveParallel && !save_.queue.empty()) {
        const TileKey tile = save_.queue.back();
        save_.queue.pop_back();
        ++save_.running;
        const int generation = save_.generation;
        fetchTile(tile, [this, generation](const QByteArray& gz, bool empty) {
            if (generation != save_.generation) {
                return;
            }
            --save_.running;
            ++save_.finished;
            if (empty || !gz.isEmpty()) {
                ++save_.saved;
            }
            if (save_.progress) {
                save_.progress(save_.finished, save_.total);
            }
            pumpSave();
        });
    }
}

void AddressOverlays::maybeRecheckRelease() {
    if (rechecked_) {
        return;
    }
    rechecked_ = true;
    const qint64 last = QSettings().value(QString::fromLatin1(kCheckedSetting), 0).toLongLong();
    if (!release_.isEmpty() && QDateTime::currentSecsSinceEpoch() - last < kRecheckSeconds) {
        return;
    }
    const QString before = release_;
    discover([this, before] {
        QSettings().setValue(QString::fromLatin1(kCheckedSetting), QDateTime::currentSecsSinceEpoch());
        if (release_ != before) {
            header_.reset();
            root_.clear();
            leaves_.clear();
            emit message(QStringLiteral("Address points: using Overture Maps release %1.").arg(release_));
        }
    });
}

void AddressOverlays::landed(const TileKey& tile, const QByteArray& gz) {
    inFlight_.erase(tile);
    const auto raw = offline::decompress(std::string_view(gz.constData(), static_cast<std::size_t>(gz.size())),
                                         header_ ? header_->tileCompression : 2);
    if (gz.isEmpty() || !raw) {
        redraw();
        return;
    }
    const std::set<std::string> only{"address"};
    const auto layers = offline::decodeMvt(*raw, kTileZoom, tile.x, tile.y, &only);
    if (!layers) {
        missing_.insert(tile);
        redraw();
        return;
    }
    std::vector<Address> addresses;
    if (const auto it = layers->find("address"); it != layers->end()) {
        addresses.reserve(it->second.size());
        for (const offline::MvtFeature& f : it->second) {
            if (f.type != offline::MvtGeometry::Point || f.parts.empty() || f.parts[0].empty()) {
                continue;
            }
            Address a;
            a.text = formatAddress(f, &a.title);
            a.number = QString::fromStdString(f.text("number")).trimmed();
            for (const offline::GeoCoord& p : f.parts[0]) {
                a.lat = p.lat;
                a.lon = p.lon;
                addresses.push_back(a);
            }
        }
    }
    tiles_[tile] = std::move(addresses);
    for (auto it = tiles_.begin(); it != tiles_.end() && tiles_.size() > kTileMemory;) {
        if (std::find(view_.begin(), view_.end(), it->first) == view_.end()) {
            it = tiles_.erase(it);
        } else {
            ++it;
        }
    }
    redraw();
}

void AddressOverlays::redraw() {
    if (!enabled_) {
        return;
    }
    shown_.clear();
    const bool numbers = viewZoom() >= kNumberZoom;
    std::vector<LivePoint> points;
    for (const TileKey& t : view_) {
        const auto it = tiles_.find(t);
        if (it == tiles_.end()) {
            continue;
        }
        for (const Address& a : it->second) {
            shown_.push_back(a);
            points.push_back(LivePoint{a.lat, a.lon, numbers ? a.number : QString(), a.text,
                                       QStringLiteral("#475569"), QString()});
        }
    }
    gis_->setLivePoints(QString::fromLatin1(kLayerName), points, false, kPointPx, kLabelPx, false);
    emit activity();
}

std::optional<AddressHit> AddressOverlays::pick(double lat, double lon, double tolerancePx) const {
    if (!enabled_ || shown_.empty()) {
        return std::nullopt;
    }
    const double mpp = mapView_->metresPerPixel();
    if (!(mpp > 0.0)) {
        return std::nullopt;
    }
    const double cosLat = std::cos(lat * kPi / 180.0);
    const Address* best = nullptr;
    double bestM = tolerancePx * mpp;
    for (const Address& a : shown_) {
        const double dx = (a.lon - lon) * 111320.0 * cosLat;
        const double dy = (a.lat - lat) * 110540.0;
        const double d = std::hypot(dx, dy);
        if (d <= bestM) {
            bestM = d;
            best = &a;
        }
    }
    if (best == nullptr) {
        return std::nullopt;
    }
    return AddressHit{best->title, best->text};
}

}  // namespace sa::app
