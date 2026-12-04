#include "EngineView.h"
#include "Product.h"

#include <QDateTime>
#include <QMessageBox>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QPainter>
#include <QPixmap>
#include <QFocusEvent>
#include <QNativeGestureEvent>
#include <QOpenGLContext>
#include <QSurfaceFormat>
#include <QGenericMatrix>
#include <QOpenGLExtraFunctions>
#include <QOpenGLFramebufferObject>
#include <QOpenGLFunctions>
#include <QOpenGLShaderProgram>
#include <QOpenGLVertexArrayObject>
#include <QLineF>
#include <QTimer>
#include <QTouchEvent>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>
#include <utility>

namespace sa::app {

namespace {

unsigned buttonBit(Qt::MouseButton b) {
    switch (b) {
        case Qt::LeftButton: return map::PointerEvent::Left;
        case Qt::RightButton: return map::PointerEvent::Right;
        case Qt::MiddleButton: return map::PointerEvent::Middle;
        default: return map::PointerEvent::None;
    }
}

constexpr double kTouchSlopPx = 10.0;
constexpr int kHoldMs = 550;
constexpr int kMapSamples = 4;
constexpr qint64 kDoubleTapMs = 320;
constexpr double kDoubleTapPx = 32.0;
constexpr qint64 kTwoFingerTapMs = 300;
constexpr double kPinchLockScale = 0.06;
constexpr double kTurnLockDeg = 12.0;
constexpr double kTiltLockPx = 24.0;

double wrapDeg(double d) {
    while (d > 180.0) d -= 360.0;
    while (d < -180.0) d += 360.0;
    return d;
}

unsigned buttonBits(Qt::MouseButtons bs) {
    unsigned out = map::PointerEvent::None;
    if (bs & Qt::LeftButton) out |= map::PointerEvent::Left;
    if (bs & Qt::RightButton) out |= map::PointerEvent::Right;
    if (bs & Qt::MiddleButton) out |= map::PointerEvent::Middle;
    return out;
}

unsigned modifierBits(Qt::KeyboardModifiers m) {
    unsigned out = map::PointerEvent::NoModifier;
    if (m & Qt::ShiftModifier) out |= map::PointerEvent::Shift;
    if (m & Qt::ControlModifier) out |= map::PointerEvent::Ctrl;
    if (m & Qt::AltModifier) out |= map::PointerEvent::Alt;
    return out;
}

map::PointerEvent fromMouse(map::PointerEvent::Kind kind, const QMouseEvent* e) {
    map::PointerEvent p;
    p.kind = kind;
    p.x = e->position().x();
    p.y = e->position().y();
    p.button = buttonBit(e->button());
    p.buttons = buttonBits(e->buttons());
    p.modifiers = modifierBits(e->modifiers());
    return p;
}

using Mat = QGenericMatrix<3, 3, float>;

Mat rows(float a, float b, float c, float d, float e, float f, float g, float h, float i) {
    const float v[9] = {a, b, c, d, e, f, g, h, i};
    return Mat(v);
}

Mat sepia(float amount) {
    const float k = 1.0f - amount;
    return rows(0.393f + 0.607f * k, 0.769f - 0.769f * k, 0.189f - 0.189f * k, 0.349f - 0.349f * k, 0.686f + 0.314f * k,
                0.168f - 0.168f * k, 0.272f - 0.272f * k, 0.534f - 0.534f * k, 0.131f + 0.869f * k);
}

Mat saturate(float s) {
    return rows(0.213f + 0.787f * s, 0.715f - 0.715f * s, 0.072f - 0.072f * s, 0.213f - 0.213f * s, 0.715f + 0.285f * s,
                0.072f - 0.072f * s, 0.213f - 0.213f * s, 0.715f - 0.715f * s, 0.072f + 0.928f * s);
}

Mat hueRotate(float degrees) {
    const float r = degrees * 3.14159265f / 180.0f;
    const float c = std::cos(r);
    const float s = std::sin(r);
    return rows(0.213f + c * 0.787f - s * 0.213f, 0.715f - c * 0.715f - s * 0.715f, 0.072f - c * 0.072f + s * 0.928f,
                0.213f - c * 0.213f + s * 0.143f, 0.715f + c * 0.285f + s * 0.140f, 0.072f - c * 0.072f - s * 0.283f,
                0.213f - c * 0.213f - s * 0.787f, 0.715f - c * 0.715f + s * 0.715f, 0.072f + c * 0.928f + s * 0.072f);
}

constexpr const char* kFilterVertex = R"(#version 410 core
out vec2 v_uv;
void main() {
    vec2 p = vec2((gl_VertexID << 1) & 2, gl_VertexID & 2);
    v_uv = p;
    gl_Position = vec4(p * 2.0 - 1.0, 0.0, 1.0);
}
)";

constexpr const char* kFilterFragment = R"(#version 410 core
in vec2 v_uv;
out vec4 o_colour;
uniform sampler2D u_image;
uniform float u_brightness;
uniform mat3 u_colour;
uniform float u_contrast;
void main() {
    vec3 c = texture(u_image, v_uv).rgb * u_brightness;
    c = clamp(u_colour * clamp(c, 0.0, 1.0), 0.0, 1.0);
    c = clamp((c - 0.5) * u_contrast + 0.5, 0.0, 1.0);
    o_colour = vec4(c, 1.0);
}
)";

}  // namespace

