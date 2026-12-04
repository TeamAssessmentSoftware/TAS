#include "ChatPane.h"

#include <QDateTime>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QScrollBar>
#include <QTextBrowser>
#include <QToolButton>
#include <QVBoxLayout>

#include "Icons.h"
#include "Theme.h"

namespace sa::app {

ChatPane::ChatPane(std::function<bool(const QString&)> send, QWidget* parent) : QWidget(parent), send_(std::move(send)) {
    setObjectName(QStringLiteral("ChatPane"));
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);

    auto* room = new QWidget;
    room->setObjectName(QStringLiteral("ChatRoom"));
    auto* roomRow = new QHBoxLayout(room);
    roomRow->setContentsMargins(10, 6, 10, 6);
    roomRow->setSpacing(8);
    auto* roomIcon = new QLabel;
    roomIcon->setPixmap(icons::icon(QStringLiteral("groups"), theme::kAccent, theme::kAccent, theme::kAccent)
                            .pixmap(theme::kIcon, theme::kIcon));
    auto* roomName = new QLabel(QStringLiteral("All Chat Rooms"));
    roomName->setFont(theme::ui(12, QFont::DemiBold));
    people_ = new QLabel;
    people_->setProperty("role", "caption");
    people_->setFont(theme::ui(theme::kFontSmall));
    roomRow->addWidget(roomIcon);
    roomRow->addWidget(roomName, 1);
    roomRow->addWidget(people_);
    column->addWidget(room);

    log_ = new QTextBrowser;
    log_->setObjectName(QStringLiteral("ChatLog"));
    log_->setOpenLinks(false);
    log_->setFrameShape(QFrame::NoFrame);
    log_->setFont(theme::ui(12));
    log_->document()->setDocumentMargin(6);
    log_->hide();
    column->addWidget(log_, 1);

    empty_ = new QLabel(QStringLiteral("No messages yet.\nMessages from Team Sync, nearby TAK devices and a TAK server all arrive here."));
    empty_->setProperty("role", "hint");
    empty_->setFont(theme::ui(theme::kFontSmall));
    empty_->setAlignment(Qt::AlignCenter);
    empty_->setWordWrap(true);
    empty_->setContentsMargins(16, 16, 16, 16);
    column->addWidget(empty_, 1);

    auto* compose = new QWidget;
    compose->setObjectName(QStringLiteral("ChatCompose"));
    auto* composeRow = new QHBoxLayout(compose);
    composeRow->setContentsMargins(8, 6, 8, 6);
    composeRow->setSpacing(6);
    input_ = new QLineEdit;
    input_->setPlaceholderText(QStringLiteral("Message everyone connected"));
    sendButton_ = new QToolButton;
    sendButton_->setObjectName(QStringLiteral("ChatSend"));
    sendButton_->setIcon(icons::icon(QStringLiteral("send"), theme::kAccentInk, theme::kAccentInk, theme::kAccentInk));
    sendButton_->setIconSize(QSize(theme::kIcon, theme::kIcon));
    sendButton_->setFixedSize(theme::kControlH + 4, theme::kControlH + 4);
    sendButton_->setToolTip(QStringLiteral("Send  ·  Enter"));
    sendButton_->setCursor(Qt::PointingHandCursor);
    composeRow->addWidget(input_, 1);
    composeRow->addWidget(sendButton_);
    column->addWidget(compose);

    connect(sendButton_, &QToolButton::clicked, this, &ChatPane::sendNow);
    connect(input_, &QLineEdit::returnPressed, this, &ChatPane::sendNow);
    setConnected(0);
}

void ChatPane::sendNow() {
    const QString text = input_->text().trimmed();
    if (text.isEmpty()) {
        return;
    }
    if (send_ && send_(text)) {
        input_->clear();
    }
}

void ChatPane::appendMessage(const QString& who, const QString& text, bool mine) {
    ++messages_;
    empty_->hide();
    log_->show();
    const QString time = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm"));
    const QColor name = mine ? theme::kAccent : theme::kText;
    const QColor ground = mine ? theme::kSelected : theme::kBgRow;
    log_->append(QStringLiteral("<table width=\"100%\" cellspacing=\"0\" cellpadding=\"6\" bgcolor=\"%1\">"
                                "<tr><td><span style=\"color:%2; font-weight:600;\">%3</span>"
                                "&nbsp;&nbsp;<span style=\"color:%4;\">%5</span><br>"
                                "<span style=\"color:%6;\">%7</span></td></tr></table>")
                     .arg(ground.name(), name.name(), who.toHtmlEscaped(), theme::kTextMuted.name(), time,
                          theme::kText.name(), text.toHtmlEscaped().replace(QLatin1Char('\n'), QStringLiteral("<br>"))));
    log_->verticalScrollBar()->setValue(log_->verticalScrollBar()->maximum());
}

void ChatPane::setConnected(int count) {
    people_->setText(count == 1 ? QStringLiteral("1 connected") : QStringLiteral("%1 connected").arg(count));
}

void ChatPane::focusInput() { input_->setFocus(Qt::OtherFocusReason); }

}  // namespace sa::app
