#include <catch2/catch_test_macros.hpp>

#include <QFontDatabase>
#include <QGuiApplication>
#include <QImage>
#include <QPainter>

#include <set>

#include "MarkerSymbols.h"

namespace ms = sa::app::markersymbols;

namespace {

QGuiApplication& app() {
    static int argc = 1;
    static char name[] = "marker_symbols_test";
    static char* argv[] = {name, nullptr};
    static QGuiApplication* a = [] {
        auto* created = new QGuiApplication(argc, argv);
        QFontDatabase::addApplicationFont(QStringLiteral(SA_TEST_BOLD_FONT));
        return created;
    }();
    return *a;
}

int inked(const QImage& img) {
    int n = 0;
    for (int y = 0; y < img.height(); ++y) {
        for (int x = 0; x < img.width(); ++x) {
            if (qAlpha(img.pixel(x, y)) > 0) ++n;
        }
    }
    return n;
}

}

TEST_CASE("the symbol set matches the web app's: eight points and fifty pins", "[symbols]") {
    app();
    std::size_t points = 0;
    std::size_t pins = 0;
    std::set<QString> ids;
    for (const ms::Category& c : ms::categories()) {
        for (const ms::Symbol& s : c.symbols) {
            ids.insert(s.id);
            (ms::isPointSymbol(s.id) ? points : pins)++;
        }
    }
    CHECK(points == 8);
    CHECK(pins == 50);
    CHECK(ids.size() == 58);
    CHECK(ms::known(QStringLiteral("pt_dot")));
    CHECK(ms::known(QStringLiteral("summit")));
    CHECK_FALSE(ms::known(QStringLiteral("nonsense")));
    CHECK(QString::fromLatin1(ms::kDefault) == QStringLiteral("pt_dot"));
}

TEST_CASE("every symbol draws, pins sit on their tip and points on their centre", "[symbols]") {
    app();
    const QColor red(0xEF, 0x44, 0x44);
    const int columns = 10;
    const double scale = 0.75;
    const int cellW = static_cast<int>(ms::kArtWidth * scale);
    const int cellH = static_cast<int>(ms::kArtHeight * scale);
    QImage sheet(columns * cellW, 6 * cellH, QImage::Format_ARGB32_Premultiplied);
    sheet.fill(QColor(40, 44, 52));
    QPainter p(&sheet);
    int i = 0;
    for (const ms::Category& c : ms::categories()) {
        for (const ms::Symbol& s : c.symbols) {
            INFO("symbol: " << s.id.toStdString());
            const QImage img = ms::render(s.id, red, scale);
            CHECK(inked(img) > 60);
            p.drawImage(QPoint((i % columns) * cellW, (i / columns) * cellH), img);
            ++i;
        }
    }
    p.end();
    CHECK(ms::anchorY(QStringLiteral("pt_dot")) == 0.5);
    CHECK(ms::anchorY(QStringLiteral("camp")) > 0.9);
    CHECK(ms::anchorY(QStringLiteral("unknown")) == 0.5);

    const QImage dot = ms::render(QStringLiteral("pt_dot"), red, 1.0);
    const QColor middle = dot.pixelColor(36, 44);
    CHECK(middle.red() > 200);
    CHECK(middle.green() < 110);

    if (const QString dir = qEnvironmentVariable("SA_RASTER_OUT"); !dir.isEmpty()) {
        sheet.save(dir + QStringLiteral("/marker-symbols.png"));
    }
}
