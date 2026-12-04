#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QGuiApplication>
#include <QImage>

#include "QrCode.h"

using namespace sa::app;

int main(int argc, char** argv) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    return Catch::Session().run(argc, argv);
}

namespace {

int inkedPixels(const QImage& img) {
    int n = 0;
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            if (qAlpha(img.pixel(x, y)) > 8) {
                ++n;
            }
        }
    }
    return n;
}

}  // namespace

TEST_CASE("a QR code is drawn for anything a teammate has to read off a screen", "[qr]") {
    const QImage code = qr::image(QStringLiteral("ABCD-2345"), 260);
    REQUIRE_FALSE(code.isNull());
    CHECK(code.width() == code.height());
    CHECK(code.width() <= 260 + 40);
    CHECK(inkedPixels(code) > 0);

    const QImage other = qr::image(QStringLiteral("geo:45.5,-121.7"), 260);
    REQUIRE_FALSE(other.isNull());
    CHECK(other != code);

    CHECK(qr::image(QString(), 260).isNull());
}
