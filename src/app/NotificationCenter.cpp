#include "NotificationCenter.h"

#include <QEvent>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPointer>
#include <QScreen>
#include <QScrollArea>
#include <QTimer>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <utility>

#include "Icons.h"
#include "Theme.h"

namespace sa::app {
namespace {

class ClickFrame : public QFrame {
public:
    explicit ClickFrame(QWidget* parent = nullptr) : QFrame(parent) {
        setCursor(Qt::PointingHandCursor);
        setAttribute(Qt::WA_StyledBackground);
    }

    void setOnClick(std::function<void()> onClick) { onClick_ = std::move(onClick); }

protected:
    void mouseReleaseEvent(QMouseEvent* event) override {
        if (event->button() == Qt::LeftButton && rect().contains(event->position().toPoint()) && onClick_) {
            const auto run = onClick_;
            run();
            return;
        }
        QFrame::mouseReleaseEvent(event);
    }

private:
    std::function<void()> onClick_;
};

QString whenText(const QDateTime& at) {
    if (at.date() == QDate::currentDate()) {
        return at.toString(QStringLiteral("HH:mm"));
    }
    return at.toString(QStringLiteral("ddd HH:mm"));
}

QLabel* label(const QString& text, const char* name, const QFont& font, bool wrap) {
    auto* l = new QLabel(text);
    l->setObjectName(QString::fromLatin1(name));
    l->setFont(font);
    l->setWordWrap(wrap);
    l->setTextFormat(Qt::PlainText);
    l->setAttribute(Qt::WA_TransparentForMouseEvents);
    return l;
}

}  // namespace

NotificationCenter::NotificationCenter(QObject* parent) : QObject(parent) {}

void NotificationCenter::add(const QString& title, const QString& text, std::function<void()> action) {
    notices_.push_front(Notice{QDateTime::currentDateTime(), title, text, std::move(action), false});
    ++unread_;
    while (notices_.size() > kMaxNotices) {
        if (!notices_.back().read) {
            --unread_;
        }
        notices_.pop_back();
    }
    emit changed();
}

void NotificationCenter::markAllRead() {
    if (unread_ == 0) {
        return;
    }
    for (Notice& n : notices_) {
        n.read = true;
    }
    unread_ = 0;
    emit changed();
}

void NotificationCenter::clear() {
    notices_.clear();
    unread_ = 0;
    emit changed();
}

void NotificationCenter::open(std::size_t index) {
    if (index >= notices_.size()) {
        return;
    }
    const auto action = notices_[index].action;
    if (action) {
        action();
    }
}

void NotificationCenter::remove(std::size_t index) {
    if (index >= notices_.size()) {
        return;
    }
    if (!notices_[index].read) {
        --unread_;
    }
    notices_.erase(notices_.begin() + static_cast<std::ptrdiff_t>(index));
    emit changed();
}

NotificationPanel::NotificationPanel(NotificationCenter* center, QWidget* parent)
    : QFrame(parent, Qt::Popup), center_(center) {
    setObjectName(QStringLiteral("NotificationPanel"));
    setAttribute(Qt::WA_StyledBackground);
    setFixedWidth(kWidth);
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);

    auto* head = new QWidget;
    head_ = head;
    head->setObjectName(QStringLiteral("NotificationHead"));
    auto* headRow = new QHBoxLayout(head);
    headRow->setContentsMargins(12, 8, 6, 8);
    headRow->setSpacing(2);
    headRow->addWidget(label(QStringLiteral("Notifications"), "NotificationHeading", theme::ui(13, QFont::DemiBold), false), 1);
    auto* readAll = new QToolButton;
    readAll->setIcon(icons::icon(QStringLiteral("done_all")));
    readAll->setToolTip(QStringLiteral("Mark all as read"));
    readAll->setCursor(Qt::PointingHandCursor);
    auto* clearAll = new QToolButton;
    clearAll->setIcon(icons::icon(QStringLiteral("delete_sweep")));
    clearAll->setToolTip(QStringLiteral("Clear all"));
    clearAll->setCursor(Qt::PointingHandCursor);
    headRow->addWidget(readAll);
    headRow->addWidget(clearAll);
    column->addWidget(head);
    connect(readAll, &QToolButton::clicked, center_, &NotificationCenter::markAllRead);
    connect(clearAll, &QToolButton::clicked, center_, &NotificationCenter::clear);
    connect(center_, &NotificationCenter::changed, this, [this] {
        if (isVisible()) {
            rebuild();
        }
    });

    auto* scroll = new QScrollArea;
    scroll->setObjectName(QStringLiteral("NotificationScroll"));
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    scroll->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    body_ = new QWidget;
    body_->setObjectName(QStringLiteral("NotificationBody"));
    rows_ = new QVBoxLayout(body_);
    rows_->setContentsMargins(0, 0, 0, 0);
    rows_->setSpacing(0);
    scroll->setWidget(body_);
    column->addWidget(scroll, 1);

    connect(center_, &NotificationCenter::changed, this, [this] {
        if (isVisible()) {
            rebuild();
        }
    });
}

