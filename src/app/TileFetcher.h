// Loads raster tiles for the 2D preview.

#pragma once

#include <QByteArray>
#include <QCache>
#include <QHash>
#include <QImage>
#include <QNetworkAccessManager>
#include <QObject>
#include <QQueue>
#include <QString>
#include <QStringList>

namespace sa::app {

// One tile's address.
struct TileKey {
    int z = 0;
    int x = 0;
    int y = 0;
    QString basemapId;

    bool operator==(const TileKey& o) const {
        return z == o.z && x == o.x && y == o.y && basemapId == o.basemapId;
    }
};

// Found by ADL, since TileKey lives in this namespace.
inline size_t qHashMultiSeed(const TileKey& k, size_t seed) {
    return ::qHashMulti(seed, k.basemapId, k.z, k.x, k.y);
}

inline size_t qHash(const TileKey& k, size_t seed = 0) { return qHashMultiSeed(k, seed); }

class TileFetcher : public QObject {
    Q_OBJECT

public:
    explicit TileFetcher(QObject* parent = nullptr);

    // The tile if it is already in memory, else a null image and a queued request.
    QImage tile(const TileKey& key);

    // Drops queued tiles the view no longer needs.
    void cancelPending();

    int pendingCount() const { return static_cast<int>(queue_.size() + inFlight_.size()); }
    QString cacheDir() const { return cacheDir_; }

    // Basemap ids whose stored tiles were removed at startup because their host may not be cached.
    QStringList purgedAtStartup() const { return purged_; }

    // Whether this basemap's tiles may be stored.
    static bool mayStore(const QString& basemapId);

signals:
    void tileReady();
    // Emitted when the in-flight/queued count changes, for the status bar.
    void activityChanged(int pending);

    // A source is failing.
    void sourceProblem(const QString& basemapId, const QString& reason, int failures);

private:
    void pump();
    void start(const TileKey& key);
    QString diskPath(const TileKey& key) const;
    bool loadFromDisk(const TileKey& key, QImage& out) const;
    void purgeForbidden();

    QNetworkAccessManager net_;
    QCache<TileKey, QImage> memory_;
    QQueue<TileKey> queue_;
    QHash<TileKey, bool> inFlight_;
    // Tiles the server answered for with an error.
    QHash<TileKey, bool> failed_;
    QString cacheDir_;
    QStringList purged_;
    // Consecutive failures per basemap id.
    QHash<QString, int> errorCount_;

    static constexpr int kMaxConcurrent = 6;
    // How long to wait for a tile server.
    static constexpr int kTransferTimeoutMs = 30000;
};

}  // namespace sa::app
