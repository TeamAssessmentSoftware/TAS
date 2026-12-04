#pragma once

#include <QString>
#include <QWidget>

#include <functional>
#include <optional>

#include "sa/tak/Alerts.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QRadioButton;
class QSpinBox;
class QVBoxLayout;

namespace sa::app {

class CasevacPane : public QWidget {
    Q_OBJECT

public:
    explicit CasevacPane(QWidget* parent = nullptr);

    void edit(const tak::Casevac& casevac, bool mine);
    tak::Casevac current() const;
    const QString& uid() const { return uid_; }

    std::function<QString(double lat, double lon)> formatLocation;
    std::function<void(const tak::Casevac&)> changed;
    std::function<bool(const tak::Casevac&)> send;
    std::function<void(const tak::Casevac&)> goTo;
    std::function<void(std::function<void(double lat, double lon)>)> pickZone;

private:
    QWidget* section(QVBoxLayout* column, int line, const QString& title, QWidget* body, QPushButton** header = nullptr);
    void refreshHeaders();
    void emitChanged();
    void rebuildZmist();

    QString uid_;
    bool loading_ = false;
    tak::Casevac data_;
    QLabel* title_ = nullptr;
    QPushButton* location_ = nullptr;
    QLineEdit* callsign_ = nullptr;
    QLineEdit* freq_ = nullptr;
    QPushButton* precedenceHeader_ = nullptr;
    QSpinBox* urgent_ = nullptr;
    QSpinBox* priority_ = nullptr;
    QSpinBox* routine_ = nullptr;
    QPushButton* equipmentHeader_ = nullptr;
    QCheckBox* equipNone_ = nullptr;
    QCheckBox* hoist_ = nullptr;
    QCheckBox* extraction_ = nullptr;
    QCheckBox* ventilator_ = nullptr;
    QCheckBox* equipOther_ = nullptr;
    QLineEdit* equipDetail_ = nullptr;
    QPushButton* typeHeader_ = nullptr;
    QSpinBox* litter_ = nullptr;
    QSpinBox* ambulatory_ = nullptr;
    QComboBox* security_ = nullptr;
    QPushButton* markingHeader_ = nullptr;
    QRadioButton* marking_[5] = {};
    QLineEdit* markingOther_ = nullptr;
    QPushButton* nationalityHeader_ = nullptr;
    QSpinBox* nationality_[6] = {};
    QPushButton* terrainHeader_ = nullptr;
    QCheckBox* terrainNone_ = nullptr;
    QCheckBox* slope_ = nullptr;
    QComboBox* slopeDir_ = nullptr;
    QCheckBox* rough_ = nullptr;
    QCheckBox* loose_ = nullptr;
    QCheckBox* terrainOther_ = nullptr;
    QLineEdit* terrainDetail_ = nullptr;
    QPlainTextEdit* remarks_ = nullptr;
    QLabel* zmistCount_ = nullptr;
    QVBoxLayout* zmistRows_ = nullptr;
    QWidget* zmistBody_ = nullptr;
    QLabel* zone_ = nullptr;
    QLineEdit* markedBy_ = nullptr;
    QLineEdit* obstacles_ = nullptr;
    QLineEdit* winds_ = nullptr;
    QLineEdit* friendlies_ = nullptr;
    QLineEdit* enemy_ = nullptr;
    QLineEdit* hlzRemarks_ = nullptr;
    QPushButton* sendButton_ = nullptr;
};

}  // namespace sa::app
