#include "PointInfoPane.h"
#include "Product.h"

#include <QAction>
#include <QClipboard>
#include <QMenu>
#include <QUrl>
#include <QDateTime>
#include <QGridLayout>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSettings>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QSvgRenderer>
#include <QTimeZone>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <map>
#include <string>

#include "Icons.h"
#include "PanelKit.h"
#include "Theme.h"
#include "WeatherFeed.h"
#include "sa/geo/FieldCalc.h"
#include "sa/geo/Format.h"
#include "sa/gis/Conditions.h"
#include "sa/geo/Measure.h"
#include "sa/geo/Sun.h"
#include "sa/geo/Utm.h"
#include "sa/js/Number.h"
#include "ExternalLinks.h"

namespace sa::app {
namespace {

QWidget* inset(QWidget* w) {
    auto* box = new QWidget;
    auto* line = new QVBoxLayout(box);
    line->setContentsMargins(14, 0, 14, 0);
    line->addWidget(w);
    return box;
}

// Label-and-value rows, two columns, as Lattice's panels set theirs.
QGridLayout* rows(QWidget* box) {
    auto* grid = new QGridLayout(box);
    grid->setContentsMargins(14, 0, 14, 0);
    grid->setHorizontalSpacing(14);
    grid->setVerticalSpacing(7);
    grid->setColumnStretch(1, 1);
    return grid;
}

QLabel* addRow(QGridLayout* grid, const QString& name) {
    QLabel* value = kit::value();
    const int row = grid->rowCount();
    grid->addWidget(kit::caption(name), row, 0, Qt::AlignLeft | Qt::AlignTop);
    grid->addWidget(value, row, 1);
    return value;
}

QString text(const std::string& s) { return QString::fromStdString(s); }

// A moment as a local clock.
QString localClock(const std::optional<double>& ms) {
    if (!ms) {
        return QStringLiteral("—");
    }
    return QDateTime::fromMSecsSinceEpoch(static_cast<qint64>(*ms)).toString(QStringLiteral("HH:mm"));
}

QWidget* heading(const QString& icon, const QString& title) {
    QWidget* row = kit::sectionHeading(title);
    auto* glyph = new QLabel;
    glyph->setPixmap(icons::pixmap(icon, 16, theme::kTextDim));
    static_cast<QHBoxLayout*>(row->layout())->insertWidget(0, glyph);
    return row;
}

QPixmap moonPhase(double phase, bool southern, int px) {
    constexpr qreal kScale = 2.0;
    constexpr double kPi = 3.14159265358979323846;
    QPixmap out(static_cast<int>(px * kScale), static_cast<int>(px * kScale));
    out.fill(Qt::transparent);
    QPainter painter(&out);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.scale(out.width() / 34.0, out.height() / 34.0);
    constexpr double r = 15.0;
    constexpr double c = 17.0;
    const QRectF disc(c - r, c - r, 2 * r, 2 * r);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0x3a, 0x3f, 0x47));
    painter.drawEllipse(disc);
    const double p = std::fmod(std::fmod(phase, 1.0) + 1.0, 1.0);
    painter.save();
    if (southern) {
        painter.translate(34.0, 0.0);
        painter.scale(-1.0, 1.0);
    }
    painter.setBrush(QColor(0xf2, 0xf2, 0xf2));
    if (p > 0.47 && p < 0.53) {
        painter.drawEllipse(disc);
    } else if (p >= 0.03 && p <= 0.97) {
        const double rx = std::abs(std::cos(2.0 * kPi * p)) * r;
        const bool waxing = p < 0.5;
        const bool crescent = waxing ? p < 0.25 : p > 0.75;
        QPainterPath lit(QPointF(c, c - r));
        lit.arcTo(disc, 90.0, waxing ? -180.0 : 180.0);
        const double innerSweep = waxing ? (crescent ? 180.0 : -180.0) : (crescent ? -180.0 : 180.0);
        lit.arcTo(QRectF(c - rx, c - r, 2 * rx, 2 * r), 270.0, innerSweep);
        lit.closeSubpath();
        painter.drawPath(lit);
    }
    painter.restore();
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(QColor(0x2a, 0x2a, 0x2a), 1.0));
    painter.drawEllipse(disc);
    painter.end();
    out.setDevicePixelRatio(kScale);
    return out;
}

}  // namespace

