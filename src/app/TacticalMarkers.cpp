#include "TacticalMarkers.h"

#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

#include <algorithm>
#include <cmath>

#include "MilSymbols.h"
#include "sa/geo/Geodesy.h"
#include "sa/geo/Measure.h"
#include "sa/milsym/Milsym.h"

namespace sa::app::tactical {

QString label(Affiliation affiliation) {
    switch (affiliation) {
        case Affiliation::Unknown: return QStringLiteral("Unknown");
        case Affiliation::Neutral: return QStringLiteral("Neutral");
        case Affiliation::Hostile: return QStringLiteral("Hostile");
        case Affiliation::Friend: return QStringLiteral("Friendly");
    }
    return {};
}

QString cotType(Affiliation affiliation) {
    switch (affiliation) {
        case Affiliation::Unknown: return QStringLiteral("a-u-G");
        case Affiliation::Neutral: return QStringLiteral("a-n-G");
        case Affiliation::Hostile: return QStringLiteral("a-h-G");
        case Affiliation::Friend: return QStringLiteral("a-f-G");
    }
    return {};
}

QColor colour(Affiliation affiliation) {
    switch (affiliation) {
        case Affiliation::Unknown: return {0xFF, 0xFF, 0x80};
        case Affiliation::Neutral: return {0xAA, 0xFF, 0xAA};
        case Affiliation::Hostile: return {0xFF, 0x80, 0x80};
        case Affiliation::Friend: return {0x80, 0xE0, 0xFF};
    }
    return {};
}

QString letter(Affiliation affiliation) {
    switch (affiliation) {
        case Affiliation::Unknown: return QStringLiteral("U");
        case Affiliation::Neutral: return QStringLiteral("N");
        case Affiliation::Hostile: return QStringLiteral("R");
        case Affiliation::Friend: return QStringLiteral("F");
    }
    return {};
}

QString symbolId(Affiliation affiliation) { return QStringLiteral("cot_") + cotType(affiliation); }

bool isSymbol(const QString& id) { return id.startsWith(QLatin1String("cot_a-")) && id.size() > 6; }

std::optional<QString> cotTypeOf(const QString& symbolId) {
    if (!isSymbol(symbolId)) {
        return std::nullopt;
    }
    return symbolId.mid(4);
}

std::optional<Affiliation> affiliationOf(const QString& cotTypeOrSymbol) {
    const QString type = cotTypeOrSymbol.startsWith(QLatin1String("cot_")) ? cotTypeOrSymbol.mid(4) : cotTypeOrSymbol;
    if (!type.startsWith(QLatin1String("a-")) || type.size() < 3) {
        return std::nullopt;
    }
    switch (type.at(2).toLatin1()) {
        case 'f':
        case 'a':
            return Affiliation::Friend;
        case 'h':
        case 's':
        case 'j':
        case 'k':
            return Affiliation::Hostile;
        case 'n':
            return Affiliation::Neutral;
        case 'u':
        case 'p':
            return Affiliation::Unknown;
        default:
            return std::nullopt;
    }
}

QString markerName(Affiliation affiliation, const QDateTime& when) {
    return QStringLiteral("%1.%2.%3")
        .arg(letter(affiliation), when.toString(QStringLiteral("dd")), when.toString(QStringLiteral("HHmmss")));
}

QString markerName(const QString& prefix, int index) { return QStringLiteral("%1 %2").arg(prefix.trimmed()).arg(index); }

QImage frame(Affiliation affiliation, double px, double devicePixelRatio) {
    const double dpr = std::max(devicePixelRatio, 1.0);
    const int side = static_cast<int>(std::ceil(px * dpr));
    QImage image(side, side, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter p(&image);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(side / 24.0, side / 24.0);
    p.setPen(QPen(QColor(0x10, 0x10, 0x10), 1.1));
    p.setBrush(colour(affiliation));
    switch (affiliation) {
        case Affiliation::Hostile:
            p.drawPolygon(QPolygonF{QPointF(12.0, 1.5), QPointF(22.5, 12.0), QPointF(12.0, 22.5), QPointF(1.5, 12.0)});
            break;
        case Affiliation::Friend:
            p.drawRect(QRectF(1.5, 5.5, 21.0, 13.0));
            break;
        case Affiliation::Neutral:
            p.drawRect(QRectF(3.5, 3.5, 17.0, 17.0));
            break;
        case Affiliation::Unknown: {
            QPainterPath clover;
            clover.addEllipse(QPointF(12.0, 6.8), 5.4, 5.4);
            clover.addEllipse(QPointF(12.0, 17.2), 5.4, 5.4);
            clover.addEllipse(QPointF(6.8, 12.0), 5.4, 5.4);
            clover.addEllipse(QPointF(17.2, 12.0), 5.4, 5.4);
            clover.addRect(QRectF(7.0, 7.0, 10.0, 10.0));
            clover.setFillRule(Qt::WindingFill);
            p.drawPath(clover.simplified());
            break;
        }
    }
    p.end();
    image.setDevicePixelRatio(dpr);
    return image;
}

QImage symbolImage(const QString& symbolId, double px, double devicePixelRatio) {
    const std::optional<QString> type = cotTypeOf(symbolId);
    if (!type) {
        return {};
    }
    if (const auto sidc = milsym::sidcFromCotType(type->toStdString())) {
        milsym::Symbol symbol;
        symbol.sidc = *sidc;
        const milsymbols::Rendered r = milsymbols::render(symbol, px * 0.62, std::max(devicePixelRatio, 1.0));
        if (!r.image.isNull()) {
            return r.image;
        }
    }
    const std::optional<Affiliation> affiliation = affiliationOf(*type);
    return frame(affiliation.value_or(Affiliation::Unknown), px, devicePixelRatio);
}

QIcon icon(Affiliation affiliation, int px) {
    QIcon out;
    for (const double ratio : {1.0, 2.0}) {
        out.addPixmap(QPixmap::fromImage(frame(affiliation, px, ratio)));
    }
    return out;
}

double magneticBearing(double fromLat, double fromLon, double toLat, double toLon) {
    const double trueBearing = geo::initialBearingDeg(geo::LatLng{fromLat, fromLon}, geo::LatLng{toLat, toLon});
    return std::fmod(trueBearing - geo::declinationDeg(fromLat, fromLon) + 720.0, 360.0);
}

QString rangeBearing(double fromLat, double fromLon, double toLat, double toLon, bool metric) {
    const double metres = geo::distanceMeters(fromLat, fromLon, toLat, toLon);
    const long degrees = std::lround(magneticBearing(fromLat, fromLon, toLat, toLon)) % 360;
    return QStringLiteral("%1  %2°M").arg(QString::fromStdString(geo::formatDistance(metres, metric))).arg(degrees);
}

}  // namespace sa::app::tactical
