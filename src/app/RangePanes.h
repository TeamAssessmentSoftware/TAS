#pragma once

#include <QString>
#include <QWidget>

#include <optional>
#include <string>
#include <vector>

#include "RangeTools.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;
class QLineEdit;
class QPushButton;
class QSpinBox;
class QStackedWidget;
class QToolButton;
class QVBoxLayout;

namespace sa::app {

class BloodhoundWidget : public QWidget {
public:
    explicit BloodhoundWidget(QWidget* map);
    void showLines(const QStringList& lines, bool flashing, const QColor& flash);
    void place();

protected:
    void paintEvent(QPaintEvent* e) override;
    bool eventFilter(QObject* watched, QEvent* e) override;

private:
    QStringList lines_;
    bool flashing_ = false;
    QColor flash_;
};

class CompassWindow : public QWidget {
public:
    CompassWindow(RangeTools* tools, int hound, QWidget* parent);
    void setHound(int hound);

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    RangeTools* tools_;
    int hound_ = 0;
};

class BloodhoundPane : public QWidget {
    Q_OBJECT

public:
    explicit BloodhoundPane(RangeTools* tools, QWidget* parent = nullptr);
    void showSetup();
    void showPrefs();

private:
    void rebuild();
    void refreshReadings();
    void refreshSetup();
    void pick(bool from);

    RangeTools* tools_;
    QStackedWidget* pages_ = nullptr;
    QLabel* count_ = nullptr;
    QVBoxLayout* list_ = nullptr;
    std::vector<std::pair<int, QLabel*>> readings_;
    QPushButton* fromButton_ = nullptr;
    QPushButton* toButton_ = nullptr;
    QPushButton* start_ = nullptr;
    std::optional<RangeRef> from_;
    std::optional<RangeRef> to_;
};

class DeadReckoningPane : public QWidget {
    Q_OBJECT

public:
    explicit DeadReckoningPane(RangeTools* tools, QWidget* parent = nullptr);

private:
    void rebuild();

    RangeTools* tools_;
    QToolButton* add_ = nullptr;
    QPushButton* cancel_ = nullptr;
    QVBoxLayout* list_ = nullptr;
};

class BullseyePane : public QWidget {
    Q_OBJECT

public:
    explicit BullseyePane(RangeTools* tools, QWidget* parent = nullptr);
    void edit(const std::string& uid);
    std::string uid() const { return uid_; }

private:
    void load();
    void commit();

    RangeTools* tools_;
    std::string uid_;
    bool loading_ = false;
    QLineEdit* name_ = nullptr;
    QPushButton* centre_ = nullptr;
    QComboBox* direction_ = nullptr;
    QComboBox* angle_ = nullptr;
    QComboBox* north_ = nullptr;
    QDoubleSpinBox* radius_ = nullptr;
    QCheckBox* rings_ = nullptr;
    QDoubleSpinBox* ringRadius_ = nullptr;
    QLabel* ringCount_ = nullptr;
    QToolButton* less_ = nullptr;
    QToolButton* more_ = nullptr;
    QLineEdit* remarks_ = nullptr;
    QPushButton* send_ = nullptr;
    QPushButton* remove_ = nullptr;
};

class ResectionPane : public QWidget {
    Q_OBJECT

public:
    explicit ResectionPane(RangeTools* tools, QWidget* parent = nullptr);

private:
    void rebuild();
    void refreshFix();

    RangeTools* tools_;
    QVBoxLayout* list_ = nullptr;
    QLabel* result_ = nullptr;
    QPushButton* setLocation_ = nullptr;
    QPushButton* drop_ = nullptr;
};

}  // namespace sa::app