EngineView::EngineView(std::unique_ptr<map::MapFacade> engine, QWidget* parent)
    : QOpenGLWidget(parent), engine_(std::move(engine)), idle_(new QTimer(this)), hold_(new QTimer(this)) {
    QSurfaceFormat surface = format();
    surface.setSamples(kMapSamples);
    setFormat(surface);
    setMouseTracking(true);  // the cursor readout wants moves without a button held
    setAttribute(Qt::WA_AcceptTouchEvents);
    hold_->setSingleShot(true);
    hold_->setInterval(kHoldMs);
    connect(hold_, &QTimer::timeout, this, &EngineView::holdExpired);
    setFocusPolicy(Qt::StrongFocus);

    // A tile that loads after the last frame needs another frame.
    idle_->setInterval(100);
    connect(idle_, &QTimer::timeout, this, [this] {
        if (isVisible() && engine_->wantsFrame()) {
            update();
        }
    });
}

EngineView::~EngineView() {
    idle_->stop();
    // The engine holds GL objects created in this widget's context.
    makeCurrent();
    resolve_.reset();
    filter_.reset();
    quad_.reset();
    engine_.reset();
    doneCurrent();
}

QString EngineView::openGlRequirement(const QString& have) {
    return QStringLiteral(SA_PRODUCT_NAME " needs a graphics card and driver with OpenGL 4.1, and this computer offered "
                          "%1.\n\nUpdate the graphics driver and start the program again.")
        .arg(have);
}

void EngineView::initializeGL() {
    const QSurfaceFormat got = context() ? context()->format() : QSurfaceFormat();
    const int version = got.majorVersion() * 10 + got.minorVersion();
    if (!context() || !context()->isValid() || version < 41) {
        glOk_ = false;
        const QString have = context() && context()->isValid()
                                 ? QStringLiteral("OpenGL %1.%2").arg(got.majorVersion()).arg(got.minorVersion())
                                 : QStringLiteral("no usable OpenGL");
        qCritical(SA_PRODUCT_NAME " needs OpenGL 4.1; the graphics driver offered %s", qPrintable(have));
        QTimer::singleShot(0, this, [this, have] {
            QMessageBox::critical(window(), QStringLiteral(SA_PRODUCT_NAME), openGlRequirement(have));
        });
        return;
    }
    // The engine must use the same OpenGL library as Qt.
    engine_->initializeGraphics([](const char* name) {
        return reinterpret_cast<void*>(QOpenGLContext::currentContext()->getProcAddress(name));
    });
    idle_->start();
}

void EngineView::resizeGL(int w, int h) {
    if (!glOk_) return;
    const double dpr = devicePixelRatioF();
    engine_->resize(static_cast<int>(w * dpr), static_cast<int>(h * dpr), dpr);
}

