#include "PointDropperPane.h"

#include <QButtonGroup>
#include <QComboBox>
#include <QDateTime>
#include <QHBoxLayout>
#include <QLabel>
#include <QLayoutItem>
#include <QLineEdit>
#include <QPushButton>
#include <QSpinBox>
#include <QToolButton>
#include <QVBoxLayout>

#include "Icons.h"
#include "Theme.h"

namespace sa::app {
namespace {

QToolButton* rowButton(const QString& icon, const QString& tip, const QColor& ink) {
    auto* b = new QToolButton;
    b->setProperty("role", "rowAction");
    b->setIcon(icons::icon(icon, ink, ink, ink));
    b->setIconSize(QSize(20, 20));
    b->setToolTip(tip);
    b->setFocusPolicy(Qt::TabFocus);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

}  // namespace

PointDropperPane::PointDropperPane(QWidget* parent) : QWidget(parent) {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(8, 8, 8, 8);
    column->setSpacing(8);

    auto* top = new QHBoxLayout;
    set_ = new QComboBox;
    set_->addItem(QStringLiteral("Markers"));
    set_->setToolTip(QStringLiteral("The icon set new points are dropped from"));
    top->addWidget(set_, 1);
    column->addLayout(top);

    auto* naming = new QHBoxLayout;
    prefix_ = new QLineEdit;
    prefix_->setPlaceholderText(QStringLiteral("Custom Prefix"));
    prefix_->setToolTip(QStringLiteral("Name new points with this prefix and a running number, instead of the time"));
    index_ = new QSpinBox;
    index_->setRange(1, 99999);
    index_->setToolTip(QStringLiteral("The number the next point gets"));
    auto* clear = new QPushButton(QStringLiteral("Clear"));
    clear->setToolTip(QStringLiteral("Back to names from the time"));
    connect(clear, &QPushButton::clicked, this, [this] {
        prefix_->clear();
        index_->setValue(1);
    });
    naming->addWidget(prefix_, 2);
    naming->addWidget(index_, 1);
    naming->addWidget(clear);
    column->addLayout(naming);

    auto* swatches = new QHBoxLayout;
    swatches->setSpacing(4);
    palette_ = new QButtonGroup(this);
    palette_->setExclusive(true);
    for (const tactical::Affiliation a : tactical::kAll) {
        auto* b = new QToolButton;
        b->setObjectName(QStringLiteral("DropperSwatch"));
        b->setCheckable(true);
        b->setIcon(tactical::icon(a, 30));
        b->setIconSize(QSize(30, 30));
        b->setMinimumSize(64, 42);
        b->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Fixed);
        b->setToolTip(QStringLiteral("%1 — click the map to place").arg(tactical::label(a)));
        b->setFocusPolicy(Qt::TabFocus);
        palette_->addButton(b, static_cast<int>(a));
        swatches->addWidget(b);
    }
    connect(palette_, &QButtonGroup::idClicked, this, [this](int id) { affiliation_ = static_cast<tactical::Affiliation>(id); });
    column->addLayout(swatches);
    setAffiliation(affiliation_);

    expand_ = new QToolButton;
    expand_->setObjectName(QStringLiteral("DropperExpand"));
    expand_->setText(QStringLiteral("Location"));
    expand_->setFont(theme::ui(17));
    expand_->setCheckable(true);
    expand_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    expand_->setIcon(icons::icon(QStringLiteral("chevron_right"), theme::kText, theme::kText, theme::kText));
    expand_->setFocusPolicy(Qt::TabFocus);
    column->addWidget(expand_);

