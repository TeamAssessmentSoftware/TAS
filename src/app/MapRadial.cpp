#include "MapRadial.h"

#include <QApplication>
#include <QDialog>
#include <QEvent>
#include <QFrame>
#include <QHBoxLayout>
#include <QHelpEvent>
#include <QKeyEvent>
#include <QLabel>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QToolButton>
#include <QToolTip>
#include <QVBoxLayout>
#include <QWheelEvent>

#include <cmath>
#include <numbers>

#include "Icons.h"
#include "Theme.h"

namespace sa::app {
namespace {

constexpr double kGap = 3.0;

QPainterPath sector(const QPointF& c, double inner, double outer, double fromDeg, double spanDeg) {
    QPainterPath path;
    const QRectF out(c.x() - outer, c.y() - outer, 2 * outer, 2 * outer);
    const QRectF in(c.x() - inner, c.y() - inner, 2 * inner, 2 * inner);
    path.arcMoveTo(out, -fromDeg);
    path.arcTo(out, -fromDeg, -spanDeg);
    path.arcTo(in, -(fromDeg + spanDeg), spanDeg);
    path.closeSubpath();
    return path;
}

}  // namespace

QDialog* mapDialog(QWidget* window, const QString& title, QVBoxLayout*& body) {
    auto* dialog = new QDialog(window, Qt::Dialog | Qt::FramelessWindowHint);
    dialog->setObjectName(QStringLiteral("MapDialog"));
    dialog->setAttribute(Qt::WA_StyledBackground);
    auto* column = new QVBoxLayout(dialog);
    column->setContentsMargins(0, 0, 0, 12);
    column->setSpacing(0);
    auto* head = new QWidget;
    auto* row = new QHBoxLayout(head);
    row->setContentsMargins(24, 14, 12, 0);
    auto* heading = new QLabel(title);
    heading->setObjectName(QStringLiteral("MapDialogTitle"));
    heading->setFont(theme::ui(20));
    auto* close = new QToolButton;
    close->setObjectName(QStringLiteral("MapDialogClose"));
    close->setIcon(icons::icon(QStringLiteral("close"), theme::kText, theme::kText, theme::kText));
    close->setIconSize(QSize(22, 22));
    close->setFocusPolicy(Qt::TabFocus);
    QObject::connect(close, &QToolButton::clicked, dialog, &QDialog::reject);
    row->addWidget(heading, 1);
    row->addWidget(close, 0, Qt::AlignTop);
    auto* rule = new QFrame;
    rule->setObjectName(QStringLiteral("MapDialogRule"));
    rule->setFixedHeight(2);
    column->addWidget(head);
    column->addWidget(rule);
    body = new QVBoxLayout;
    body->setContentsMargins(24, 8, 24, 0);
    body->setSpacing(0);
    column->addLayout(body);
    return dialog;
}

int runCentred(QWidget* window, QDialog* dialog) {
    dialog->adjustSize();
    const QPoint centre = window->mapToGlobal(window->rect().center());
    dialog->move(centre - QPoint(dialog->width() / 2, dialog->height() / 2));
    return dialog->exec();
}

MapRadial::MapRadial(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("MapRadial"));
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_TranslucentBackground);
    setMouseTracking(true);
    setFocusPolicy(Qt::StrongFocus);
    parent->installEventFilter(this);
    hide();
}

double MapRadial::wedgeAngle(int index, int count) { return -90.0 + index * 360.0 / std::max(count, 1); }

void MapRadial::open(const QPointF& centre, std::vector<RadialItem> items, std::function<void()> centreAction,
                     QString centreTip) {
    items_ = std::move(items);
    centreAction_ = std::move(centreAction);
    centreTip_ = std::move(centreTip);
    hover_ = -1;
    pressed_ = -1;
    centre_ = centre;
    setGeometry(parentWidget()->rect());
    show();
    raise();
    setFocus(Qt::PopupFocusReason);
    qApp->installEventFilter(this);
    update();
}

void MapRadial::moveCentre(const QPointF& centre) {
    if (centre_ == centre) {
        return;
    }
    centre_ = centre;
    update();
}

