#pragma once

#include <QIcon>
#include <QImage>
#include <QPointF>
#include <QString>

#include "sa/milsym/Milsym.h"

namespace sa::app::milsymbols {

struct Rendered {
    QImage image;
    QPointF anchor;
    bool valid = false;
};

Rendered render(const milsym::Symbol& symbol, double size, double devicePixelRatio = 1.0);
QString svg(const milsym::Symbol& symbol, double size);
QIcon icon(const QString& sidc, int px = 28);
bool available();

}
