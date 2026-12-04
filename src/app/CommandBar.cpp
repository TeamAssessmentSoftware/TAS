#include "CommandBar.h"

#include <QAbstractButton>
#include <QAction>
#include <QComboBox>
#include <QFrame>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QScreen>
#include <QStyle>
#include <QTabBar>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>

#include "Icons.h"
#include "Theme.h"

namespace sa::app {
namespace {

constexpr int kRow = 26;

QToolButton* windowButton(const char* name, const char* glyph, const QString& tip) {
    auto* b = new QToolButton;
    b->setObjectName(QString::fromLatin1(name));
    b->setProperty("role", "window");
    b->setIcon(icons::icon(QString::fromLatin1(glyph), theme::kText, theme::kText, theme::kText));
    b->setIconSize(QSize(18, 18));
    b->setFixedSize(44, kRow);
    b->setToolTip(tip);
    b->setFocusPolicy(Qt::TabFocus);
    return b;
}

}  // namespace

CommandBar::CommandBar(QMenu* mainMenu, QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("CommandBar"));
    setAttribute(Qt::WA_StyledBackground);
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);

    titleRow_ = new QWidget;
    titleRow_->setObjectName(QStringLiteral("TitleRow"));
    titleRow_->setAttribute(Qt::WA_StyledBackground);
    titleRow_->setFixedHeight(kRow);
    titleLine_ = new QHBoxLayout(titleRow_);
    titleLine_->setContentsMargins(0, 0, 0, 0);
    titleLine_->setSpacing(0);

    auto* windowMenu = new QMenu(this);
    restore_ = windowMenu->addAction(QStringLiteral("Restore"), this, &CommandBar::maximizeRequested);
    windowMenu->addAction(icons::icon(QStringLiteral("minimize")), QStringLiteral("Minimize"), this,
                          &CommandBar::minimizeRequested);
    maximizeItem_ = windowMenu->addAction(icons::icon(QStringLiteral("crop_square")), QStringLiteral("Maximize"), this,
                                          &CommandBar::maximizeRequested);
    windowMenu->addSeparator();
    windowMenu->addAction(icons::icon(QStringLiteral("close")), QStringLiteral("Close"), this, &CommandBar::closeRequested);

    title_ = new QToolButton;
    title_->setObjectName(QStringLiteral("AppTitle"));
    title_->setIcon(icons::icon(QStringLiteral("arrow_drop_down"), theme::kText, theme::kText, theme::kText));
    title_->setIconSize(QSize(18, 18));
    title_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    title_->setFont(theme::ui(14));
    title_->setPopupMode(QToolButton::InstantPopup);
    title_->setMenu(windowMenu);
    title_->setFixedHeight(kRow);
    title_->setFocusPolicy(Qt::TabFocus);
    titleLine_->addWidget(title_);
    titleLine_->addStretch(1);

    windowButtons_ = new QWidget;
    windowButtons_->setObjectName(QStringLiteral("WindowButtons"));
    auto* buttons = new QHBoxLayout(windowButtons_);
    buttons->setContentsMargins(0, 0, 0, 0);
    buttons->setSpacing(0);
    auto* minimize = windowButton("WindowMinimize", "minimize", QStringLiteral("Minimize"));
    maximize_ = windowButton("WindowMaximize", "crop_square", QStringLiteral("Maximize"));
    auto* close = windowButton("WindowClose", "close", QStringLiteral("Close"));
    buttons->addWidget(minimize);
    buttons->addWidget(maximize_);
    buttons->addWidget(close);
    connect(minimize, &QToolButton::clicked, this, &CommandBar::minimizeRequested);
    connect(maximize_, &QToolButton::clicked, this, &CommandBar::maximizeRequested);
    connect(close, &QToolButton::clicked, this, &CommandBar::closeRequested);
    titleLine_->addWidget(windowButtons_);
    windowButtons_->hide();

    auto* tabRow = new QWidget;
    tabRow->setObjectName(QStringLiteral("TabRow"));
    tabRow->setAttribute(Qt::WA_StyledBackground);
    tabRow->setFixedHeight(kRow);
    tabLine_ = new QHBoxLayout(tabRow);
    tabLine_->setContentsMargins(4, 0, 0, 0);
    tabLine_->setSpacing(0);

    auto* menuButton = new QToolButton;
    menuButton->setObjectName(QStringLiteral("MainMenu"));
    menuButton->setIcon(icons::icon(QStringLiteral("menu"), theme::kText, theme::kText, theme::kText));
    menuButton->setIconSize(QSize(18, 18));
    menuButton->setText(QString(QChar(0x25BE)));
    menuButton->setFont(theme::ui(11));
    menuButton->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    menuButton->setPopupMode(QToolButton::InstantPopup);
    menuButton->setMenu(mainMenu);
    menuButton->setToolTip(QStringLiteral("Menu"));
    menuButton->setFixedHeight(kRow);
    menuButton->setFocusPolicy(Qt::TabFocus);
    tabLine_->addWidget(menuButton);
    tabLine_->addSpacing(14);
    tabLine_->addStretch(1);

    collapse_ = new QToolButton;
    collapse_->setObjectName(QStringLiteral("RibbonCollapse"));
    collapse_->setIconSize(QSize(18, 18));
    collapse_->setFixedSize(28, kRow);
    collapse_->setFocusPolicy(Qt::TabFocus);
    collapse_->hide();
    tabLine_->addWidget(collapse_);

    column->addWidget(titleRow_);
    column->addWidget(tabRow);

    goTo_ = new QFrame(this, Qt::Popup);
    goTo_->setObjectName(QStringLiteral("GoToPopup"));
    auto* popup = new QVBoxLayout(goTo_);
    popup->setContentsMargins(12, 10, 12, 12);
    popup->setSpacing(6);
    auto* heading = new QLabel(QStringLiteral("Go To"));
    heading->setObjectName(QStringLiteral("GoToTitle"));
    heading->setFont(theme::ui(14));
    search_ = new QLineEdit;
    search_->setObjectName(QStringLiteral("CommandSearch"));
    search_->setPlaceholderText(QStringLiteral("MGRS, lat, lon, UTM, DMS or a place"));
    search_->setFont(theme::ui(13));
    search_->setClearButtonEnabled(true);
    search_->setMinimumWidth(380);
    search_->addAction(icons::icon(QStringLiteral("search"), theme::kTextMuted, theme::kTextMuted, theme::kTextMuted),
                       QLineEdit::LeadingPosition);
    connect(search_, &QLineEdit::returnPressed, this, [this] { emit searchSubmitted(search_->text()); });
    auto* hint = new QLabel(QStringLiteral("18S UJ 23478 06483  ·  38.8895, -77.0353  ·  18S 323478 4306483\n"
                                           "38°53'22\"N 77°02'07\"W  ·  Washington, DC"));
    hint->setObjectName(QStringLiteral("GoToHint"));
    hint->setFont(theme::ui(11));
    popup->addWidget(heading);
    popup->addWidget(search_);
    popup->addWidget(hint);

    connected_ = new QToolButton;
    connected_->setObjectName(QStringLiteral("NetworkStatus"));
    connected_->setFont(theme::ui(12));
    connected_->setCursor(Qt::PointingHandCursor);
    connected_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    connected_->setLayoutDirection(Qt::RightToLeft);
    connected_->setIconSize(QSize(18, 18));
    connected_->setText(QStringLiteral("TAK Network Status"));
    connected_->setFocusPolicy(Qt::TabFocus);
    connect(connected_, &QToolButton::clicked, this, &CommandBar::connectedClicked);
    setConnected(0);

    bell_ = new QToolButton;
    bell_->setObjectName(QStringLiteral("NotificationBell"));
    bell_->setIconSize(QSize(16, 16));
    bell_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    bell_->setFont(theme::ui(12));
    bell_->setCursor(Qt::PointingHandCursor);
    bell_->setFocusPolicy(Qt::TabFocus);
    bell_->setFixedHeight(kRow - 4);
    connect(bell_, &QToolButton::clicked, this, &CommandBar::bellClicked);
    titleLine_->insertWidget(titleLine_->indexOf(windowButtons_), bell_);
    titleLine_->insertSpacing(titleLine_->indexOf(windowButtons_), 10);
    setUnread(0);

    messages_ = new QToolButton;
    messages_->setObjectName(QStringLiteral("MessageCount"));
    messages_->setIcon(icons::icon(QStringLiteral("info"), theme::kText, theme::kText, theme::kText));
    messages_->setIconSize(QSize(18, 18));
    messages_->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    messages_->setFont(theme::ui(12));
    messages_->setCursor(Qt::PointingHandCursor);
    messages_->setFocusPolicy(Qt::TabFocus);
    messages_->setToolTip(QStringLiteral("Messages: what the program has said"));
    connect(messages_, &QToolButton::clicked, this, &CommandBar::messagesClicked);
    setMessages(0);
}

