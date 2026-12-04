#pragma once

#include <QString>
#include <QWidget>

#include <vector>

class QLabel;

namespace sa::app {

QString spacedMgrs(double lat, double lon);

class CoordinateStrip : public QWidget {
public:
    explicit CoordinateStrip(QWidget* parent = nullptr);

    void setPosition(double lat, double lon, bool fromCursor);
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

protected:
    void resizeEvent(QResizeEvent* e) override;

private:
    struct Group {
        QWidget* box = nullptr;
        QLabel* value = nullptr;
        int width = 0;
    };

    void fit();

    std::vector<Group> groups_;
};

}  // namespace sa::app
