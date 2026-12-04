#include "Ribbon.h"

#include <QAction>
#include <QActionEvent>
#include <QButtonGroup>
#include <QResizeEvent>
#include <QScrollArea>
#include <QScrollBar>
#include <QStackedWidget>
#include <QStyleOption>
#include <QStylePainter>
#include <QTimer>
#include <QWheelEvent>
#include <QFontMetrics>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cstdlib>

#include "Icons.h"
#include "Theme.h"

namespace sa::app {
namespace {

constexpr int kButtonHeight = 70;
constexpr int kButtonMinWidth = 40;
constexpr int kButtonMaxWidth = 84;
constexpr int kIconPx = theme::kIconRibbon;
constexpr int kIconTop = 4;
constexpr int kLineHeight = 14;
constexpr int kPageHeight = 92;

QString twoLines(QString text) {
    text.remove(QChar(0x2026));
    text = text.trimmed();
    if (!text.contains(QLatin1Char(' '))) {
        return text;
    }
    const int middle = static_cast<int>(text.size()) / 2;
    int best = -1;
    for (int i = 0; i < text.size(); ++i) {
        if (text[i] == QLatin1Char(' ') && (best < 0 || std::abs(i - middle) < std::abs(best - middle))) {
            best = i;
        }
    }
    text[best] = QLatin1Char('\n');
    return text;
}

class RibbonButton : public QToolButton {
public:
    RibbonButton() {
        setProperty("role", "ribbon");
        setToolButtonStyle(Qt::ToolButtonTextUnderIcon);
        setIconSize(QSize(kIconPx, kIconPx));
        setFont(theme::ui(12));
        setFocusPolicy(Qt::TabFocus);
        setCursor(Qt::PointingHandCursor);
        setMinimumWidth(kButtonMinWidth);
        setMaximumWidth(kButtonMaxWidth);
        setFixedHeight(kButtonHeight);
    }

protected:
    void actionEvent(QActionEvent* e) override {
        QToolButton::actionEvent(e);
        if (QAction* a = defaultAction(); a != nullptr && e->action() == a) {
            setText(twoLines(a->iconText()));
        }
    }

    void paintEvent(QPaintEvent*) override {
        QStylePainter p(this);
        QStyleOptionToolButton opt;
        initStyleOption(&opt);
        const QIcon glyph = opt.icon;
        opt.text.clear();
        opt.icon = QIcon();
        p.drawComplexControl(QStyle::CC_ToolButton, opt);
        const QIcon::Mode mode = !isEnabled() ? QIcon::Disabled : underMouse() ? QIcon::Active : QIcon::Normal;
        glyph.paint(&p, QRect((width() - kIconPx) / 2, kIconTop, kIconPx, kIconPx), Qt::AlignCenter, mode, QIcon::Off);
        p.setFont(font());
        p.setPen(isEnabled() ? theme::kText : theme::kTextDisabled);
        int y = kIconTop + kIconPx + 2;
        for (const QString& line : text().split(QLatin1Char('\n'))) {
            p.drawText(QRect(0, y, width(), kLineHeight + 2), Qt::AlignHCenter | Qt::AlignTop | Qt::TextHideMnemonic, line);
            y += kLineHeight;
        }
    }
};

}  // namespace

RibbonGroup::RibbonGroup(const QString& title, QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("RibbonGroup"));
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Preferred);
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(2, 3, 2, 2);
    column->setSpacing(0);
    row_ = new QHBoxLayout;
    row_->setContentsMargins(0, 0, 0, 0);
    row_->setSpacing(0);
    column->addLayout(row_);
    column->addStretch(1);
    auto* caption = new QLabel(title);
    caption->setProperty("role", "groupCaption");
    caption->setAlignment(Qt::AlignHCenter);
    caption->setFont(theme::ui(12));
    column->addWidget(caption);
}

QToolButton* RibbonGroup::add(QAction* action) {
    auto* b = new RibbonButton;
    b->setDefaultAction(action);
    b->setText(twoLines(action->iconText()));
    row_->addWidget(b, 0, Qt::AlignTop);
    return b;
}

QToolButton* RibbonGroup::addMenu(const QString& label, const QString& icon, const QString& tooltip, QMenu* menu) {
    auto* b = new RibbonButton;
    const QString lines = twoLines(label);
    b->setText(lines + (lines.contains(QLatin1Char('\n')) ? QStringLiteral(" ▾") : QStringLiteral("\n▾")));
    b->setIcon(icons::icon(icon, theme::kIconInk, theme::kIconInk, theme::kIconInk));
    b->setToolTip(tooltip);
    b->setPopupMode(QToolButton::InstantPopup);
    b->setMenu(menu);
    row_->addWidget(b, 0, Qt::AlignTop);
    return b;
}