void CommandBar::setTabs(QWidget* strip) {
    for (QToolButton* tab : strip->findChildren<QToolButton*>()) {
        tab->setFixedHeight(kRow);
        tab->setFont(theme::ui(12));
    }
    strip->layout()->setSpacing(2);
    tabLine_->insertWidget(2, strip);
}

void CommandBar::setCollapseAction(QAction* action) {
    const auto paint = [this](bool collapsed) {
        collapse_->setIcon(icons::icon(collapsed ? QStringLiteral("keyboard_arrow_down") : QStringLiteral("keyboard_arrow_up"),
                                       theme::kText, theme::kText, theme::kText));
    };
    paint(action->isChecked());
    collapse_->setToolTip(action->toolTip());
    connect(collapse_, &QToolButton::clicked, action, &QAction::toggle);
    connect(action, &QAction::toggled, this, paint);
    collapse_->show();
}

void CommandBar::setTitle(const QString& title) { title_->setText(title); }

void CommandBar::showGoTo(QWidget* anchor) {
    goTo_->adjustSize();
    QPoint at = anchor != nullptr ? anchor->mapToGlobal(QPoint(0, anchor->height()))
                                  : mapToGlobal(QPoint(8, height()));
    if (const QScreen* screen = (anchor != nullptr ? anchor : this)->screen()) {
        const QRect area = screen->availableGeometry();
        at.setX(std::clamp(at.x(), area.left(), area.right() - goTo_->width()));
    }
    goTo_->move(at);
    goTo_->show();
    goTo_->raise();
    search_->setFocus(Qt::PopupFocusReason);
    search_->selectAll();
}