void MapRadial::dismiss() {
    if (isHidden()) {
        return;
    }
    hide();
    qApp->removeEventFilter(this);
    items_.clear();
    centreAction_ = nullptr;
    emit closed();
}

int MapRadial::wedgeAt(const QPointF& at) const {
    const int n = static_cast<int>(items_.size());
    if (n == 0) {
        return -1;
    }
    const QPointF d = at - centre_;
    const double r = std::hypot(d.x(), d.y());
    if (r < kInner || r > kOuter) {
        return -1;
    }
    const double span = 360.0 / n;
    double deg = std::atan2(d.y(), d.x()) * 180.0 / std::numbers::pi;
    deg = std::fmod(deg - (-90.0 - span / 2.0) + 720.0, 360.0);
    return std::min(n - 1, static_cast<int>(deg / span));
}

void MapRadial::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    const int n = static_cast<int>(items_.size());
    if (n == 0) {
        return;
    }
    const double span = 360.0 / n;
    for (int i = 0; i < n; ++i) {
        const double from = wedgeAngle(i, n) - span / 2.0;
        const QPainterPath wedge = sector(centre_, kInner, kOuter, from, span);
        QColor fill(0xEF, 0xEF, 0xEF, 245);
        if (i == hover_ && items_[static_cast<std::size_t>(i)].enabled) {
            fill = theme::kAccent;
        }
        p.fillPath(wedge, fill);
    }
    p.setPen(QPen(QColor(0x8C, 0x8C, 0x8C), kGap, Qt::SolidLine, Qt::FlatCap));
    for (int i = 0; i < n; ++i) {
        const double a = (wedgeAngle(i, n) - span / 2.0) * std::numbers::pi / 180.0;
        p.drawLine(centre_ + QPointF(std::cos(a), std::sin(a)) * kInner, centre_ + QPointF(std::cos(a), std::sin(a)) * kOuter);
    }
    p.setPen(QPen(QColor(0x8C, 0x8C, 0x8C), 1.5));
    p.setBrush(Qt::NoBrush);
    p.drawEllipse(centre_, kOuter, kOuter);
    p.drawEllipse(centre_, kInner, kInner);
    const double mid = (kInner + kOuter) / 2.0;
    constexpr double kIconPx = 46.0;
    for (int i = 0; i < n; ++i) {
        const RadialItem& item = items_[static_cast<std::size_t>(i)];
        const double a = wedgeAngle(i, n) * std::numbers::pi / 180.0;
        const QPointF at = centre_ + QPointF(std::cos(a), std::sin(a)) * mid;
        const QRectF box(at.x() - kIconPx / 2.0, at.y() - kIconPx / 2.0, kIconPx, kIconPx);
        p.setOpacity(item.enabled ? 1.0 : 0.35);
        if (!item.image.isNull()) {
            const QSizeF size = QSizeF(item.image.size()) / item.image.devicePixelRatio();
            const double scale = std::min(kIconPx / size.width(), kIconPx / size.height());
            const QSizeF fit = size * scale;
            p.drawImage(QRectF(at.x() - fit.width() / 2.0, at.y() - fit.height() / 2.0, fit.width(), fit.height()), item.image);
        } else if (!item.icon.isEmpty()) {
            const QColor ink = i == hover_ && item.enabled ? QColor(Qt::white) : item.ink;
            p.drawPixmap(box.toRect(), icons::pixmap(item.icon, static_cast<int>(kIconPx), ink));
        }
        p.setOpacity(1.0);
    }
    p.setPen(QPen(QColor(0x20, 0x20, 0x20), 1.0));
    p.drawLine(centre_ + QPointF(-9, 0), centre_ + QPointF(9, 0));
    p.drawLine(centre_ + QPointF(0, -9), centre_ + QPointF(0, 9));
    p.setPen(QPen(Qt::white, 1.0));
    p.drawEllipse(centre_, 5.0, 5.0);
}

void MapRadial::mouseMoveEvent(QMouseEvent* e) {
    const int at = wedgeAt(e->position());
    if (at != hover_) {
        hover_ = at;
        setCursor(at >= 0 && items_[static_cast<std::size_t>(at)].enabled ? Qt::PointingHandCursor : Qt::ArrowCursor);
        update();
    }
}

