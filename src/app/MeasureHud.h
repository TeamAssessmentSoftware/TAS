#pragma once

#include <QFrame>

class QLabel;
class QPushButton;
class QToolButton;

namespace sa::app {

class ToolPill : public QFrame {
    Q_OBJECT

public:
    explicit ToolPill(QWidget* parent = nullptr);

    // The line to show.
    void showState(const QString& text, bool canUndo, bool finishable, bool canFinish);
    // Just the line, the buttons as they were.
    void setText(const QString& text);
    void setButtonsVisible(bool on) { buttons_ = on; }

signals:
    void undoRequested();
    void finishRequested();
    void exitRequested();

private:
    QLabel* text_ = nullptr;
    QPushButton* undo_ = nullptr;
    QPushButton* done_ = nullptr;
    QPushButton* exit_ = nullptr;
    bool buttons_ = false;
};

class ReadoutCard : public QFrame {
    Q_OBJECT

public:
    explicit ReadoutCard(QWidget* parent = nullptr);

    // The readout font.
    void showText(const QString& text);

signals:
    void dismissRequested();

private:
    QLabel* text_ = nullptr;
    QToolButton* close_ = nullptr;
};

}  // namespace sa::app