    location_ = new QWidget;
    auto* form = new QVBoxLayout(location_);
    form->setContentsMargins(8, 0, 0, 0);
    form->setSpacing(6);
    coordinate_ = new QLineEdit;
    coordinate_->setPlaceholderText(QStringLiteral("MGRS, lat, lon, UTM or DMS"));
    auto* buttons = new QHBoxLayout;
    auto* ok = new QPushButton(QStringLiteral("OK"));
    auto* cancel = new QPushButton(QStringLiteral("Cancel"));
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    form->addWidget(coordinate_);
    form->addLayout(buttons);
    location_->hide();
    column->addWidget(location_);
    connect(expand_, &QToolButton::toggled, this, [this](bool on) {
        location_->setVisible(on);
        expand_->setIcon(icons::icon(on ? QStringLiteral("keyboard_arrow_down") : QStringLiteral("chevron_right"), theme::kText,
                                     theme::kText, theme::kText));
        if (on) {
            coordinate_->setFocus();
        }
    });
    const auto submit = [this] {
        if (!parse || !dropAt) {
            return;
        }
        if (const auto at = parse(coordinate_->text())) {
            dropAt(at->first, at->second);
            coordinate_->clear();
            expand_->setChecked(false);
        } else {
            coordinate_->setProperty("invalid", true);
            coordinate_->setToolTip(QStringLiteral("Not a coordinate: MGRS, lat/lon, UTM or DMS"));
        }
    };
    connect(ok, &QPushButton::clicked, this, submit);
    connect(coordinate_, &QLineEdit::returnPressed, this, submit);
    connect(cancel, &QPushButton::clicked, this, [this] {
        coordinate_->clear();
        expand_->setChecked(false);
    });

    auto* recent = new QLabel(QStringLiteral("Recently Added"));
    recent->setFont(theme::ui(17));
    column->addWidget(recent);
    auto* rows = new QWidget;
    recentRows_ = new QVBoxLayout(rows);
    recentRows_->setContentsMargins(0, 0, 0, 0);
    recentRows_->setSpacing(2);
    column->addWidget(rows);
    column->addStretch(1);
    rebuildRecent();
}

void PointDropperPane::setAffiliation(tactical::Affiliation affiliation) {
    affiliation_ = affiliation;
    if (QAbstractButton* b = palette_->button(static_cast<int>(affiliation))) {
        b->setChecked(true);
    }
}

QString PointDropperPane::nextName(tactical::Affiliation affiliation) {
    const QString prefix = prefix_->text().trimmed();
    if (prefix.isEmpty()) {
        return tactical::markerName(affiliation, QDateTime::currentDateTimeUtc());
    }
    const int n = index_->value();
    index_->setValue(n + 1);
    return tactical::markerName(prefix, n);
}

void PointDropperPane::addRecent(const Dropped& dropped) {
    recent_.insert(recent_.begin(), dropped);
    if (recent_.size() > 20) {
        recent_.resize(20);
    }
    rebuildRecent();
}

void PointDropperPane::removeRecent(std::uint64_t layer, std::size_t index) {
    std::erase_if(recent_, [&](const Dropped& d) { return d.layer == layer && d.index == index; });
    for (Dropped& d : recent_) {
        if (d.layer == layer && d.index > index) {
            --d.index;
        }
    }
    rebuildRecent();
}

void PointDropperPane::clearRecent() {
    recent_.clear();
    rebuildRecent();
}

void PointDropperPane::rebuildRecent() {
    while (QLayoutItem* item = recentRows_->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->deleteLater();
        }
        delete item;
    }
    if (recent_.empty()) {
        auto* none = new QLabel(QStringLiteral("Click the map to drop a point."));
        none->setProperty("role", "hint");
        recentRows_->addWidget(none);
        return;
    }
    for (const Dropped& d : recent_) {
        auto* row = new QWidget;
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(0, 2, 0, 2);
        line->setSpacing(6);
        auto* swatch = new QLabel;
        swatch->setPixmap(tactical::icon(d.affiliation, 20).pixmap(20, 20));
        auto* text = new QLabel(QStringLiteral("%1\n%2").arg(d.name, d.where));
        text->setFont(theme::ui(11));
        auto* details = rowButton(QStringLiteral("edit"), QStringLiteral("Details"), theme::kText);
        auto* del = rowButton(QStringLiteral("delete"), QStringLiteral("Delete"), QColor(0xE8, 0x11, 0x23));
        line->addWidget(swatch);
        line->addWidget(text, 1);
        line->addWidget(details);
        line->addWidget(del);
        const Dropped item = d;
        connect(details, &QToolButton::clicked, this, [this, item] {
            if (this->edit) {
                this->edit(item);
            }
        });
        connect(del, &QToolButton::clicked, this, [this, item] {
            if (remove) {
                remove(item);
            }
        });
        recentRows_->addWidget(row);
    }
}

}  // namespace sa::app
