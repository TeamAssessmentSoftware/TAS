#pragma once

#include <QString>
#include <QWidget>

#include <array>
#include <functional>
#include <optional>
#include <vector>

#include "AreaDownloader.h"
#include "GlobeView.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QSpinBox;
class QVBoxLayout;

namespace sa::app {

// How the area to save is picked on the map, as ATAK offers it.
enum class AreaTool { Rectangle, FreeForm, Lasso, MapSelect };

// An area's outline as longitude, latitude pairs.
using AreaOutline = std::vector<std::array<double, 2>>;

struct DownloadAreaHooks {
    std::function<std::optional<GlobeView::GroundBox>()> viewBox;
    std::function<void(AreaTool, std::function<void(const AreaOutline&)>)> pickArea;
    std::function<void(const std::optional<GlobeView::GroundBox>&, const AreaOutline&)> showArea;
    std::function<QString()> basemapId;
    std::function<int()> zoom;
    std::function<void(const QString& path, bool terrain)> opened;
    std::function<void(const QString& line)> log;
    std::function<void(const QString& line)> notify;
    std::function<int(const GlobeView::GroundBox&)> addressTiles;
    std::function<void(const GlobeView::GroundBox&, std::function<void(int, int)>,
                       std::function<void(int, int, const QString&)>)>
        saveAddresses;
    std::function<void()> cancelAddresses;
};

class DownloadAreaPane : public QWidget {
    Q_OBJECT

public:
    static constexpr int kTerrainMaxZoom = 14;
    static constexpr qint64 kLargeTiles = 50000;

    DownloadAreaPane(DownloadAreaHooks hooks, QWidget* parent = nullptr);

    void begin();
    void end();
    bool busy() const;
    std::optional<GlobeView::GroundBox> area() const { return area_; }
    void setArea(const std::optional<GlobeView::GroundBox>& box);
    void setOutline(const AreaOutline& outline, const QString& kind);
    void viewMoved();
    bool download(bool confirm);
    void setBasemap(const QString& id);
    void setZoomRange(int minZoom, int maxZoom);
    void setTerrain(bool on, int maxZoom);
    void setFolder(const QString& folder);
    void setAddresses(bool on);

signals:
    void allDone(bool ok);

protected:
    void hideEvent(QHideEvent* e) override;
    void resizeEvent(QResizeEvent* e) override;

private:
    void refresh();
    void areaFromView();
    void placeArea(const std::optional<GlobeView::GroundBox>& box);
    void showFolder();
    void refreshBasemaps();
    void startNext();
    void onProgress(qint64 done, qint64 total, qint64 bytes);
    void onFinished(const DownloadOutcome& outcome);
    void onFailed(const QString& reason);
    void setRunning(bool on);
    QString uniquePath(const QString& stem) const;
    qint64 mapTiles() const;
    qint64 terrainTiles() const;

    DownloadAreaHooks hooks_;
    AreaDownloader* downloader_ = nullptr;
    std::optional<GlobeView::GroundBox> area_;
    AreaOutline outline_;
    QString outlineKind_;
    offline::Area plannedArea() const;
    void showArea();
    std::vector<DownloadJob> pending_;
    bool anyFailed_ = false;
    QLabel* areaText_ = nullptr;
    QComboBox* basemap_ = nullptr;
    QSpinBox* minZoom_ = nullptr;
    QSpinBox* maxZoom_ = nullptr;
    QCheckBox* terrain_ = nullptr;
    QSpinBox* terrainMax_ = nullptr;
    QCheckBox* addresses_ = nullptr;
    bool addressesRunning_ = false;
    bool addressesQueued_ = false;
    qint64 addressTiles() const;
    void startAddresses();
    QLineEdit* name_ = nullptr;
    QLabel* folder_ = nullptr;
    QString folderPath_;
    QLabel* estimate_ = nullptr;
    QPushButton* start_ = nullptr;
    QPushButton* stop_ = nullptr;
    QProgressBar* bar_ = nullptr;
    QLabel* status_ = nullptr;
    bool nameEdited_ = false;
    bool followView_ = true;
};

}  // namespace sa::app
