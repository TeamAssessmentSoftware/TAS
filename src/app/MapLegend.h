// The legend over the globe for the slope layers.

#pragma once

#include <QImage>
#include <QWidget>

#include <vector>

namespace sa::app {

struct LegendRow {
    QString label;
    QColor colour;
    QImage swatch;
};

struct LegendBlock {
    QString title;
    std::vector<LegendRow> rows;
};

class MapLegend : public QWidget {
    // A class of its own so the style sheet leaves it alone.
    Q_OBJECT

public:
    explicit MapLegend(QWidget* parent = nullptr);

    // The blocks to show, and in which palette.
    void setLayers(bool slopeAngle, bool slopeAspect, bool colourBlind);
    void setExtraBlocks(std::vector<LegendBlock> blocks);

    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    bool slopeAngle_ = false;
    bool slopeAspect_ = false;
    bool colourBlind_ = false;
    std::vector<LegendBlock> extra_;

};

}  // namespace sa::app
