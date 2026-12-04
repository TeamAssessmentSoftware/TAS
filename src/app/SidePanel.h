#pragma once

#include <QString>
#include <QStringList>
#include <QWidget>

#include <vector>

class QLabel;
class QMenu;
class QStackedWidget;
class QTabBar;
class QToolButton;

namespace sa::app {

class DockHeader : public QWidget {
    Q_OBJECT

public:
    explicit DockHeader(QWidget* parent = nullptr);
    void setTitle(const QString& title);
    void setActive(bool active);
    QToolButton* menuButton() const { return menu_; }
    QToolButton* closeButton() const { return close_; }

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    QString title_;
    bool active_ = false;
    QToolButton* menu_ = nullptr;
    QToolButton* close_ = nullptr;
};

class SidePanel : public QWidget {
    Q_OBJECT

public:
    explicit SidePanel(const QString& side, QWidget* parent = nullptr);

    int addPage(const QString& title, QWidget* page, const QString& icon = QString());
    int currentPage() const;
    void showPage(int index);
    void closePage(int index);
    void closeAll();
    bool isOpen(int index) const;
    int openCount() const { return static_cast<int>(open_.size()); }
    void setPageTitle(int index, const QString& title, const QString& icon);

signals:
    void closeRequested();
    void pageClosed(int index);

private:
    void refreshTabs();
    void fillMenu();

    DockHeader* header_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    QTabBar* tabs_ = nullptr;
    QMenu* menu_ = nullptr;
    QStringList titles_;
    QStringList pageIcons_;
    std::vector<int> open_;
};

}  // namespace sa::app
