#pragma once

#include <QString>
#include <QWidget>

#include <vector>

class QAction;
class QButtonGroup;
class QScrollArea;
class QStackedWidget;
class QGridLayout;
class QHBoxLayout;
class QVBoxLayout;
class QMenu;
class QToolButton;

namespace sa::app {

class RibbonGroup : public QWidget {
    Q_OBJECT

public:
    explicit RibbonGroup(const QString& title, QWidget* parent = nullptr);

    QToolButton* add(QAction* action);
    QToolButton* addMenu(const QString& label, const QString& icon, const QString& tooltip, QMenu* menu);

private:
    QHBoxLayout* row_ = nullptr;
};

class Ribbon : public QWidget {
    Q_OBJECT

public:
    explicit Ribbon(QWidget* parent = nullptr);

    // A tab of its own.
    void addTab(const QString& title);
    // A group, with its name under it, after the last on the current tab.
    RibbonGroup* addGroup(const QString& title);
    RibbonGroup* addGroupToTab(const QString& tab, const QString& title);
    void removeGroup(QWidget* group);
    QWidget* tabStrip() const { return strip_; }
    int currentTab() const;
    bool showTab(const QString& title);
    void setCollapsed(bool collapsed);
    bool collapsed() const { return collapsed_; }
    void showContext(const QString& title, QWidget* content);
    void hideContext();
    bool contextShown() const;

signals:
    void tabChanged(int index);
    void collapsedChanged(bool collapsed);

protected:
    void resizeEvent(QResizeEvent* e) override;
    bool eventFilter(QObject* watched, QEvent* e) override;

private:
    QHBoxLayout* page();
    QScrollArea* currentScroll() const;
    void scrollBy(int dx);
    void refreshArrows();
    QToolButton* left_ = nullptr;
    QToolButton* right_ = nullptr;

    QStackedWidget* pages_ = nullptr;
    QWidget* strip_ = nullptr;
    QHBoxLayout* stripRow_ = nullptr;
    QButtonGroup* tabs_ = nullptr;
    std::vector<QHBoxLayout*> rows_;
    bool collapsed_ = false;
    bool clickExpanded_ = false;
    QToolButton* contextTab_ = nullptr;
    QWidget* contextPage_ = nullptr;
    QHBoxLayout* contextRow_ = nullptr;
    int contextIndex_ = -1;
    int returnTo_ = 0;

};

}  // namespace sa::app
