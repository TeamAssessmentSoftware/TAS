#pragma once

#include <QAbstractButton>
#include <QString>
#include <QWidget>

#include <functional>
#include <map>
#include <optional>

#include "sa/tak/Alerts.h"

class QComboBox;
class QLabel;
class QTimer;
class QVBoxLayout;

namespace sa::app {

class SlideSwitch : public QAbstractButton {
    Q_OBJECT

public:
    explicit SlideSwitch(QString onText, QWidget* parent = nullptr);
    QSize sizeHint() const override;

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    QString onText_;
};

class EmergencyPane : public QWidget {
    Q_OBJECT

public:
    explicit EmergencyPane(QWidget* parent = nullptr);

    bool active() const { return active_; }
    tak::EmergencyType type() const;
    void received(const tak::Emergency& emergency);
    void reset();

    std::function<bool(tak::EmergencyType type, bool cancel)> send;
    std::function<void(double lat, double lon)> goTo;

signals:
    void activeChanged(bool on);
    void othersChanged(int count);

private:
    void refresh();
    void rebuildOthers();

    SlideSwitch* first_ = nullptr;
    SlideSwitch* second_ = nullptr;
    QComboBox* type_ = nullptr;
    QLabel* state_ = nullptr;
    QVBoxLayout* others_ = nullptr;
    QTimer* repeat_ = nullptr;
    bool active_ = false;
    std::map<std::string, tak::Emergency> received_;
};

}  // namespace sa::app
