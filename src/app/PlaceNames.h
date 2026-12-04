#pragma once

#include <QFile>
#include <QWidget>

#include <map>
#include <optional>
#include <tuple>
#include <vector>

#include "sa/offline/PmTilesReader.h"

namespace sa::app {

class GlobeView;

// The names of countries, states, cities and towns over the map.
class PlaceNames : public QWidget {
    Q_OBJECT

public:
    explicit PlaceNames(GlobeView* globe);

    static QString dataPath();

    // Forgets the open file so the next one is read.
    void reset();
    void showCities(bool on);
    void showRegions(bool on);
    void viewChanged();

signals:
    void message(const QString& line);

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    enum class Kind { City = 0, Country = 2, State = 4 };
    struct Place {
        double lat = 0.0;
        double lon = 0.0;
        // People in a city, or metres across a country or state.
        double size = 0.0;
        Kind kind = Kind::City;
        QString name;
        double x = 0.0, y = 0.0, z = 0.0;
    };
    using TileKey = std::tuple<int, int, int>;

    bool open();
    void refresh();
    std::string bytesAt(std::uint64_t offset, std::uint64_t length);
    const std::vector<Place>& tile(const TileKey& key);
    void gather(double metresPerPixel);

    GlobeView* globe_;
    QFile file_;
    std::optional<offline::ArchiveHeader> header_;
    std::vector<offline::DirectoryEntry> root_;
    std::map<std::uint64_t, std::vector<offline::DirectoryEntry>> leaves_;
    std::map<TileKey, std::vector<Place>> tiles_;
    std::vector<TileKey> view_;
    std::vector<Place> places_;
    bool tried_ = false;
    bool cities_ = false;
    bool regions_ = false;
};

}  // namespace sa::app
