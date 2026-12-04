#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QFontDatabase>
#include <QMenu>
#include <QToolButton>

#include "Icons.h"
#include "Ribbon.h"
#include "Theme.h"

using sa::app::Ribbon;
using sa::app::RibbonGroup;

namespace {

QApplication& app() {
    static int argc = 1;
    static char name[] = "ribbon_test";
    static char* argv[] = {name, nullptr};
    static QApplication* a = new QApplication(argc, argv);
    return *a;
}

QAction* action(QObject* owner, const QString& text, const char* icon) {
    auto* a = new QAction(sa::app::icons::icon(QString::fromLatin1(icon)), text, owner);
    return a;
}

}  // namespace

TEST_CASE("every ribbon button is one size, its label at most two lines under its icon") {
    app();
    QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/AtkinsonHyperlegible-Regular.ttf"));
    app().setStyleSheet(sa::app::theme::styleSheet());
    QObject owner;
    QMenu menu;
    menu.addAction(QStringLiteral("OpenStreetMap"));

    Ribbon ribbon;
    ribbon.addTab(QStringLiteral("Map"));
    RibbonGroup* navigate = ribbon.addGroup(QStringLiteral("Navigate"));
    navigate->add(action(&owner, QStringLiteral("Zoom In"), "zoom_in"));
    navigate->add(action(&owner, QStringLiteral("Zoom Out"), "zoom_out"));
    navigate->add(action(&owner, QStringLiteral("North Up"), "explore"));
    navigate->addMenu(QStringLiteral("Bookmarks"), QStringLiteral("bookmarks"), QStringLiteral("Bookmarks"), &menu);
    RibbonGroup* layer = ribbon.addGroup(QStringLiteral("Layer"));
    layer->addMenu(QStringLiteral("Basemap"), QStringLiteral("map"), QStringLiteral("Basemap"), &menu);
    layer->add(action(&owner, QStringLiteral("Download Area…"), "download_for_offline"));
    layer->add(action(&owner, QStringLiteral("Open Terrain Archive…"), "map"));
    ribbon.addTab(QStringLiteral("Range & Bearing"));
    ribbon.addGroup(QStringLiteral("Measure"))->add(action(&owner, QStringLiteral("Distance"), "straighten"));

    ribbon.resize(900, ribbon.sizeHint().height());
    ribbon.show();
    app().processEvents();

    const QList<QToolButton*> buttons = ribbon.findChildren<QToolButton*>();
    int height = -1;
    int checked = 0;
    for (const QToolButton* b : buttons) {
        if (b->property("role").toString() != QLatin1String("ribbon")) {
            continue;
        }
        if (height < 0) {
            height = b->height();
        }
        CHECK(b->height() == height);
        CHECK(b->toolButtonStyle() == Qt::ToolButtonTextUnderIcon);
        CHECK(b->text().count(QLatin1Char('\n')) <= 1);
        CHECK_FALSE(b->text().contains(QChar(0x2026)));
        ++checked;
    }
    CHECK(checked == 8);

    const auto labelOf = [&](const QString& oneLine) {
        for (const QToolButton* b : buttons) {
            if (QString(b->text()).replace(QLatin1Char('\n'), QLatin1Char(' ')) == oneLine) {
                return b->text();
            }
        }
        return QString();
    };
    CHECK(labelOf(QStringLiteral("Open Terrain Archive")).contains(QLatin1Char('\n')));
    CHECK(labelOf(QStringLiteral("Zoom In")) == QStringLiteral("Zoom\nIn"));

    CHECK(ribbon.showTab(QStringLiteral("range")));
    CHECK(ribbon.currentTab() == 1);
    ribbon.showTab(QStringLiteral("map"));

    if (const QString shot = qEnvironmentVariable("SA_RIBBON_SHOT"); !shot.isEmpty()) {
        ribbon.grab().save(shot);
    }
}