Ribbon::Ribbon(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("Ribbon"));
    setAttribute(Qt::WA_StyledBackground);
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    pages_ = new QStackedWidget;
    pages_->setFixedHeight(kPageHeight);
    column->addWidget(pages_);
    for (int side = 0; side < 2; ++side) {
        auto* arrow = new QToolButton(this);
        arrow->setProperty("role", "ribbonScroll");
        arrow->setIcon(icons::icon(side == 0 ? QStringLiteral("chevron_left") : QStringLiteral("chevron_right")));
        arrow->setIconSize(QSize(theme::kIcon, theme::kIcon));
        arrow->setFixedSize(20, kPageHeight - 8);
        arrow->setAutoRepeat(true);
        arrow->setFocusPolicy(Qt::TabFocus);
        arrow->hide();
        connect(arrow, &QToolButton::clicked, this, [this, side] { scrollBy(side == 0 ? -120 : 120); });
        (side == 0 ? left_ : right_) = arrow;
    }
    strip_ = new QWidget;
    strip_->setObjectName(QStringLiteral("RibbonTabs"));
    stripRow_ = new QHBoxLayout(strip_);
    stripRow_->setContentsMargins(0, 0, 0, 0);
    stripRow_->setSpacing(2);
    tabs_ = new QButtonGroup(this);
    tabs_->setExclusive(true);
    connect(tabs_, &QButtonGroup::idClicked, this, [this](int id) {
        pages_->setCurrentIndex(id);
        clickExpanded_ = collapsed_;
        if (collapsed_) {
            setCollapsed(false);
        }
        refreshArrows();
        emit tabChanged(id);
    });
}

void Ribbon::setCollapsed(bool collapsed) {
    if (collapsed == collapsed_) {
        return;
    }
    collapsed_ = collapsed;
    pages_->setVisible(!collapsed);
    refreshArrows();
    emit collapsedChanged(collapsed);
}

QScrollArea* Ribbon::currentScroll() const { return qobject_cast<QScrollArea*>(pages_->currentWidget()); }

void Ribbon::scrollBy(int dx) {
    if (QScrollArea* s = currentScroll()) {
        s->horizontalScrollBar()->setValue(s->horizontalScrollBar()->value() + dx);
        refreshArrows();
    }
}

void Ribbon::refreshArrows() {
    QScrollArea* s = currentScroll();
    const QScrollBar* bar = s != nullptr ? s->horizontalScrollBar() : nullptr;
    const bool overflow = !collapsed_ && bar != nullptr && bar->maximum() > 0;
    left_->setVisible(overflow && bar->value() > 0);
    right_->setVisible(overflow && bar->value() < bar->maximum());
    left_->move(2, 4);
    right_->move(width() - right_->width() - 2, 4);
    left_->raise();
    right_->raise();
}

void Ribbon::resizeEvent(QResizeEvent* e) {
    QWidget::resizeEvent(e);
    QTimer::singleShot(0, this, &Ribbon::refreshArrows);
}

bool Ribbon::eventFilter(QObject* watched, QEvent* e) {
    if (e->type() == QEvent::MouseButtonDblClick && watched->property("role").toString() == QLatin1String("ribbonTab")) {
        if (!clickExpanded_) {
            setCollapsed(true);
        }
        clickExpanded_ = false;
        return true;

    }
    if (e->type() == QEvent::Wheel) {
        auto* wheel = static_cast<QWheelEvent*>(e);
        const int delta = wheel->angleDelta().y() != 0 ? wheel->angleDelta().y() : wheel->angleDelta().x();
        scrollBy(-delta / 2);
        return true;
    }
    return QWidget::eventFilter(watched, e);
}

void Ribbon::addTab(const QString& title) {
    auto* body = new QWidget;
    body->setObjectName(QStringLiteral("RibbonPage"));
    auto* row = new QHBoxLayout(body);
    row->setContentsMargins(4, 0, 4, 0);
    row->setSpacing(3);
    row->addStretch(1);
    auto* scroll = new QScrollArea;
    scroll->setObjectName(QStringLiteral("RibbonScroll"));
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setWidgetResizable(true);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setWidget(body);
    scroll->viewport()->installEventFilter(this);
    connect(scroll->horizontalScrollBar(), &QScrollBar::rangeChanged, this, &Ribbon::refreshArrows);
    const int index = pages_->addWidget(scroll);

    rows_.push_back(row);
    auto* tab = new QToolButton;
    tab->setProperty("role", "ribbonTab");
    tab->setText(QString(title).replace(QLatin1Char('&'), QStringLiteral("&&")));
    tab->setCheckable(true);
    tab->setFont(theme::ui(12));
    tab->setCursor(Qt::PointingHandCursor);
    tab->setFocusPolicy(Qt::TabFocus);
    tab->installEventFilter(this);
    tabs_->addButton(tab, index);

    stripRow_->addWidget(tab);
    if (index == 0) {
        tab->setChecked(true);
        pages_->setCurrentIndex(0);
    }
}