void MapRadial::mousePressEvent(QMouseEvent* e) {
    pressed_ = e->button() == Qt::LeftButton ? wedgeAt(e->position()) : -1;
    if (pressed_ < 0) {
        const QPointF d = e->position() - centre_;
        const bool hole = std::hypot(d.x(), d.y()) < kInner;
        std::function<void()> action = hole && e->button() == Qt::LeftButton ? centreAction_ : std::function<void()>{};
        dismiss();
        if (action) {
            action();
        }
    }
    e->accept();
}

void MapRadial::mouseReleaseEvent(QMouseEvent* e) {
    const int at = wedgeAt(e->position());
    if (pressed_ >= 0 && at == pressed_ && e->button() == Qt::LeftButton) {
        const RadialItem item = items_[static_cast<std::size_t>(at)];
        if (item.enabled) {
            dismiss();
            if (item.run) {
                item.run();
            }
        }
    }
    pressed_ = -1;
    e->accept();
}

void MapRadial::wheelEvent(QWheelEvent* e) {
    dismiss();
    e->ignore();
}

void MapRadial::keyPressEvent(QKeyEvent* e) {
    if (e->key() == Qt::Key_Escape) {
        dismiss();
        return;
    }
    const int count = static_cast<int>(items_.size());
    if (count > 0 && (e->key() == Qt::Key_Right || e->key() == Qt::Key_Down)) {
        hover_ = (hover_ + 1) % count;
        update();
        return;
    }
    if (count > 0 && (e->key() == Qt::Key_Left || e->key() == Qt::Key_Up)) {
        hover_ = hover_ <= 0 ? count - 1 : hover_ - 1;
        update();
        return;
    }
    if (hover_ >= 0 && hover_ < count && (e->key() == Qt::Key_Return || e->key() == Qt::Key_Enter || e->key() == Qt::Key_Space)) {
        const RadialItem item = items_[static_cast<std::size_t>(hover_)];
        if (item.enabled) {
            dismiss();
            if (item.run) {
                item.run();
            }
        }
        return;
    }
    QWidget::keyPressEvent(e);
}

void MapRadial::leaveEvent(QEvent*) {
    if (hover_ != -1) {
        hover_ = -1;
        update();
    }
}

bool MapRadial::event(QEvent* e) {
    if (e->type() == QEvent::ToolTip) {
        auto* help = static_cast<QHelpEvent*>(e);
        const int at = wedgeAt(help->pos());
        const QPointF d = QPointF(help->pos()) - centre_;
        if (at >= 0 && !items_[static_cast<std::size_t>(at)].tip.isEmpty()) {
            QToolTip::showText(help->globalPos(), items_[static_cast<std::size_t>(at)].tip, this);
        } else if (at < 0 && std::hypot(d.x(), d.y()) < kInner && !centreTip_.isEmpty()) {
            QToolTip::showText(help->globalPos(), centreTip_, this);
        } else {
            QToolTip::hideText();
        }
        return true;
    }
    return QWidget::event(e);
}

bool MapRadial::eventFilter(QObject* watched, QEvent* e) {
    if (watched == parentWidget() && e->type() == QEvent::Resize && !isHidden()) {
        setGeometry(parentWidget()->rect());
    }
    if ((e->type() == QEvent::ShortcutOverride || e->type() == QEvent::KeyPress) && !isHidden() &&
        static_cast<QKeyEvent*>(e)->key() == Qt::Key_Escape) {
        e->accept();
        if (e->type() == QEvent::KeyPress) {
            dismiss();
        }
        return true;
    }
    return QWidget::eventFilter(watched, e);
}

MapInfoBox::MapInfoBox(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("MapInfoBox"));
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_TranslucentBackground);
    hide();
}

void MapInfoBox::showLines(const QStringList& lines) {
    lines_ = lines;
    if (lines_.isEmpty()) {
        hide();
        return;
    }
    const QFontMetrics fm(theme::ui(14));
    int width = 0;
    for (const QString& line : lines_) {
        width = std::max(width, fm.horizontalAdvance(line));
    }
    resize(width + 16, static_cast<int>(lines_.size()) * (fm.height() + 2) + 10);
    place();
    show();
    raise();
    update();
}

