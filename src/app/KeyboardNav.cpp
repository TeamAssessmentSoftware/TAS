#include "KeyboardNav.h"

#include <QAbstractButton>
#include <QApplication>
#include <QKeyEvent>
#include <QPainter>
#include <QPointer>
#include <QTabBar>

#include "Theme.h"

namespace sa::app {

KeyboardNav::KeyboardNav(QWidget* window) : QWidget(window) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);
    hide();
    qApp->installEventFilter(this);
    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now) { follow(now); });
}

void KeyboardNav::follow(QWidget* now) {
    const bool control = qobject_cast<QAbstractButton*>(now) != nullptr || qobject_cast<QTabBar*>(now) != nullptr;
    if (!control || now->window() != window()) {
        hide();
        return;
    }
    setGeometry(QRect(now->mapTo(window(), QPoint(0, 0)), now->size()));
    show();
    raise();
}

void KeyboardNav::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setPen(QPen(theme::kAccent, 2.0));
    p.drawRect(rect().adjusted(1, 1, -1, -1));
}

bool KeyboardNav::eventFilter(QObject* watched, QEvent* e) {
    if (e->type() == QEvent::KeyPress) {
        const int key = static_cast<QKeyEvent*>(e)->key();
        auto* button = qobject_cast<QAbstractButton*>(watched);
        if (button != nullptr && button->hasFocus() && (key == Qt::Key_Return || key == Qt::Key_Enter)) {
            button->click();
            return true;
        }
    } else if (e->type() == QEvent::MouseButtonPress) {
        hide();
    }
    return false;
}

bool KeyboardNav::enter(QWidget* region) {
    if (region == nullptr || !region->isVisible()) {
        return false;
    }
    if ((region->focusPolicy() & Qt::TabFocus) != 0) {
        region->setFocus(Qt::TabFocusReason);
        return true;
    }
    for (QWidget* child : region->findChildren<QWidget*>()) {
        if (child->isVisible() && child->isEnabled() && (child->focusPolicy() & Qt::TabFocus) != 0) {
            child->setFocus(Qt::TabFocusReason);
            return true;
        }
    }
    return false;
}

void KeyboardNav::cycle(const std::vector<QWidget*>& regions, int step) {
    const int count = static_cast<int>(regions.size());
    const QWidget* now = QApplication::focusWidget();
    int at = 0;
    for (int i = 0; i < count; ++i) {
        const QWidget* region = regions[static_cast<std::size_t>(i)];
        if (now != nullptr && region != nullptr && (region == now || region->isAncestorOf(now))) {
            at = i;
        }
    }
    for (int i = 1; i <= count; ++i) {
        if (enter(regions[static_cast<std::size_t>(((at + step * i) % count + count) % count)])) {
            return;
        }
    }
}

}  // namespace sa::app
