#include "MapCanvas.h"

#include "AttributionWord.h"

#include <QFontMetrics>
#include <QMouseEvent>
#include <QOpenGLContext>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QSurfaceFormat>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

#include "TileFetcher.h"
#include "Theme.h"
#include "sa/basemaps/Basemap.h"
#include "sa/geo/Utm.h"

namespace sa::app {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr int kTilePx = 256;

// Web Mercator's latitude limit.
constexpr double kMercatorMaxLat = 85.05112878;

// Meters per pixel at zoom 0, on the equator.
constexpr double kEquatorMetresPerPixelZ0 = 156543.03392804097;

double clampLat(double lat) { return std::clamp(lat, -kMercatorMaxLat, kMercatorMaxLat); }

constexpr double kDegreeSteps[] = {30, 10, 5, 2, 1, 0.5, 0.25, 0.1, 0.05, 0.02, 0.01, 0.005, 0.001};
constexpr double kUtmSteps[] = {100000, 10000, 1000, 100};

// The finest step that keeps lines apart.
template <std::size_t N>
double pickStep(const double (&steps)[N], double pxPerUnit, double minPx) {
    double chosen = steps[0];
    for (double s : steps) {
        if (s * pxPerUnit < minPx) break;
        chosen = s;
    }
    return chosen;
}

QString formatDeg(double v, double step) {
    int decimals = 0;
    if (step < 1.0) decimals = 1;
    if (step < 0.1) decimals = 2;
    if (step < 0.01) decimals = 3;
    return QString::number(v, 'f', decimals);
}

}  // namespace

MapCanvas::MapCanvas(QWidget* parent) : QOpenGLWidget(parent) {
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::CrossCursor);
    setMinimumSize(320, 240);

    basemapId_ = QString::fromStdString(basemaps::defaultId());

    tiles_ = new TileFetcher(this);
    connect(tiles_, &TileFetcher::tileReady, this, qOverload<>(&QWidget::update));
    connect(tiles_, &TileFetcher::activityChanged, this, &MapCanvas::tileActivity);
    connect(tiles_, &TileFetcher::sourceProblem, this, &MapCanvas::sourceProblem);
}

MapCanvas::~MapCanvas() = default;

// -- Web Mercator ------------------------------------------------------------

double MapCanvas::lonToWorldX(double lon, double worldSize) {
    return (lon + 180.0) / 360.0 * worldSize;
}

double MapCanvas::latToWorldY(double lat, double worldSize) {
    const double r = clampLat(lat) * kPi / 180.0;
    return (1.0 - std::log(std::tan(r) + 1.0 / std::cos(r)) / kPi) / 2.0 * worldSize;
}

double MapCanvas::worldXToLon(double x, double worldSize) {
    return x / worldSize * 360.0 - 180.0;
}

double MapCanvas::worldYToLat(double y, double worldSize) {
    const double n = kPi - 2.0 * kPi * y / worldSize;
    return 180.0 / kPi * std::atan(0.5 * (std::exp(n) - std::exp(-n)));
}

int MapCanvas::tileZoom() const {
    const basemaps::Basemap* b = basemaps::byId(basemapId_.toStdString());
    // Zooms past the source's limit have no tiles.
    const int ceiling = b != nullptr ? b->nativeMaxZoom : 19;
    return std::clamp(static_cast<int>(std::lround(zoom_)), 0, ceiling);
}

double MapCanvas::tileScale() const { return std::pow(2.0, zoom_ - tileZoom()); }

QPointF MapCanvas::toScreen(double lat, double lon) const {
    const double ws = static_cast<double>(kTilePx) * std::pow(2.0, tileZoom());
    const double s = tileScale();
    const double cx = lonToWorldX(centreLon_, ws);
    const double cy = latToWorldY(centreLat_, ws);
    return {(lonToWorldX(lon, ws) - cx) * s + width() / 2.0,
            (latToWorldY(lat, ws) - cy) * s + height() / 2.0};
}

