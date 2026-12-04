#pragma once

#include <QWidget>

#include <vector>

namespace sa::app {

// Outlines the control that has the keyboard, and lets Enter press it.
class KeyboardNav final : public QWidget {
public:
    explicit KeyboardNav(QWidget* window);

    // Moves the keyboard to the first control inside a region.
    static bool enter(QWidget* region);
    // Moves to the next visible region, or the previous one for a negative step.
    static void cycle(const std::vector<QWidget*>& regions, int step);

protected:
    void paintEvent(QPaintEvent* e) override;
    bool eventFilter(QObject* watched, QEvent* e) override;

private:
    void follow(QWidget* now);
};

}  // namespace sa::app
