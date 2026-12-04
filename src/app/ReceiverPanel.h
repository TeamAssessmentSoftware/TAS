// The Receiver panel

#pragma once

#include <QColor>
#include <QString>
#include <QWidget>

#include <optional>

class QAction;
class QLabel;
class QPushButton;

namespace sa::app {

class ReceiverPanel : public QWidget {
    Q_OBJECT

public:
    ReceiverPanel(QAction* connectAction, QAction* replayAction, QAction* disconnectAction,
                  QWidget* parent = nullptr);

    // A fix, in words already.
    struct Fix {
        QString position;  // decimal degrees
        QString grid;      // MGRS
        QString altitude;
        QString quality;
        QString time;
    };

    // How the link stands, in its color, and where it comes from.
    void showState(const QString& state, const QColor& colour, const QString& source);
    // The last fix, or none.
    void showFix(const std::optional<Fix>& fix);
    // Connected or replaying
    void setBusy(bool busy);

private:
    QLabel* state_ = nullptr;
    QLabel* source_ = nullptr;
    QWidget* fixBox_ = nullptr;
    QLabel* position_ = nullptr;
    QLabel* grid_ = nullptr;
    QLabel* altitude_ = nullptr;
    QLabel* quality_ = nullptr;
    QLabel* time_ = nullptr;
    QPushButton* connect_ = nullptr;
    QPushButton* replay_ = nullptr;
    QPushButton* disconnect_ = nullptr;
};

}  // namespace sa::app