QHBoxLayout* Ribbon::page() {
    if (rows_.empty()) {
        addTab(QStringLiteral("Home"));
        strip_->hide();
    }
    return rows_.back();
}

int Ribbon::currentTab() const { return pages_->currentIndex(); }

bool Ribbon::contextShown() const { return contextTab_ != nullptr && !contextTab_->isHidden(); }

void Ribbon::showContext(const QString& title, QWidget* content) {
    if (contextTab_ == nullptr) {
        contextPage_ = new QWidget;
        contextPage_->setObjectName(QStringLiteral("RibbonPage"));
        contextRow_ = new QHBoxLayout(contextPage_);
        contextRow_->setContentsMargins(4, 0, 4, 0);
        contextRow_->setSpacing(3);
        contextIndex_ = pages_->addWidget(contextPage_);
        contextTab_ = new QToolButton;
        contextTab_->setProperty("role", "ribbonTab");
        contextTab_->setCheckable(true);
        contextTab_->setFont(theme::ui(12));
        contextTab_->setFocusPolicy(Qt::TabFocus);
        contextTab_->setFixedHeight(strip_->height() > 0 ? strip_->height() : 26);
        tabs_->addButton(contextTab_, contextIndex_);
        stripRow_->addWidget(contextTab_);
    }
    if (!contextShown()) {
        returnTo_ = pages_->currentIndex() == contextIndex_ ? 0 : pages_->currentIndex();
    }
    while (QLayoutItem* item = contextRow_->takeAt(0)) {
        if (QWidget* w = item->widget(); w != nullptr && w != content) {
            w->hide();
            w->setParent(nullptr);
        }
        delete item;
    }
    contextRow_->addWidget(content);
    contextRow_->addStretch(1);
    content->show();
    contextTab_->setText(QString(title).replace(QLatin1Char('&'), QStringLiteral("&&")));
    contextTab_->show();
    contextTab_->setChecked(true);
    pages_->setCurrentIndex(contextIndex_);
    if (collapsed_) {
        setCollapsed(false);
    }
}

void Ribbon::hideContext() {
    if (!contextShown()) {
        return;
    }
    contextTab_->hide();
    if (QAbstractButton* back = tabs_->button(returnTo_)) {
        back->setChecked(true);
    }
    pages_->setCurrentIndex(returnTo_);
    refreshArrows();
}

bool Ribbon::showTab(const QString& title) {
    for (QAbstractButton* b : tabs_->buttons()) {
        const QString shown = QString(b->text()).replace(QStringLiteral("&&"), QStringLiteral("&"));
        if (shown.compare(title, Qt::CaseInsensitive) == 0 || shown.startsWith(title, Qt::CaseInsensitive)) {
            b->setChecked(true);
            pages_->setCurrentIndex(tabs_->id(b));
            emit tabChanged(tabs_->id(b));
            return true;
        }
    }
    return false;
}

RibbonGroup* Ribbon::addGroupToTab(const QString& tab, const QString& title) {
    for (QAbstractButton* b : tabs_->buttons()) {
        const QString shown = QString(b->text()).replace(QStringLiteral("&&"), QStringLiteral("&"));
        if (shown.compare(tab, Qt::CaseInsensitive) != 0) {
            continue;
        }
        const int index = tabs_->id(b);
        if (index < 0 || static_cast<std::size_t>(index) >= rows_.size()) {
            return nullptr;
        }
        QHBoxLayout* row = rows_[static_cast<std::size_t>(index)];
        auto* holder = new QWidget;
        auto* line = new QHBoxLayout(holder);
        line->setContentsMargins(0, 0, 0, 0);
        line->setSpacing(3);
        if (row->count() > 1) {
            auto* rule = new QFrame;
            rule->setObjectName(QStringLiteral("RibbonRule"));
            rule->setFixedWidth(1);
            line->addWidget(rule);
        }
        auto* group = new RibbonGroup(title);
        line->addWidget(group);
        row->insertWidget(row->count() - 1, holder);
        refreshArrows();
        return group;
    }
    return nullptr;
}

void Ribbon::removeGroup(QWidget* group) {
    if (group == nullptr) {
        return;
    }
    QWidget* holder = group->parentWidget();
    if (holder != nullptr && holder->objectName().isEmpty() && holder->layout() != nullptr && holder->layout()->count() <= 2) {
        holder->hide();
        holder->deleteLater();
    } else {
        group->hide();
        group->deleteLater();
    }
    refreshArrows();
}

RibbonGroup* Ribbon::addGroup(const QString& title) {
    QHBoxLayout* row = page();
    if (row->count() > 1) {
        auto* rule = new QFrame;
        rule->setObjectName(QStringLiteral("RibbonRule"));
        rule->setFixedWidth(1);
        row->insertWidget(row->count() - 1, rule);
    }
    auto* group = new RibbonGroup(title);
    row->insertWidget(row->count() - 1, group);
    return group;
}

}  // namespace sa::app
