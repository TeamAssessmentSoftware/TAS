#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>
#include <QTimer>

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <vector>

#include "sa/offline/Mvt.h"
#include "sa/offline/PmTilesReader.h"

class QNetworkAccessManager;

namespace sa::app {

class GisWorkbench;
class GlobeView;

struct AddressHit {
    QString title;
    QString text;
};

class AddressOverlays : public QObject {
    Q_OBJECT

public:
    static constexpr const char* kKey = "addresses";
    static constexpr const char* kLayerName = "Addresses";
    static constexpr const char* kCredit = "Addresses © Overture Maps Foundation, OpenStreetMap";
    static constexpr double kMinViewZoom = 16.0;
    static constexpr double kNumberZoom = 17.0;
    static constexpr int kTileZoom = 14;
    static constexpr int kMaxTiles = 12;

    AddressOverlays(GisWorkbench* gis, GlobeView* mapView, QObject* parent = nullptr);

    void setEnabled(bool on);
    bool enabled() const { return enabled_; }
    void viewChanged();
    bool busy() const { return !inFlight_.empty() || discovering_ || loadingDirectories_ || debounce_.isActive(); }
    std::optional<AddressHit> pick(double lat, double lon, double tolerancePx) const;

    static int areaTileCount(double south, double west, double north, double east);
    void saveArea(double south, double west, double north, double east, std::function<void(int, int)> progress,
                  std::function<void(int, int, const QString&)> done);
    void cancelSave();
    bool saving() const { return save_.active; }

    static QString formatAddress(const offline::MvtFeature& f, QString* title);

signals:
    void message(const QString& line);
    void activity();

private:
    struct TileKey {
        int x = 0;
        int y = 0;
        bool operator<(const TileKey& o) const { return std::tie(x, y) < std::tie(o.x, o.y); }
        bool operator==(const TileKey& o) const { return x == o.x && y == o.y; }
    };
    struct Address {
        double lat = 0.0;
        double lon = 0.0;
        QString number;
        QString title;
        QString text;
    };

    void refresh();
    void discover(std::function<void()> ready);
    void withDirectories(std::function<void()> ready);
    void readRange(std::uint64_t offset, std::uint64_t length, const QString& cacheName,
                   std::function<void(const QByteArray&)> done);
    void loadTile(const TileKey& tile);
    void landed(const TileKey& tile, const QByteArray& gz);
    void redraw();
    std::vector<TileKey> tilesInView() const;
    double viewZoom() const;
    QString cacheDir() const;
    void fail(const QString& why);
    QString cachedTile(const TileKey& tile, bool* empty) const;
    void markEmpty(const TileKey& tile) const;
    void fetchTile(const TileKey& tile, std::function<void(const QByteArray&, bool empty)> done);
    void resolveEntry(std::uint64_t id, const std::vector<offline::DirectoryEntry>& dir, int depth,
                      std::function<void(std::optional<offline::DirectoryEntry>, bool reached)> done);
    void pumpSave();
    void maybeRecheckRelease();

    GisWorkbench* gis_;
    GlobeView* mapView_;
    QNetworkAccessManager* network_ = nullptr;
    QTimer debounce_;
    bool enabled_ = false;
    QString release_;
    QString url_;
    bool discovering_ = false;
    std::vector<std::function<void()>> discovered_;
    std::optional<offline::ArchiveHeader> header_;
    std::vector<offline::DirectoryEntry> root_;
    std::map<std::uint64_t, std::vector<offline::DirectoryEntry>> leaves_;
    bool loadingDirectories_ = false;
    std::vector<std::function<void()>> waiting_;
    std::map<TileKey, std::vector<Address>> tiles_;
    std::set<TileKey> inFlight_;
    std::set<TileKey> missing_;
    std::vector<TileKey> view_;
    std::vector<Address> shown_;
    bool failed_ = false;
    bool rechecked_ = false;
    struct SaveJob {
        bool active = false;
        std::vector<TileKey> queue;
        int total = 0;
        int finished = 0;
        int saved = 0;
        int running = 0;
        int generation = 0;
        std::function<void(int, int)> progress;
        std::function<void(int, int, const QString&)> done;
    } save_;
};

}  // namespace sa::app
