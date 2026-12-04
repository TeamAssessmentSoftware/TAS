#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QGuiApplication>

#include "MilSymbols.h"

using namespace sa;
using namespace sa::app;

namespace {

int opaquePixels(const QImage& image) {
    int n = 0;
    for (int y = 0; y < image.height(); ++y) {
        for (int x = 0; x < image.width(); ++x) {
            n += qAlpha(image.pixel(x, y)) > 0 ? 1 : 0;
        }
    }
    return n;
}

}

TEST_CASE("2525 symbols from every standard render to images with an anchor inside them") {
    REQUIRE(milsymbols::available());
    for (const char* sidc : {"SFGPUCI----D", "SHAPMFQ--------", "10031000001211000000", "130310000016050000000000000000", "SNSP-----------"}) {
        milsym::Symbol symbol;
        symbol.sidc = sidc;
        symbol.setModifier("T", "A1");
        const auto r = milsymbols::render(symbol, 32.0, 2.0);
        INFO(sidc);
        CHECK(r.valid);
        REQUIRE_FALSE(r.image.isNull());
        CHECK(r.image.devicePixelRatio() == 2.0);
        CHECK(opaquePixels(r.image) > 200);
        const QSizeF logical = QSizeF(r.image.size()) / 2.0;
        CHECK(r.anchor.x() > 0);
        CHECK(r.anchor.x() < logical.width());
        CHECK(r.anchor.y() > 0);
        CHECK(r.anchor.y() < logical.height());
    }
}

TEST_CASE("an unknown code is drawn as an unknown frame and reported invalid") {
    milsym::Symbol symbol;
    symbol.sidc = "garbage";
    const auto r = milsymbols::render(symbol, 32.0);
    CHECK_FALSE(r.valid);
}

TEST_CASE("the same symbol twice comes from the cache, and icons are square") {
    milsym::Symbol symbol;
    symbol.sidc = "SFGPUCI----D";
    const auto a = milsymbols::render(symbol, 40.0);
    const auto b = milsymbols::render(symbol, 40.0);
    CHECK(a.image.cacheKey() == b.image.cacheKey());
    const QIcon icon = milsymbols::icon(QStringLiteral("SHGPUCA---"), 28);
    REQUIRE_FALSE(icon.isNull());
    const QPixmap pixmap = icon.pixmap(28);
    CHECK(pixmap.width() == pixmap.height());
}

int main(int argc, char** argv) {
    QGuiApplication app(argc, argv);
    return Catch::Session().run(argc, argv);
}