void EngineView::paintGL() {
    if (!glOk_) return;
    // The widget's framebuffer is not the screen's.
    engine_->renderFrame(defaultFramebufferObject());

    // The globe is opaque.
    QOpenGLFunctions* gl = context()->functions();
    gl->glBindFramebuffer(GL_FRAMEBUFFER, defaultFramebufferObject());
    const GLboolean scissor = gl->glIsEnabled(GL_SCISSOR_TEST);
    gl->glDisable(GL_SCISSOR_TEST);
    gl->glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_TRUE);
    gl->glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    gl->glClear(GL_COLOR_BUFFER_BIT);
    gl->glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    if (scissor == GL_TRUE) {
        gl->glEnable(GL_SCISSOR_TEST);
    }

    if (nightMode_ != NightMode::Off && !grabbing_) {
        applyNightFilter();
    }

    if (engine_->wantsFrame()) {
        update();  // queued, so the event loop still runs between frames
    }
}

void EngineView::setNightMode(NightMode mode) {
    if (mode != nightMode_) {
        nightMode_ = mode;
        update();
    }
}

QImage EngineView::grabMap() {
    grabbing_ = true;
    QImage image = grabFramebuffer();
    grabbing_ = false;
    update();
    return image;
}

void EngineView::applyNightFilter() {
    QOpenGLExtraFunctions* gl = context()->extraFunctions();
    const double dpr = devicePixelRatioF();
    const QSize size(static_cast<int>(width() * dpr), static_cast<int>(height() * dpr));
    if (size.isEmpty()) {
        return;
    }
    if (!filter_) {
        filter_ = std::make_unique<QOpenGLShaderProgram>();
        filter_->addShaderFromSourceCode(QOpenGLShader::Vertex, kFilterVertex);
        filter_->addShaderFromSourceCode(QOpenGLShader::Fragment, kFilterFragment);
        if (!filter_->link()) {
            qWarning("night filter: %s", qUtf8Printable(filter_->log()));
            nightMode_ = NightMode::Off;
            return;
        }
        quad_ = std::make_unique<QOpenGLVertexArrayObject>();
        quad_->create();
    }
    if (!resolve_ || resolve_->size() != size) {
        resolve_ = std::make_unique<QOpenGLFramebufferObject>(size);
    }
    QOpenGLFramebufferObject::blitFramebuffer(resolve_.get(), QRect(QPoint(), size), nullptr, QRect(QPoint(), size),
                                              GL_COLOR_BUFFER_BIT, GL_NEAREST);
    gl->glBindFramebuffer(GL_FRAMEBUFFER, defaultFramebufferObject());
    const GLboolean scissor = gl->glIsEnabled(GL_SCISSOR_TEST);
    const GLboolean depth = gl->glIsEnabled(GL_DEPTH_TEST);
    const GLboolean blend = gl->glIsEnabled(GL_BLEND);
    const GLboolean cull = gl->glIsEnabled(GL_CULL_FACE);
    gl->glDisable(GL_SCISSOR_TEST);
    gl->glDisable(GL_DEPTH_TEST);
    gl->glDisable(GL_BLEND);
    gl->glDisable(GL_CULL_FACE);
    gl->glViewport(0, 0, size.width(), size.height());
    filter_->bind();
    gl->glActiveTexture(GL_TEXTURE0);
    gl->glBindTexture(GL_TEXTURE_2D, resolve_->texture());
    filter_->setUniformValue("u_image", 0);
    if (nightMode_ == NightMode::Red) {
        filter_->setUniformValue("u_brightness", 0.7f);
        filter_->setUniformValue("u_colour", hueRotate(-18.0f) * saturate(2.2f) * sepia(0.9f));
        filter_->setUniformValue("u_contrast", 1.02f);
    } else {
        filter_->setUniformValue("u_brightness", 0.62f);
        filter_->setUniformValue("u_colour", rows(1, 0, 0, 0, 1, 0, 0, 0, 1));
        filter_->setUniformValue("u_contrast", 1.05f);
    }
    quad_->bind();
    gl->glDrawArrays(GL_TRIANGLES, 0, 3);
    quad_->release();
    filter_->release();
    gl->glBindTexture(GL_TEXTURE_2D, 0);
    if (scissor == GL_TRUE) gl->glEnable(GL_SCISSOR_TEST);
    if (depth == GL_TRUE) gl->glEnable(GL_DEPTH_TEST);
    if (blend == GL_TRUE) gl->glEnable(GL_BLEND);
    if (cull == GL_TRUE) gl->glEnable(GL_CULL_FACE);
}