void MapInfoBox::place() {
    if (parentWidget() != nullptr) {
        move(parentWidget()->width() - width() - 6, 6);
    }
}

void MapInfoBox::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.setRenderHint(QPainter::Antialiasing);
    p.setPen(Qt::NoPen);
    p.setBrush(QColor(0x1C, 0x1C, 0x1E, 235));
    p.drawRoundedRect(QRectF(rect()), 4.0, 4.0);
    p.setFont(theme::ui(14));
    p.setPen(QColor(0xF1, 0xF1, 0xF1));
    const QFontMetrics fm(p.font());
    int y = 5;
    for (const QString& line : lines_) {
        p.drawText(QRect(8, y, width() - 12, fm.height()), Qt::AlignLeft | Qt::AlignVCenter, line);
        y += fm.height() + 2;
    }
}

MapBanner::MapBanner(QWidget* parent) : QWidget(parent) {
    setObjectName(QStringLiteral("MapBanner"));
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    setAttribute(Qt::WA_TranslucentBackground);
    hide();
}

void MapBanner::showText(const QString& text) {
    text_ = text;
    if (text_.isEmpty()) {
        hide();
        return;
    }
    const QFontMetrics fm(theme::ui(15));
    resize(fm.horizontalAdvance(text_) + 14, fm.height() + 4);
    place();
    show();
    raise();
    update();
}

void MapBanner::place() {
    if (parentWidget() != nullptr) {
        move((parentWidget()->width() - width()) / 2, 0);
    }
}

void MapBanner::paintEvent(QPaintEvent*) {
    QPainter p(this);
    p.fillRect(rect(), QColor(0x1C, 0x1C, 0x1E, 225));
    p.setFont(theme::ui(15));
    p.setPen(QColor(0x2E, 0xE6, 0x2E));
    p.drawText(rect(), Qt::AlignCenter, text_);
}

int chooseFrom(QWidget* window, const QString& title, const std::vector<ChoiceRow>& rows) {
    QVBoxLayout* body = nullptr;
    QDialog* dialog = mapDialog(window, title, body);
    int chosen = -1;
    for (int i = 0; i < static_cast<int>(rows.size()); ++i) {
        auto* row = new QPushButton(rows[static_cast<std::size_t>(i)].icon,
                                    QString(rows[static_cast<std::size_t>(i)].text).replace(QLatin1Char('&'), QStringLiteral("&&")));
        row->setObjectName(QStringLiteral("MapChoice"));
        row->setIconSize(QSize(30, 30));
        row->setFont(theme::ui(13));
        row->setCursor(Qt::PointingHandCursor);
        row->setFocusPolicy(Qt::TabFocus);
        QObject::connect(row, &QPushButton::clicked, dialog, [dialog, &chosen, i] {
            chosen = i;
            dialog->accept();
        });
        body->addWidget(row);
    }
    body->addSpacing(10);
    dialog->setFixedWidth(348);
    runCentred(window, dialog);
    dialog->deleteLater();
    return chosen;
}

bool confirmAction(QWidget* window, const QString& title, const QString& text, const QString& yesText, const QString& noText) {
    QVBoxLayout* body = nullptr;
    QDialog* dialog = mapDialog(window, title, body);
    auto* line = new QLabel(text);
    line->setObjectName(QStringLiteral("MapDialogText"));
    line->setFont(theme::ui(15));
    line->setWordWrap(true);
    body->addWidget(line);
    body->addSpacing(52);
    auto* buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    buttons->addStretch(1);
    auto* yes = new QPushButton(yesText);
    auto* no = new QPushButton(noText);
    for (QPushButton* b : {yes, no}) {
        b->setObjectName(QStringLiteral("MapDialogButton"));
        b->setFixedSize(64, 26);
        buttons->addWidget(b);
    }
    QObject::connect(yes, &QPushButton::clicked, dialog, &QDialog::accept);
    QObject::connect(no, &QPushButton::clicked, dialog, &QDialog::reject);
    body->addLayout(buttons);
    dialog->setFixedWidth(398);
    no->setFocus();
    const bool ok = runCentred(window, dialog) == QDialog::Accepted;
    dialog->deleteLater();
    return ok;
}

}  // namespace sa::app
