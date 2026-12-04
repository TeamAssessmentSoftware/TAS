#pragma once

#include <QList>
#include <QString>

class QAction;
class QNetworkAccessManager;
class QWidget;

namespace sa::app {

void showFeedbackDialog(QWidget* parent, QNetworkAccessManager* network, const QString& diagnostics);

void showShortcutsDialog(QWidget* parent, const QList<QAction*>& actions);

}
