#pragma once

#include <QImage>
#include <QString>

namespace sa::app::qr {

QImage image(const QString& payload, int sizePx, bool dark = true);

}  // namespace sa::app::qr