PointInfoPane::PointInfoPane(QAction* pick, QWidget* parent) : QWidget(parent) {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 14, 0, 14);
    column->setSpacing(0);

    auto* choose = new QPushButton(QStringLiteral("Pick a Point on the Map"));
    choose->setProperty("role", "primary");
    choose->setCursor(Qt::PointingHandCursor);
    choose->setToolTip(pick->toolTip());
    connect(choose, &QPushButton::clicked, pick, &QAction::trigger);
    column->addWidget(inset(choose));

    column->addSpacing(12);
    empty_ = kit::hint(QStringLiteral(
        "Click any point on the ground for its position in every format, its elevation and its daylight."));
    empty_->setContentsMargins(14, 0, 14, 0);
    column->addWidget(empty_);

    body_ = new QWidget;
    auto* bodyColumn = new QVBoxLayout(body_);
    bodyColumn->setContentsMargins(0, 0, 0, 0);
    bodyColumn->setSpacing(0);

    // Every coordinate format and the declination.
    bodyColumn->addWidget(heading(QStringLiteral("my_location"), QStringLiteral("Position")));
    auto* position = new QWidget;
    QGridLayout* positionRows = rows(position);
    dd_ = addRow(positionRows, QStringLiteral("DD"));
    dms_ = addRow(positionRows, QStringLiteral("DMS"));
    ddm_ = addRow(positionRows, QStringLiteral("DDM"));
    utm_ = addRow(positionRows, QStringLiteral("UTM"));
    mgrs_ = addRow(positionRows, QStringLiteral("MGRS"));
    declination_ = addRow(positionRows, QStringLiteral("Declination"));
    declination_->setToolTip(QStringLiteral("Advisory: a dipole model, within about 20° of the real field"));
    bodyColumn->addWidget(position);

    bodyColumn->addSpacing(10);
    auto* actions = new QWidget;
    auto* actionLine = new QHBoxLayout(actions);
    actionLine->setContentsMargins(14, 0, 14, 0);
    actionLine->setSpacing(8);
    auto* centre = new QPushButton(QStringLiteral("Center Map"));
    centre->setCursor(Qt::PointingHandCursor);
    connect(centre, &QPushButton::clicked, this, [this] { emit centreRequested(lat_, lon_); });
    auto* copy = new QPushButton(QStringLiteral("Copy"));
    copy->setCursor(Qt::PointingHandCursor);
    copy->setToolTip(QStringLiteral("Copy the point in every format"));
    connect(copy, &QPushButton::clicked, this, [this] {
        QGuiApplication::clipboard()->setText(QStringLiteral("%1\n%2\n%3\n%4\n%5")
                                                  .arg(dd_->text(), dms_->text(), ddm_->text(), utm_->text(),
                                                       mgrs_->text()));
    });
    auto* directions = new QPushButton(QStringLiteral("Directions"));
    directions->setCursor(Qt::PointingHandCursor);
    directions->setToolTip(QStringLiteral("Directions to this point in a web map"));
    auto* ways = new QMenu(directions);
    const auto way = [this, ways](const QString& label, const QString& prefix) {
        ways->addAction(label, this, [this, prefix] {
            const QString lat = QString::fromStdString(js::numberToString(lat_));
            const QString lon = QString::fromStdString(js::numberToString(lon_));
            openExternal(QUrl(prefix + lat + QStringLiteral("%2C") + lon));
        });
    };
    way(QStringLiteral("Google Maps"), QStringLiteral("https://www.google.com/maps/dir/?api=1&destination="));
    way(QStringLiteral("Apple Maps"), QStringLiteral("https://maps.apple.com/?daddr="));
    way(QStringLiteral("OpenStreetMap"), QStringLiteral("https://www.openstreetmap.org/directions?to="));
    ways->addSeparator();
    ways->addAction(QStringLiteral("Copy Coordinates"), this, [this] {
        QGuiApplication::clipboard()->setText(QStringLiteral("%1, %2").arg(
            QString::fromStdString(js::toFixed(lat_, 6)), QString::fromStdString(js::toFixed(lon_, 6))));
    });
    directions->setMenu(ways);
    actionLine->addWidget(centre);
    actionLine->addWidget(directions);
    actionLine->addWidget(copy);
    actionLine->addStretch(1);
    bodyColumn->addWidget(actions);

    // The height comes from the loaded terrain.
    bodyColumn->addWidget(heading(QStringLiteral("landscape"), QStringLiteral("Elevation")));
    auto* height = new QWidget;
    elevation_ = addRow(rows(height), QStringLiteral("Elevation"));
    bodyColumn->addWidget(height);

    // Worked out offline in local time.
    bodyColumn->addWidget(heading(QStringLiteral("sunny"), QStringLiteral("Sun & daylight  ·  today")));
    polar_ = kit::hint(QStringLiteral("Polar day or night — the sun does not cross the horizon."));
    polar_->setContentsMargins(14, 0, 14, 0);
    bodyColumn->addWidget(polar_);
    sunRows_ = new QWidget;
    QGridLayout* sun = rows(sunRows_);
    daylightLeft_ = addRow(sun, QStringLiteral("Daylight left"));
    sunrise_ = addRow(sun, QStringLiteral("Sunrise"));
    sunset_ = addRow(sun, QStringLiteral("Sunset"));
    civil_ = addRow(sun, QStringLiteral("Civil dawn / dusk"));
    dayLength_ = addRow(sun, QStringLiteral("Day length"));
    bodyColumn->addWidget(sunRows_);
    bodyColumn->addWidget(heading(QStringLiteral("dark_mode"), QStringLiteral("Moon")));
    {
        auto* phaseRow = new QWidget;
        auto* phaseLine = new QHBoxLayout(phaseRow);
        phaseLine->setContentsMargins(14, 2, 14, 4);
        phaseLine->setSpacing(10);
        moonIcon_ = new QLabel;
        moonIcon_->setFixedSize(34, 34);
        phaseLine->addWidget(moonIcon_);
        moon_ = kit::value();
        moon_->setFont(theme::ui(13, QFont::DemiBold));
        phaseLine->addWidget(moon_, 1);
        moonLit_ = kit::value();
        phaseLine->addWidget(moonLit_);
        bodyColumn->addWidget(phaseRow);
        auto* moonBox = new QWidget;
        moonRiseSet_ = addRow(rows(moonBox), QStringLiteral("Moonrise / set"));
        bodyColumn->addWidget(moonBox);
    }

    bodyColumn->addWidget(heading(QStringLiteral("partly_cloudy_day"), QStringLiteral("Weather")));
    {
        auto* weatherBox = new QWidget;
        auto* weatherLine = new QHBoxLayout(weatherBox);
        weatherLine->setContentsMargins(14, 2, 14, 4);
        weatherLine->setSpacing(12);
        weatherIcon_ = new QLabel;
        weatherIcon_->setFixedSize(36, 36);
        weatherLine->addWidget(weatherIcon_);
        auto* weatherText = new QVBoxLayout;
        weatherText->setSpacing(0);
        weatherTemp_ = kit::value();
        weatherTemp_->setFont(theme::ui(20, QFont::DemiBold));
        weatherText->addWidget(weatherTemp_);
        weather_ = kit::value();
        weatherText->addWidget(weather_);
        weatherLine->addLayout(weatherText, 1);
        bodyColumn->addWidget(weatherBox);
    }

    tideHeading_ = heading(QStringLiteral("waves"), QStringLiteral("Tide"));
    bodyColumn->addWidget(tideHeading_);
    tideRows_ = new QWidget;
    QGridLayout* tide = rows(tideRows_);
    tideNow_ = addRow(tide, QStringLiteral("Now"));
    tideHigh_ = addRow(tide, QStringLiteral("Next high"));
    tideLow_ = addRow(tide, QStringLiteral("Next low"));
    auto* tideNote = kit::hint(QStringLiteral("Model estimate (MSL datum) — not for navigation"));
    tide->addWidget(tideNote, tide->rowCount(), 0, 1, 2);
    bodyColumn->addWidget(tideRows_);
    tideHeading_->hide();
    tideRows_->hide();
    network_ = new QNetworkAccessManager(this);

    column->addWidget(body_);
    column->addStretch(1);
    body_->hide();
}

