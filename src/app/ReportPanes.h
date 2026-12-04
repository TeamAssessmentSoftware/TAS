#pragma once

#include <QString>
#include <QStringList>
#include <QTimer>
#include <QWidget>

#include <functional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "sa/reports/Report.h"

class QCheckBox;
class QDateEdit;
class QFrame;
class QGridLayout;
class QLabel;
class QLineEdit;
class QScrollArea;
class QToolButton;
class QVBoxLayout;

namespace sa::app {

class Reports;

QString reportDate(const std::string& iso);
QToolButton* reportTool(const QString& icon, const QString& tip);
QWidget* popupFrame(QWidget* anchor, QWidget* content);

class ReportFilterView : public QWidget {
    Q_OBJECT

public:
    ReportFilterView(Reports* reports, QWidget* parent = nullptr);

    reports::Filter filter(const QString& text) const;
    void refreshChoices();
    void clear();

signals:
    void changed();

private:
    struct Group {
        QCheckBox* head = nullptr;
        QVBoxLayout* box = nullptr;
        std::vector<QCheckBox*> items;
    };

    void fill(Group& g, const QStringList& values);
    static std::set<std::string> picked(const Group& g);

    Reports* reports_;
    QCheckBox* view_ = nullptr;
    QCheckBox* range_ = nullptr;
    QDateEdit* from_ = nullptr;
    QDateEdit* to_ = nullptr;
    Group types_;
    Group statuses_;
    Group importances_;
    Group callsigns_;
};

class ReportsPane : public QWidget {
    Q_OBJECT

public:
    explicit ReportsPane(Reports* reports, QWidget* parent = nullptr);

    void rebuild();

protected:
    void resizeEvent(QResizeEvent* e) override;

private:
    void showSort();
    QWidget* row(const reports::Report& r, bool draft);
    QWidget* wideRow(const reports::Report& r, bool draft);
    QWidget* wideHeader();

    Reports* reports_;
    QLineEdit* search_ = nullptr;
    QToolButton* filterButton_ = nullptr;
    QToolButton* sortButton_ = nullptr;
    QToolButton* add_ = nullptr;
    ReportFilterView* filter_ = nullptr;
    QWidget* filterPopup_ = nullptr;
    QVBoxLayout* rows_ = nullptr;
    QLabel* empty_ = nullptr;
    reports::SortBy sort_ = reports::SortBy::Date;
    bool descending_ = true;
    bool wide_ = false;
};

class ReportDetailsPane : public QWidget {
    Q_OBJECT

public:
    explicit ReportDetailsPane(Reports* reports, QWidget* parent = nullptr);

    void showReport(const QString& id);
    QString current() const { return id_; }
    void refreshButtons();
    void leave();

private:
    void build();
    void changedNow();
    void addField(QVBoxLayout* into, reports::Field& f, int depth);
    void addOption(QVBoxLayout* into, reports::Field& f);
    void addList(QVBoxLayout* into, reports::Field& f, int depth);
    QWidget* labelRow(const QString& title, bool required);
    QWidget* locationEditor(std::string* wkt);
    QString describeLocation(const std::string& wkt) const;
    void addAttachment();
    void openAttachment(std::size_t index);
    void exportKmz();
    void publishNow();
    void removeNow();

    Reports* reports_;
    QString id_;
    reports::Report report_;
    std::vector<reports::Attachment> attachments_;
    int generation_ = 0;
    QLabel* title_ = nullptr;
    QToolButton* delete_ = nullptr;
    QToolButton* attach_ = nullptr;
    QToolButton* publish_ = nullptr;
    QToolButton* export_ = nullptr;
    QScrollArea* scroll_ = nullptr;
    QWidget* form_ = nullptr;
    QLabel* loading_ = nullptr;
    QTimer saveTimer_;
};

class ReportChart : public QWidget {
    Q_OBJECT

public:
    ReportChart(reports::ChartBy by, bool pie, QWidget* parent = nullptr);

    reports::ChartBy by() const { return by_; }
    bool pie() const { return pie_; }
    void setCounts(std::vector<std::pair<std::string, int>> counts);
    QSize sizeHint() const override { return {300, 190}; }

signals:
    void closeRequested();

protected:
    void paintEvent(QPaintEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;

private:
    QRectF closeRect() const;

    reports::ChartBy by_;
    bool pie_;
    std::vector<std::pair<std::string, int>> counts_;
};

class ReportDashboard : public QWidget {
    Q_OBJECT

public:
    explicit ReportDashboard(Reports* reports, QWidget* parent = nullptr);

    void refresh();

protected:
    void resizeEvent(QResizeEvent* e) override;

private:
    void addChart(reports::ChartBy by, bool pie, bool save);
    void saveCharts() const;
    void showCreate();
    void arrange();

    Reports* reports_;
    QLabel* count_ = nullptr;
    QToolButton* add_ = nullptr;
    QLineEdit* search_ = nullptr;
    ReportFilterView* filter_ = nullptr;
    QToolButton* filterToggle_ = nullptr;
    QScrollArea* filterScroll_ = nullptr;
    QWidget* body_ = nullptr;
    QGridLayout* grid_ = nullptr;
    QWidget* charts_ = nullptr;
    QScrollArea* chartScroll_ = nullptr;
    QGridLayout* chartGrid_ = nullptr;
    QLabel* none_ = nullptr;
    std::vector<ReportChart*> list_;
    bool side_ = false;
};

}  // namespace sa::app
