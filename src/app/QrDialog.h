#pragma once

#include <QDialog>
#include <QImage>
#include <QString>

class QLabel;

namespace sa::app {

class QrDialog : public QDialog {
    Q_OBJECT

public:
    static void show(QWidget* parent, const QString& title, const QString& payload, const QString& caption);

    QrDialog(QWidget* parent, QString title, QString payload, const QString& caption);

private:
    void savePng();

    QString payload_;
    QString title_;
    QImage code_;
    QLabel* status_ = nullptr;
};

}  // namespace sa::app
