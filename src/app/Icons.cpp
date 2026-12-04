#include "Icons.h"

#include <QHash>
#include <QImage>
#include <QPainter>
#include <QSvgRenderer>

#include "Theme.h"

namespace sa::app::icons {
namespace {

// Rendered at twice the size asked for and marked so.
constexpr qreal kRatio = 2.0;

// The sizes a control is likely to ask a QIcon for.
constexpr int kSizes[] = {14, 16, 18, 20, 24, 28, 32};

}  // namespace

QPixmap pixmap(const QString& name, int px, const QColor& colour) {
    static QHash<QString, QPixmap> cache;
    const QString key = QStringLiteral("%1|%2|%3").arg(name).arg(px).arg(colour.name(QColor::HexArgb));
    if (const auto hit = cache.constFind(key); hit != cache.cend()) {
        return *hit;
    }
    QSvgRenderer svg(QStringLiteral(":/icons/%1.svg").arg(name));
    if (!svg.isValid()) {
        return {};
    }
    const int side = static_cast<int>(px * kRatio);
    QImage image(side, side, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    {
        QPainter p(&image);
        p.setRenderHint(QPainter::Antialiasing);
        svg.render(&p, QRectF(0, 0, side, side));
        // The glyph's own black becomes the color asked for, its edges kept.
        p.setCompositionMode(QPainter::CompositionMode_SourceIn);
        p.fillRect(image.rect(), colour);
    }
    QPixmap out = QPixmap::fromImage(image);
    out.setDevicePixelRatio(kRatio);
    cache.insert(key, out);
    return out;
}

QIcon icon(const QString& name, const QColor& rest, const QColor& hover, const QColor& checked) {
    QIcon out;
    for (const int px : kSizes) {
        out.addPixmap(pixmap(name, px, rest), QIcon::Normal, QIcon::Off);
        out.addPixmap(pixmap(name, px, hover), QIcon::Active, QIcon::Off);
        out.addPixmap(pixmap(name, px, checked), QIcon::Normal, QIcon::On);
        out.addPixmap(pixmap(name, px, checked), QIcon::Active, QIcon::On);
        out.addPixmap(pixmap(name, px, hover), QIcon::Selected, QIcon::Off);
        out.addPixmap(pixmap(name, px, checked), QIcon::Selected, QIcon::On);
        out.addPixmap(pixmap(name, px, theme::kTextDisabled), QIcon::Disabled, QIcon::Off);
        out.addPixmap(pixmap(name, px, theme::kTextDisabled), QIcon::Disabled, QIcon::On);
    }
    return out;
}

QIcon icon(const QString& name) { return icon(name, theme::kIconInk, theme::kText, theme::kAccent); }

QIcon toggle(const QString& on, const QString& off, const QColor& onColour, const QColor& offColour) {
    QIcon out;
    for (const int px : kSizes) {
        out.addPixmap(pixmap(off, px, offColour), QIcon::Normal, QIcon::Off);
        out.addPixmap(pixmap(off, px, theme::kText), QIcon::Active, QIcon::Off);
        out.addPixmap(pixmap(on, px, onColour), QIcon::Normal, QIcon::On);
        out.addPixmap(pixmap(on, px, onColour), QIcon::Active, QIcon::On);
        out.addPixmap(pixmap(off, px, theme::kText), QIcon::Selected, QIcon::Off);
        out.addPixmap(pixmap(on, px, onColour), QIcon::Selected, QIcon::On);
        out.addPixmap(pixmap(off, px, theme::kTextMuted), QIcon::Disabled, QIcon::Off);
        out.addPixmap(pixmap(on, px, theme::kTextMuted), QIcon::Disabled, QIcon::On);
    }
    return out;
}

}  // namespace sa::app::icons
