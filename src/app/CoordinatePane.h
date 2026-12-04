#pragma once

#include <QWidget>

#include <functional>
#include <optional>

#include "sa/gis/Feature.h"

class QLabel;
class QLineEdit;
class QGridLayout;

namespace sa::app {

class CoordinatePane : public QWidget {
    Q_OBJECT

public:
    explicit CoordinatePane(QWidget* parent = nullptr);

    void setPoint(double lat, double lon);

    std::function<void(const QString& prompt, std::function<void(const gis::Coord&)>)> pickPoint;
    std::function<void(double lat, double lon)> goTo;
    std::function<void(double lat, double lon, const QString& label)> addPoint;

private:
    void convert();
    void refreshCustom();

    QLineEdit* input_ = nullptr;
    QLabel* status_ = nullptr;
    QGridLayout* grid_ = nullptr;
    QLabel* dd_ = nullptr;
    QLabel* dms_ = nullptr;
    QLabel* ddm_ = nullptr;
    QLabel* utm_ = nullptr;
    QLabel* mgrs_ = nullptr;
    QLineEdit* crs_ = nullptr;
    QLabel* crsName_ = nullptr;
    QLabel* projected_ = nullptr;
    std::optional<gis::Coord> point_;
};

}