void MapCanvas::fromScreen(double x, double y, double& lat, double& lon) const {
    const double ws = static_cast<double>(kTilePx) * std::pow(2.0, tileZoom());
    const double s = tileScale();
    const double cx = lonToWorldX(centreLon_, ws);
    const double cy = latToWorldY(centreLat_, ws);
    lon = worldXToLon(cx + (x - width() / 2.0) / s, ws);
    lat = worldYToLat(cy + (y - height() / 2.0) / s, ws);
}

double MapCanvas::metresPerPixel() const {
    return kEquatorMetresPerPixelZ0 * std::cos(centreLat_ * kPi / 180.0) / std::pow(2.0, zoom_);
}

QString MapCanvas::attribution() const {
    const basemaps::Basemap* b = basemaps::byId(basemapId_.toStdString());
    return b != nullptr ? attributionWord(QString::fromStdString(b->attribution)) : QString();
}

// -- GL ----------------------------------------------------------------------

void MapCanvas::initializeGL() {
    initializeOpenGLFunctions();

    // The OpenGL context in use.
    const QSurfaceFormat fmt = context()->format();
    const char* profile = "no profile";
    switch (fmt.profile()) {
        case QSurfaceFormat::CoreProfile: profile = "core"; break;
        case QSurfaceFormat::CompatibilityProfile: profile = "compatibility"; break;
        case QSurfaceFormat::NoProfile: profile = "no profile"; break;
    }
    glDescription_ = QStringLiteral("OpenGL %1.%2 %3")
                         .arg(fmt.majorVersion())
                         .arg(fmt.minorVersion())
                         .arg(QString::fromLatin1(profile));

    const auto* renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    if (renderer != nullptr) {
        glDescription_ += QStringLiteral("  ·  %1").arg(QString::fromLatin1(renderer));
    }

    emit contextReady(glDescription_);
}

void MapCanvas::paintGL() {
    glClearColor(theme::kBgDark.redF(), theme::kBgDark.greenF(), theme::kBgDark.blueF(), 1.0f);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing, true);
    p.setRenderHint(QPainter::TextAntialiasing, true);
    p.setRenderHint(QPainter::SmoothPixmapTransform, true);

    drawTiles(p);
    if (showGraticule_) drawGraticule(p);
    if (showUtmGrid_) drawUtmGrid(p);
    drawCrosshair(p);
    drawReceiver(p);
    drawScaleBar(p);
    drawAttribution(p);
}

void MapCanvas::drawTiles(QPainter& p) {
    const int z = tileZoom();
    const double s = tileScale();
    const double ws = static_cast<double>(kTilePx) * std::pow(2.0, z);
    const int n = 1 << z;  // tiles across the world at this zoom

    const double cx = lonToWorldX(centreLon_, ws);
    const double cy = latToWorldY(centreLat_, ws);

    // World-pixel bounds of the viewport at this tile zoom.
    const double wx0 = cx - (width() / 2.0) / s;
    const double wx1 = cx + (width() / 2.0) / s;
    const double wy0 = cy - (height() / 2.0) / s;
    const double wy1 = cy + (height() / 2.0) / s;

    const int tx0 = static_cast<int>(std::floor(wx0 / kTilePx));
    const int tx1 = static_cast<int>(std::floor(wx1 / kTilePx));
    const int ty0 = std::max(0, static_cast<int>(std::floor(wy0 / kTilePx)));
    const int ty1 = std::min(n - 1, static_cast<int>(std::floor(wy1 / kTilePx)));

    for (int ty = ty0; ty <= ty1; ++ty) {
        for (int tx = tx0; tx <= tx1; ++tx) {
            // Wraps the map from east to west.
            const int wrapped = ((tx % n) + n) % n;

            const QImage img = tiles_->tile(TileKey{z, wrapped, ty, basemapId_});
            const QRectF dest((tx * kTilePx - cx) * s + width() / 2.0,
                              (ty * kTilePx - cy) * s + height() / 2.0,
                              kTilePx * s, kTilePx * s);
            if (img.isNull()) {
                // Leaves the ground color until tiles load.
                continue;
            }
            p.drawImage(dest, img);
        }
    }
}