void PointInfoPane::showPoint(double lat, double lon) {
    lat_ = lat;
    lon_ = lon;
    hasPoint_ = true;
    empty_->hide();
    body_->show();

    // Formats a coordinate.
    dd_->setText(text(js::toFixed(lat, 5) + "°, " + js::toFixed(lon, 5) + "°"));
    dms_->setText(text(geo::toDMS(lat, lon)));
    ddm_->setText(text(geo::toDDM(lat, lon)));
    utm_->setText(text(geo::toUtmString(lat, lon)));
    mgrs_->setText(text(geo::toMgrs(lat, lon)));
    const double decl = geo::declinationDeg(lat, lon);
    declination_->setText(text((decl > 0 ? "+" : "") + js::toFixed(decl, 1) + "° " + (decl > 0 ? "E" : "W")));

    elevation_->setText(QStringLiteral("Reading the ground…"));

    const quint64 generation = ++generation_;
    weather_->setText(QStringLiteral("Loading weather…"));
    weatherIcon_->clear();
    weatherIcon_->hide();
    weatherTemp_->hide();
    tideHeading_->hide();
    tideRows_->hide();
    loadWeather(lat, lon, generation);
    loadTide(lat, lon, generation);

    // Shows the daylight left when there is a sunset.
    const double now = static_cast<double>(QDateTime::currentMSecsSinceEpoch());
    const geo::SunTimes s = geo::sunTimes(lat, lon, now);
    polar_->setVisible(s.polar());
    sunRows_->setVisible(!s.polar());
    {
        const geo::MoonPhase phase = geo::moonIllumination(now);
        moonIcon_->setPixmap(moonPhase(phase.phase, lat < 0.0, 34));
        moon_->setText(QString::fromStdString(phase.name));
        moonLit_->setText(QStringLiteral("%1% lit").arg(static_cast<int>(std::floor(phase.fraction * 100 + 0.5))));
        const double dayStart =
            static_cast<double>(QDateTime::currentDateTime().date().startOfDay().toMSecsSinceEpoch());
        const geo::MoonDay day = geo::moonTimes(lat, lon, dayStart);
        moonRiseSet_->setText(day.alwaysUp     ? QStringLiteral("Up all day")
                              : day.alwaysDown ? QStringLiteral("Down all day")
                                               : QStringLiteral("%1 / %2").arg(localClock(day.riseMs), localClock(day.setMs)));
    }
    if (!s.polar()) {
        if (s.sunsetMs) {
            // Counted from sunrise until the sun is up.
            const double from = s.sunriseMs ? std::max(now, *s.sunriseMs) : now;
            const double left = *s.sunsetMs - from;
            daylightLeft_->setText(left > 0 ? text(geo::formatDuration(left)) : QStringLiteral("After sunset"));
        } else {
            daylightLeft_->setText(QStringLiteral("—"));
        }
        sunrise_->setText(localClock(s.sunriseMs));
        sunset_->setText(localClock(s.sunsetMs));
        civil_->setText(QStringLiteral("%1 / %2").arg(localClock(s.dawnMs), localClock(s.duskMs)));
        dayLength_->setText(s.sunriseMs && s.sunsetMs ? text(geo::formatDuration(*s.sunsetMs - *s.sunriseMs))
                                                      : QStringLiteral("—"));
    }
}

