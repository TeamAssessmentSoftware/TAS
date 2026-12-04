#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QElapsedTimer>
#include <QUrl>

#include <cstdlib>
#include <functional>

#include "UasVideo.h"

using sa::app::UasVideo;

namespace {

QApplication& app() {
    static int argc = 1;
    static char name[] = "uas_video_test";
    static char* argv[] = {name, nullptr};
    static QApplication a(argc, argv);
    return a;
}

bool waitUntil(const std::function<bool()>& done, int ms = 15000) {
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

bool whiteish(QRgb c) { return qRed(c) > 220 && qGreen(c) > 220 && qBlue(c) > 220; }

}

TEST_CASE("The UAS video plays through Qt Multimedia and draws the crosshair and readout on the picture") {
    app();
    UasVideo video;
    video.resize(640, 400);
    CHECK_FALSE(video.hasPicture());
    video.play(QUrl::fromLocalFile(QStringLiteral(SA_TEST_DATA_DIR "/uas-video.mp4")).toString());
    CHECK(video.playing());
    REQUIRE(waitUntil([&] { return video.hasPicture(); }));
    const QImage frame = video.view()->frame();
    CHECK(frame.width() == 320);
    CHECK(frame.height() == 180);

    video.setOverlay({QStringLiteral("UAS-1  Loiter  ARMED")}, {QStringLiteral("SPI 12TVN 12345 67890")});
    const QImage shot = video.view()->composed();
    REQUIRE(shot.size() == frame.size());
    const int cx = shot.width() / 2;
    const int cy = shot.height() / 2;
    CHECK(whiteish(shot.pixel(cx + 9, cy)));
    CHECK(whiteish(shot.pixel(cx - 9, cy)));
    CHECK(whiteish(shot.pixel(cx, cy + 9)));
    CHECK(whiteish(shot.pixel(cx, cy - 9)));

    video.view()->setReticle(false);
    const QImage plain = video.view()->composed();
    const QImage source = frame.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    for (const QPoint at : {QPoint(cx + 9, cy), QPoint(cx - 9, cy), QPoint(cx, cy + 9), QPoint(cx, cy - 9)}) {
        CHECK(std::abs(qRed(plain.pixel(at)) - qRed(source.pixel(at))) <= 2);
        CHECK(std::abs(qGreen(plain.pixel(at)) - qGreen(source.pixel(at))) <= 2);
    }

    video.stop();
    CHECK_FALSE(video.playing());
}

TEST_CASE("A camera feed plays without the crosshair, and switching streams drops the old picture") {
    app();
    UasVideo video;
    video.resize(640, 400);
    video.play(QUrl::fromLocalFile(QStringLiteral(SA_TEST_DATA_DIR "/uas-video.mp4")).toString(), QStringLiteral("Camera 1"), false);
    CHECK_FALSE(video.view()->reticle());
    REQUIRE(waitUntil([&] { return video.hasPicture(); }));
    video.play(QStringLiteral("udp://127.0.0.1:59998"), QStringLiteral("Camera 2"), false);
    CHECK_FALSE(video.hasPicture());
    CHECK(video.playing());
    video.play(QStringLiteral("udp://127.0.0.1:59997"));
    CHECK(video.view()->reticle());
    video.stop();
}

TEST_CASE("A live stream that is not there is retried, not given up on") {
    app();
    UasVideo video;
    video.play(QStringLiteral("udp://127.0.0.1:59999"));
    CHECK(video.playing());
    QElapsedTimer t;
    t.start();
    while (t.elapsed() < 1500) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    CHECK(video.playing());
    CHECK_FALSE(video.hasPicture());
    video.stop();
    CHECK_FALSE(video.playing());
}
