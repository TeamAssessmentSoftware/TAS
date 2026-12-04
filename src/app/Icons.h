// The application's icons

#pragma once

#include <QColor>
#include <QIcon>
#include <QPixmap>
#include <QString>

namespace sa::app::icons {

// One glyph at `px` logical pixels in `color`.
QPixmap pixmap(const QString& name, int px, const QColor& colour);

// A glyph for a control.
QIcon icon(const QString& name);

// Draws a glyph in the given colors.
QIcon icon(const QString& name, const QColor& rest, const QColor& hover, const QColor& checked);

// Two glyphs for a control's two states.
QIcon toggle(const QString& on, const QString& off, const QColor& onColour, const QColor& offColour);

}  // namespace sa::app::icons
