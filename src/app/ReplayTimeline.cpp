#include "ReplayPanes.h"

#include <QCheckBox>
#include <QDateTime>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QScrollArea>
#include <QScrollBar>
#include <QTimeZone>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "Icons.h"
#include "TakReplay.h"
#include "Theme.h"

namespace sa::app {
namespace {

const QColor kBar{0x5C, 0xA0, 0x2A};
const QColor kCursor{0x4A, 0x8E, 0xD6};
const QColor kChatInk{0xFF, 0x48, 0x3B};
constexpr int kCursorRadius = 14;

QLabel* label(const QString& value, int px, const QColor& ink = theme::kText, QFont::Weight weight = QFont::Normal) {
    auto* l = new QLabel(value);
    l->setFont(theme::ui(px, weight));
    QPalette p = l->palette();
    p.setColor(QPalette::WindowText, ink);
    l->setPalette(p);
    return l;
}

QToolButton* roundButton(const QString& icon, const QString& tip) {
    auto* b = new QToolButton;
    b->setObjectName(QStringLiteral("ReplayRound"));
    b->setIcon(icons::icon(icon, theme::kText, theme::kText, theme::kText));
    b->setIconSize(QSize(24, 24));
    b->setFixedSize(40, 40);
    b->setToolTip(tip);
    b->setFocusPolicy(Qt::TabFocus);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

QString utc(qint64 ms, const QString& format) { return QDateTime::fromMSecsSinceEpoch(ms, QTimeZone::UTC).toString(format); }

QString span(qint64 ms) {
    const qint64 s = std::max<qint64>(0, ms / 1000);
    return QStringLiteral("%1:%2:%3")
        .arg(s / 3600, 2, 10, QLatin1Char('0'))
        .arg(s / 60 % 60, 2, 10, QLatin1Char('0'))
        .arg(s % 60, 2, 10, QLatin1Char('0'));
}

QString speedText(double speed) { return QStringLiteral("%1x").arg(static_cast<int>(speed)); }

}  // namespace

ReplayChart::ReplayChart(TakReplay* replay, QWidget* parent) : QWidget(parent), replay_(replay) {
    setMouseTracking(false);
    setCursor(Qt::PointingHandCursor);
    connect(replay_, &TakReplay::playerChanged, this, qOverload<>(&QWidget::update));
    connect(replay_, &TakReplay::opened, this, qOverload<>(&QWidget::update));
}

QRectF ReplayChart::plot() const { return QRectF(28, 2 * kCursorRadius + 4, width() - 36, height() - 2 * kCursorRadius - 30); }

qint64 ReplayChart::timeAt(double x) const {
    const QRectF p = plot();
    const auto& s = replay_->summary();
    const double f = std::clamp((x - p.left()) / std::max(1.0, p.width()), 0.0, 1.0);
    return s.start + static_cast<qint64>(std::llround(f * static_cast<double>(s.end - s.start)));
}

double ReplayChart::xAt(qint64 time) const {
    const QRectF p = plot();
    const auto& s = replay_->summary();
    const double span = static_cast<double>(std::max<qint64>(1, s.end - s.start));
    return p.left() + std::clamp(static_cast<double>(time - s.start) / span, 0.0, 1.0) * p.width();
}

void ReplayChart::paintEvent(QPaintEvent*) {
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const QRectF p = plot();
    if (p.width() < 10 || p.height() < 10) {
        return;
    }
    painter.save();
    painter.translate(10, p.center().y());
    painter.rotate(-90);
    painter.setFont(theme::ui(10));
    painter.setPen(theme::kText);
    painter.drawText(QRectF(-40, -8, 80, 16), Qt::AlignCenter, QStringLiteral("Events"));
    painter.restore();

    const std::vector<int>& bins = replay_->bins();
    const int most = bins.empty() ? 0 : *std::max_element(bins.begin(), bins.end());
    if (most > 0) {
        const double w = p.width() / static_cast<double>(bins.size());
        painter.setPen(Qt::NoPen);
        painter.setBrush(kBar);
        for (std::size_t i = 0; i < bins.size(); ++i) {
            if (bins[i] == 0) {
                continue;
            }
            const double h = (p.height() - 4) * bins[i] / most;
            painter.drawRect(QRectF(p.left() + w * static_cast<double>(i) + w * 0.15, p.bottom() - h, std::max(1.5, w * 0.7), h));
        }
    }
    painter.setBrush(Qt::NoBrush);
    painter.setPen(QPen(theme::kText, 1.0));
    painter.drawRect(p);

    const auto& s = replay_->summary();
    painter.setFont(theme::ui(11));
    const int ticks = std::max(2, static_cast<int>(p.width() / 80));
    for (int i = 0; i <= ticks; ++i) {
        const double x = p.left() + p.width() * i / ticks;
        const qint64 t = timeAt(x);
        painter.drawLine(QPointF(x, p.bottom()), QPointF(x, p.bottom() + 3));
        const QRectF box(x - 40, p.bottom() + 4, 80, 18);
        if (box.left() >= 0 && box.right() <= width() + 10) {
            painter.drawText(box, Qt::AlignHCenter | Qt::AlignTop, utc(t, QStringLiteral("HH:mm:ss")));
        }
    }

    if (s.end <= s.start && s.events == 0) {
        return;
    }
    const double x = xAt(replay_->playerTime());
    painter.setPen(QPen(kCursor, 1.0));
    painter.drawLine(QPointF(x, kCursorRadius * 2 + 2), QPointF(x, p.bottom()));
    painter.setPen(QPen(QColor(0x9C, 0xC6, 0xEE), 1.5));
    painter.setBrush(kCursor);
    painter.drawEllipse(QPointF(x, kCursorRadius + 1), kCursorRadius, kCursorRadius);
    painter.setPen(Qt::NoPen);
    painter.setBrush(QColor(0xE8, 0xF2, 0xFC));
    painter.drawEllipse(QPointF(x, kCursorRadius + 1), 5, 5);
}

void ReplayChart::mousePressEvent(QMouseEvent* e) {
    if (e->button() != Qt::LeftButton || replay_->events().empty()) {
        return;
    }
    dragging_ = true;
    replay_->seek(timeAt(e->position().x()));
}

void ReplayChart::mouseMoveEvent(QMouseEvent* e) {
    if (dragging_) {
        replay_->seek(timeAt(e->position().x()));
    }
}

void ReplayChart::mouseReleaseEvent(QMouseEvent*) { dragging_ = false; }

ReplayChatList::ReplayChatList(TakReplay* replay, QWidget* parent) : QWidget(parent), replay_(replay) {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    scroll_ = new QScrollArea;
    scroll_->setWidgetResizable(true);
    scroll_->setFrameShape(QFrame::NoFrame);
    scroll_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    auto* body = new QWidget;
    column_ = new QVBoxLayout(body);
    column_->setContentsMargins(0, 0, 4, 0);
    column_->setSpacing(0);
    column_->addStretch(1);
    scroll_->setWidget(body);
    column->addWidget(scroll_);
}

void ReplayChatList::refresh() {
    while (column_->count() > 1) {
        QLayoutItem* item = column_->takeAt(0);
        delete item->widget();
        delete item;
    }
    int at = 0;
    for (const replay::ChatMessage& m : replay_->chatHistory()) {
        auto* entry = new QWidget;
        entry->setObjectName(QStringLiteral("ReplayChat"));
        entry->setStyleSheet(QStringLiteral("#ReplayChat { border-top: 1px solid #3F3F46; }"));
        auto* lines = new QVBoxLayout(entry);
        lines->setContentsMargins(0, 3, 0, 4);
        lines->setSpacing(0);
        lines->addWidget(label(utc(m.timeMs, QStringLiteral("M/d/yyyy h:mm:ss AP")), 10, kChatInk));
        auto* header = label(QStringLiteral("%1 → %2:").arg(QString::fromStdString(m.fromName), QString::fromStdString(m.toName)), 12,
                             kChatInk, QFont::Bold);
        lines->addWidget(header);
        auto* content = label(QString::fromStdString(m.content), 15);
        content->setWordWrap(true);
        content->setTextInteractionFlags(Qt::TextSelectableByMouse);
        lines->addWidget(content);
        column_->insertWidget(at++, entry);
    }
    QScrollBar* bar = scroll_->verticalScrollBar();
    QMetaObject::invokeMethod(bar, [bar] { bar->setValue(bar->maximum()); }, Qt::QueuedConnection);
}

ReplayTimeline::ReplayTimeline(TakReplay* replay, QWidget* parent) : QWidget(parent), replay_(replay) {
    setStyleSheet(QStringLiteral("QToolButton#ReplayRound { background: transparent; border: 2px solid #F1F1F1; border-radius: 20px; }"
                                 "QToolButton#ReplayRound:hover { background: #3E3E40; }"
                                 "QToolButton#ReplayRound:pressed { background: #007ACC; }"
                                 "QToolButton#ReplayWindow { background: transparent; border: none; }"
                                 "QToolButton#ReplayWindow:hover { background: #3E3E40; }"));
    auto* row = new QHBoxLayout(this);
    row->setContentsMargins(6, 4, 6, 4);
    row->setSpacing(10);

    auto* left = new QVBoxLayout;
    left->setSpacing(2);
    chart_ = new ReplayChart(replay_);
    left->addWidget(chart_, 1);
    auto* bottom = new QHBoxLayout;
    bottom->setSpacing(8);
    auto* info = new QGridLayout;
    info->setHorizontalSpacing(4);
    info->setVerticalSpacing(0);
    startTime_ = label(QString(), 11);
    endTime_ = label(QString(), 11);
    timeSpan_ = label(QString(), 11);
    info->addWidget(label(QStringLiteral("Start Time:"), 11), 0, 0);
    info->addWidget(startTime_, 0, 1);
    info->addWidget(label(QStringLiteral("End Time:"), 11), 1, 0);
    info->addWidget(endTime_, 1, 1);
    info->addWidget(label(QStringLiteral("Time Span:"), 11), 2, 0);
    info->addWidget(timeSpan_, 2, 1);
    bottom->addLayout(info);
    bottom->addStretch(1);
    bottom->addWidget(label(QStringLiteral("Player Speed:"), 14, theme::kText, QFont::Bold));
    speed_ = label(QString(), 14);
    speed_->setMinimumWidth(34);
    bottom->addWidget(speed_);
    rewind_ = roundButton(QStringLiteral("fast_rewind"), QStringLiteral("Slower, then backwards"));
    play_ = roundButton(QStringLiteral("play_arrow"), QStringLiteral("Play"));
    forward_ = roundButton(QStringLiteral("fast_forward"), QStringLiteral("Faster"));
    bottom->addWidget(rewind_);
    bottom->addWidget(play_);
    bottom->addWidget(forward_);
    bottom->addSpacing(6);
    bottom->addWidget(label(QStringLiteral("Player Time:"), 14, theme::kText, QFont::Bold));
    playerTime_ = label(QString(), 14);
    bottom->addWidget(playerTime_);
    bottom->addSpacing(6);
    bottom->addWidget(label(QStringLiteral("Elapsed Time:"), 14, theme::kText, QFont::Bold));
    elapsed_ = label(QString(), 14);
    bottom->addWidget(elapsed_);
    bottom->addStretch(1);
    panTo_ = new QCheckBox(QStringLiteral("Pan To Map Events"));
    panTo_->setToolTip(QStringLiteral("Pan the map so that all replayed events can be viewed"));
    panTo_->setChecked(replay_->panTo());
    bottom->addWidget(panTo_, 0, Qt::AlignBottom);
    left->addLayout(bottom);
    row->addLayout(left, 1);

    auto* side = new QWidget;
    side->setFixedWidth(250);
    auto* chatColumn = new QVBoxLayout(side);
    chatColumn->setContentsMargins(0, 0, 0, 0);
    chatColumn->setSpacing(4);
    auto* head = new QHBoxLayout;
    head->addWidget(label(QStringLiteral("Chat Message History"), 15));
    head->addStretch(1);
    auto* window = new QToolButton;
    window->setObjectName(QStringLiteral("ReplayWindow"));
    window->setIcon(icons::icon(QStringLiteral("open_in_new"), theme::kText, theme::kText, theme::kText));
    window->setIconSize(QSize(20, 20));
    window->setToolTip(QStringLiteral("Open Chat History in New Window"));
    window->setCursor(Qt::PointingHandCursor);
    head->addWidget(window);
    chatColumn->addLayout(head);
    chat_ = new ReplayChatList(replay_);
    chatColumn->addWidget(chat_, 1);
    row->addWidget(side);

    connect(rewind_, &QToolButton::clicked, replay_, &TakReplay::rewind);
    connect(forward_, &QToolButton::clicked, replay_, &TakReplay::fastForward);
    connect(play_, &QToolButton::clicked, replay_, [this] {
        if (replay_->playing()) {
            replay_->pause();
        } else {
            replay_->play();
        }
    });
    connect(panTo_, &QCheckBox::toggled, replay_, &TakReplay::setPanTo);
    connect(window, &QToolButton::clicked, this, &ReplayTimeline::openChatWindow);
    connect(replay_, &TakReplay::opened, this, &ReplayTimeline::refreshInfo);
    connect(replay_, &TakReplay::playerChanged, this, &ReplayTimeline::refreshPlayer);
    connect(replay_, &TakReplay::chatChanged, chat_, [this] { chat_->refresh(); });
    refreshInfo();
}

void ReplayTimeline::refreshInfo() {
    const auto& s = replay_->summary();
    startTime_->setText(utc(s.start, QStringLiteral("yyyy-MM-dd HH:mm:ss 'Z'")));
    endTime_->setText(utc(s.end, QStringLiteral("yyyy-MM-dd HH:mm:ss 'Z'")));
    timeSpan_->setText(span(s.end - s.start));
    refreshPlayer();
    chat_->refresh();
    if (chatWindow_ != nullptr) {
        chatWindow_->setWindowTitle(QStringLiteral("TAK Replay Chat History (%1)").arg(replay_->openName()));
    }
}

void ReplayTimeline::refreshPlayer() {
    speed_->setText(speedText(replay_->speed()));
    play_->setIcon(icons::icon(replay_->playing() ? QStringLiteral("pause") : QStringLiteral("play_arrow"), theme::kText, theme::kText,
                               theme::kText));
    play_->setToolTip(replay_->playing() ? QStringLiteral("Pause") : QStringLiteral("Play"));
    playerTime_->setText(utc(replay_->playerTime(), QStringLiteral("HH:mm:ss")));
    elapsed_->setText(span(replay_->playerTime() - replay_->summary().start));
}

void ReplayTimeline::openChatWindow() {
    if (chatWindow_ != nullptr) {
        chatWindow_->raise();
        chatWindow_->activateWindow();
        return;
    }
    auto* w = new QWidget(window(), Qt::Window);
    w->setAttribute(Qt::WA_DeleteOnClose);
    w->setWindowTitle(QStringLiteral("TAK Replay Chat History (%1)").arg(replay_->openName()));
    w->resize(360, 480);
    auto* column = new QVBoxLayout(w);
    column->setContentsMargins(8, 8, 8, 8);
    auto* list = new ReplayChatList(replay_);
    column->addWidget(list);
    list->refresh();
    connect(replay_, &TakReplay::chatChanged, list, [list] { list->refresh(); });
    connect(replay_, &TakReplay::stateChanged, w, [this, w] {
        if (!replay_->replaying()) {
            w->close();
        }
    });
    chatWindow_ = w;
    w->show();
}

}  // namespace sa::app
