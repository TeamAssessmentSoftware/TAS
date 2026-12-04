#include "MapFurniture.h"

#include <QFontMetrics>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QLocale>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QTimer>
#include <QPainterPath>
#include <QPen>
#include <QPolygonF>
#include <QToolButton>
#include <QToolTip>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <utility>

#include "Icons.h"
#include "Theme.h"

namespace sa::app {
namespace {

constexpr int kButton = 34;
constexpr double kWidth = 44.0;
constexpr double kCentre = kWidth / 2.0;
constexpr double kBelow = 44.0;

QToolButton* controlButton(const QString& icon, const QString& tip) {
    auto* b = new QToolButton;
    b->setProperty("role", "tool");
    b->setIcon(icons::icon(icon, theme::kIconInk, theme::kText, theme::kAccent));
    b->setIconSize(QSize(theme::kIconLg, theme::kIconLg));
    b->setFixedSize(kButton, kButton);
    b->setToolTip(tip);
    b->setFocusPolicy(Qt::TabFocus);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

double roundDown(double limit) {
    const double power = std::pow(10.0, std::floor(std::log10(limit)));
    for (const double step : {5.0, 2.0, 1.0}) {
        if (step * power <= limit) {
            return step * power;
        }
    }
    return power;
}

QColor controlFill() {
    QColor c = theme::kMapControl;
    c.setAlpha(235);
    return c;
}

QPen controlPen() { return QPen(QColor(0xE6, 0xE6, 0xE6), 1.6); }

double distance(const QPointF& a, const QPointF& b) { return std::hypot(a.x() - b.x(), a.y() - b.y()); }

}  // namespace

MapControls::MapControls(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("MapControls"));
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_TranslucentBackground);
    setMouseTracking(true);
    resize(sizeHint());
}

QSize MapControls::sizeHint() const { return {static_cast<int>(kWidth), 346 + static_cast<int>(kBelow)}; }

QRectF MapControls::fullScreenRect() const { return {4.0, 3.0, 36.0, 36.0}; }
QRectF MapControls::compassRect() const { return {3.0, kBelow + 3.0, 38.0, 38.0}; }
QRectF MapControls::zoomInRect() const { return {7.0, kBelow + 50.0, 30.0, 30.0}; }
QRectF MapControls::trackRect() const { return {13.0, kBelow + 84.0, 18.0, 92.0}; }
QRectF MapControls::zoomOutRect() const { return {7.0, kBelow + 180.0, 30.0, 30.0}; }
QRectF MapControls::tiltRect() const { return {6.0, kBelow + 220.0, 34.0, 30.0}; }
QRectF MapControls::needleRect() const { return {8.0, kBelow + 258.0, 28.0, 86.0}; }

double MapControls::knobY() const {
    const QRectF t = trackRect();
    const double top = t.top() + 9.0;
    const double bottom = t.bottom() - 9.0;
    return bottom - zoom_ * (bottom - top);
}

double MapControls::needleKnobY() const {
    const QRectF n = needleRect();
    const double top = n.top() + 14.0;
    const double bottom = n.bottom() - 9.0;
    const double t = std::clamp((pitch_ - kFlatPitchDeg) / (kSteepestPitchDeg - kFlatPitchDeg), 0.0, 1.0);
    return bottom - t * (bottom - top);
}

double MapControls::trackFraction(const QPointF& at) const {
    const QRectF t = trackRect();
    const double top = t.top() + 9.0;
    const double bottom = t.bottom() - 9.0;
    return std::clamp((bottom - at.y()) / (bottom - top), 0.0, 1.0);
}

double MapControls::tiltFraction(const QPointF& at) const {
    const QRectF n = needleRect();
    const double top = n.top() + 14.0;
    const double bottom = n.bottom() - 9.0;
    return std::clamp((bottom - at.y()) / (bottom - top), 0.0, 1.0);
}

QPointF MapControls::gaugePivot() const { return {tiltRect().left() + 2.0, tiltRect().bottom()}; }