void MapCanvas::drawGraticule(QPainter& p) {
    double southLat = 0.0, westLon = 0.0, northLat = 0.0, eastLon = 0.0;
    fromScreen(0, height(), southLat, westLon);
    fromScreen(width(), 0, northLat, eastLon);

    // Degrees of longitude per pixel is constant in Mercator.
    const double pxPerDegLon = width() / std::max(1e-9, eastLon - westLon);
    const double pxPerDegLat = height() / std::max(1e-9, northLat - southLat);

    const double stepLon = pickStep(kDegreeSteps, pxPerDegLon, 90.0);
    const double stepLat = pickStep(kDegreeSteps, pxPerDegLat, 90.0);

    QPen pen(theme::kGridLine);
    pen.setWidthF(1.0);
    p.setFont(theme::mono(10));

    const double firstLon = std::floor(westLon / stepLon) * stepLon;
    for (double lon = firstLon; lon <= eastLon; lon += stepLon) {
        const double x = toScreen(centreLat_, lon).x();
        p.setPen(pen);
        p.drawLine(QPointF(x, 0), QPointF(x, height()));
        // Skip a label the left edge would clip.
        if (x >= 8) {
            p.setPen(theme::kTextDim);
            p.drawText(QPointF(x + 4, height() - 8), formatDeg(lon, stepLon) + QStringLiteral("°"));
        }
    }

    const double firstLat = std::floor(southLat / stepLat) * stepLat;
    for (double lat = firstLat; lat <= northLat; lat += stepLat) {
        const double y = toScreen(lat, centreLon_).y();
        p.setPen(pen);
        p.drawLine(QPointF(0, y), QPointF(width(), y));
        p.setPen(theme::kTextDim);
        p.drawText(QPointF(6, y - 4), formatDeg(lat, stepLat) + QStringLiteral("°"));
    }
}

void MapCanvas::drawUtmGrid(QPainter& p) {
    // The whole screen uses the view center's zone.
    if (!geo::isInsideUtm(centreLat_)) return;

    const int zone = geo::zoneFor(centreLat_, centreLon_);
    const bool north = centreLat_ >= 0;
    const double pxPerMetre = 1.0 / std::max(1e-9, metresPerPixel());

    const double step = pickStep(kUtmSteps, pxPerMetre, 110.0);

    // All four corners
    double minE = 1e18, maxE = -1e18, minN = 1e18, maxN = -1e18;
    const double xs[4] = {0.0, static_cast<double>(width()), 0.0, static_cast<double>(width())};
    const double ys[4] = {0.0, 0.0, static_cast<double>(height()), static_cast<double>(height())};
    for (int i = 0; i < 4; ++i) {
        double la = 0.0, lo = 0.0;
        fromScreen(xs[i], ys[i], la, lo);
        const auto en = geo::projectInto(clampLat(la), lo, zone);
        minE = std::min(minE, en.first);
        maxE = std::max(maxE, en.first);
        minN = std::min(minN, en.second);
        maxN = std::max(maxN, en.second);
    }

    if ((maxE - minE) / step > 200 || (maxN - minN) / step > 200) return;

    QPen pen(theme::kGridMajor);
    pen.setWidthF(1.0);
    pen.setStyle(Qt::DashLine);
    p.setFont(theme::mono(10));

    const double firstE = std::floor(minE / step) * step;
    for (double e = firstE; e <= maxE; e += step) {
        QPainterPath path;
        bool started = false;
        for (double nn = minN; nn <= maxN; nn += (maxN - minN) / 24.0) {
            const auto ll = geo::toLatLon(zone, north, e, nn);
            const QPointF pt = toScreen(ll.lat, ll.lon);
            if (!started) { path.moveTo(pt); started = true; } else { path.lineTo(pt); }
        }
        p.setPen(pen);
        p.drawPath(path);
    }

    const double firstN = std::floor(minN / step) * step;
    for (double nn = firstN; nn <= maxN; nn += step) {
        QPainterPath path;
        bool started = false;
        for (double e = minE; e <= maxE; e += (maxE - minE) / 24.0) {
            const auto ll = geo::toLatLon(zone, north, e, nn);
            const QPointF pt = toScreen(ll.lat, ll.lon);
            if (!started) { path.moveTo(pt); started = true; } else { path.lineTo(pt); }
        }
        p.setPen(pen);
        p.drawPath(path);
    }

    // Name the zone and the interval.
    const QString label =
        QStringLiteral("UTM %1%2  ·  %3 grid")
            .arg(zone)
            .arg(QChar(geo::bandFor(centreLat_)))
            .arg(step >= 1000 ? QStringLiteral("%1 km").arg(step / 1000.0, 0, 'g', 3)
                              : QStringLiteral("%1 m").arg(step, 0, 'g', 3));
    p.setPen(theme::kGridMajor);
    p.drawText(QPointF(10, 18), label);
}

