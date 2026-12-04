#pragma once

#include <QString>
#include <QWidget>

class QAction;
class QFrame;
class QHBoxLayout;
class QLabel;
class QLineEdit;
class QMenu;
class QToolButton;

namespace sa::app {

class CommandBar : public QWidget {
    Q_OBJECT

public:
    explicit CommandBar(QMenu* mainMenu, QWidget* parent = nullptr);

    QLineEdit* search() const { return search_; }
    QToolButton* bell() const { return bell_; }
    QToolButton* messages() const { return messages_; }
    QToolButton* connected() const { return connected_; }

    void setTabs(QWidget* strip);
    void setCollapseAction(QAction* action);
    void setTitle(const QString& title);

    void showGoTo(QWidget* anchor);
    void hideGoTo();
    void flagSearch();

    void setUnread(int count);
    void setMessages(int count);
    void setConnected(int count);
    void setWindowControls(bool on);
    void setMaximized(bool on);
    void setTopInset(int px);
    bool isDragArea(const QPoint& local) const;

signals:
    void searchSubmitted(const QString& text);
    void bellClicked();
    void messagesClicked();
    void connectedClicked();
    void minimizeRequested();
    void maximizeRequested();
    void closeRequested();

private:
    QWidget* titleRow_ = nullptr;
    QHBoxLayout* titleLine_ = nullptr;
    QHBoxLayout* tabLine_ = nullptr;
    QToolButton* title_ = nullptr;
    QFrame* goTo_ = nullptr;
    QLineEdit* search_ = nullptr;
    QToolButton* connected_ = nullptr;
    QToolButton* bell_ = nullptr;
    QToolButton* messages_ = nullptr;
    QWidget* windowButtons_ = nullptr;
    QToolButton* maximize_ = nullptr;
    QToolButton* collapse_ = nullptr;
    QAction* restore_ = nullptr;
    QAction* maximizeItem_ = nullptr;
    int inset_ = 0;
};

}  // namespace sa::app