void PointInfoPane::fetch(const QString& url, int timeoutMs, std::function<void(const QByteArray&)> done) {
    QNetworkRequest request{QUrl(url)};
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral(SA_USER_AGENT));
    request.setTransferTimeout(timeoutMs);
    QNetworkReply* reply = network_->get(request);
    connect(reply, &QNetworkReply::finished, this, [reply, done = std::move(done)] {
        reply->deleteLater();
        done(reply->error() == QNetworkReply::NoError ? reply->readAll() : QByteArray());
    });
}

void PointInfoPane::loadWeather(double lat, double lon, quint64 generation) {
    const bool imperial = !QSettings().value(QStringLiteral("display/metric"), false).toBool();
    const auto show = [this, generation](std::optional<gis::CurrentWeather> w) {
        if (generation != generation_) {
            return;
        }
        if (!w) {
            weather_->setText(QStringLiteral("Weather unavailable"));
            return;
        }
        const gis::WeatherLabel label = gis::weatherLabel(w->code);
        weatherIcon_->setPixmap(weatherGlyph(label.glyph, 36, theme::kText));
        weatherIcon_->show();
        weatherTemp_->setText(QStringLiteral("%1°%2")
                                  .arg(js::mathRound(w->temperature) + 0.0)
                                  .arg(w->imperial ? QLatin1Char('F') : QLatin1Char('C')));
        weatherTemp_->show();
        weather_->setText(QStringLiteral("%1  ·  %2 %3")
                              .arg(QString::fromStdString(label.label))
                              .arg(js::mathRound(w->windSpeed) + 0.0)
                              .arg(w->imperial ? QStringLiteral("mph") : QStringLiteral("km/h")));
    };
    fetch(QString::fromStdString(gis::openMeteoCurrentUrl(lat, lon, imperial)), 8000,
          [this, lat, lon, imperial, generation, show](const QByteArray& body) {
              if (generation != generation_) {
                  return;
              }
              if (auto w = gis::parseOpenMeteoCurrent(body.toStdString(), imperial)) {
                  show(w);
                  return;
              }
              fetch(QString::fromStdString(gis::metNoUrl(lat, lon)), 10000, [imperial, show](const QByteArray& fallback) {
                  show(gis::parseMetNo(fallback.toStdString(), imperial));
              });
          });
}