void EngineView::forward(const map::PointerEvent& e) {
    using Kind = map::PointerEvent::Kind;
    const bool begins = e.kind == Kind::Press || e.kind == Kind::GestureBegin;
    const bool ends = e.kind == Kind::Release || e.kind == Kind::GestureEnd;
    // A drag that began before the lock still ends.
    if (navigationLocked_ && !(ends && steering_)) {
        return;
    }
    if (begins || ends) {
        steering_ = begins;
    }
    engine_->pointer(e);
    update();
}

void EngineView::mousePressEvent(QMouseEvent* e) { forward(fromMouse(map::PointerEvent::Kind::Press, e)); }

void EngineView::mouseReleaseEvent(QMouseEvent* e) { forward(fromMouse(map::PointerEvent::Kind::Release, e)); }

void EngineView::mouseDoubleClickEvent(QMouseEvent* e) {
    forward(fromMouse(map::PointerEvent::Kind::DoubleClick, e));
}

void EngineView::mouseMoveEvent(QMouseEvent* e) {
    if (cross_ != nullptr) {
        cross_->hide();
    }
    forward(fromMouse(map::PointerEvent::Kind::Move, e));

    const auto ground = engine_->screenToGround(e->position().x(), e->position().y());
    if (ground) {
        cursorOverGround_ = true;
        emit cursorMoved(ground->lat, ground->lon);
    } else if (cursorOverGround_) {
        cursorOverGround_ = false;
        emit cursorLeft();  // the pointer is over sky now, which is not an error
    }
}

void EngineView::wheelEvent(QWheelEvent* e) {
    map::PointerEvent p;
    p.kind = map::PointerEvent::Kind::Wheel;
    p.x = e->position().x();
    p.y = e->position().y();
    p.buttons = buttonBits(e->buttons());
    p.modifiers = modifierBits(e->modifiers());
    p.wheelSteps = e->angleDelta().y() / 120.0;  // one notch is 120 eighths of a degree
    forward(p);
}

bool EngineView::event(QEvent* e) {
    switch (e->type()) {
        case QEvent::TouchBegin:
        case QEvent::TouchUpdate:
        case QEvent::TouchEnd:
        case QEvent::TouchCancel:
            return touch(static_cast<QTouchEvent*>(e));
        case QEvent::NativeGesture:
            return nativeGesture(static_cast<QNativeGestureEvent*>(e));
        default:
            return QOpenGLWidget::event(e);
    }
}

void EngineView::sendMouse(QEvent::Type type, const QPointF& at, Qt::MouseButton button, Qt::MouseButtons held) {
    QMouseEvent synthetic(type, at, mapToGlobal(at), button, held, Qt::NoModifier);
    QOpenGLWidget::event(&synthetic);
}

void EngineView::forwardGesture(map::PointerEvent::Kind kind, const QPointF& at) {
    map::PointerEvent p;
    p.kind = kind;
    p.x = at.x();
    p.y = at.y();
    forward(p);
}

void EngineView::holdExpired() {
    if (touch_ != Touch::Pending) {
        return;
    }
    touch_ = Touch::Spent;
    sendMouse(QEvent::MouseButtonPress, touchStart_, Qt::RightButton, Qt::RightButton);
    sendMouse(QEvent::MouseButtonRelease, touchStart_, Qt::RightButton, Qt::NoButton);
}

