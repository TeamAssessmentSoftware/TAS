#include "CoordinateStrip.h"

#include <QFontMetrics>
#include <QHBoxLayout>
#include <QLabel>
#include <QRegularExpression>

#include "Theme.h"
#include "sa/geo/Format.h"
#include "sa/geo/Utm.h"

namespace sa::app {
namespace {

constexpr int kGap = 6;
constexpr int kPad = 6;

struct Format {
    const char* name;
    const char* widest;
};

constexpr Format kFormats[] = {
    {"MGRS", "60X WW 00000 00000"},
    {"UTM", "60X 000000E 0000000N"},
    {"DD", "-00.00000°, -000.00000°"},
    {"DMS", "00°00'00.0\" S 000°00'00.0\" W"},
    {"DDM", "00° 00.000' S 000° 00.000' W"},
};

}  // namespace

QString spacedMgrs(double lat, double lon) {
    QString mgrs = QString::fromStdString(geo::toMgrs(lat, lon));
    static const QRegularExpression square(QStringLiteral("^(\\d{1,2}[C-X])([A-Z]{2})\\s*"));
    mgrs.replace(square, QStringLiteral("\\1 \\2 "));
    return mgrs;
}

CoordinateStrip::CoordinateStrip(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("CoordinateStrip"));
    const QFont valueFont = theme::ui(13, QFont::Bold);
    const QFont captionFont = theme::ui(11);
    const QFontMetrics valueMetrics(valueFont);
    const QFontMetrics captionMetrics(captionFont);
    for (const Format& f : kFormats) {
        Group g;
        g.box = new QWidget(this);
        g.box->setObjectName(QStringLiteral("CoordinateBox"));
        g.box->setAttribute(Qt::WA_StyledBackground);
        auto* row = new QHBoxLayout(g.box);
        row->setContentsMargins(kPad, 0, kPad, 0);
        row->setSpacing(5);
        auto* caption = new QLabel(QString::fromLatin1(f.name), g.box);
        caption->setObjectName(QStringLiteral("CoordinateCaption"));
        caption->setProperty("role", "caption");
        caption->setFont(captionFont);
        row->addWidget(caption);
        g.value = new QLabel(g.box);
        g.value->setObjectName(QStringLiteral("CoordinateReadout"));
        g.value->setFont(valueFont);
        g.value->setTextInteractionFlags(Qt::TextSelectableByMouse);
        const int valueWidth = valueMetrics.horizontalAdvance(QString::fromUtf8(f.widest)) + 6;
        g.value->setFixedWidth(valueWidth);
        row->addWidget(g.value);
        g.width = captionMetrics.horizontalAdvance(QString::fromLatin1(f.name)) + 2 + 5 + valueWidth + 2 * kPad;
        groups_.push_back(g);
    }
    setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Preferred);
}

void CoordinateStrip::setPosition(double lat, double lon, bool fromCursor) {
    const QString values[] = {
        spacedMgrs(lat, lon),
        QString::fromStdString(geo::toUtmString(lat, lon)),
        QString::fromStdString(geo::toDD(lat, lon)),
        QString::fromStdString(geo::toDMS(lat, lon)),
        QString::fromStdString(geo::toDDM(lat, lon)),
    };
    const QString where = fromCursor ? QStringLiteral("under the pointer") : QStringLiteral("at the middle of the map");
    for (std::size_t i = 0; i < groups_.size(); ++i) {
        groups_[i].value->setText(values[i]);
        groups_[i].box->setToolTip(QStringLiteral("%1 %2").arg(QString::fromLatin1(kFormats[i].name), where));
    }
}

QSize CoordinateStrip::sizeHint() const {
    int w = 0;
    for (const Group& g : groups_) {
        w += g.width + (w > 0 ? kGap : 0);
    }
    return {w, QFontMetrics(theme::ui(13, QFont::Bold)).height() + 4};
}

QSize CoordinateStrip::minimumSizeHint() const {
    return {groups_.empty() ? 0 : groups_.front().width, QFontMetrics(theme::ui(13, QFont::Bold)).height() + 4};
}

void CoordinateStrip::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    fit();
}

void CoordinateStrip::fit() {
    int x = 0;
    for (const Group& g : groups_) {
        const int start = x > 0 ? x + kGap : 0;
        const bool fits = start + g.width <= width() || x == 0;
        g.box->setVisible(fits);
        if (fits) {
            g.box->setGeometry(start, 0, g.width, height());
            x = start + g.width;
        } else {
            x = width() + 1;
        }
    }
}

}  // namespace sa::app
