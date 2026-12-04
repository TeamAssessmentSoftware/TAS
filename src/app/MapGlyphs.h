#pragma once

#include <QColor>
#include <QIcon>
#include <QImage>

namespace sa::app::glyphs {

QImage pointer(int index, int side, const QColor& ink);
QImage redX(int side);
QImage report(int side, const QColor& ink);
QIcon pointerIcon(int index, const QColor& ink);

}  // namespace sa::app::glyphs