void CommandBar::hideGoTo() { goTo_->hide(); }

void CommandBar::flagSearch() {
    search_->setProperty("invalid", true);
    search_->style()->unpolish(search_);
    search_->style()->polish(search_);
    QTimer::singleShot(900, search_, [this] {
        search_->setProperty("invalid", false);
        search_->style()->unpolish(search_);
        search_->style()->polish(search_);
    });
}

void CommandBar::setUnread(int count) {
    const bool unread = count > 0;
    bell_->setProperty("unread", unread);
    bell_->setText(count > 99 ? QStringLiteral("99+") : QString::number(count));
    const QColor ink = unread ? QColor(0x11, 0x11, 0x11) : theme::kText;
    bell_->setIcon(icons::icon(QStringLiteral("filter_alt"), ink, ink, ink));
    bell_->setToolTip(unread ? QStringLiteral("%1 new notification%2").arg(count).arg(count == 1 ? QString() : QStringLiteral("s"))
                             : QStringLiteral("Notifications"));
    bell_->style()->unpolish(bell_);
    bell_->style()->polish(bell_);
}

void CommandBar::setMessages(int count) {
    messages_->setText(count > 999 ? QStringLiteral("999+") : QString::number(count));
}

void CommandBar::setConnected(int count) {
    const bool on = count > 0;
    connected_->setIcon(icons::icon(on ? QStringLiteral("cloud_done") : QStringLiteral("cloud_off"), on ? theme::kOk : theme::kDanger,
                                    on ? theme::kOk : theme::kDanger, on ? theme::kOk : theme::kDanger));
    connected_->setToolTip(on ? QStringLiteral("%1 connected over the mesh, radio and TAK servers").arg(count)
                              : QStringLiteral("Nobody connected. Click to set up the mesh or a TAK server."));
}

void CommandBar::setWindowControls(bool on) { windowButtons_->setVisible(on); }

void CommandBar::setMaximized(bool on) {
    maximize_->setIcon(icons::icon(on ? QStringLiteral("filter_none") : QStringLiteral("crop_square"), theme::kText,
                                   theme::kText, theme::kText));
    maximize_->setToolTip(on ? QStringLiteral("Restore Down") : QStringLiteral("Maximize"));
    restore_->setEnabled(on);
    maximizeItem_->setEnabled(!on);
}

void CommandBar::setTopInset(int px) {
    if (px == inset_) {
        return;
    }
    inset_ = px;
    titleRow_->setFixedHeight(kRow + px);
    titleLine_->setContentsMargins(0, px, 0, 0);
}

bool CommandBar::isDragArea(const QPoint& local) const {
    for (const QWidget* w = childAt(local); w != nullptr && w != this; w = w->parentWidget()) {
        if (qobject_cast<const QAbstractButton*>(w) != nullptr || qobject_cast<const QLineEdit*>(w) != nullptr ||
            qobject_cast<const QComboBox*>(w) != nullptr || qobject_cast<const QTabBar*>(w) != nullptr) {
            return false;
        }
    }
    return true;
}

}  // namespace sa::app
