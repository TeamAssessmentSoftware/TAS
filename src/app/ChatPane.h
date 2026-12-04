#pragma once

#include <QString>
#include <QWidget>

#include <functional>

class QLabel;
class QLineEdit;
class QTextBrowser;
class QToolButton;

namespace sa::app {

class ChatPane : public QWidget {
    Q_OBJECT

public:
    explicit ChatPane(std::function<bool(const QString&)> send, QWidget* parent = nullptr);

    void appendMessage(const QString& who, const QString& text, bool mine);
    void setConnected(int count);
    void focusInput();
    int messageCount() const { return messages_; }

private:
    void sendNow();

    std::function<bool(const QString&)> send_;
    QLabel* people_ = nullptr;
    QTextBrowser* log_ = nullptr;
    QLabel* empty_ = nullptr;
    QLineEdit* input_ = nullptr;
    QToolButton* sendButton_ = nullptr;
    int messages_ = 0;
};

}  // namespace sa::app