void NotificationPanel::rebuild() {
    while (QLayoutItem* item = rows_->takeAt(0)) {
        if (QWidget* w = item->widget()) {
            w->deleteLater();
        }
        delete item;
    }
    const auto& notices = center_->notices();
    if (notices.empty()) {
        auto* none = label(QStringLiteral("No notifications yet. Messages, people connecting and shared map items show up here."),
                           "NoticeEmpty", theme::ui(12), true);
        none->setContentsMargins(12, 14, 12, 14);
        rows_->addWidget(none);
    }
    for (std::size_t i = 0; i < notices.size(); ++i) {
        const Notice& n = notices[i];
        auto* row = new ClickFrame;
        QPointer<NotificationPanel> self(this);
        NotificationCenter* center = center_;
        row->setOnClick([self, center, i] {
            if (self) {
                self->hide();
            }
            center->open(i);
        });
        row->setObjectName(QStringLiteral("NoticeRow"));
        row->setProperty("unread", !n.read);
        auto* lines = new QVBoxLayout(row);
        lines->setContentsMargins(12, 8, 12, 8);
        lines->setSpacing(2);
        auto* top = new QHBoxLayout;
        top->setSpacing(8);
        top->addWidget(label(n.title, "NoticeTitle", theme::ui(12, QFont::DemiBold), false), 1);
        top->addWidget(label(whenText(n.at), "NoticeTime", theme::mono(11), false));
        auto* drop = new QToolButton;
        drop->setObjectName(QStringLiteral("NoticeDelete"));
        drop->setIcon(icons::icon(QStringLiteral("close")));
        drop->setIconSize(QSize(14, 14));
        drop->setToolTip(QStringLiteral("Delete"));
        drop->setCursor(Qt::PointingHandCursor);
        drop->setAutoRaise(true);
        connect(drop, &QToolButton::clicked, center, [center, i] { center->remove(i); });
        top->addWidget(drop);
        lines->addLayout(top);
        if (!n.text.isEmpty()) {
            lines->addWidget(label(n.text, "NoticeText", theme::ui(12), true));
        }
        rows_->addWidget(row);
    }
    rows_->addStretch(1);
}

void NotificationPanel::popUpUnder(QWidget* anchor) {
    rebuild();
    int height = head_->sizeHint().height() + 2;
    for (int i = 0; i < rows_->count(); ++i) {
        if (QWidget* w = rows_->itemAt(i)->widget()) {
            height += w->hasHeightForWidth() ? w->heightForWidth(kWidth - 2) : w->sizeHint().height();
        }
    }
    setFixedHeight(std::clamp(height, 96, kMaxHeight));
    const QPoint below = anchor->mapToGlobal(QPoint(anchor->width(), anchor->height()));
    QPoint at(below.x() - kWidth, below.y() + 2);
    if (const QScreen* screen = anchor->screen()) {
        const QRect area = screen->availableGeometry();
        at.setX(std::clamp(at.x(), area.left(), area.right() - kWidth));
        if (at.y() + this->height() > area.bottom()) {
            at.setY(anchor->mapToGlobal(QPoint(0, 0)).y() - this->height() - 2);
        }
    }
    move(at);
    show();
    raise();
}

ToastStack::ToastStack(QWidget* host) : QWidget(host), host_(host) {
    setObjectName(QStringLiteral("ToastStack"));
    setAttribute(Qt::WA_StyledBackground);
    column_ = new QVBoxLayout(this);
    column_->setContentsMargins(0, 0, 0, 0);
    column_->setSpacing(8);
    host_->installEventFilter(this);
    hide();
}

void ToastStack::push(const QString& title, const QString& text, std::function<void()> action) {
    while (column_->count() >= kMaxToasts) {
        QLayoutItem* item = column_->takeAt(0);
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    auto* toast = new ClickFrame;
    toast->setObjectName(QStringLiteral("Toast"));
    toast->setFixedWidth(kWidth);
    QPointer<ToastStack> self(this);
    QPointer<ClickFrame> guard(toast);
    const auto remove = [self, guard] {
        if (!self || !guard) {
            return;
        }
        self->column_->removeWidget(guard);
        guard->hide();
        guard->deleteLater();
        if (self->column_->count() == 0) {
            self->hide();
        } else {
            self->place();
        }
    };
    toast->setOnClick([remove, action] {
        remove();
        if (action) {
            action();
        }
    });

    auto* lines = new QVBoxLayout(toast);
    lines->setContentsMargins(12, 9, 8, 10);
    lines->setSpacing(3);
    auto* top = new QHBoxLayout;
    top->setSpacing(6);
    auto* bell = new QLabel;
    bell->setObjectName(QStringLiteral("ToastIcon"));
    bell->setPixmap(icons::pixmap(QStringLiteral("notifications_active"), theme::kIcon, theme::kAccent));
    bell->setAttribute(Qt::WA_TransparentForMouseEvents);
    top->addWidget(bell);
    top->addWidget(label(title, "ToastTitle", theme::ui(12, QFont::DemiBold), false), 1);
    auto* close = new QToolButton;
    close->setObjectName(QStringLiteral("ToastClose"));
    close->setIcon(icons::icon(QStringLiteral("close")));
    close->setIconSize(QSize(theme::kIconSm, theme::kIconSm));
    close->setCursor(Qt::PointingHandCursor);
    close->setToolTip(QStringLiteral("Dismiss"));
    top->addWidget(close);
    lines->addLayout(top);
    if (!text.isEmpty()) {
        auto* body = label(text, "ToastText", theme::ui(12), true);
        body->setMaximumHeight(QFontMetrics(body->font()).lineSpacing() * 3 + 2);
        lines->addWidget(body);
    }
    connect(close, &QToolButton::clicked, toast, remove);
    QTimer::singleShot(kShowMs, toast, remove);
    column_->addWidget(toast);
    show();
    place();
}

bool ToastStack::eventFilter(QObject* watched, QEvent* event) {
    if (watched == host_ && event->type() == QEvent::Resize && isVisible()) {
        place();
    }
    return QWidget::eventFilter(watched, event);
}

void ToastStack::place() {
    adjustSize();
    const QSize size = sizeHint();
    setGeometry(host_->width() - size.width() - kMargin, kMargin, size.width(), size.height());
    raise();
}

}  // namespace sa::app