double MapControls::gaugePitch(const QPointF& at) const {
    const QPointF d = at - gaugePivot();
    const double deg = std::atan2(-d.y(), d.x()) * 180.0 / std::numbers::pi;
    return std::clamp(-deg, kFlatPitchDeg, kSteepestPitchDeg);
}

MapControls::Part MapControls::partAt(const QPointF& at) const {
    if (fullScreenRect().contains(at)) {
        return Part::FullScreen;
    }
    if (distance(at, compassRect().center()) <= compassRect().width() / 2.0 + 1.0) {
        return Part::Compass;
    }
    if (distance(at, zoomInRect().center()) <= zoomInRect().width() / 2.0 + 1.0) {
        return Part::ZoomIn;
    }
    if (distance(at, zoomOutRect().center()) <= zoomOutRect().width() / 2.0 + 1.0) {
        return Part::ZoomOut;
    }
    if (trackRect().adjusted(-6, 0, 6, 0).contains(at)) {
        return Part::ZoomTrack;
    }
    if (tiltRect().contains(at)) {
        return Part::Tilt;
    }
    if (needleRect().adjusted(-4, 0, 4, 0).contains(at)) {
        return Part::TiltTrack;
    }
    return Part::None;
}

void MapControls::setHeading(double headingDeg) {
    if (std::abs(headingDeg - heading_) < 0.05) {
        return;
    }
    heading_ = headingDeg;
    update();
}

void MapControls::setZoomFraction(double fraction) {
    if (dragging_ == Part::ZoomTrack || std::abs(fraction - zoom_) < 1e-4) {
        return;
    }
    zoom_ = std::clamp(fraction, 0.0, 1.0);
    update();
}

void MapControls::setPitch(double pitchDeg) {
    if (dragging_ == Part::TiltTrack || dragging_ == Part::Tilt || std::abs(pitchDeg - pitch_) < 0.05) {
        return;
    }
    pitch_ = pitchDeg;
    update();
}

void MapControls::setFullScreen(bool on) {
    fullScreen_ = on;
    update();
}

void MapControls::setLocked(bool locked) {
    locked_ = locked;
    update();
}

bool MapControls::event(QEvent* e) {
    if (e->type() == QEvent::ToolTip) {
        auto* help = static_cast<QHelpEvent*>(e);
        QString tip;
        switch (partAt(help->pos())) {
            case Part::FullScreen:
                tip = fullScreen_ ? QStringLiteral("Exit full screen  ·  F11") : QStringLiteral("Full screen  ·  F11");
                break;
            case Part::Compass:
                tip = QStringLiteral("North up  ·  the view faces %1°")
                          .arg(std::fmod(std::fmod(heading_, 360.0) + 360.0, 360.0), 0, 'f', 0);
                break;
            case Part::ZoomIn: tip = QStringLiteral("Zoom in  ·  Ctrl++"); break;
            case Part::ZoomOut: tip = QStringLiteral("Zoom out  ·  Ctrl+-"); break;
            case Part::ZoomTrack: tip = QStringLiteral("Drag to zoom"); break;
            case Part::Tilt: tip = QStringLiteral("Click to look straight down or tilt, or drag the red line"); break;
            case Part::TiltTrack: tip = QStringLiteral("Drag up to tilt the view"); break;
            case Part::None: break;
        }
        if (locked_ && !tip.isEmpty() && partAt(help->pos()) != Part::FullScreen) {
            tip = QStringLiteral("The view is locked");
        }
        if (tip.isEmpty()) {
            QToolTip::hideText();
            e->ignore();
        } else {
            QToolTip::showText(help->globalPos(), tip, this);
        }
        return true;
    }
    return QWidget::event(e);
}

