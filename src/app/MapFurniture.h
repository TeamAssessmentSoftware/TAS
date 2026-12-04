#pragma once

#include <QFrame>
#include <QPixmap>
#include <QRectF>
#include <QString>
#include <QToolButton>
#include <QTimer>
#include <QWidget>
#include <functional>
#include <QElapsedTimer>

#include <optional>
#include <vector>

namespace sa::app {

enum class MapTool { Pan, Distance, Area, Bearing, Profile, Viewshed, PointInfo, Custom };

class MapControls : public QWidget {
    Q_OBJECT

public:
    static constexpr double kFlatPitchDeg = -90.0;
    static constexpr double kSteepestPitchDeg = -1.0;

    explicit MapControls(QWidget* parent = nullptr);

    void setHeading(double headingDeg);
    void setZoomFraction(double fraction);
    void setPitch(double pitchDeg);
    void setLocked(bool locked);
    void setFullScreen(bool on);

    QSize sizeHint() const override;

signals:
    void fullScreenRequested();
    void northUpRequested();
    void zoomRequested(double steps);
    void zoomFractionRequested(double fraction);
    void pitchRequested(double pitchDeg);

protected:
    bool event(QEvent* e) override;
    void paintEvent(QPaintEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;

private:
    enum class Part { None, FullScreen, Compass, ZoomIn, ZoomOut, ZoomTrack, Tilt, TiltTrack };
    Part partAt(const QPointF& at) const;
    double trackFraction(const QPointF& at) const;
    double tiltFraction(const QPointF& at) const;
    double gaugePitch(const QPointF& at) const;
    QPointF gaugePivot() const;
    QRectF fullScreenRect() const;
    QRectF compassRect() const;
    QRectF zoomInRect() const;
    QRectF zoomOutRect() const;
    QRectF trackRect() const;
    QRectF tiltRect() const;
    QRectF needleRect() const;
    double knobY() const;
    double needleKnobY() const;

    double heading_ = 0.0;
    double zoom_ = 0.5;
    double pitch_ = kFlatPitchDeg;
    Part dragging_ = Part::None;
    QPointF pressAt_;
    bool gaugeMoved_ = false;
    bool locked_ = false;
    bool fullScreen_ = false;
};

class LocationCard : public QWidget {
    Q_OBJECT

public:
    struct State {
        bool located = false;
        bool noGps = true;
        QString callsign;
        QString grid;
        QString latLon;
        QString elevation;
        QString heading;
        bool motion = false;
        QString speed;
        QString accuracy;
        QPixmap weatherIcon;
        QString weather;
        QString weatherWhere;
    };

    explicit LocationCard(QWidget* parent = nullptr);
    void setState(const State& state);
    const State& state() const { return state_; }
    QSize sizeHint() const override;

signals:
    void setLocationRequested();
    void centreRequested();
    void clearLocationRequested();
    void weatherRequested();
    void resized();

protected:
    void paintEvent(QPaintEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;

private:
    struct Row {
        QString left;
        QString right;
        QColor colour;
        bool weather = false;
    };
    std::vector<Row> rows() const;

    State state_;
    QRect weatherRect_;
    QTimer hold_;
    bool held_ = false;
};

class GpsControls : public QFrame {
    Q_OBJECT

public:
    explicit GpsControls(QWidget* parent = nullptr);
    void setLocating(bool on);

signals:
    void locateToggled(bool on);
    void actionsRequested(const QPoint& globalAnchor);

private:
    QToolButton* locate_ = nullptr;
};

class ScaleBar : public QWidget {
    Q_OBJECT

public:
    explicit ScaleBar(QWidget* parent = nullptr);

    void setScale(double metresPerPixel, bool metric);

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    double px_ = 0.0;
    QString label_;
};

struct GridText {
    QString text;
    QPointF at;
    bool vertical = false;
    bool utm = false;
};

class GridLabels : public QWidget {
    Q_OBJECT

public:
    explicit GridLabels(QWidget* parent = nullptr);

    void setLabels(std::vector<GridText> labels, std::vector<QRect> avoid);

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    std::vector<GridText> labels_;
    std::vector<QRect> avoid_;
};

// Rings that spread from an emergency on the map.
class MapPulse : public QWidget {
    Q_OBJECT

public:
    explicit MapPulse(std::function<std::optional<QPointF>()> place, QWidget* parent = nullptr);

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    void follow();

    std::function<std::optional<QPointF>()> place_;
    QElapsedTimer clock_;
};

}  // namespace sa::app
