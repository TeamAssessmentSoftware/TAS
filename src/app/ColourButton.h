#pragma once

#include <QColor>
#include <QColorDialog>
#include <QPainter>
#include <QPushButton>

#include <functional>

#include "Theme.h"

namespace sa::app {

class ColourButton : public QPushButton {
public:
    explicit ColourButton(bool alpha) : alpha_(alpha) {
        setFixedSize(64, 26);
        setCursor(Qt::PointingHandCursor);
        connect(this, &QPushButton::clicked, this, [this] {
            const QColor c = QColorDialog::getColor(colour_, this, QStringLiteral("Color"),
                                                    alpha_ ? QColorDialog::ShowAlphaChannel : QColorDialog::ColorDialogOptions());
            if (c.isValid()) {
                setColour(c);
                if (onChanged) {
                    onChanged();
                }
            }
        });
    }

    QColor colour() const { return colour_; }
    void setColour(const QColor& c) {
        colour_ = c;
        update();
    }

    std::function<void()> onChanged;

protected:
    void paintEvent(QPaintEvent*) override {
        QPainter p(this);
        p.setRenderHint(QPainter::Antialiasing);
        const QRectF r = QRectF(rect()).adjusted(1, 1, -1, -1);
        p.setPen(QPen(theme::kBorder, 1));
        p.setBrush(theme::kBgRow);
        p.drawRect(r);
        const QRectF chip = r.adjusted(4, 4, -4, -4);
        for (int i = 0; i < 6; ++i) {
            p.fillRect(QRectF(chip.left() + i * chip.width() / 6.0, chip.top(), chip.width() / 12.0, chip.height()),
                       QColor(255, 255, 255, 30));
        }
        p.setPen(Qt::NoPen);
        p.setBrush(colour_);
        p.drawRect(chip);
    }

private:
    QColor colour_;
    bool alpha_;
};

}
