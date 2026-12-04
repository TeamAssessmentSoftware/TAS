#include "SidePanel.h"

#include <QApplication>
#include <QHBoxLayout>
#include <QLabel>
#include <QMenu>
#include <QPainter>
#include <QScrollArea>
#include <QSignalBlocker>
#include <QStackedWidget>
#include <QStyle>
#include <QTabBar>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

#include "Icons.h"
#include "Theme.h"

namespace sa::app {
namespace {

constexpr int kHeaderHeight = 24;

QToolButton* headerButton(const QString& icon, const QString& tip) {
    auto* b = new QToolButton;
    b->setIcon(icons::icon(icon, theme::kText, theme::kText, theme::kText));
    b->setIconSize(QSize(14, 14));
    b->setFixedSize(18, 18);
    b->setToolTip(tip);
    b->setFocusPolicy(Qt::TabFocus);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

}  // namespace

DockHeader::DockHeader(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("DockHeader"));
    setFixedHeight(kHeaderHeight);
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(0, 0, 3, 0);
    row->setSpacing(1);
    row->addStretch(1);
    menu_ = headerButton(QStringLiteral("arrow_drop_down"), QStringLiteral("Open panes"));
    menu_->setPopupMode(QToolButton::InstantPopup);
    close_ = headerButton(QStringLiteral("close"), QStringLiteral("Close"));
    row->addWidget(menu_);
    row->addWidget(close_);
}

void DockHeader::setTitle(const QString& title) {
    title_ = title;
    update();
}

void DockHeader::setActive(bool active) {
    if (active == active_) {
        return;
    }
    active_ = active;
    setProperty("active", active);
    style()->unpolish(this);
    style()->polish(this);
    for (QToolButton* b : {menu_, close_}) {
        style()->unpolish(b);
        style()->polish(b);
    }
    update();
}

void DockHeader::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), active_ ? theme::kAccent : theme::kBgTitle);
    if (!active_) {
        p.fillRect(0, 0, 2, height(), theme::kBorderStrong);
        p.fillRect(0, height() - 1, width(), 1, theme::kBorder);
    }
    p.setFont(theme::ui(12, QFont::DemiBold));
    p.setPen(theme::kIconInk);
    const QFontMetrics fm(p.font());
    const QString text = fm.elidedText(title_, Qt::ElideRight, std::max(0, width() - 60));
    const int textRight = 8 + fm.horizontalAdvance(text);
    p.drawText(QRect(8, 0, width(), height()), Qt::AlignVCenter | Qt::AlignLeft, text);
    const int gripLeft = textRight + 8;
    const int gripRight = menu_->x() - 6;
    const QColor dot = active_ ? QColor(0x59, 0xA8, 0xE0) : QColor(0x5A, 0x5A, 0x5E);
    const int mid = height() / 2;
    for (int x = gripLeft; x < gripRight; x += 4) {
        p.fillRect(x, mid - 3, 1, 1, dot);
        p.fillRect(x + 2, mid - 1, 1, 1, dot);
        p.fillRect(x, mid + 1, 1, 1, dot);
        p.fillRect(x + 2, mid + 3, 1, 1, dot);
    }
}

SidePanel::SidePanel(const QString& side, QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("SidePanel"));
    setAttribute(Qt::WA_StyledBackground);
    setProperty("side", side == QLatin1String("left") ? "left" : "right");
    setMinimumWidth(260);
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);

    header_ = new DockHeader;
    menu_ = new QMenu(this);
    header_->menuButton()->setMenu(menu_);
    connect(menu_, &QMenu::aboutToShow, this, &SidePanel::fillMenu);
    connect(header_->closeButton(), &QToolButton::clicked, this, [this] { closePage(currentPage()); });

    pages_ = new QStackedWidget;
    tabs_ = new QTabBar;
    tabs_->setObjectName(QStringLiteral("DockTabs"));
    tabs_->setShape(QTabBar::RoundedSouth);
    tabs_->setDrawBase(false);
    tabs_->setExpanding(false);
    tabs_->setFont(theme::ui(12));
    tabs_->setFocusPolicy(Qt::TabFocus);
    tabs_->hide();
    connect(tabs_, &QTabBar::currentChanged, this, [this](int tab) {
        if (tab >= 0) {
            showPage(tabs_->tabData(tab).toInt());
        }
    });

    column->addWidget(header_);
    column->addWidget(pages_, 1);
    column->addWidget(tabs_);

    connect(qApp, &QApplication::focusChanged, this, [this](QWidget*, QWidget* now) {
        header_->setActive(now != nullptr && isAncestorOf(now));
    });
}

int SidePanel::addPage(const QString& title, QWidget* page, const QString& icon) {
    auto* scroll = new QScrollArea;
    scroll->setWidget(page);
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    scroll->setFocusPolicy(Qt::ClickFocus);
    titles_ << title;
    pageIcons_ << icon;
    return pages_->addWidget(scroll);
}

void SidePanel::setPageTitle(int index, const QString& title, const QString& icon) {
    if (index < 0 || index >= titles_.size()) {
        return;
    }
    titles_[index] = title;
    pageIcons_[index] = icon;
    if (pages_->currentIndex() == index) {
        header_->setTitle(title);
    }
    refreshTabs();
}

int SidePanel::currentPage() const { return open_.empty() ? -1 : pages_->currentIndex(); }

bool SidePanel::isOpen(int index) const { return std::find(open_.begin(), open_.end(), index) != open_.end(); }

void SidePanel::showPage(int index) {
    if (index < 0 || index >= pages_->count()) {
        return;
    }
    if (!isOpen(index)) {
        open_.push_back(index);
    }
    pages_->setCurrentIndex(index);
    header_->setTitle(titles_.at(index));
    refreshTabs();
    if (isVisible()) {
        pages_->currentWidget()->setFocus(Qt::OtherFocusReason);
    }
}

void SidePanel::closePage(int index) {
    const auto it = std::find(open_.begin(), open_.end(), index);
    if (it == open_.end()) {
        return;
    }
    open_.erase(it);
    emit pageClosed(index);
    if (open_.empty()) {
        refreshTabs();
        emit closeRequested();
        return;
    }
    if (pages_->currentIndex() == index) {
        showPage(open_.back());
    } else {
        refreshTabs();
    }
}

void SidePanel::closeAll() {
    const std::vector<int> was = std::exchange(open_, {});
    refreshTabs();
    for (const int index : was) {
        emit pageClosed(index);
    }
}

void SidePanel::refreshTabs() {
    const QSignalBlocker quiet(tabs_);
    while (tabs_->count() > 0) {
        tabs_->removeTab(0);
    }
    for (const int index : open_) {
        const int tab = tabs_->addTab(QString(titles_.at(index)).replace(QLatin1Char('&'), QStringLiteral("&&")));
        tabs_->setTabData(tab, index);
        if (index == pages_->currentIndex()) {
            tabs_->setCurrentIndex(tab);
        }
    }
    tabs_->setVisible(open_.size() > 1);
}

void SidePanel::fillMenu() {
    menu_->clear();
    for (const int index : open_) {
        QAction* a = menu_->addAction(QString(titles_.at(index)).replace(QLatin1Char('&'), QStringLiteral("&&")), this,
                                      [this, index] { showPage(index); });
        a->setCheckable(true);
        a->setChecked(index == pages_->currentIndex());
    }
    menu_->addSeparator();
    menu_->addAction(QStringLiteral("Close All"), this, [this] {
        closeAll();
        emit closeRequested();
    });
}

}  // namespace sa::app
