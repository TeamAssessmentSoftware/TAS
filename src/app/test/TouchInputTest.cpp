#include <catch2/catch_approx.hpp>
#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QElapsedTimer>
#include <QEventPoint>
#include <QNativeGestureEvent>
#include <QPointingDevice>
#include <QTest>
#include <QTouchEvent>
#include <QtGui/private/qeventpoint_p.h>

#include <cmath>
#include <numbers>
#include <utility>
#include <vector>

#include "EngineView.h"
#include "sa/map/MapFacade.h"

namespace {

using sa::app::EngineView;
using sa::map::CameraMotion;
using sa::map::CameraState;

struct Finger {
    int id;
    QPointF at;
};

class TouchRig {
public:
    TouchRig() : view_(sa::map::createMap()), device_(QTest::createTouchDevice()) {
        view_.resize(800, 600);
        view_.engine().resize(800, 600, 1.0);
        CameraState start;
        start.focus = {45.0, -120.0, 0.0};
        start.rangeM = 100000.0;
        start.headingDeg = 0.0;
        start.pitchDeg = -60.0;
        view_.engine().setCamera(start, CameraMotion::Instant);
    }

    CameraState camera() const { return view_.engine().camera(); }

    void send(QEvent::Type type, const std::vector<std::pair<Finger, QEventPoint::State>>& fingers) {
        QList<QEventPoint> points;
        for (const auto& [finger, state] : fingers) {
            points.append(QMutableEventPoint::withTimeStamp(0, finger.id, state, finger.at, finger.at, finger.at));
        }
        QTouchEvent event(type, device_, Qt::NoModifier, points);
        QCoreApplication::sendEvent(&view_, &event);
    }

    void twoFingers(QPointF a0, QPointF b0, QPointF a1, QPointF b1, int steps = 12) {
        send(QEvent::TouchBegin, {{{1, a0}, QEventPoint::Pressed}, {{2, b0}, QEventPoint::Pressed}});
        for (int i = 1; i <= steps; ++i) {
            const double t = static_cast<double>(i) / steps;
            send(QEvent::TouchUpdate, {{{1, a0 + (a1 - a0) * t}, QEventPoint::Updated},
                                       {{2, b0 + (b1 - b0) * t}, QEventPoint::Updated}});
        }
        send(QEvent::TouchEnd, {{{1, a1}, QEventPoint::Released}, {{2, b1}, QEventPoint::Released}});
    }

    EngineView& view() { return view_; }

private:
    EngineView view_;
    QPointingDevice* device_;
};

QPointF around(QPointF centre, double radius, double deg) {
    const double r = deg * std::numbers::pi / 180.0;
    return centre + QPointF(radius * std::cos(r), radius * std::sin(r));
}

}  // namespace

TEST_CASE("spreading two fingers zooms in, pinching them zooms out") {
    TouchRig rig;
    const double before = rig.camera().rangeM;
    rig.twoFingers({350, 300}, {450, 300}, {200, 300}, {600, 300});
    const double zoomedIn = rig.camera().rangeM;
    CHECK(zoomedIn < before * 0.5);

    rig.twoFingers({200, 300}, {600, 300}, {350, 300}, {450, 300});
    CHECK(rig.camera().rangeM > zoomedIn * 2.0);
}

TEST_CASE("a locked view holds still until it is unlocked") {
    TouchRig rig;
    const double before = rig.camera().rangeM;
    rig.view().setNavigationLocked(true);
    rig.twoFingers({350, 300}, {450, 300}, {200, 300}, {600, 300});
    CHECK(rig.camera().rangeM == before);

    rig.view().setNavigationLocked(false);
    rig.twoFingers({350, 300}, {450, 300}, {200, 300}, {600, 300});
    CHECK(rig.camera().rangeM < before * 0.5);
}

TEST_CASE("twisting two fingers turns the map with them") {
    TouchRig rig;
    const QPointF centre(400, 300);
    rig.twoFingers(around(centre, 120, 180), around(centre, 120, 0), around(centre, 120, 225), around(centre, 120, 45),
                   18);
    const double turned = rig.camera().headingDeg;
    CHECK(std::abs(turned) > 20.0);
    CHECK(rig.camera().rangeM == Catch::Approx(100000.0).epsilon(0.1));
}

TEST_CASE("dragging two fingers up together tilts toward the horizon") {
    TouchRig rig;
    const double before = rig.camera().pitchDeg;
    rig.twoFingers({300, 450}, {500, 450}, {300, 300}, {500, 300});
    CHECK(rig.camera().pitchDeg > before + 10.0);
    CHECK(rig.camera().rangeM == Catch::Approx(100000.0).epsilon(0.05));
    CHECK(rig.camera().headingDeg == Catch::Approx(0.0).margin(0.5));
}

TEST_CASE("a tap and a held finger do not move the camera") {
    TouchRig rig;
    const CameraState before = rig.camera();
    rig.send(QEvent::TouchBegin, {{{1, {400, 300}}, QEventPoint::Pressed}});
    rig.send(QEvent::TouchUpdate, {{{1, {403, 302}}, QEventPoint::Updated}});
    rig.send(QEvent::TouchEnd, {{{1, {403, 302}}, QEventPoint::Released}});

    rig.send(QEvent::TouchBegin, {{{1, {400, 300}}, QEventPoint::Pressed}});
    QElapsedTimer clock;
    clock.start();
    while (clock.elapsed() < 700) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    rig.send(QEvent::TouchEnd, {{{1, {400, 300}}, QEventPoint::Released}});

    const CameraState after = rig.camera();
    CHECK(after.rangeM == Catch::Approx(before.rangeM));
    CHECK(after.headingDeg == Catch::Approx(before.headingDeg).margin(1e-6));
    CHECK(after.pitchDeg == Catch::Approx(before.pitchDeg).margin(1e-6));
}

TEST_CASE("a touchpad pinch zooms") {
    TouchRig rig;
    const double before = rig.camera().rangeM;
    const QPointingDevice* pad = QPointingDevice::primaryPointingDevice();
    const QPointF at(400, 300);
    QNativeGestureEvent begin(Qt::BeginNativeGesture, pad, 0, at, at, at, 0.0, {});
    QCoreApplication::sendEvent(&rig.view(), &begin);
    for (int i = 0; i < 10; ++i) {
        QNativeGestureEvent zoom(Qt::ZoomNativeGesture, pad, 0, at, at, at, 0.08, {});
        QCoreApplication::sendEvent(&rig.view(), &zoom);
    }
    QNativeGestureEvent end(Qt::EndNativeGesture, pad, 0, at, at, at, 0.0, {});
    QCoreApplication::sendEvent(&rig.view(), &end);
    CHECK(rig.camera().rangeM < before * 0.6);
}

int main(int argc, char** argv) {
    QApplication app(argc, argv);
    const int result = Catch::Session().run(argc, argv);
    sa::map::shutdownEngine();
    return result;
}