QStringList MapCanvas::purgedTileCaches() const { return tiles_->purgedAtStartup(); }

void MapCanvas::setReceiverMark(const std::optional<ReceiverMark>& mark) {
    receiver_ = mark;
    update();
}

void MapCanvas::drawReceiver(QPainter& p) {
    if (!receiver_) {
        return;
    }
    const QPointF at = toScreen(receiver_->lat, receiver_->lon);
    // The position dot.
    const QColor fill = receiver_->stale ? theme::kTextDim : theme::kAccent2;

    p.save();
    p.translate(at);
    if (receiver_->headingDeg && !receiver_->stale) {
        p.save();
        p.rotate(*receiver_->headingDeg);  // 0 is north, clockwise, like the screen
        QPolygonF arrow;
        arrow << QPointF(0, -19) << QPointF(-6, -7) << QPointF(6, -7);
        p.setPen(Qt::NoPen);
        p.setBrush(fill);
        p.drawPolygon(arrow);
        p.restore();
    }
    p.setPen(QPen(theme::kBgDark, 2.0));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(QPointF(0, 0), 10.5, 10.5);
    p.setPen(QPen(Qt::white, 2.5));
    p.setBrush(fill);
    p.drawEllipse(QPointF(0, 0), 8.0, 8.0);
    p.restore();

    if (receiver_->stale && !receiver_->staleLabel.isEmpty()) {
        p.setFont(theme::mono(10));
        const QFontMetrics fm(p.font());
        const QRectF box(at.x() + 14, at.y() - 9, fm.horizontalAdvance(receiver_->staleLabel) + 10, 18);
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0x11, 0x11, 0x11, 220));
        p.drawRoundedRect(box, 3, 3);
        p.setPen(theme::kText);
        p.drawText(box, Qt::AlignCenter, receiver_->staleLabel);
    }
}

void MapCanvas::drawCrosshair(QPainter& p) {
    const double cx = width() / 2.0;
    const double cy = height() / 2.0;
    QPen pen(theme::kAccent);
    pen.setWidthF(1.2);
    p.setPen(pen);
    p.drawLine(QPointF(cx - 10, cy), QPointF(cx - 3, cy));
    p.drawLine(QPointF(cx + 3, cy), QPointF(cx + 10, cy));
    p.drawLine(QPointF(cx, cy - 10), QPointF(cx, cy - 3));
    p.drawLine(QPointF(cx, cy + 3), QPointF(cx, cy + 10));
}

void MapCanvas::drawScaleBar(QPainter& p) {
    const double mpp = metresPerPixel();
    if (mpp <= 0) return;

    double metres = mpp * 140.0;
    // Rounds to a 1, 2 or 5 step.
    const double mag = std::pow(10.0, std::floor(std::log10(metres)));
    const double norm = metres / mag;
    metres = (norm >= 5 ? 5 : norm >= 2 ? 2 : 1) * mag;
    const double barPx = metres / mpp;

    const double x = 14.0;
    const double y = height() - 34.0;  // above the longitude label row

    // A hairline of backing so the bar stays readable over bright imagery.
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 130));
    p.drawRect(QRectF(x - 6, y - 14, barPx + 78, 22));
    p.setBrush(Qt::NoBrush);

    QPen pen(theme::kText);
    pen.setWidthF(1.4);
    p.setPen(pen);
    p.drawLine(QPointF(x, y), QPointF(x + barPx, y));
    p.drawLine(QPointF(x, y - 4), QPointF(x, y + 4));
    p.drawLine(QPointF(x + barPx, y - 4), QPointF(x + barPx, y + 4));

    const QString text = metres >= 1000 ? QStringLiteral("%1 km").arg(metres / 1000.0, 0, 'g', 3)
                                        : QStringLiteral("%1 m").arg(metres, 0, 'g', 3);
    p.setFont(theme::mono(11));
    p.drawText(QPointF(x + barPx + 8, y + 4), text);
}