void MapControls::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPen outline = controlPen();
    const QColor fill = controlFill();

    const QRectF full = fullScreenRect();
    p.setPen(outline);
    p.setBrush(fill);
    p.drawRoundedRect(full, 6.0, 6.0);
    p.setPen(QPen(QColor(0xFF, 0xFF, 0xFF), 2.4, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
    for (const double sx : {-1.0, 1.0}) {
        for (const double sy : {-1.0, 1.0}) {
            // The corners point out to enter full screen and in to leave it.
            const double corner = fullScreen_ ? 4.0 : 10.0;
            const double end = fullScreen_ ? 10.0 : 4.0;
            const QPointF c = full.center();
            p.drawPolyline(QPolygonF{c + QPointF(sx * end, sy * corner), c + QPointF(sx * corner, sy * corner),
                                     c + QPointF(sx * corner, sy * end)});
        }
    }
    p.setOpacity(locked_ ? 0.45 : 1.0);

    const QRectF compass = compassRect();
    p.setPen(outline);
    p.setBrush(fill);
    p.drawEllipse(compass);
    p.save();
    p.translate(compass.center());
    p.rotate(-heading_);
    const double r = compass.width() / 2.0;
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0xE0, 0x3C, 0x31));
    p.drawPolygon(QPolygonF{QPointF(0, -r + 2.0), QPointF(-5.5, -r + 10.0), QPointF(5.5, -r + 10.0)});
    QFont north = theme::ui(14, QFont::Bold);
    p.setFont(north);
    p.setPen(QColor(0xFF, 0xFF, 0xFF));
    p.drawText(QRectF(-r, -r + 8.0, 2 * r, 2 * r - 8.0), Qt::AlignCenter, QStringLiteral("N"));
    p.restore();

    const auto roundButton = [&](const QRectF& box, bool plus) {
        p.setPen(outline);
        p.setBrush(fill);
        p.drawEllipse(box);
        const QPointF c = box.center();
        p.setPen(QPen(QColor(0xFF, 0xFF, 0xFF), 2.6, Qt::SolidLine, Qt::FlatCap));
        p.drawLine(QPointF(c.x() - 9.0, c.y()), QPointF(c.x() + 9.0, c.y()));
        if (plus) {
            p.drawLine(QPointF(c.x(), c.y() - 9.0), QPointF(c.x(), c.y() + 9.0));
        }
    };
    roundButton(zoomInRect(), true);
    roundButton(zoomOutRect(), false);

    const QRectF track = trackRect();
    p.setPen(outline);
    p.setBrush(fill);
    p.drawRoundedRect(track, track.width() / 2.0, track.width() / 2.0);
    p.drawEllipse(QPointF(kCentre, knobY()), 11.0, 11.0);

    const QRectF tilt = tiltRect();
    const QPointF pivot = gaugePivot();
    const double radius = tilt.height() - 2.0;
    QPainterPath pie;
    pie.moveTo(pivot);
    pie.arcTo(QRectF(pivot.x() - radius, pivot.y() - radius, 2 * radius, 2 * radius), 90.0, -90.0);
    pie.closeSubpath();
    p.setPen(Qt::NoPen);
    p.setBrush(fill);
    p.drawPath(pie);
    p.setPen(QPen(QColor(0xFF, 0xFF, 0xFF), 2.0));
    p.setBrush(Qt::NoBrush);
    p.drawArc(QRectF(pivot.x() - radius, pivot.y() - radius, 2 * radius, 2 * radius), 90 * 16, -90 * 16);
    p.setPen(QPen(QColor(0xE0, 0x3C, 0x31), 2.4, Qt::SolidLine, Qt::FlatCap));
    const double tiltRad = std::clamp(-pitch_, -kSteepestPitchDeg, -kFlatPitchDeg) * std::numbers::pi / 180.0;
    p.drawLine(pivot, pivot + QPointF(std::cos(tiltRad), -std::sin(tiltRad)) * radius);
    QPainterPath degrees;
    degrees.addText(pivot + (pitch_ > -45.0 ? QPointF(2.0, -13.0) : QPointF(9.0, -3.0)), theme::ui(11, QFont::Bold),
                    QStringLiteral("%1°").arg(std::lround(-pitch_)));
    p.strokePath(degrees, QPen(QColor(0, 0, 0), 3.0, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    p.fillPath(degrees, QColor(0xFF, 0xFF, 0xFF));

    const QRectF needle = needleRect();
    QPolygonF taper{QPointF(kCentre, needle.top()), QPointF(kCentre + 6.0, needle.bottom() - 10.0),
                    QPointF(kCentre - 6.0, needle.bottom() - 10.0)};
    p.setPen(outline);
    p.setBrush(fill);
    p.drawPolygon(taper);
    p.drawRoundedRect(QRectF(kCentre - 13.0, needleKnobY() - 8.0, 26.0, 16.0), 8.0, 8.0);
}

void MapControls::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton) {
        QWidget::mousePressEvent(e);
        return;
    }
    const QPointF at = e->position();
    if (locked_ && partAt(at) != Part::None && partAt(at) != Part::FullScreen) {
        e->accept();
        return;
    }
    switch (partAt(at)) {
        case Part::FullScreen: emit fullScreenRequested(); break;
        case Part::Compass: emit northUpRequested(); break;
        case Part::ZoomIn: emit zoomRequested(1.0); break;
        case Part::ZoomOut: emit zoomRequested(-1.0); break;
        case Part::ZoomTrack:
            dragging_ = Part::ZoomTrack;
            zoom_ = trackFraction(at);
            emit zoomFractionRequested(zoom_);
            update();
            break;
        case Part::Tilt:
            dragging_ = Part::Tilt;
            pressAt_ = at;
            gaugeMoved_ = false;
            break;
        case Part::TiltTrack:
            dragging_ = Part::TiltTrack;
            pitch_ = kFlatPitchDeg + tiltFraction(at) * (kSteepestPitchDeg - kFlatPitchDeg);
            emit pitchRequested(pitch_);
            update();
            break;
        case Part::None: e->ignore(); return;
    }
    e->accept();
}

