#pragma once

#include <QPointer>
#include <QString>
#include <QWidget>

#include <utility>
#include <vector>

class QCheckBox;
class QDateTimeEdit;
class QLabel;
class QPushButton;
class QScrollArea;
class QStackedWidget;
class QToolButton;
class QVBoxLayout;

namespace sa::app {

class TakReplay;

class ReplayRegionPreview : public QWidget {
public:
    explicit ReplayRegionPreview(QWidget* parent = nullptr);
    void setRegion(const std::vector<std::pair<double, double>>& region);

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    std::vector<std::pair<double, double>> region_;
};

class ReplayPane : public QWidget {
    Q_OBJECT

public:
    explicit ReplayPane(TakReplay* replay, QWidget* parent = nullptr);

    void setDownloading(bool on);

private:
    void refresh();
    void refreshList();
    void refreshCounters();
    void refreshCreate();
    void setRegion(std::vector<std::pair<double, double>> region);
    void showSettings();

    TakReplay* replay_;
    QToolButton* record_ = nullptr;
    QToolButton* stop_ = nullptr;
    QToolButton* cloud_ = nullptr;
    QToolButton* folder_ = nullptr;
    QToolButton* settings_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    QWidget* listPage_ = nullptr;
    QVBoxLayout* listColumn_ = nullptr;
    QWidget* createPage_ = nullptr;
    QWidget* activePage_ = nullptr;
    QWidget* busyPage_ = nullptr;
    QLabel* elapsed_ = nullptr;
    QLabel* eventCount_ = nullptr;
    QLabel* itemCount_ = nullptr;
    QLabel* chatCount_ = nullptr;
    std::vector<QPushButton*> pickers_;
    QPushButton* reset_ = nullptr;
    ReplayRegionPreview* preview_ = nullptr;
    QLabel* centre_ = nullptr;
    QWidget* serverRows_ = nullptr;
    QDateTimeEdit* from_ = nullptr;
    QDateTimeEdit* to_ = nullptr;
    QLabel* span_ = nullptr;
    QLabel* spanError_ = nullptr;
    QLabel* server_ = nullptr;
    QPushButton* start_ = nullptr;
    QPushButton* download_ = nullptr;
    std::vector<std::pair<double, double>> region_;
    bool downloading_ = false;
};

class ReplayChart : public QWidget {
    Q_OBJECT

public:
    explicit ReplayChart(TakReplay* replay, QWidget* parent = nullptr);
    QSize minimumSizeHint() const override { return {320, 110}; }

protected:
    void paintEvent(QPaintEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;

private:
    QRectF plot() const;
    qint64 timeAt(double x) const;
    double xAt(qint64 time) const;

    TakReplay* replay_;
    bool dragging_ = false;
};

class ReplayChatList : public QWidget {
public:
    explicit ReplayChatList(TakReplay* replay, QWidget* parent = nullptr);
    void refresh();

private:
    TakReplay* replay_;
    QScrollArea* scroll_ = nullptr;
    QVBoxLayout* column_ = nullptr;
};

class ReplayTimeline : public QWidget {
    Q_OBJECT

public:
    explicit ReplayTimeline(TakReplay* replay, QWidget* parent = nullptr);

private:
    void refreshInfo();
    void refreshPlayer();
    void openChatWindow();

    TakReplay* replay_;
    ReplayChart* chart_ = nullptr;
    QLabel* startTime_ = nullptr;
    QLabel* endTime_ = nullptr;
    QLabel* timeSpan_ = nullptr;
    QLabel* speed_ = nullptr;
    QToolButton* rewind_ = nullptr;
    QToolButton* play_ = nullptr;
    QToolButton* forward_ = nullptr;
    QLabel* playerTime_ = nullptr;
    QLabel* elapsed_ = nullptr;
    QCheckBox* panTo_ = nullptr;
    ReplayChatList* chat_ = nullptr;
    QPointer<QWidget> chatWindow_;
};

}  // namespace sa::app