void PointInfoPane::loadTide(double lat, double lon, quint64 generation) {
    fetch(QString::fromStdString(gis::tideUrl(lat, lon)), 8000, [this, lat, lon, generation](const QByteArray& body) {
        if (generation != generation_) {
            return;
        }
        const double now = static_cast<double>(QDateTime::currentMSecsSinceEpoch());
        const auto tide = gis::parseTide(body.toStdString(), lat, lon, now);
        if (!tide) {
            return;
        }
        const auto height = [](double m) {
            return QStringLiteral("%1 ft / %2 m")
                .arg(QString::fromStdString(js::toFixed(m * 3.28084, 1)), QString::fromStdString(js::toFixed(m, 2)));
        };
        const auto clock = [now](double t) {
            const QDateTime at = QDateTime::fromMSecsSinceEpoch(static_cast<qint64>(t));
            const QDateTime today = QDateTime::fromMSecsSinceEpoch(static_cast<qint64>(now));
            const QString time = at.toString(QStringLiteral("HH:mm"));
            return at.date() == today.date() ? time : at.toString(QStringLiteral("ddd ")) + time;
        };
        tideNow_->setText(tide->current ? height(*tide->current) +
                                              (tide->rising ? (*tide->rising ? QStringLiteral("  ·  Rising ▲")
                                                                             : QStringLiteral("  ·  Falling ▼"))
                                                            : QString())
                                        : QStringLiteral("—"));
        tideHigh_->setText(tide->nextHigh ? QStringLiteral("%1 (%2)").arg(clock(tide->nextHigh->t), height(tide->nextHigh->h))
                                          : QStringLiteral("—"));
        tideLow_->setText(tide->nextLow ? QStringLiteral("%1 (%2)").arg(clock(tide->nextLow->t), height(tide->nextLow->h))
                                        : QStringLiteral("—"));
        tideHeading_->show();
        tideRows_->show();
    });
}

void PointInfoPane::showElevation(double lat, double lon, std::optional<double> metres) {
    if (!hasPoint_ || lat != lat_ || lon != lon_) {
        return;  // The point is no longer shown.
    }
    elevation_->setText(metres ? text(js::toFixed(*metres * 3.28084, 0) + " ft  /  " + js::toFixed(*metres, 0) + " m")
                               : QStringLiteral("Unavailable — no elevation covers this point"));
}

}  // namespace sa::app