void MapControls::mouseMoveEvent(QMouseEvent* e) {
    const QPointF at = e->position();
    if (dragging_ == Part::ZoomTrack) {
        zoom_ = trackFraction(at);
        emit zoomFractionRequested(zoom_);
        update();
        return;
    }
    if (dragging_ == Part::TiltTrack) {
        pitch_ = kFlatPitchDeg + tiltFraction(at) * (kSteepestPitchDeg - kFlatPitchDeg);
        emit pitchRequested(pitch_);
        update();
        return;
    }
    if (dragging_ == Part::Tilt) {
        gaugeMoved_ = gaugeMoved_ || distance(at, pressAt_) > 3.0;
        if (gaugeMoved_) {
            pitch_ = gaugePitch(at);
            emit pitchRequested(pitch_);
            update();
        }
        return;
    }
    setCursor(partAt(at) == Part::None ? Qt::ArrowCursor : Qt::PointingHandCursor);
}

void MapControls::mouseReleaseEvent(QMouseEvent* e) {
    const bool toggle = dragging_ == Part::Tilt && !gaugeMoved_;
    dragging_ = Part::None;
    if (toggle) {
        emit pitchRequested(pitch_ < -85.0 ? -55.0 : kFlatPitchDeg);
    }
    QWidget::mouseReleaseEvent(e);
}

namespace {

constexpr int kCardPadX = 7;
constexpr int kCardPadY = 4;
constexpr int kCardGap = 18;
constexpr int kWeatherIcon = 18;
constexpr int kHoldMs = 700;
const QColor kCardInk(0x00, 0xFF, 0xFF);
const QColor kCardAlarm(0xFF, 0x20, 0x20);

}  // namespace

LocationCard::LocationCard(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("LocationCard"));
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_TranslucentBackground);
    setCursor(Qt::PointingHandCursor);
    hold_.setSingleShot(true);
    hold_.setInterval(kHoldMs);
    connect(&hold_, &QTimer::timeout, this, [this] {
        held_ = true;
        emit clearLocationRequested();
    });
    setState(State{});
}

