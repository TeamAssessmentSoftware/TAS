#pragma once

#include <QString>
#include <QStringList>

class QWidget;

namespace sa::app::hashtags {

QStringList sticky();
void setSticky(const QStringList& tags);
QString withSticky(const QString& remarks);
QStringList parse(const QString& text);
QStringList fromList(const QString& commaSeparated);
void editSticky(QWidget* window);

}  // namespace sa::app::hashtags
