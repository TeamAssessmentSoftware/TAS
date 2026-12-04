// The 3D map viewport.

#pragma once

#include <QEvent>
#include <QOpenGLWidget>
#include <QImage>

#include <memory>

#include "sa/map/MapFacade.h"

class QTimer;
class QTouchEvent;
class QNativeGestureEvent;
class QOpenGLFramebufferObject;
class QOpenGLShaderProgram;
class QOpenGLVertexArrayObject;

namespace sa::app {

class EngineView : public QOpenGLWidget {
    Q_OBJECT

public:
    // Takes ownership of the engine.
    explicit EngineView(std::unique_ptr<map::MapFacade> engine, QWidget* parent = nullptr);
    ~EngineView() override;

    map::MapFacade& engine() { return *engine_; }
    const map::MapFacade& engine() const { return *engine_; }

    static QString openGlRequirement(const QString& have);

    enum class NightMode { Off, Dim, Red };
    void setNightMode(NightMode mode);
    NightMode nightMode() const { return nightMode_; }
    QImage grabMap();
    // Keeps the pointer, wheel and touch from moving the map.
    void setNavigationLocked(bool locked) { navigationLocked_ = locked; }
    bool navigationLocked() const { return navigationLocked_; }

signals:
    // The ground under the pointer, when the pointer is over ground.
    void cursorMoved(double lat, double lon);
    void cursorLeft();

protected:
    void initializeGL() override;
    void resizeGL(int w, int h) override;
    void paintGL() override;

    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseDoubleClickEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void leaveEvent(QEvent* e) override;
    bool event(QEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void focusOutEvent(QFocusEvent* e) override;

private:
    enum class Touch { None, Pending, Panning, Pinching, Spent };

    void forward(const map::PointerEvent& e);
    bool touch(QTouchEvent* e);
    bool nativeGesture(QNativeGestureEvent* e);
    void sendMouse(QEvent::Type type, const QPointF& at, Qt::MouseButton button, Qt::MouseButtons held);
    void forwardGesture(map::PointerEvent::Kind kind, const QPointF& at);
    void holdExpired();
    void aim();
    void applyNightFilter();

    std::unique_ptr<map::MapFacade> engine_;
    QTimer* idle_ = nullptr;
    bool cursorOverGround_ = false;
    NightMode nightMode_ = NightMode::Off;
    bool grabbing_ = false;
    bool glOk_ = true;
    bool navigationLocked_ = false;
    bool steering_ = false;
    std::unique_ptr<QOpenGLFramebufferObject> resolve_;
    std::unique_ptr<QOpenGLShaderProgram> filter_;
    std::unique_ptr<QOpenGLVertexArrayObject> quad_;

    QWidget* cross_ = nullptr;
    QTimer* hold_ = nullptr;
    Touch touch_ = Touch::None;
    QPointF touchStart_;
    qint64 touchStartMs_ = 0;
    int touchMost_ = 0;
    QPointF lastTap_;
    qint64 lastTapMs_ = -1;
    bool gestureLocked_ = false;
    bool gestureTilt_ = false;
    bool gestureTurn_ = false;
    QPointF pinchCentre_;
    double pinchDistance_ = 0.0;
    double pinchAngle_ = 0.0;
    QPointF pinchStartA_;
    QPointF pinchStartB_;
    double pinchStartDistance_ = 0.0;
    double pinchStartAngle_ = 0.0;

};

}  // namespace sa::app
