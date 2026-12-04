// The Viewshed pane

#pragma once

#include <QString>
#include <QWidget>

#include "GlobeView.h"

class QAction;
class QCheckBox;
class QComboBox;
class QLabel;

namespace sa::app {

class ViewshedPane : public QWidget {
    Q_OBJECT

public:
    // `pick` arms the tool and `clear` takes the viewshed off the map.
    ViewshedPane(QAction* pick, QAction* clear, QWidget* parent = nullptr);

    // The parameters to show, without saying they changed.
    void setSettings(const GlobeView::ViewshedSettings& settings);
    // What the viewshed on the map shows.
    void setSummary(const QString& text);

signals:
    void settingsChanged(const sa::app::GlobeView::ViewshedSettings& settings);

private:
    void emitSettings();

    QComboBox* radius_ = nullptr;
    QComboBox* eye_ = nullptr;
    QComboBox* target_ = nullptr;
    QCheckBox* radio_ = nullptr;
    QLabel* summary_ = nullptr;
    bool quiet_ = false;
};

}  // namespace sa::app
