#include "MarkerSymbols.h"

#include <QFile>
#include <QFont>
#include <QFontMetricsF>
#include <QPainter>
#include <QRegularExpression>
#include <QPainterPath>
#include <QPixmap>
#include <QSvgRenderer>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <set>

namespace sa::app::markersymbols {

namespace {

const QColor kHalo(255, 255, 255, 235);
const QColor kInk(2, 6, 23, 140);
const QColor kShadow(2, 6, 23, 70);
constexpr double kCx = 36.0;
constexpr double kCy = 44.0;

void disc(QPainter& p, double r, const QColor& c) {
    p.setPen(Qt::NoPen);
    p.setBrush(c);
    p.drawEllipse(QPointF(kCx, kCy), r, r);
}

void ring(QPainter& p, double r, double width, const QColor& c) {
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(c, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawEllipse(QPointF(kCx, kCy), r, r);
}

void stroke(QPainter& p, const QPainterPath& path, double width, const QColor& c) {
    p.setBrush(Qt::NoBrush);
    p.setPen(QPen(c, width, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.drawPath(path);
}

void drawPoint(QPainter& p, const QString& id, const QColor& colour) {
    p.save();
    p.translate(0.0, 1.5);
    if (id == QLatin1String("pt_dot")) {
        disc(p, 15.5, kShadow);
    } else if (id == QLatin1String("pt_ring") || id == QLatin1String("pt_ring_dot")) {
        ring(p, 13.0, 9.0, kShadow);
    } else if (id == QLatin1String("pt_target")) {
        ring(p, 15.0, 6.5, kShadow);
    }
    p.restore();

    if (id == QLatin1String("pt_dot")) {
        disc(p, 15.0, kHalo);
        disc(p, 12.5, colour);
        ring(p, 12.5, 1.4, kInk);
    } else if (id == QLatin1String("pt_ring")) {
        ring(p, 13.0, 8.0, kHalo);
        ring(p, 13.0, 5.0, colour);
    } else if (id == QLatin1String("pt_ring_dot")) {
        ring(p, 13.0, 8.0, kHalo);
        ring(p, 13.0, 4.5, colour);
        disc(p, 6.0, kHalo);
        disc(p, 4.5, colour);
    } else if (id == QLatin1String("pt_crosshair")) {
        ring(p, 12.0, 6.0, kHalo);
        ring(p, 12.0, 3.2, colour);
        QPainterPath ticks;
        const std::pair<double, double> directions[] = {{0.0, -1.0}, {0.0, 1.0}, {-1.0, 0.0}, {1.0, 0.0}};
        for (const auto& [dx, dy] : directions) {
            ticks.moveTo(kCx + dx * 7.0, kCy + dy * 7.0);
            ticks.lineTo(kCx + dx * 20.0, kCy + dy * 20.0);
        }
        stroke(p, ticks, 5.5, kHalo);
        stroke(p, ticks, 3.0, colour);
    } else if (id == QLatin1String("pt_target")) {
        ring(p, 15.0, 5.5, kHalo);
        ring(p, 15.0, 3.0, colour);
        ring(p, 8.5, 5.5, kHalo);
        ring(p, 8.5, 3.0, colour);
        disc(p, 4.0, kHalo);
        disc(p, 2.6, colour);
    } else if (id.startsWith(QLatin1String("pt_arrow"))) {
        const double width = id == QLatin1String("pt_arrow_thin") ? 4.5 : id == QLatin1String("pt_arrow") ? 7.0 : 9.5;
        QPainterPath arrow;
        arrow.moveTo(kCx, kCy + 15.0);
        arrow.lineTo(kCx, kCy - 15.0);
        arrow.moveTo(kCx - 11.0, kCy - 4.0);
        arrow.lineTo(kCx, kCy - 16.0);
        arrow.lineTo(kCx + 11.0, kCy - 4.0);
        stroke(p, arrow, width + 3.5, kHalo);
        stroke(p, arrow, width, colour);
    } else {
        disc(p, 12.5, colour);
    }
}

struct Pin {
    std::unique_ptr<QSvgRenderer> svg;
    QString letter;
};

const Pin* pinFor(const QString& id) {
    static auto* cache = new std::map<QString, Pin>;
    auto it = cache->find(id);
    if (it == cache->end()) {
        Pin pin;
        QFile file(QStringLiteral(":/pins/%1.svg").arg(id));
        QByteArray bytes = file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
        static const QRegularExpression textRe(QStringLiteral("<text[^>]*>([^<]*)</text>"));
        const auto match = textRe.match(QString::fromUtf8(bytes));
        if (match.hasMatch()) {
            pin.letter = match.captured(1).trimmed();
            bytes = QString::fromUtf8(bytes).remove(match.capturedStart(0), match.capturedLength(0)).toUtf8();
        }
        pin.svg = std::make_unique<QSvgRenderer>(bytes);
        it = cache->emplace(id, std::move(pin)).first;
    }
    return it->second.svg && it->second.svg->isValid() ? &it->second : nullptr;
}

}  // namespace

const std::vector<Category>& categories() {
    static const std::vector<Category> all{
        {QStringLiteral("Points"),
         {{QStringLiteral("pt_dot"), QStringLiteral("Dot")},
          {QStringLiteral("pt_ring"), QStringLiteral("Circle")},
          {QStringLiteral("pt_ring_dot"), QStringLiteral("Circle Dot")},
          {QStringLiteral("pt_crosshair"), QStringLiteral("Crosshair")},
          {QStringLiteral("pt_target"), QStringLiteral("Target")},
          {QStringLiteral("pt_arrow_thin"), QStringLiteral("Arrow")},
          {QStringLiteral("pt_arrow"), QStringLiteral("Arrow Bold")},
          {QStringLiteral("pt_arrow_bold"), QStringLiteral("Arrow Heavy")}}},
        {QStringLiteral("Navigation"),
         {{QStringLiteral("waypoint"), QStringLiteral("Waypoint")},
          {QStringLiteral("flag"), QStringLiteral("Flag")},
          {QStringLiteral("camp"), QStringLiteral("Camp")},
          {QStringLiteral("summit"), QStringLiteral("Summit")},
          {QStringLiteral("trailhead"), QStringLiteral("Trailhead")},
          {QStringLiteral("viewpoint"), QStringLiteral("Viewpoint")},
          {QStringLiteral("signpost"), QStringLiteral("Signpost")}}},
        {QStringLiteral("Hazards"),
         {{QStringLiteral("alert"), QStringLiteral("Alert")},
          {QStringLiteral("hazard"), QStringLiteral("Hazard")},
          {QStringLiteral("danger_nogo"), QStringLiteral("No-Go")},
          {QStringLiteral("restricted"), QStringLiteral("Restricted")},
          {QStringLiteral("cliff_drop"), QStringLiteral("Cliff")},
          {QStringLiteral("washout"), QStringLiteral("Washout")}}},
        {QStringLiteral("Safety & Facilities"),
         {{QStringLiteral("first_aid"), QStringLiteral("First Aid")},
          {QStringLiteral("safe_zone"), QStringLiteral("Safe Zone")},
          {QStringLiteral("shelter"), QStringLiteral("Shelter")},
          {QStringLiteral("ranger_station"), QStringLiteral("Ranger")},
          {QStringLiteral("parking"), QStringLiteral("Parking")},
          {QStringLiteral("restroom"), QStringLiteral("Restroom")},
          {QStringLiteral("fuel_gas"), QStringLiteral("Fuel")}}},
        {QStringLiteral("Water & Fishing"),
         {{QStringLiteral("water"), QStringLiteral("Water")},
          {QStringLiteral("stream"), QStringLiteral("Stream")},
          {QStringLiteral("lake_pond"), QStringLiteral("Lake")},
          {QStringLiteral("boat_launch"), QStringLiteral("Boat Launch")},
          {QStringLiteral("fishing_spot"), QStringLiteral("Fishing")},
          {QStringLiteral("rod_cast"), QStringLiteral("Casting")},
          {QStringLiteral("catch_trophy"), QStringLiteral("Trophy")}}},
        {QStringLiteral("Hunting"),
         {{QStringLiteral("game_animal"), QStringLiteral("Game")},
          {QStringLiteral("buck_deer"), QStringLiteral("Buck")},
          {QStringLiteral("shot_kill"), QStringLiteral("Harvest")},
          {QStringLiteral("stand_blind"), QStringLiteral("Stand")},
          {QStringLiteral("trail_camera"), QStringLiteral("Trail Cam")}}},
        {QStringLiteral("Survey & Recon"),
         {{QStringLiteral("compass"), QStringLiteral("Compass")},
          {QStringLiteral("survey_point"), QStringLiteral("Survey")},
          {QStringLiteral("grid_area"), QStringLiteral("Grid Area")},
          {QStringLiteral("photo_pin"), QStringLiteral("Photo")},
          {QStringLiteral("note_report"), QStringLiteral("Note")},
          {QStringLiteral("checklist"), QStringLiteral("Checklist")},
          {QStringLiteral("inspection"), QStringLiteral("Inspection")}}},
        {QStringLiteral("Status & POI"),
         {{QStringLiteral("person"), QStringLiteral("Person")},
          {QStringLiteral("gps_location"), QStringLiteral("GPS Fix")},
          {QStringLiteral("star_poi"), QStringLiteral("POI")},
          {QStringLiteral("favorite"), QStringLiteral("Favorite")},
          {QStringLiteral("visited"), QStringLiteral("Visited")},
          {QStringLiteral("unvisited"), QStringLiteral("Unvisited")},
          {QStringLiteral("archived"), QStringLiteral("Archived")}}},
        {QStringLiteral("Access & Labels"),
         {{QStringLiteral("access_gate"), QStringLiteral("Gate")},
          {QStringLiteral("gate_closure"), QStringLiteral("Gate Closed")},
          {QStringLiteral("label_a"), QStringLiteral("Label A")},
          {QStringLiteral("label_b"), QStringLiteral("Label B")}}},
    };
    return all;
}

bool known(const QString& id) {
    static const std::set<QString> ids = [] {
        std::set<QString> out;
        for (const Category& c : categories()) {
            for (const Symbol& s : c.symbols) out.insert(s.id);
        }
        return out;
    }();
    return ids.count(id) > 0;
}

bool isPointSymbol(const QString& id) { return id.startsWith(QLatin1String("pt_")) && known(id); }

QString labelOf(const QString& id) {
    for (const Category& c : categories()) {
        for (const Symbol& s : c.symbols) {
            if (s.id == id) return s.label;
        }
    }
    return id;
}

QImage render(const QString& id, const QColor& colour, double scale) {
    const QString symbol = known(id) ? id : QString::fromLatin1(kDefault);
    const int w = std::max(1, static_cast<int>(std::ceil(kArtWidth * scale)));
    const int h = std::max(1, static_cast<int>(std::ceil(kArtHeight * scale)));
    QImage img(w, h, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.setRenderHint(QPainter::SmoothPixmapTransform);
    p.scale(scale, scale);
    if (isPointSymbol(symbol)) {
        drawPoint(p, symbol, colour.isValid() ? colour : QColor(0xEF, 0x44, 0x44));
    } else if (const Pin* pin = pinFor(symbol)) {
        pin->svg->render(&p, QRectF(0.0, 0.0, kArtWidth, kArtHeight));
        if (!pin->letter.isEmpty()) {
            QFont font(QStringLiteral("Atkinson Hyperlegible"));
            font.setBold(true);
            font.setPixelSize(22);
            p.setFont(font);
            p.setPen(Qt::white);
            const double width = QFontMetricsF(font).horizontalAdvance(pin->letter);
            p.drawText(QPointF(kCx - width / 2.0, 40.0), pin->letter);
        }
    } else {
        drawPoint(p, QString::fromLatin1(kDefault), colour);
    }
    p.end();
    return img;
}

QIcon icon(const QString& id, const QColor& colour, int px) {
    const double scale = px / kArtHeight;
    QImage img = render(id, colour, scale * 2.0);
    img.setDevicePixelRatio(2.0);
    return QIcon(QPixmap::fromImage(img));
}

double anchorY(const QString& id) {
    const QString symbol = known(id) ? id : QString::fromLatin1(kDefault);
    return isPointSymbol(symbol) ? 0.5 : kPinTipY / kArtHeight;
}

}  // namespace sa::app::markersymbols
