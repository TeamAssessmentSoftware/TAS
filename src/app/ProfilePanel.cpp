#include "ProfilePanel.h"

#include <QFont>
#include <QFontMetrics>
#include <QPaintEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPen>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <string>

#include "Theme.h"
#include "sa/geo/FieldCalc.h"
#include "sa/terrain/ProfileText.h"

namespace sa::app {
namespace {

// The chart's drawing box.
constexpr double kChartW = 520.0;
constexpr double kChartH = 150.0;
constexpr double kPadL = 2.0;
constexpr double kPadR = 2.0;
constexpr double kPadT = 8.0;
constexpr double kPadB = 2.0;
// The chart's least height.
constexpr int kChartMinH = 60;

constexpr int kMargin = 14;
constexpr int kHeadingGap = 10;
constexpr int kStatsTop = 14;   // _profileStats' margin-top
constexpr int kCellMinW = 96;   // _profileCell's min-width
constexpr int kGapX = 12;       // and the gap between cells, 10px 12px
constexpr int kGapY = 10;
// The widest the panel grows.
constexpr int kFiguresMaxW = 524;
constexpr int kReasonTop = 20;  // the padding above the loading line and the reasons

const QColor kChartGround(255, 255, 255, 8);
const QColor kChartFill(0, 151, 251, 46);
const QColor kGainInk = theme::kOk;
const QColor kLossInk = theme::kDanger;

QFont labelFont() { return theme::ui(11); }

struct Cell {
    QString label;
    QString value;
    QColor ink;
};

// The distance, climb and height figures.
std::array<Cell, 6> cellsFor(const terrain::ProfileSummary& s, bool metricFirst) {
    const auto both = [](const std::string& text) { return QString::fromStdString(text); };
    return {{
        {QStringLiteral("Distance"), both(terrain::distanceBoth(s.totalDistanceM, metricFirst)), theme::kText},
        {QStringLiteral("Gain"), QStringLiteral("↑ ") + both(terrain::elevationBoth(s.gainM, metricFirst)), kGainInk},
        {QStringLiteral("Loss"), QStringLiteral("↓ ") + both(terrain::elevationBoth(s.lossM, metricFirst)), kLossInk},
        {QStringLiteral("Min"), both(terrain::elevationBoth(s.minM, metricFirst)), theme::kText},
        {QStringLiteral("Max"), both(terrain::elevationBoth(s.maxM, metricFirst)), theme::kText},
        {QStringLiteral("Est. time"), both(geo::formatHours(geo::munterHours(s.totalDistanceM, s.gainM, s.lossM))),
         theme::kText},
    }};
}

// Cells to a row.
int cellsPerRow(int width) {
    if (width >= 3 * kCellMinW + 2 * kGapX) {
        return 3;
    }
    return width >= 2 * kCellMinW + kGapX ? 2 : 1;
}

// Draws the figures and returns their height.
int figures(QPainter* p, const std::array<Cell, 6>& cells, int left, int top, int width) {
    const QFont valueFont = theme::ui(12, QFont::Bold);
    const QFont captionFont = labelFont();
    const QFontMetrics valueMetrics(valueFont);
    const QFontMetrics captionMetrics(captionFont);
    const auto perRow = static_cast<std::size_t>(cellsPerRow(width));
    int y = top;
    for (std::size_t first = 0; first < cells.size(); first += perRow) {
        const std::size_t count = std::min(perRow, cells.size() - first);
        const int cellW = (width - static_cast<int>(count - 1) * kGapX) / static_cast<int>(count);
        int rowH = 0;
        for (std::size_t i = first; i < first + count; ++i) {
            const int x = left + static_cast<int>(i - first) * (cellW + kGapX);
            const int valueH =
                valueMetrics.boundingRect(QRect(x, y, cellW, 10000), Qt::AlignLeft | Qt::TextWordWrap, cells[i].value)
                    .height();
            if (p != nullptr) {
                p->fillRect(QRect(x, y, 2, captionMetrics.height() + valueH), theme::kBorderStrong);
                p->setFont(captionFont);
                p->setPen(theme::kTextMuted);
                p->drawText(QRect(x + 8, y, cellW - 8, captionMetrics.height()), Qt::AlignLeft | Qt::AlignTop,
                            cells[i].label);
                p->setFont(valueFont);
                p->setPen(cells[i].ink);
                p->drawText(QRect(x + 8, y + captionMetrics.height(), cellW - 8, valueH),
                            Qt::AlignLeft | Qt::AlignTop | Qt::TextWordWrap, cells[i].value);
            }
            rowH = std::max(rowH, valueH + captionMetrics.height());
        }
        y += rowH + (first + count < cells.size() ? kGapY : 0);
    }
    return y - top;
}

// The panel's height with a chart this tall.
int panelHeight(int chartH) {
    const QFontMetrics heading(theme::ui(12, QFont::Bold));
    const QFontMetrics value(theme::ui(12, QFont::Bold));
    const QFontMetrics label(labelFont());
    const int row = value.height() + label.height();
    return kMargin + heading.height() + kHeadingGap + chartH + kStatsTop + 2 * row + kGapY + kMargin;
}

}  // namespace

ProfilePanel::ProfilePanel(QWidget* parent) : QWidget(parent) { setAttribute(Qt::WA_OpaquePaintEvent); }

QSize ProfilePanel::sizeHint() const { return {520, panelHeight(static_cast<int>(kChartH))}; }

QSize ProfilePanel::minimumSizeHint() const {
    // The layout holds the panel to this.
    return {2 * kMargin + kCellMinW, summary_ ? panelHeight(kChartMinH) : 80};
}

void ProfilePanel::showLoading(const QString& name) {
    name_ = name;
    text_ = QStringLiteral("Reading the terrain along the line…");
    summary_.reset();
    updateGeometry();
    update();
}

void ProfilePanel::showProfile(const QString& name, const sa::terrain::ProfileSummary& summary) {
    name_ = name;
    text_.clear();
    summary_ = summary;
    updateGeometry();  // a taller minimum, which the panel grows to if it has to
    update();
}

void ProfilePanel::showReason(const QString& name, const QString& reason) {
    name_ = name;
    text_ = reason;
    summary_.reset();
    updateGeometry();
    update();
}

void ProfilePanel::setMetricFirst(bool on) {
    metricFirst_ = on;
    update();
}

void ProfilePanel::clear() {
    name_.clear();
    text_.clear();
    summary_.reset();
    updateGeometry();
    update();
}

void ProfilePanel::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), theme::kBgPanel);
    p.setRenderHint(QPainter::Antialiasing);
    const int width = std::max(0, this->width() - 2 * kMargin);

    if (name_.isEmpty()) {
        p.setFont(theme::ui(12));
        p.setPen(theme::kTextDim);
        p.drawText(rect().adjusted(kMargin, kMargin, -kMargin, -kMargin), Qt::AlignCenter | Qt::TextWordWrap,
                   QStringLiteral("No profile yet. Measure ▸ Profile on the ribbon, then click points along a line on "
                                  "the globe and double-click to finish."));
        return;
    }

    int y = kMargin;
    p.setFont(theme::ui(12, QFont::Bold));
    p.setPen(theme::kText);
    const QFontMetrics heading(p.font());
    p.drawText(QRect(kMargin, y, width, heading.height()), Qt::AlignLeft | Qt::AlignVCenter,
               heading.elidedText(name_, Qt::ElideRight, width));
    y += heading.height() + kHeadingGap;

    if (!summary_ || !(summary_->totalDistanceM > 0.0) || summary_->points.size() < 2) {
        p.setFont(theme::ui(12));
        p.setPen(theme::kTextDim);
        p.drawText(QRect(kMargin, y + kReasonTop, width, std::max(0, height() - y - kReasonTop - kMargin)),
                   Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap, text_);
        return;
    }
    const terrain::ProfileSummary& s = *summary_;
    const std::array<Cell, 6> cells = cellsFor(s, metricFirst_);
    const int figuresW = std::min(width, kFiguresMaxW);
    const int figuresH = figures(nullptr, cells, kMargin, 0, figuresW);
    const int chartH =
        std::clamp(height() - y - kStatsTop - figuresH - kMargin, kChartMinH, static_cast<int>(kChartH));

    const QRectF chart(kMargin, y, width, chartH);
    QPainterPath ground;
    ground.addRect(chart);
    p.fillPath(ground, kChartGround);
    p.setPen(QPen(theme::kGridLine, 1.0, Qt::DashLine));
    for (int i = 1; i < 4; ++i) {
        const double gy = std::round(chart.top() + chart.height() * i / 4.0) + 0.5;
        p.drawLine(QPointF(chart.left(), gy), QPointF(chart.right(), gy));
    }
    p.setPen(QPen(theme::kBorder, 1.0));
    p.setBrush(Qt::NoBrush);
    p.drawRect(chart.adjusted(0.5, 0.5, -0.5, -0.5));
    p.save();
    p.setClipPath(ground);
    // A level line has no range.
    const double range = (s.maxM - s.minM) != 0.0 ? s.maxM - s.minM : 1.0;
    const double stretchX = chart.width() / kChartW;
    const double stretchY = chart.height() / kChartH;
    const auto xOf = [&](double d) {
        return chart.left() + (kPadL + d / s.totalDistanceM * (kChartW - kPadL - kPadR)) * stretchX;
    };
    const auto yOf = [&](double e) {
        return chart.top() + (kPadT + (1.0 - (e - s.minM) / range) * (kChartH - kPadT - kPadB)) * stretchY;
    };
    const double base = chart.top() + (kChartH - kPadB) * stretchY;

    // From the start of the route and to its end, not its first and last readings.
    QPainterPath area;
    area.moveTo(xOf(0.0), base);
    for (const terrain::ProfilePoint& point : s.points) {
        area.lineTo(xOf(point.distanceM), yOf(point.elevationM));
    }
    area.lineTo(xOf(s.totalDistanceM), base);
    area.closeSubpath();
    p.fillPath(area, kChartFill);

    QPainterPath line;
    line.moveTo(xOf(s.points.front().distanceM), yOf(s.points.front().elevationM));
    for (std::size_t i = 1; i < s.points.size(); ++i) {
        line.lineTo(xOf(s.points[i].distanceM), yOf(s.points[i].elevationM));
    }
    p.setPen(QPen(theme::kTabActive, 2.0, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin));
    p.setBrush(Qt::NoBrush);
    p.drawPath(line);
    p.restore();

    figures(&p, cells, kMargin, y + chartH + kStatsTop, figuresW);
}

}  // namespace sa::app