std::vector<LocationCard::Row> LocationCard::rows() const {
    std::vector<Row> out;
    if (!state_.located) {
        for (const char* line : {"NO GPS", "Please tap here to", "set your location", "manually"}) {
            out.push_back({QString::fromLatin1(line), QString(), kCardAlarm});
        }
    } else {
        if (state_.noGps) {
            out.push_back({QStringLiteral("NO GPS"), QString(), kCardAlarm});
        }
        out.push_back({QStringLiteral("Callsign: %1").arg(state_.callsign.isEmpty() ? QStringLiteral("---") : state_.callsign),
                       QString(), kCardInk});
        out.push_back({state_.grid, QString(), kCardInk});
        out.push_back({state_.latLon, QString(), kCardInk});
        out.push_back({state_.elevation, state_.heading, kCardInk});
        if (state_.motion) {
            out.push_back({state_.speed, state_.accuracy, kCardInk});
        }
    }
    if (!state_.weather.isEmpty()) {
        Row w{state_.weather, QString(), kCardInk};
        w.weather = true;
        out.push_back(w);
    }
    return out;
}

void LocationCard::setState(const State& state) {
    state_ = state;
    const QFontMetrics fm(theme::ui(15));
    int width = 0;
    int height = kCardPadY * 2;
    for (const Row& r : rows()) {
        int w = fm.horizontalAdvance(r.left);
        if (!r.right.isEmpty()) {
            w += kCardGap + fm.horizontalAdvance(r.right);
        }
        if (r.weather && !state_.weatherIcon.isNull()) {
            w += kWeatherIcon + 6;
        }
        width = std::max(width, w);
        height += fm.height();
    }
    QString tip = state_.located ? QStringLiteral("Click to centre the map on you")
                                 : QStringLiteral("Click, then click the map where you are");
    if (state_.located) {
        tip += QStringLiteral("\nHold to turn your location off");
    }
    if (!state_.weatherWhere.isEmpty()) {
        tip += QStringLiteral("\nWeather %1; click it to refresh").arg(state_.weatherWhere);
    }
    setToolTip(tip);
    const QSize size(width + kCardPadX * 2, height);
    if (size != this->size()) {
        resize(size);
        emit resized();
    }
    update();
}

QSize LocationCard::sizeHint() const { return size(); }

void LocationCard::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0x14, 0x16, 0x14, 220));
    p.drawRoundedRect(QRectF(rect()), 6.0, 6.0);
    const QFont font = theme::ui(15);
    p.setFont(font);
    const QFontMetrics fm(font);
    int y = kCardPadY;
    weatherRect_ = QRect();
    for (const Row& r : rows()) {
        const QRect line(kCardPadX, y, width() - kCardPadX * 2, fm.height());
        p.setPen(r.colour);
        if (r.weather) {
            weatherRect_ = QRect(0, y, width(), fm.height() + kCardPadY);
            int x = line.left();
            if (!state_.weatherIcon.isNull()) {
                p.drawPixmap(QRect(x, line.center().y() - kWeatherIcon / 2, kWeatherIcon, kWeatherIcon), state_.weatherIcon);
                x += kWeatherIcon + 6;
            }
            p.drawText(QRect(x, line.top(), line.right() - x, line.height()), Qt::AlignLeft | Qt::AlignVCenter, r.left);
        } else {
            p.drawText(line, Qt::AlignLeft | Qt::AlignVCenter, r.left);
            if (!r.right.isEmpty()) {
                p.drawText(line, Qt::AlignRight | Qt::AlignVCenter, r.right);
            }
        }
        y += fm.height();
    }
}

void LocationCard::mousePressEvent(QMouseEvent* e) {
    held_ = false;
    if (e->button() == Qt::LeftButton && state_.located) {
        hold_.start();
    }
    e->accept();
}

