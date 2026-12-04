#pragma once

#include <QProcessEnvironment>
#include <QString>
#include <QStringList>
#include <QUrl>

namespace sa::app {

void noteLaunchEnvironment();

QProcessEnvironment launchEnvironment(const QProcessEnvironment& current, const QString& appDir);

QStringList openerCandidates();

bool openExternal(const QUrl& url);

}  // namespace sa::app