void MapCanvas::drawAttribution(QPainter& p) {
    // Every map source needs its credit shown.
    const QString text = attribution();
    if (text.isEmpty()) return;

    p.setFont(theme::ui(10));
    const QFontMetrics fm(p.font());
    const int w = fm.horizontalAdvance(text) + 14;
    const QRect box(width() - w - 8, height() - 26, w, 18);

    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0, 0, 0, 130));
    p.drawRect(box);
    p.setPen(theme::kTextDim);
    p.drawText(box, Qt::AlignCenter, text);
}

// -- interaction -------------------------------------------------------------

void MapCanvas::setBasemap(const QString& id) {
    if (id == basemapId_ || basemaps::byId(id.toStdString()) == nullptr) return;
    basemapId_ = id;
    tiles_->cancelPending();
    emit basemapChanged(id);
    update();
}

void MapCanvas::setCentre(double lat, double lon) {
    centreLat_ = clampLat(lat);
    centreLon_ = geo::wrapLongitude(lon);
    emit viewChanged();
    update();
}

void MapCanvas::setZoom(double z) {
    zoom_ = std::clamp(z, 1.0, 20.0);
    emit viewChanged();
    update();
}

void MapCanvas::zoomBy(double steps) { setZoom(zoom_ + steps); }

void MapCanvas::setGraticuleVisible(bool on) {
    showGraticule_ = on;
    update();
}

void MapCanvas::setUtmGridVisible(bool on) {
    showUtmGrid_ = on;
    update();
}

void MapCanvas::mousePressEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton) {
        dragging_ = true;
        dragFrom_ = e->pos();
        dragFromLat_ = centreLat_;
        dragFromLon_ = centreLon_;
        setCursor(Qt::ClosedHandCursor);
    }
}

void MapCanvas::mouseMoveEvent(QMouseEvent* e) {
    if (dragging_) {
        // Pans in pixels.
        const QPoint d = e->pos() - dragFrom_;
        const double ws = static_cast<double>(kTilePx) * std::pow(2.0, tileZoom());
        const double s = tileScale();
        const double cx = lonToWorldX(dragFromLon_, ws) - d.x() / s;
        const double cy = latToWorldY(dragFromLat_, ws) - d.y() / s;
        centreLon_ = geo::wrapLongitude(worldXToLon(cx, ws));
        centreLat_ = clampLat(worldYToLat(std::clamp(cy, 0.0, ws), ws));
        // Drop work for the view we just left.
        tiles_->cancelPending();
        emit viewChanged();
        update();
    }

    double lat = 0.0, lon = 0.0;
    fromScreen(e->position().x(), e->position().y(), lat, lon);
    emit cursorMoved(lat, geo::wrapLongitude(lon));
}

void MapCanvas::mouseReleaseEvent(QMouseEvent* e) {
    if (e->button() == Qt::LeftButton) {
        dragging_ = false;
        setCursor(Qt::CrossCursor);
    }
}

void MapCanvas::wheelEvent(QWheelEvent* e) {
    // Zooms about the cursor.
    double beforeLat = 0.0, beforeLon = 0.0;
    fromScreen(e->position().x(), e->position().y(), beforeLat, beforeLon);

    zoom_ = std::clamp(zoom_ + e->angleDelta().y() / 120.0 * 0.5, 1.0, 20.0);

    double afterLat = 0.0, afterLon = 0.0;
    fromScreen(e->position().x(), e->position().y(), afterLat, afterLon);
    centreLon_ = geo::wrapLongitude(centreLon_ + beforeLon - afterLon);
    centreLat_ = clampLat(centreLat_ + beforeLat - afterLat);

    tiles_->cancelPending();
    emit viewChanged();
    update();
}

void MapCanvas::leaveEvent(QEvent* e) {
    emit cursorLeft();
    QOpenGLWidget::leaveEvent(e);
}

}  // namespace sa::app
