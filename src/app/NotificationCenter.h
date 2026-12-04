#pragma once

#include <QDateTime>
#include <QFrame>
#include <QObject>
#include <QString>
#include <QWidget>

#include <cstddef>
#include <deque>
#include <functional>

class QLabel;
class QVBoxLayout;

namespace sa::app {

struct Notice {
    QDateTime at;
    QString title;
    QString text;
    std::function<void()> action;
    bool read = false;
};

class NotificationCenter : public QObject {
    Q_OBJECT

public:
    static constexpr std::size_t kMaxNotices = 100;

    explicit NotificationCenter(QObject* parent = nullptr);

    void add(const QString& title, const QString& text, std::function<void()> action = {});
    void markAllRead();
    void clear();
    void open(std::size_t index);
    void remove(std::size_t index);
    const std::deque<Notice>& notices() const { return notices_; }
    int unread() const { return unread_; }

signals:
    void changed();

private:
    std::deque<Notice> notices_;
    int unread_ = 0;
};

class NotificationPanel : public QFrame {
    Q_OBJECT

public:
    static constexpr int kWidth = 360;
    static constexpr int kMaxHeight = 460;

    explicit NotificationPanel(NotificationCenter* center, QWidget* parent = nullptr);

    void popUpUnder(QWidget* anchor);

private:
    void rebuild();

    NotificationCenter* center_ = nullptr;
    QVBoxLayout* rows_ = nullptr;
    QWidget* body_ = nullptr;
    QWidget* head_ = nullptr;
};

class ToastStack : public QWidget {
    Q_OBJECT

public:
    static constexpr int kShowMs = 6000;
    static constexpr int kMaxToasts = 3;
    static constexpr int kWidth = 320;
    static constexpr int kMargin = 12;

    explicit ToastStack(QWidget* host);

    void push(const QString& title, const QString& text, std::function<void()> action);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void place();

    QWidget* host_ = nullptr;
    QVBoxLayout* column_ = nullptr;
};

}  // namespace sa::app