void LocationCard::mouseMoveEvent(QMouseEvent* e) {
    if (!rect().contains(e->position().toPoint())) {
        hold_.stop();
    }
}

void LocationCard::mouseReleaseEvent(QMouseEvent* e) {
    hold_.stop();
    if (std::exchange(held_, false)) {
        return;
    }
    if (e->button() != Qt::LeftButton || !rect().contains(e->position().toPoint())) {
        return;
    }
    if (weatherRect_.contains(e->position().toPoint())) {
        emit weatherRequested();
    } else if (!state_.located) {
        emit setLocationRequested();
    } else {
        emit centreRequested();
    }
}

GpsControls::GpsControls(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("GpsControls"));
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(3, 3, 3, 3);
    row->setSpacing(2);

    QToolButton* locate = controlButton(QStringLiteral("my_location"), QStringLiteral("My Location"));
    locate->setCheckable(true);
    locate_ = locate;
    connect(locate, &QToolButton::toggled, this, &GpsControls::locateToggled);
    QToolButton* actions = controlButton(QStringLiteral("grid_view"), QStringLiteral("GPS Actions"));
    connect(actions, &QToolButton::clicked, this, [this, actions] {
        emit actionsRequested(actions->mapToGlobal(QPoint(actions->width(), 0)));
    });
    row->addWidget(locate);
    row->addWidget(actions);
}

void GpsControls::setLocating(bool on) {
    if (locate_ == nullptr || locate_->isChecked() == on) {
        return;
    }
    locate_->blockSignals(true);
    locate_->setChecked(on);
    locate_->blockSignals(false);
}

ScaleBar::ScaleBar(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_TranslucentBackground);
    hide();
}

void ScaleBar::setScale(double metresPerPixel, bool metric) {
    constexpr double kLongestPx = 260.0;
    constexpr double kFootM = 0.3048;
    constexpr double kMileM = 1609.344;
    if (!(metresPerPixel > 0.0)) {
        px_ = 0.0;
        hide();
        return;
    }
    const double limit = metresPerPixel * kLongestPx;
    double metres = 0.0;
    if (metric) {
        metres = roundDown(limit);
        label_ = metres >= 1000.0 ? QStringLiteral("%1 km").arg(QLocale(QLocale::English).toString(metres / 1000.0, 'g', 6))
                                  : QStringLiteral("%1 m").arg(metres);
    } else if (limit >= kMileM) {
        const double miles = roundDown(limit / kMileM);
        metres = miles * kMileM;
        label_ = QStringLiteral("%1 mi").arg(QLocale(QLocale::English).toString(miles, 'g', 6));
    } else {
        const double feet = roundDown(limit / kFootM);
        metres = feet * kFootM;
        label_ = QStringLiteral("%1 ft").arg(QLocale(QLocale::English).toString(feet, 'f', 0));
    }
    px_ = metres / metresPerPixel;
    resize(sizeHint());
    show();
    update();
}

QSize ScaleBar::sizeHint() const {
    const QFontMetrics fm(theme::ui(14));
    const int text = fm.horizontalAdvance(label_) + 14;
    return {std::max(static_cast<int>(px_), text) + 14, fm.height() + 10};
}

void ScaleBar::paintEvent(QPaintEvent*) {
    if (!(px_ > 0.0)) {
        return;
    }
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const double left = 6.0;
    const double y = height() / 2.0;
    const double tick = 9.0;
    const QFont font = theme::ui(14);
    const double half = QFontMetrics(font).horizontalAdvance(label_) / 2.0 + 6.0;
    const double middle = left + px_ / 2.0;
    QPainterPath bar;
    bar.moveTo(left, y - tick);
    bar.lineTo(left, y);
    bar.lineTo(middle - half, y);
    bar.moveTo(middle + half, y);
    bar.lineTo(left + px_, y);
    bar.lineTo(left + px_, y + tick);
    p.strokePath(bar, QPen(QColor(0, 0, 0, 200), 4.0, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));
    p.strokePath(bar, QPen(QColor(0xFF, 0xFF, 0xFF), 2.0, Qt::SolidLine, Qt::SquareCap, Qt::MiterJoin));

    const QRectF box(middle - half + 2.0, 0.0, 2.0 * half - 4.0, height());
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 230));
    p.drawRoundedRect(box.adjusted(0.0, 3.0, 0.0, -3.0), 4.0, 4.0);
    p.setFont(font);
    p.setPen(QColor(0xFF, 0xFF, 0xFF));
    p.drawText(box, Qt::AlignCenter, label_);
}

