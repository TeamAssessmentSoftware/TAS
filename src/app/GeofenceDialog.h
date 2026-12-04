#pragma once

#include <QDialog>

#include "sa/tak/Alerts.h"

class QCheckBox;
class QComboBox;
class QDoubleSpinBox;
class QLabel;

namespace sa::app {

class SlideSwitch;

class GeofenceDialog : public QDialog {
    Q_OBJECT

public:
    enum class Result { Cancel, Create, Send };

    GeofenceDialog(const tak::Geofence& fence, bool existing, int tracking, bool metric, QWidget* parent = nullptr);

    tak::Geofence fence() const;
    Result result() const { return result_; }

private:
    tak::Geofence fence_;
    bool metric_ = false;
    SlideSwitch* enabled_ = nullptr;
    QComboBox* trigger_ = nullptr;
    QComboBox* monitor_ = nullptr;
    QCheckBox* elevation_ = nullptr;
    QDoubleSpinBox* min_ = nullptr;
    QDoubleSpinBox* max_ = nullptr;
    Result result_ = Result::Cancel;
};

}  // namespace sa::app
