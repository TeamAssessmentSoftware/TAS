#include "MapLegend.h"

#include <QFontMetrics>
#include <QPaintEvent>
#include <QPainter>
#include <QPen>

#include <algorithm>
#include <cstddef>
#include <vector>

#include "Theme.h"
#include "sa/terrain/SlopeShading.h"

namespace sa::app {
namespace {

// index.html's #mapLegend and _legendBlock's rows, in CSS pixels.
constexpr int kPadX = 10;
constexpr int kPadY = 7;
constexpr int kMaxWidth = 230;
constexpr int kSwatch = 11;
constexpr int kSwatchWide = 20;
constexpr int kSwatchGap = 8;
constexpr int kRowGap = 4;
constexpr int kTitlePad = 6;
constexpr int kTick = 3;
constexpr int kTitleGap = 4;
constexpr int kBlockGap = 4;

const QColor kSwatchEdge(255, 255, 255, 64);

using Row = LegendRow;
using Block = LegendBlock;

constexpr std::size_t kMaxRows = 8;

template <typename Legend>
std::vector<Row> rowsOf(const Legend& legend) {
    std::vector<Row> rows;
    for (const terrain::LegendEntry& entry : legend) {
        rows.push_back({QString::fromUtf8(entry.label.data(), static_cast<qsizetype>(entry.label.size())),
                        QColor(entry.rgb[0], entry.rgb[1], entry.rgb[2]), QImage()});
    }
    return rows;
}

std::vector<Block> blocksFor(bool slopeAngle, bool slopeAspect, bool colourBlind, const std::vector<Block>& extra) {
    std::vector<Block> out;
    for (const Block& b : extra) {
        Block shown{b.title, {}};
        for (std::size_t i = 0; i < b.rows.size() && i < kMaxRows; ++i) {
            shown.rows.push_back(b.rows[i]);
        }
        if (b.rows.size() > kMaxRows) {
            shown.rows.push_back({QStringLiteral("+%1 more").arg(b.rows.size() - kMaxRows), QColor(), QImage()});
        }
        out.push_back(std::move(shown));
    }
    if (slopeAngle) {
        out.push_back({QStringLiteral("Slope angle"), rowsOf(terrain::slopeLegend(colourBlind))});
    }
    if (slopeAspect) {
        out.push_back({QStringLiteral("Aspect"), rowsOf(terrain::aspectLegend(colourBlind))});
    }
    return out;
}

QFont titleFont() {
    return theme::ui(12, QFont::DemiBold);
}

QFont rowFont() { return theme::ui(12); }

int rowHeight() { return std::max(kSwatch, QFontMetrics(rowFont()).height()) + kRowGap; }

}  // namespace

MapLegend::MapLegend(QWidget* parent) : QWidget(parent) {
    setAttribute(Qt::WA_TransparentForMouseEvents);
    hide();
}

void MapLegend::setLayers(bool slopeAngle, bool slopeAspect, bool colourBlind) {
    slopeAngle_ = slopeAngle;
    slopeAspect_ = slopeAspect;
    colourBlind_ = colourBlind;
    resize(sizeHint());
    setVisible(slopeAngle || slopeAspect || !extra_.empty());
    update();
}

void MapLegend::setExtraBlocks(std::vector<LegendBlock> blocks) {
    extra_ = std::move(blocks);
    setLayers(slopeAngle_, slopeAspect_, colourBlind_);
}

QSize MapLegend::sizeHint() const {
    const QFontMetrics title(titleFont());
    const QFontMetrics row(rowFont());
    int width = 0;
    int height = kPadY;
    const std::vector<Block> blocks = blocksFor(slopeAngle_, slopeAspect_, colourBlind_, extra_);
    for (std::size_t b = 0; b < blocks.size(); ++b) {
        width = std::max(width, kTick + title.horizontalAdvance(blocks[b].title));
        for (const Row& r : blocks[b].rows) {
            width = std::max(width, kSwatchWide + kSwatchGap + row.horizontalAdvance(r.label));
        }
        height += (b > 0 ? kBlockGap : 0) + title.height() + kTitlePad + kTitleGap +
                  static_cast<int>(blocks[b].rows.size()) * rowHeight();
    }
    return {std::min(kMaxWidth, width + 2 * kPadX), height};
}

void MapLegend::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(QPen(theme::kBorder, 1.0));
    p.setBrush(theme::kBgDark);
    p.drawRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5));

    const QFont title = titleFont();
    const QFont row = rowFont();
    const QFontMetrics titleMetrics(title);
    const QFontMetrics rowMetrics(row);
    const int innerWidth = width() - 2 * kPadX;
    const int labelX = kPadX + kSwatchWide + kSwatchGap;
    const int labelWidth = innerWidth - kSwatchWide - kSwatchGap;
    const int rowH = rowHeight();
    const int bandH = titleMetrics.height() + kTitlePad;
    int y = 0;
    const std::vector<Block> blocks = blocksFor(slopeAngle_, slopeAspect_, colourBlind_, extra_);
    for (std::size_t b = 0; b < blocks.size(); ++b) {
        y += b > 0 ? kBlockGap : 0;
        p.setPen(Qt::NoPen);
        p.setBrush(theme::kBgTitle);
        p.drawRect(QRectF(1, y + 1, width() - 2, bandH - 1));
        p.setBrush(theme::kTabActive);
        p.drawRect(QRectF(1, y + 1, kTick, bandH - 1));
        p.setFont(title);
        p.setPen(theme::kText);
        p.drawText(QRect(kPadX, y + 1, innerWidth, bandH - 1), Qt::AlignLeft | Qt::AlignVCenter,
                   titleMetrics.elidedText(blocks[b].title, Qt::ElideRight, innerWidth));
        y += bandH + kTitleGap;

        p.setFont(row);
        for (const Row& r : blocks[b].rows) {
            const QRectF swatch(kPadX, y + (rowH - kSwatch) / 2.0, kSwatchWide, kSwatch);
            if (!r.swatch.isNull()) {
                p.drawImage(swatch, r.swatch);
            } else if (r.colour.isValid()) {
                p.setPen(QPen(kSwatchEdge, 1.0));
                p.setBrush(r.colour);
                p.drawRect(swatch.adjusted(0.5, 0.5, -0.5, -0.5));
            }

            p.setPen(theme::kText);
            p.drawText(QRect(labelX, y, labelWidth, rowH), Qt::AlignLeft | Qt::AlignVCenter,
                       rowMetrics.elidedText(r.label, Qt::ElideRight, labelWidth));
            y += rowH;
        }
    }
}

}  // namespace sa::app
