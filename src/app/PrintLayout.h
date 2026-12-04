#pragma once

#include <QString>

#include <functional>

class QWidget;

namespace sa::app {

class GisDocument;
class GisMap;
class GlobeView;

void showPrintDialog(QWidget* parent, GlobeView* globe, GisDocument* document, GisMap* map,
                     const std::function<void(const QString&)>& notify);

bool renderLayout(const QString& path, GlobeView* globe, GisDocument* document, GisMap* map, const QString& title,
                  const QString& notes, const QString& paper, bool landscape, bool legend);

}
