#pragma once

#include <QList>
#include <QString>
#include <QWidget>

#include <vector>

class QAction;
class QMenu;
class QStackedWidget;
class QTabBar;
class QVBoxLayout;

namespace sa::app {

class MapsPane : public QWidget {
    Q_OBJECT

public:
    explicit MapsPane(QWidget* parent = nullptr);

    void addTab(const QString& title, QMenu* source, const QList<QAction*>& tools = {});
    void refresh();

protected:
    void showEvent(QShowEvent* e) override;

private:
    struct Tab {
        QMenu* source = nullptr;
        QVBoxLayout* rows = nullptr;
    };
    void fill(const Tab& tab);

    QTabBar* tabs_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    std::vector<Tab> list_;
};

}  // namespace sa::app
