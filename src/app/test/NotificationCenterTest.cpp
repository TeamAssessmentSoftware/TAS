#include <catch2/catch_test_macros.hpp>

#include <QApplication>
#include <QFrame>
#include <QToolButton>
#include <QWidget>

#include "NotificationCenter.h"

using sa::app::NotificationCenter;
using sa::app::NotificationPanel;
using sa::app::ToastStack;

namespace {

QApplication& app() {
    static int argc = 1;
    static char name[] = "notification_center_test";
    static char* argv[] = {name, nullptr};
    static QApplication a(argc, argv);
    return a;
}

int toastsIn(const QWidget* stack) {
    int count = 0;
    for (const QFrame* f : stack->findChildren<QFrame*>(QStringLiteral("Toast"), Qt::FindDirectChildrenOnly)) {
        if (!f->isHidden()) {
            ++count;
        }
    }
    return count;
}

}  // namespace

TEST_CASE("notices are newest first, stay unread until marked read, and run their action when opened") {
    app();
    NotificationCenter center;
    int changes = 0;
    QObject::connect(&center, &NotificationCenter::changed, [&] { ++changes; });
    int opened = 0;
    center.add(QStringLiteral("Harbor-55 connected"), QStringLiteral("Nearby TAK"));
    center.add(QStringLiteral("Condor-74"), QStringLiteral("On my way"), [&] { ++opened; });
    CHECK(center.unread() == 2);
    CHECK(center.notices().front().title == QStringLiteral("Condor-74"));
    CHECK(changes == 2);

    center.open(0);
    CHECK(opened == 1);
    CHECK(center.unread() == 2);
    center.open(0);
    CHECK(opened == 2);
    CHECK(center.unread() == 2);

    center.remove(1);
    CHECK(center.notices().size() == 1);
    CHECK(center.unread() == 1);
    center.remove(5);
    CHECK(center.notices().size() == 1);

    center.markAllRead();
    CHECK(center.unread() == 0);
    center.clear();
    CHECK(center.notices().empty());
    center.open(3);
    CHECK(opened == 2);
}

TEST_CASE("the list keeps the newest hundred and the unread count stays true") {
    app();
    NotificationCenter center;
    for (int i = 0; i < 130; ++i) {
        center.add(QStringLiteral("n%1").arg(i), QString());
    }
    CHECK(center.notices().size() == NotificationCenter::kMaxNotices);
    CHECK(center.unread() == static_cast<int>(NotificationCenter::kMaxNotices));
    CHECK(center.notices().front().title == QStringLiteral("n129"));
    CHECK(center.notices().back().title == QStringLiteral("n30"));
}

TEST_CASE("toasts sit at the top right of the map and never stack more than three") {
    app();
    QWidget host;
    host.resize(900, 600);
    host.show();
    ToastStack stack(&host);
    int clicked = 0;
    for (int i = 0; i < 5; ++i) {
        stack.push(QStringLiteral("Title %1").arg(i), QStringLiteral("Body"), [&] { ++clicked; });
        app().processEvents();
    }
    CHECK(toastsIn(&stack) <= ToastStack::kMaxToasts);
    CHECK(stack.isVisible());
    CHECK(stack.geometry().right() <= host.width() - ToastStack::kMargin + 1);
    CHECK(stack.geometry().top() == ToastStack::kMargin);
    CHECK(stack.width() == ToastStack::kWidth);
}

TEST_CASE("the list opens under its button and grows with what is in it") {
    app();
    QWidget window;
    window.resize(800, 500);
    auto* bell = new QToolButton(&window);
    bell->setGeometry(700, 0, 40, 40);
    window.show();
    NotificationCenter center;
    NotificationPanel panel(&center, &window);

    center.add(QStringLiteral("One"), QStringLiteral("first"));
    panel.popUpUnder(bell);
    app().processEvents();
    REQUIRE(panel.isVisible());
    const int one = panel.height();
    panel.hide();
    CHECK(center.unread() == 1);

    center.add(QStringLiteral("Two"), QStringLiteral("second"));
    center.add(QStringLiteral("Three"), QStringLiteral("third"));
    panel.popUpUnder(bell);
    app().processEvents();
    CHECK(panel.height() > one);
    panel.hide();
}
