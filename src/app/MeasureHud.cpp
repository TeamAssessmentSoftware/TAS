#include "MeasureHud.h"

#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QToolButton>

#include "Theme.h"

namespace sa::app {
namespace {

// A frame drawn by its own name, so the rule reaches no child of it.
QString boxStyle(const QString& objectName) {
    return QStringLiteral("#%1 { background:%2; border:1px solid %3; }")
        .arg(objectName, theme::kBgDark.name(), theme::kBorder.name());
}

QString labelStyle(const QColor& ink) {
    return QStringLiteral("color:%1; background:transparent; border:none;").arg(ink.name());
}

QPushButton* pillButton(const QString& text, bool accent) {
    auto* b = new QPushButton(text);
    b->setFont(theme::ui(12, QFont::DemiBold));
    b->setCursor(Qt::PointingHandCursor);
    b->setFocusPolicy(Qt::TabFocus);
    const QString ink = (accent ? theme::kAccent : theme::kText).name();
    b->setStyleSheet(QStringLiteral("QPushButton { color:%1; background:%2; border:1px solid %3; padding:3px 10px; }"
                                    "QPushButton:hover { background:%4; }"
                                    "QPushButton:disabled { color:%5; border-color:%6; }")
                         .arg(ink, theme::kBgPanel.name(), accent ? theme::kAccent.name() : theme::kBorder.name(),
                              theme::kBgRow.name(), theme::kTextDim.name(), theme::kBorder.name()));
    return b;
}

}  // namespace

ToolPill::ToolPill(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("ToolPill"));
    setStyleSheet(QStringLiteral("#ToolPill { background: rgba(28, 28, 30, 225); border: none; }"));
    auto* line = new QHBoxLayout(this);
    line->setContentsMargins(8, 1, 8, 2);
    line->setSpacing(8);
    text_ = new QLabel;
    text_->setFont(theme::ui(15));
    text_->setStyleSheet(labelStyle(QColor(0x2E, 0xE6, 0x2E)));
    undo_ = pillButton(QStringLiteral("Undo"), false);
    done_ = pillButton(QStringLiteral("Done"), true);
    exit_ = pillButton(QStringLiteral("Exit"), false);
    line->addWidget(text_, 1);
    line->addWidget(undo_);
    line->addWidget(done_);
    line->addWidget(exit_);
    connect(undo_, &QPushButton::clicked, this, &ToolPill::undoRequested);
    connect(done_, &QPushButton::clicked, this, &ToolPill::finishRequested);
    connect(exit_, &QPushButton::clicked, this, &ToolPill::exitRequested);
    hide();
}

void ToolPill::showState(const QString& text, bool canUndo, bool finishable, bool canFinish) {
    text_->setText(text);
    undo_->setVisible(buttons_ && canUndo);
    done_->setVisible(buttons_ && finishable);
    done_->setEnabled(canFinish);
    exit_->setVisible(buttons_);
    adjustSize();
    show();
    raise();
}

void ToolPill::setText(const QString& text) {
    text_->setText(text);
    adjustSize();
}

ReadoutCard::ReadoutCard(QWidget* parent) : QFrame(parent) {
    setObjectName(QStringLiteral("ReadoutCard"));
    setStyleSheet(boxStyle(objectName()));
    auto* line = new QHBoxLayout(this);
    line->setContentsMargins(14, 8, 8, 8);
    line->setSpacing(10);
    text_ = new QLabel;
    text_->setFont(theme::mono(13));
    text_->setStyleSheet(labelStyle(theme::kText));
    // A number somebody may want to put in a log or a radio message.
    text_->setTextInteractionFlags(Qt::TextSelectableByMouse);
    close_ = new QToolButton;
    close_->setText(QStringLiteral("×"));
    close_->setToolTip(QStringLiteral("Dismiss the measurement"));
    close_->setFocusPolicy(Qt::TabFocus);
    close_->setCursor(Qt::PointingHandCursor);
    close_->setStyleSheet(QStringLiteral("QToolButton { color:%1; background:%2; border:none; padding:0px 7px;"
                                         " font-size:16px; }"
                                         "QToolButton:hover { color:%3; background:%4; }")
                              .arg(theme::kTextDim.name(), theme::kBgPanel.name(), theme::kText.name(),
                                   theme::kHover.name()));
    line->addWidget(text_, 1);
    line->addWidget(close_, 0, Qt::AlignTop);
    connect(close_, &QToolButton::clicked, this, &ReadoutCard::dismissRequested);
    hide();
}

void ReadoutCard::showText(const QString& text) {
    if (text.isEmpty()) {
        hide();
        return;
    }
    text_->setText(text);
    adjustSize();
    show();
    raise();
}

}  // namespace sa::app
