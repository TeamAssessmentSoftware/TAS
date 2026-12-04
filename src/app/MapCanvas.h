// The 2D map preview.

#pragma once

#include <QImage>
#include <QOpenGLFunctions>
#include <QOpenGLWidget>
#include <QPoint>
#include <QString>
#include <QStringList>

#include <cmath>
#include <optional>

#include "ReceiverMark.h"

namespace sa::app {

class TileFetcher;

class MapCanvas : public QOpenGLWidget, protected QOpenGLFunctions {
    Q_OBJECT

public:
    explicit MapCanvas(QWidget* parent = nullptr);
    ~MapCanvas() override;

    QString glDescription() const { return glDescription_; }

    double centreLat() const { return centreLat_; }
    double centreLon() const { return centreLon_; }
    double zoom() const { return zoom_; }

    QString basemapId() const { return basemapId_; }

    // Basemap ids whose stored tiles the cache removed at startup.
    QStringList purgedTileCaches() const;
    QString attribution() const;

    // Meters per screen pixel at the view center.
    double metresPerPixel() const;

    bool graticuleVisible() const { return showGraticule_; }
    bool utmGridVisible() const { return showUtmGrid_; }

    // The receiver's position, or empty to draw none.
    void setReceiverMark(const std::optional<ReceiverMark>& mark);

public slots:
    void setBasemap(const QString& id);
    void setCentre(double lat, double lon);
    // The built-in first-launch view.
    static bool isHome(double lat, double lon, double zoom) {
        return std::abs(lat - 44.4280) < 1e-4 && std::abs(lon + 110.5885) < 1e-4 && std::abs(zoom - 11.0) < 1e-6;
    }
    void setZoom(double z);
    void zoomBy(double steps);
    void setGraticuleVisible(bool on);
    void setUtmGridVisible(bool on);

signals:
    void cursorMoved(double lat, double lon);
    void cursorLeft();
    void viewChanged();
    void contextReady(const QString& description);
    void basemapChanged(const QString& id);
    void tileActivity(int pending);
    // Reports which source is failing and why.
    void sourceProblem(const QString& basemapId, const QString& reason, int failures);

protected:
    void initializeGL() override;
    void paintGL() override;

    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void leaveEvent(QEvent* e) override;

private:
    // Converts between coordinates and world pixels.
    static double lonToWorldX(double lon, double worldSize);
    static double latToWorldY(double lat, double worldSize);
    static double worldXToLon(double x, double worldSize);
    static double worldYToLat(double y, double worldSize);

    int tileZoom() const;
    double tileScale() const;

    QPointF toScreen(double lat, double lon) const;
    void fromScreen(double x, double y, double& lat, double& lon) const;

    void drawTiles(QPainter& p);
    void drawGraticule(QPainter& p);
    void drawUtmGrid(QPainter& p);
    void drawScaleBar(QPainter& p);
    void drawCrosshair(QPainter& p);
    void drawReceiver(QPainter& p);
    void drawAttribution(QPainter& p);

    double centreLat_ = 44.4280;    // Yellowstone
    double centreLon_ = -110.5885;
    double zoom_ = 11.0;

    QString basemapId_;
    TileFetcher* tiles_ = nullptr;

    bool showGraticule_ = true;
    bool showUtmGrid_ = true;

    std::optional<ReceiverMark> receiver_;

    bool dragging_ = false;
    QPoint dragFrom_;
    double dragFromLat_ = 0.0;
    double dragFromLon_ = 0.0;

    QString glDescription_;
};

}  // namespace sa::app
