#pragma once

#include <QColor>
#include <QIcon>
#include <QImage>
#include <QPointF>
#include <QString>
#include <QStringList>
#include <QWidget>

#include <functional>
#include <optional>
#include <vector>

class QDialog;
class QLabel;
class QVBoxLayout;

namespace sa::app {

struct RadialItem {
    QString icon;
    QColor ink{0x1E, 0x1E, 0x1E};
    QImage image;
    QString tip;
    std::function<void()> run;
    bool enabled = true;
};

class MapRadial : public QWidget {
    Q_OBJECT

public:
    static constexpr double kOuter = 168.0;
    static constexpr double kInner = 84.0;

    explicit MapRadial(QWidget* parent);

    void open(const QPointF& centre, std::vector<RadialItem> items, std::function<void()> centreAction = {},
              QString centreTip = {});
    void moveCentre(const QPointF& centre);
    void dismiss();
    bool isOpen() const { return !isHidden(); }
    QPointF centre() const { return centre_; }
    int wedgeAt(const QPointF& at) const;
    int count() const { return static_cast<int>(items_.size()); }
    static double wedgeAngle(int index, int count);

signals:
    void closed();

protected:
    void paintEvent(QPaintEvent* e) override;
    void mouseMoveEvent(QMouseEvent* e) override;
    void mousePressEvent(QMouseEvent* e) override;
    void mouseReleaseEvent(QMouseEvent* e) override;
    void wheelEvent(QWheelEvent* e) override;
    void keyPressEvent(QKeyEvent* e) override;
    void leaveEvent(QEvent* e) override;
    bool event(QEvent* e) override;
    bool eventFilter(QObject* watched, QEvent* e) override;

private:
    QPointF centre_;
    std::vector<RadialItem> items_;
    std::function<void()> centreAction_;
    QString centreTip_;
    int hover_ = -1;
    int pressed_ = -1;
};

class MapInfoBox : public QWidget {
    Q_OBJECT

public:
    explicit MapInfoBox(QWidget* parent);
    void showLines(const QStringList& lines);
    void place();

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    QStringList lines_;
};

class MapBanner : public QWidget {
    Q_OBJECT

public:
    explicit MapBanner(QWidget* parent);
    void showText(const QString& text);
    void place();

protected:
    void paintEvent(QPaintEvent* e) override;

private:
    QString text_;
};

struct ChoiceRow {
    QIcon icon;
    QString text;
};

QDialog* mapDialog(QWidget* window, const QString& title, QVBoxLayout*& body);
int runCentred(QWidget* window, QDialog* dialog);
int chooseFrom(QWidget* window, const QString& title, const std::vector<ChoiceRow>& rows);
bool confirmAction(QWidget* window, const QString& title, const QString& text,
                   const QString& yesText = QStringLiteral("Yes"), const QString& noText = QStringLiteral("No"));

}  // namespace sa::app