bool EngineView::touch(QTouchEvent* e) {
    e->accept();
    const QList<QEventPoint>& points = e->points();
    QList<const QEventPoint*> down;
    for (const QEventPoint& p : points) {
        if (p.state() != QEventPoint::Released) {
            down.push_back(&p);
        }
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();

    if (e->type() == QEvent::TouchCancel) {
        hold_->stop();
        if (touch_ == Touch::Panning) {
            sendMouse(QEvent::MouseButtonRelease, touchStart_, Qt::LeftButton, Qt::NoButton);
        } else if (touch_ == Touch::Pinching) {
            forwardGesture(map::PointerEvent::Kind::GestureEnd, pinchCentre_);
        }
        touch_ = Touch::None;
        return true;
    }

    if (e->type() == QEvent::TouchBegin) {
        touch_ = Touch::Pending;
        touchStart_ = points.isEmpty() ? QPointF() : points.first().position();
        touchStartMs_ = now;
        touchMost_ = static_cast<int>(down.size());
        hold_->start();
    }
    touchMost_ = std::max(touchMost_, static_cast<int>(down.size()));

    if (down.size() >= 2 && (touch_ == Touch::Pending || touch_ == Touch::Panning)) {
        hold_->stop();
        if (touch_ == Touch::Panning) {
            sendMouse(QEvent::MouseButtonRelease, down.first()->position(), Qt::LeftButton, Qt::NoButton);
        }
        const QPointF a = down[0]->position();
        const QPointF b = down[1]->position();
        pinchCentre_ = (a + b) / 2.0;
        pinchDistance_ = std::max(1.0, QLineF(a, b).length());
        pinchAngle_ = QLineF(a, b).angle();
        pinchStartA_ = a;
        pinchStartB_ = b;
        pinchStartDistance_ = pinchDistance_;
        pinchStartAngle_ = pinchAngle_;
        gestureLocked_ = false;
        gestureTilt_ = false;
        gestureTurn_ = false;
        touch_ = Touch::Pinching;
        forwardGesture(map::PointerEvent::Kind::GestureBegin, pinchCentre_);
        return true;
    }

    if (touch_ == Touch::Pinching) {
        if (down.size() < 2) {
            forwardGesture(map::PointerEvent::Kind::GestureEnd, pinchCentre_);
            if (!gestureLocked_ && touchMost_ == 2 && now - touchStartMs_ <= kTwoFingerTapMs) {
                map::PointerEvent out;
                out.kind = map::PointerEvent::Kind::DoubleClick;
                out.button = map::PointerEvent::Right;
                out.x = pinchCentre_.x();
                out.y = pinchCentre_.y();
                forward(out);
            }
            touch_ = down.isEmpty() ? Touch::None : Touch::Spent;
            return true;
        }
        const QPointF a = down[0]->position();
        const QPointF b = down[1]->position();
        const QPointF centre = (a + b) / 2.0;
        const double distance = std::max(1.0, QLineF(a, b).length());
        const double angle = QLineF(a, b).angle();
        if (!gestureLocked_) {
            const double spread = std::abs(std::log(distance / pinchStartDistance_));
            const double twist = std::abs(wrapDeg(angle - pinchStartAngle_));
            const double dyA = a.y() - pinchStartA_.y();
            const double dyB = b.y() - pinchStartB_.y();
            const double dxA = a.x() - pinchStartA_.x();
            const double dxB = b.x() - pinchStartB_.x();
            const bool together = dyA * dyB > 0.0 && std::abs(dyA) > kTiltLockPx && std::abs(dyB) > kTiltLockPx &&
                                  std::abs(dyA) > 1.5 * std::abs(dxA) && std::abs(dyB) > 1.5 * std::abs(dxB);
            if (together && spread < kPinchLockScale) {
                gestureLocked_ = true;
                gestureTilt_ = true;
            } else if (spread >= kPinchLockScale || twist >= kTurnLockDeg ||
                       QLineF(centre, (pinchStartA_ + pinchStartB_) / 2.0).length() > 2.0 * kTiltLockPx) {
                gestureLocked_ = true;
                gestureTurn_ = twist >= kTurnLockDeg;
            }
            if (gestureLocked_) {
                pinchCentre_ = centre;
                pinchDistance_ = distance;
                pinchAngle_ = angle;
            }
            return true;
        }
        if (!gestureTurn_ && !gestureTilt_ && std::abs(wrapDeg(angle - pinchStartAngle_)) >= 2.0 * kTurnLockDeg) {
            gestureTurn_ = true;
            pinchAngle_ = angle;
        }
        map::PointerEvent p;
        p.kind = map::PointerEvent::Kind::Gesture;
        p.x = centre.x();
        p.y = centre.y();
        if (gestureTilt_) {
            p.follow = false;
            p.tiltPx = pinchCentre_.y() - centre.y();
        } else {
            p.scale = distance / pinchDistance_;
            p.rotateDeg = gestureTurn_ ? -wrapDeg(angle - pinchAngle_) : 0.0;
        }
        pinchCentre_ = centre;
        pinchDistance_ = distance;
        pinchAngle_ = angle;
        forward(p);
        return true;
    }

    if (touch_ == Touch::Spent) {
        if (down.isEmpty()) {
            touch_ = Touch::None;
        }
        return true;
    }

    if (points.isEmpty()) {
        return true;
    }
    const QPointF at = points.first().position();

    if (touch_ == Touch::Pending) {
        if (e->type() == QEvent::TouchEnd || down.isEmpty()) {
            hold_->stop();
            touch_ = Touch::None;
            const bool doubled = lastTapMs_ >= 0 && now - lastTapMs_ <= kDoubleTapMs &&
                                 QLineF(lastTap_, touchStart_).length() <= kDoubleTapPx;
            if (doubled) {
                lastTapMs_ = -1;
                sendMouse(QEvent::MouseButtonDblClick, touchStart_, Qt::LeftButton, Qt::LeftButton);
                sendMouse(QEvent::MouseButtonRelease, touchStart_, Qt::LeftButton, Qt::NoButton);
            } else {
                lastTap_ = touchStart_;
                lastTapMs_ = now;
                sendMouse(QEvent::MouseButtonPress, touchStart_, Qt::LeftButton, Qt::LeftButton);
                sendMouse(QEvent::MouseButtonRelease, touchStart_, Qt::LeftButton, Qt::NoButton);
            }
            return true;
        }
        if (QLineF(at, touchStart_).length() > kTouchSlopPx) {
            hold_->stop();
            touch_ = Touch::Panning;
            lastTapMs_ = -1;
            sendMouse(QEvent::MouseButtonPress, touchStart_, Qt::LeftButton, Qt::LeftButton);
            sendMouse(QEvent::MouseMove, at, Qt::NoButton, Qt::LeftButton);
        }
        return true;
    }

    if (touch_ == Touch::Panning) {
        if (e->type() == QEvent::TouchEnd || down.isEmpty()) {
            sendMouse(QEvent::MouseButtonRelease, at, Qt::LeftButton, Qt::NoButton);
            touch_ = Touch::None;
        } else {
            sendMouse(QEvent::MouseMove, at, Qt::NoButton, Qt::LeftButton);
        }
    }
    return true;
}

// Marks the middle of the map, where the keyboard clicks.
void EngineView::aim() {
    constexpr int kSize = 36;
    if (cross_ == nullptr) {
        QPixmap mark(kSize, kSize);
        mark.fill(Qt::transparent);
        QPainter p(&mark);
        for (const QPen& pen : {QPen(Qt::black, 4.0), QPen(Qt::white, 2.0)}) {
            p.setPen(pen);
            p.drawLine(2, 18, 13, 18);
            p.drawLine(23, 18, 34, 18);
            p.drawLine(18, 2, 18, 13);
            p.drawLine(18, 23, 18, 34);
        }
        p.end();
        auto* label = new QLabel(this);
        label->setAttribute(Qt::WA_TransparentForMouseEvents);
        label->setPixmap(mark);
        label->setFixedSize(kSize, kSize);
        cross_ = label;
    }
    cross_->move((width() - kSize) / 2, (height() - kSize) / 2);
    cross_->show();
}

void EngineView::focusOutEvent(QFocusEvent* e) {
    if (cross_ != nullptr) {
        cross_->hide();
    }
    QOpenGLWidget::focusOutEvent(e);
}

void EngineView::keyPressEvent(QKeyEvent* e) {
    const bool shift = (e->modifiers() & Qt::ShiftModifier) != 0;
    const bool fine = (e->modifiers() & Qt::ControlModifier) != 0;
    const QPointF centre(width() / 2, height() / 2);
    const auto click = [&](Qt::MouseButton button) {
        aim();
        sendMouse(QEvent::MouseButtonPress, centre, button, button);
        sendMouse(QEvent::MouseButtonRelease, centre, button, Qt::NoButton);
    };
    if (e->key() == Qt::Key_Space || e->key() == Qt::Key_Select) {
        click(Qt::LeftButton);
        return;
    }
    if (e->key() == Qt::Key_Menu || (shift && e->key() == Qt::Key_F10)) {
        click(Qt::RightButton);
        return;
    }
    int right = 0;
    int up = 0;
    map::CameraState next = engine_->camera();
    switch (e->key()) {
        case Qt::Key_Left: right = -1; break;
        case Qt::Key_Right: right = 1; break;
        case Qt::Key_Up: up = 1; break;
        case Qt::Key_Down: up = -1; break;
        case Qt::Key_PageUp: next.rangeM = std::max(next.rangeM * 0.6, 50.0); break;
        case Qt::Key_PageDown: next.rangeM = std::min(next.rangeM / 0.6, 2.0e7); break;
        case Qt::Key_Home:
            next.headingDeg = 0.0;
            next.pitchDeg = -90.0;
            break;
        default: QOpenGLWidget::keyPressEvent(e); return;
    }
    if (navigationLocked_) {
        return;
    }
    if (shift) {
        next.headingDeg = std::fmod(next.headingDeg + 10.0 * right + 360.0, 360.0);
        next.pitchDeg = std::clamp(next.pitchDeg + 5.0 * up, -90.0, -10.0);
    } else if (right != 0 || up != 0) {
        constexpr double kDeg = 57.29577951308232;
        const double turn = next.headingDeg / kDeg;
        const double step = next.rangeM * (fine ? 0.01 : 0.1) / 6371000.0 * kDeg;
        const double north = step * (up * std::cos(turn) - right * std::sin(turn));
        const double east = step * (up * std::sin(turn) + right * std::cos(turn));
        next.focus.lon += east / std::max(std::cos(next.focus.lat / kDeg), 0.05);
        next.focus.lon = std::remainder(next.focus.lon, 360.0);
        next.focus.lat = std::clamp(next.focus.lat + north, -89.0, 89.0);
        next.focus.altM.reset();
    }
    aim();
    engine_->setCamera(next, map::CameraMotion::Ease);
    update();
}

bool EngineView::nativeGesture(QNativeGestureEvent* e) {
    const QPointF at = e->position();
    switch (e->gestureType()) {
        case Qt::BeginNativeGesture:
            forwardGesture(map::PointerEvent::Kind::GestureBegin, at);
            break;
        case Qt::EndNativeGesture:
            forwardGesture(map::PointerEvent::Kind::GestureEnd, at);
            break;
        case Qt::ZoomNativeGesture: {
            map::PointerEvent p;
            p.kind = map::PointerEvent::Kind::Gesture;
            p.x = at.x();
            p.y = at.y();
            p.follow = false;
            p.scale = std::max(0.1, 1.0 + e->value());
            forward(p);
            break;
        }
        case Qt::RotateNativeGesture: {
            map::PointerEvent p;
            p.kind = map::PointerEvent::Kind::Gesture;
            p.x = at.x();
            p.y = at.y();
            p.follow = false;
            p.rotateDeg = e->value();
            forward(p);
            break;
        }
        default:
            return QOpenGLWidget::event(e);
    }
    e->accept();
    return true;
}

void EngineView::leaveEvent(QEvent* e) {
    QOpenGLWidget::leaveEvent(e);
    if (cursorOverGround_) {
        cursorOverGround_ = false;
        emit cursorLeft();
    }
}

}  // namespace sa::app
