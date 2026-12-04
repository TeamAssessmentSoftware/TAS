#include "MapGlyphs.h"

#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

namespace sa::app::glyphs {
namespace {

void stroke(QPainter& p, const QPainterPath& path, const QColor& ink, double width) {
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(QColor(0, 0, 0, 220), width + 2.2, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(path);
    p.setPen(QPen(ink, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(path);
}

}  // namespace

QImage pointer(int index, int side, const QColor& ink) {
    QImage img(side, side, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(side / 32.0, side / 32.0);
    QPainterPath cross;
    cross.addEllipse(QPointF(14.0, 14.0), 7.5, 7.5);
    cross.moveTo(14.0, 2.0);
    cross.lineTo(14.0, 9.0);
    cross.moveTo(14.0, 19.0);
    cross.lineTo(14.0, 26.0);
    cross.moveTo(2.0, 14.0);
    cross.lineTo(9.0, 14.0);
    cross.moveTo(19.0, 14.0);
    cross.lineTo(26.0, 14.0);
    stroke(p, cross, ink, 1.8);
    p.setPen(Qt::NoPen);
    p.setBrush(ink);
    p.drawEllipse(QPointF(14.0, 14.0), 1.8, 1.8);
    if (index > 0) {
        QFont f;
        f.setPixelSize(12);
        f.setBold(true);
        QPainterPath digit;
        digit.addText(QPointF(23.0, 31.0), f, QString::number(index));
        p.setPen(QPen(QColor(0, 0, 0, 230), 2.4));
        p.setBrush(Qt::NoBrush);
        p.drawPath(digit);
        p.setPen(Qt::NoPen);
        p.setBrush(ink);
        p.drawPath(digit);
    }
    return img;
}

QImage redX(int side) {
    QImage img(side, side, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(side / 24.0, side / 24.0);
    QPainterPath x;
    x.moveTo(5.0, 5.0);
    x.lineTo(19.0, 19.0);
    x.moveTo(19.0, 5.0);
    x.lineTo(5.0, 19.0);
    stroke(p, x, QColor(0xFF, 0x1E, 0x1E), 2.6);
    return img;
}

QImage report(int side, const QColor& ink) {
    QImage img(side, side, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(side / 24.0, side / 24.0);
    QPainterPath page;
    page.addRoundedRect(QRectF(5.0, 2.5, 14.0, 19.0), 1.2, 1.2);
    p.setPen(QPen(QColor(0, 0, 0, 220), 3.0));
    p.setBrush(QColor(0x1E, 0x1E, 0x1E));
    p.drawPath(page);
    p.setPen(QPen(ink, 1.4));
    p.setBrush(Qt::NoBrush);
    p.drawPath(page);
    for (double y : {7.0, 10.5, 14.0, 17.5}) {
        p.drawLine(QPointF(8.0, y), QPointF(16.0, y));
    }
    return img;
}

QIcon pointerIcon(int index, const QColor& ink) {
    QIcon icon;
    icon.addPixmap(QPixmap::fromImage(pointer(index, 64, ink)));
    return icon;
}

}  // namespace sa::app::glyphs
