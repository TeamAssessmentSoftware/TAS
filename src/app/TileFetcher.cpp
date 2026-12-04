#include "TileFetcher.h"
#include "Product.h"

#include "GoogleTiles.h"
#include "MapKeys.h"

#include <QDir>
#include <QFile>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStandardPaths>

#include "sa/basemaps/Basemap.h"
#include "sa/net/CachePolicy.h"

namespace sa::app {

TileFetcher::TileFetcher(QObject* parent) : QObject(parent) {
    memory_.setMaxCost(1200);  // Counts tiles.

    cacheDir_ = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) +
                QStringLiteral("/tiles");
    QDir().mkpath(cacheDir_);
    purgeForbidden();

    // Some map servers redirect to another host.
    net_.setRedirectPolicy(QNetworkRequest::NoLessSafeRedirectPolicy);
}

QString TileFetcher::diskPath(const TileKey& key) const {
    return QStringLiteral("%1/%2/%3/%4/%5.png")
        .arg(cacheDir_, key.basemapId)
        .arg(key.z)
        .arg(key.x)
        .arg(key.y);
}

bool TileFetcher::mayStore(const QString& basemapId) {
    const basemaps::Basemap* b = basemaps::byId(basemapId.toStdString());
    return b != nullptr && net::isCacheable(b->urlTemplate);
}

void TileFetcher::purgeForbidden() {
    // Removes stored tiles whose provider forbids storage.
    const QStringList dirs = QDir(cacheDir_).entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString& id : dirs) {
        if (!mayStore(id)) {
            QDir(cacheDir_ + QLatin1Char('/') + id).removeRecursively();
            purged_ << id;
        }
    }
}

bool TileFetcher::loadFromDisk(const TileKey& key, QImage& out) const {
    if (!mayStore(key.basemapId)) return false;
    const QString path = diskPath(key);
    if (!QFile::exists(path)) return false;
    return out.load(path);
}

QImage TileFetcher::tile(const TileKey& key) {
    if (const QImage* hit = memory_.object(key)) return *hit;
    if (failed_.contains(key)) return {};

    QImage fromDisk;
    if (loadFromDisk(key, fromDisk)) {
        memory_.insert(key, new QImage(fromDisk), 1);
        return fromDisk;
    }

    if (!inFlight_.contains(key) && !queue_.contains(key)) {
        queue_.enqueue(key);
        pump();
    }
    return {};
}

void TileFetcher::cancelPending() {
    if (queue_.isEmpty()) return;
    queue_.clear();
    emit activityChanged(pendingCount());
}

void TileFetcher::pump() {
    while (inFlight_.size() < kMaxConcurrent && !queue_.isEmpty()) {
        start(queue_.dequeue());
    }
    emit activityChanged(pendingCount());
}

void TileFetcher::start(const TileKey& key) {
    const basemaps::Basemap* b = basemaps::byId(key.basemapId.toStdString());
    if (b == nullptr) {
        failed_.insert(key, true);
        return;
    }

    QString url = QString::fromStdString(basemaps::tileUrl(*b, key.z, key.x, key.y));
    if (basemaps::isGoogle(*b)) {
        const QString type = QString::fromStdString(basemaps::googleType(*b));
        const QString resolved = GoogleTiles::instance().readyTemplate(type);
        if (resolved.isEmpty()) {
            GoogleTiles::instance().request(type);
            failed_.insert(key, true);
            return;
        }
        basemaps::Basemap signedBase = *b;
        signedBase.urlTemplate = resolved.toStdString();
        url = QString::fromStdString(basemaps::tileUrl(signedBase, key.z, key.x, key.y));
    } else if (basemaps::needsKey(*b)) {
        const QString k = MapKeys::instance().key(QString::fromStdString(b->provider));
        if (k.isEmpty() || !basemaps::isUrlTemplate(*b)) {
            failed_.insert(key, true);
            return;
        }
        url = QString::fromStdString(basemaps::withKey(basemaps::tileUrl(*b, key.z, key.x, key.y), k.toStdString()));
    }

    QNetworkRequest req{QUrl(url)};
    // Tile servers need a User-Agent.
    req.setHeader(QNetworkRequest::UserAgentHeader,
                  QStringLiteral(SA_USER_AGENT));
    req.setAttribute(QNetworkRequest::CacheLoadControlAttribute,
                     QNetworkRequest::PreferNetwork);
    req.setTransferTimeout(kTransferTimeoutMs);

    inFlight_.insert(key, true);
    QNetworkReply* reply = net_.get(req);

    connect(reply, &QNetworkReply::finished, this, [this, reply, key] {
        reply->deleteLater();
        inFlight_.remove(key);

        if (reply->error() != QNetworkReply::NoError) {
            // Remember the failure.
            failed_.insert(key, true);

            const int n = errorCount_[key.basemapId] + 1;
            errorCount_[key.basemapId] = n;
            // Loud the first time, then every 25th.
            if (n == 1 || n % 25 == 0) {
                emit sourceProblem(key.basemapId, reply->errorString(), n);
            }
            pump();
            return;
        }
        errorCount_[key.basemapId] = 0;

        const QByteArray body = reply->readAll();
        QImage img;
        if (!img.loadFromData(body)) {
            failed_.insert(key, true);
            pump();
            return;
        }

        memory_.insert(key, new QImage(img), 1);

        // Only allowed hosts reach the disk.
        if (mayStore(key.basemapId)) {
            const QString path = diskPath(key);
            QDir().mkpath(QFileInfo(path).absolutePath());
            QFile f(path);
            if (f.open(QIODevice::WriteOnly)) {
                // Stores the tile as received.
                f.write(body);
            }
        }

        emit tileReady();
        pump();
    });
}

}  // namespace sa::app
