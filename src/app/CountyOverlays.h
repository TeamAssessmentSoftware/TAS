#pragma once

#include <QObject>
#include <QString>
#include <QTimer>

#include <utility>
#include <vector>

namespace sa::app {

class GisWorkbench;
class GlobeView;

class CountyOverlays : public QObject {
    Q_OBJECT

public:
    static constexpr const char* kKey = "countylines";
    static constexpr double kMinZoom = 5.0;
    static constexpr int kMaxRetries = 40;

    CountyOverlays(GisWorkbench* gis, GlobeView* globe, QObject* parent = nullptr);

    static QString dataPath();

    // Forgets the loaded lines so the next file is read.
    void reset();
    void setEnabled(bool on);
    bool enabled() const { return enabled_; }
    void viewChanged();

signals:
    void message(const QString& line);

private:
    struct Area {
        QString name;
        double west = 0, south = 0, east = 0, north = 0;
        std::vector<std::vector<std::pair<double, double>>> rings;
    };

    bool load();
    void refresh();
    void clear();

    GisWorkbench* gis_;
    GlobeView* globe_;
    QTimer debounce_;
    std::vector<Area> areas_;
    bool loaded_ = false;
    bool enabled_ = false;
    int retries_ = 0;
};

}  // namespace sa::app
