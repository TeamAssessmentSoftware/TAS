#pragma once

#include <QColor>
#include <QImage>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QString>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <iterator>
#include <utility>

namespace sa::app::vehicleicons {

inline QString kindFor(const QString& icon) {
    const QString n = icon.trimmed().toLower();
    if (n == QLatin1String("flight") || n == QLatin1String("aircraft") || n == QLatin1String("airplane") ||
        n == QLatin1String("local_airport") || n == QLatin1String("jet") || n == QLatin1String("airliner")) {
        return QStringLiteral("jet");
    }
    if (n == QLatin1String("plane") || n == QLatin1String("light_aircraft") || n == QLatin1String("prop") ||
        n == QLatin1String("light")) {
        return QStringLiteral("plane");
    }
    if (n == QLatin1String("widebody") || n == QLatin1String("heavy") || n == QLatin1String("quadjet")) {
        return QStringLiteral("widebody");
    }
    if (n == QLatin1String("bizjet") || n == QLatin1String("business_jet")) {
        return QStringLiteral("bizjet");
    }
    if (n == QLatin1String("turboprop")) {
        return QStringLiteral("turboprop");
    }
    if (n == QLatin1String("glider") || n == QLatin1String("sailplane")) {
        return QStringLiteral("glider");
    }
    if (n == QLatin1String("fastjet") || n == QLatin1String("fighter")) {
        return QStringLiteral("fastjet");
    }
    if (n == QLatin1String("camera") || n == QLatin1String("cctv") || n == QLatin1String("traffic_camera")) {
        return QStringLiteral("camera");
    }
    if (n == QLatin1String("alpr") || n == QLatin1String("lpr")) {
        return QStringLiteral("alpr");
    }
    if (n == QLatin1String("ship") || n == QLatin1String("vessel") || n == QLatin1String("boat")) {
        return QStringLiteral("ship");
    }
    if (n == QLatin1String("helicopter") || n == QLatin1String("rotorcraft")) {
        return QStringLiteral("helicopter");
    }
    if (n == QLatin1String("drone") || n == QLatin1String("uav") || n == QLatin1String("uas") ||
        n == QLatin1String("quadcopter")) {
        return QStringLiteral("drone");
    }
    return {};
}

inline QString markerId(const QString& icon, const QString& colour) {
    const QString kind = kindFor(icon);
    return kind.isEmpty() ? icon : QStringLiteral("vehicle-%1:%2").arg(kind, colour);
}

inline void addClockwise(QPainterPath& p, QPolygonF poly) {
    double twiceArea = 0.0;
    for (qsizetype i = 0; i < poly.size(); ++i) {
        const QPointF& a = poly[i];
        const QPointF& b = poly[(i + 1) % poly.size()];
        twiceArea += a.x() * b.y() - b.x() * a.y();
    }
    if (twiceArea < 0.0) {
        std::reverse(poly.begin(), poly.end());
    }
    p.addPolygon(poly);
    p.closeSubpath();
}

inline QPainterPath mirrored(const std::initializer_list<QPointF>& half) {
    QPolygonF poly;
    for (const QPointF& pt : half) {
        poly << pt;
    }
    for (auto it = std::rbegin(half); it != std::rend(half); ++it) {
        poly << QPointF(24.0 - it->x(), it->y());
    }
    QPainterPath p;
    addClockwise(p, poly);
    return p;
}

inline QPainterPath wingPair(const std::initializer_list<QPointF>& left) {
    QPolygonF l;
    QPolygonF r;
    for (const QPointF& pt : left) {
        l << pt;
        r << QPointF(24.0 - pt.x(), pt.y());
    }
    QPainterPath p;
    p.setFillRule(Qt::WindingFill);
    addClockwise(p, l);
    addClockwise(p, r);
    return p;
}

inline QPainterPath shape(const QString& kind) {
    QPainterPath p;
    p.setFillRule(Qt::WindingFill);
    if (kind == QLatin1String("widebody")) {
        p.addRoundedRect(QRectF(10.6, 0.6, 2.8, 22.8), 1.4, 1.4);
        p.addPath(wingPair({{10.8, 8.2}, {0.4, 15.0}, {0.4, 16.6}, {10.8, 12.8}}));
        p.addRoundedRect(QRectF(4.9, 10.0, 2.0, 3.8), 1.0, 1.0);
        p.addRoundedRect(QRectF(17.1, 10.0, 2.0, 3.8), 1.0, 1.0);
        p.addPath(wingPair({{10.8, 18.8}, {5.8, 22.4}, {5.8, 23.4}, {10.8, 21.6}}));
        return p.simplified();
    }
    if (kind == QLatin1String("bizjet")) {
        p.addRoundedRect(QRectF(10.9, 2.6, 2.2, 18.4), 1.1, 1.1);
        p.addPath(wingPair({{11.0, 9.8}, {3.6, 14.0}, {3.6, 15.1}, {11.0, 13.0}}));
        p.addRoundedRect(QRectF(8.5, 14.6, 2.0, 3.8), 1.0, 1.0);
        p.addRoundedRect(QRectF(13.5, 14.6, 2.0, 3.8), 1.0, 1.0);
        p.addPath(wingPair({{11.0, 19.0}, {7.2, 21.3}, {7.2, 22.2}, {11.0, 20.9}}));
        return p.simplified();
    }
    if (kind == QLatin1String("turboprop")) {
        p.addRoundedRect(QRectF(10.9, 2.0, 2.2, 20.0), 1.1, 1.1);
        p.addRect(QRectF(1.4, 8.4, 21.2, 2.5));
        p.addRoundedRect(QRectF(5.9, 6.2, 2.0, 5.8), 1.0, 1.0);
        p.addRoundedRect(QRectF(16.1, 6.2, 2.0, 5.8), 1.0, 1.0);
        p.addRect(QRectF(4.6, 5.6, 4.6, 0.8));
        p.addRect(QRectF(14.8, 5.6, 4.6, 0.8));
        p.addRect(QRectF(7.4, 19.2, 9.2, 1.9));
        return p.simplified();
    }
    if (kind == QLatin1String("glider")) {
        p.addRoundedRect(QRectF(11.1, 5.4, 1.8, 15.0), 0.9, 0.9);
        p.addRoundedRect(QRectF(0.4, 9.0, 23.2, 2.0), 1.0, 1.0);
        p.addRect(QRectF(9.0, 18.6, 6.0, 1.3));
        return p.simplified();
    }
    if (kind == QLatin1String("camera")) {
        p.addEllipse(QPointF(12.0, 16.4), 5.2, 5.2);
        p.addPath(mirrored({{12.0, 9.4}, {5.2, 1.6}, {12.0, 1.6}}));
        return p;
    }
    if (kind == QLatin1String("alpr")) {
        p.addRoundedRect(QRectF(7.0, 11.6, 10.0, 10.0), 1.4, 1.4);
        p.addPath(mirrored({{12.0, 9.4}, {5.2, 1.6}, {12.0, 1.6}}));
        return p;
    }
    if (kind == QLatin1String("ship")) {
        return mirrored({{12.0, 1.2}, {14.0, 3.6}, {16.6, 8.6}, {16.6, 20.8}, {15.2, 22.8}, {12.0, 22.8}});
    }
    if (kind == QLatin1String("fastjet")) {
        return mirrored({{12.0, 0.8}, {11.1, 4.6}, {10.9, 9.0}, {4.2, 15.6}, {4.2, 17.0}, {10.6, 15.4},
                         {10.4, 18.6}, {7.2, 21.3}, {7.2, 22.6}, {11.3, 21.7}, {12.0, 22.8}});
    }
    if (kind == QLatin1String("jet")) {
        p.moveTo(21.0, 16.0);
        p.lineTo(21.0, 14.0);
        p.lineTo(13.0, 9.0);
        p.lineTo(13.0, 3.5);
        p.arcTo(QRectF(10.0, 2.0, 3.0, 3.0), 0.0, 180.0);
        p.lineTo(10.0, 9.0);
        p.lineTo(2.0, 14.0);
        p.lineTo(2.0, 16.0);
        p.lineTo(10.0, 13.5);
        p.lineTo(10.0, 19.0);
        p.lineTo(8.0, 20.5);
        p.lineTo(8.0, 22.0);
        p.lineTo(11.5, 21.0);
        p.lineTo(15.0, 22.0);
        p.lineTo(15.0, 20.5);
        p.lineTo(13.0, 19.0);
        p.lineTo(13.0, 13.5);
        p.closeSubpath();
        p.translate(0.5, 0.0);
        return p;
    }
    const double u = 24.0 / 32.0;
    if (kind == QLatin1String("plane")) {
        p.addEllipse(QRectF(13.8 * u, 3.5 * u, 4.4 * u, 25.0 * u));
        p.addRect(QRectF(2.0 * u, 10.0 * u, 28.0 * u, 4.2 * u));
        p.addRect(QRectF(9.5 * u, 25.0 * u, 13.0 * u, 3.0 * u));
        p.addRect(QRectF(12.0 * u, 2.2 * u, 8.0 * u, 1.4 * u));
        return p;
    }
    if (kind == QLatin1String("helicopter")) {
        p.addEllipse(QRectF(11.4 * u, 6.2 * u, 9.2 * u, 13.6 * u));
        p.addRect(QRectF(15.0 * u, 18.0 * u, 2.0 * u, 11.0 * u));
        p.addRect(QRectF(12.0 * u, 27.5 * u, 8.0 * u, 1.8 * u));
        QPainterPath blades;
        blades.moveTo(4.0 * u, 1.5 * u);
        blades.lineTo(28.0 * u, 24.5 * u);
        blades.moveTo(28.0 * u, 1.5 * u);
        blades.lineTo(4.0 * u, 24.5 * u);
        QPainterPathStroker stroker;
        stroker.setWidth(1.8 * u);
        stroker.setCapStyle(Qt::RoundCap);
        p.addPath(stroker.createStroke(blades));
        return p;
    }
    QPainterPath frame;
    const double c = 12.0;
    const double arm = 24.0 * 0.3;
    for (const auto& [dx, dy] : {std::pair{-1.0, -1.0}, std::pair{1.0, -1.0}, std::pair{1.0, 1.0}, std::pair{-1.0, 1.0}}) {
        frame.moveTo(c, c);
        frame.lineTo(c + dx * arm, c + dy * arm);
    }
    QPainterPathStroker arms;
    arms.setWidth(24.0 * 0.08);
    arms.setCapStyle(Qt::RoundCap);
    p.addPath(arms.createStroke(frame));
    QPainterPath rotors;
    for (const auto& [dx, dy] : {std::pair{-1.0, -1.0}, std::pair{1.0, -1.0}, std::pair{1.0, 1.0}, std::pair{-1.0, 1.0}}) {
        rotors.addEllipse(QPointF(c + dx * arm, c + dy * arm), 24.0 * 0.15, 24.0 * 0.15);
    }
    QPainterPathStroker rings;
    rings.setWidth(24.0 * 0.06);
    p.addPath(rings.createStroke(rotors));
    QPainterPath nose;
    nose.moveTo(c, c - 24.0 * 0.16);
    nose.lineTo(c + 24.0 * 0.11, c + 24.0 * 0.1);
    nose.lineTo(c - 24.0 * 0.11, c + 24.0 * 0.1);
    nose.closeSubpath();
    p.addPath(nose);
    return p;
}

inline QImage image(const QString& markerId, double px, double dpr) {
    const QString kind = markerId.section(QLatin1Char(':'), 0, 0).mid(8);
    QColor colour(markerId.section(QLatin1Char(':'), 1));
    if (!colour.isValid()) {
        colour = QColor(0xF9, 0x73, 0x16);
    }
    const int side = static_cast<int>(std::ceil(px * dpr));
    QImage img(side, side, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(side / 24.0, side / 24.0);
    const QPainterPath path = shape(kind);
    p.setPen(QPen(QColor(0, 0, 0, 220), 1.6, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.setBrush(Qt::NoBrush);
    p.drawPath(path);
    p.setPen(Qt::NoPen);
    p.setBrush(colour);
    p.drawPath(path);
    return img;
}

}  // namespace sa::app::vehicleicons
