// The pieces the side panels are built from.

#pragma once

#include <QFont>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QString>
#include <QWidget>

#include <functional>

#include "Theme.h"

namespace sa::app::kit {

// A section heading with an optional control.
inline QWidget* sectionHeading(const QString& title, QWidget* trailing = nullptr) {
    auto* row = new QWidget;
    row->setProperty("role", "sectionRow");
    row->setAttribute(Qt::WA_StyledBackground);
    row->setMinimumHeight(28);
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(11, 0, 6, 0);
    line->setSpacing(6);
    auto* label = new QLabel(title);
    label->setProperty("role", "section");
    label->setFont(theme::ui(13, QFont::DemiBold));
    line->addWidget(label, 1);
    if (trailing != nullptr) {
        line->addWidget(trailing);
    }
    return row;
}

// A value's kind.
inline QLabel* caption(const QString& text) {
    auto* l = new QLabel(text);
    l->setProperty("role", "caption");
    l->setFont(theme::ui(theme::kFontSmall));
    return l;
}

// A value somebody reads, and may copy into a log.
inline QLabel* value(const QString& text = QString()) {
    auto* l = new QLabel(text);
    l->setProperty("role", "value");
    l->setFont(theme::ui(12, QFont::DemiBold));
    l->setTextInteractionFlags(Qt::TextSelectableByMouse);
    l->setWordWrap(true);
    return l;
}

// A line of help under a control, wrapped to the panel's width.
inline QLabel* hint(const QString& text) {
    auto* l = new QLabel(text);
    l->setProperty("role", "hint");
    l->setFont(theme::ui(theme::kFontSmall));
    l->setWordWrap(true);
    return l;
}

// A row the whole of which is a button.
class ClickRow : public QFrame {
public:
    explicit ClickRow(const QString& objectName, QWidget* parent = nullptr) : QFrame(parent) {
        setObjectName(objectName);
        setAttribute(Qt::WA_Hover);  // Enables the hover style.
        setCursor(Qt::PointingHandCursor);
    }

    std::function<void()> onClick;

protected:
    void mouseReleaseEvent(QMouseEvent* e) override {
        QFrame::mouseReleaseEvent(e);
        if (e->button() == Qt::LeftButton && rect().contains(e->position().toPoint()) && onClick) {
            onClick();
        }
    }
};

}  // namespace sa::app::kit
