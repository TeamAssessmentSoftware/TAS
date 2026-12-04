#include "QrCode.h"

#include <QPainter>

#include <qrcodegen.hpp>

#include <algorithm>
#include <string>

namespace sa::app::qr {
namespace {

constexpr int kQuietZone = 2;

}  // namespace

QImage image(const QString& payload, int sizePx, bool dark) {
    if (payload.isEmpty() || sizePx <= 0) {
        return {};
    }
    const std::string text = payload.toStdString();
    const qrcodegen::QrCode code = qrcodegen::QrCode::encodeText(text.c_str(), qrcodegen::QrCode::Ecc::MEDIUM);
    const int modules = code.getSize() + kQuietZone * 2;
    const int scale = std::max(1, sizePx / modules);
    const int side = modules * scale;
    QImage img(side, side, QImage::Format_ARGB32_Premultiplied);
    img.fill(dark ? Qt::white : Qt::black);
    QPainter p(&img);
    p.setPen(Qt::NoPen);
    p.setBrush(dark ? Qt::black : Qt::white);
    for (int y = 0; y < code.getSize(); ++y) {
        for (int x = 0; x < code.getSize(); ++x) {
            if (code.getModule(x, y)) {
                p.drawRect((x + kQuietZone) * scale, (y + kQuietZone) * scale, scale, scale);
            }
        }
    }
    p.end();
    return img;
}

}  // namespace sa::app::qr