GridLabels::GridLabels(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    hide();
}

void GridLabels::setLabels(std::vector<GridText> labels, std::vector<QRect> avoid) {
    labels_ = std::move(labels);
    avoid_ = std::move(avoid);
    setVisible(!labels_.empty());
    update();
}

void GridLabels::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QFont font = theme::ui(11, QFont::DemiBold);
    p.setFont(font);
    const QFontMetrics metrics(font);
    constexpr int kInset = 4;
    constexpr int kPadX = 4;
    const int boxH = metrics.height() + 2;
    std::vector<QRect> taken = avoid_;
    for (int pass = 0; pass < 2; ++pass) {
        for (const GridText& label : labels_) {
            if (label.utm != (pass == 1)) {
                continue;
            }
            const int boxW = metrics.horizontalAdvance(label.text) + 2 * kPadX;
            QRect box;
            if (label.vertical) {
                const int x = static_cast<int>(std::lround(label.at.x())) - boxW / 2;
                const int y = std::max(kInset, static_cast<int>(std::lround(label.at.y())));
                box = QRect(x, pass == 1 ? y + boxH + 2 : y, boxW, boxH);
            } else {
                const int x = std::max(kInset, static_cast<int>(std::lround(label.at.x())));
                const int y = static_cast<int>(std::lround(label.at.y())) - boxH / 2;
                box = QRect(pass == 1 ? x + 2 : x, y, boxW, boxH);
            }
            if (box.left() < 0 || box.right() > width() || box.top() < 0 || box.bottom() > height()) {
                continue;
            }
            const QRect padded = box.adjusted(-3, -2, 3, 2);
            if (std::any_of(taken.begin(), taken.end(), [&](const QRect& r) { return r.intersects(padded); })) {
                continue;
            }
            taken.push_back(box);
            p.setPen(Qt::NoPen);
            p.setBrush(QColor(0, 0, 0, 150));
            p.drawRect(box);
            p.setPen(label.utm ? QColor(255, 196, 92) : QColor(255, 255, 255));
            p.drawText(box, Qt::AlignCenter, label.text);
        }
    }
}

MapPulse::MapPulse(std::function<std::optional<QPointF>()> place, QWidget* parent) : QWidget(parent), place_(std::move(place)) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    setFixedSize(150, 150);
    clock_.start();
    auto* timer = new QTimer(this);
    connect(timer, &QTimer::timeout, this, &MapPulse::follow);
    timer->start(33);
    follow();
}

void MapPulse::follow() {
    const auto at = place_();
    setVisible(at.has_value());
    if (at) {
        move((*at - QPointF(width() / 2.0, height() / 2.0)).toPoint());
        update();
    }
}

void MapPulse::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const QPointF middle(width() / 2.0, height() / 2.0);
    for (int i = 0; i < 3; ++i) {
        const double t = std::fmod(static_cast<double>(clock_.elapsed()) / 1800.0 + i / 3.0, 1.0);
        const int fade = static_cast<int>(230.0 * (1.0 - t));
        p.setPen(QPen(QColor(0xFF, 0x2D, 0x2D, fade), 4.0 - 2.0 * t));
        p.setBrush(QColor(0xFF, 0x2D, 0x2D, fade / 5));
        p.drawEllipse(middle, 14.0 + 56.0 * t, 14.0 + 56.0 * t);
    }
}

}  // namespace sa::app
