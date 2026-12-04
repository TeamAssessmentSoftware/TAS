#pragma once

#include <QWidget>

#include <functional>
#include <map>
#include <optional>

#include "GisTools.h"

class QFormLayout;
class QLabel;
class QLineEdit;
class QPushButton;
class QStackedWidget;
class QTreeWidget;
class QPlainTextEdit;

namespace sa::app {

class GisDocument;

class GeoprocessingPane : public QWidget {
    Q_OBJECT

public:
    GeoprocessingPane(GisDocument* document, QWidget* parent = nullptr);

    void openTool(const QString& id);
    void showList();
    void runNow() { run(); }
    bool busy() const { return running_; }

    std::function<std::optional<gis::Bounds>()> viewBounds;
    std::function<void(const QString& prompt, std::function<void(const gis::Coord&)>)> pickPoint;
    std::function<void(const ToolSpec& tool, ToolOutput output)> onDone;
    const map::MapFacade* engine = nullptr;
    bool metric = false;

private:
    void fillList(const QString& filter);
    void buildForm(const ToolSpec& tool);
    void refreshLayers();
    void refreshFields(const QString& layerKey);
    void run();

    GisDocument* document_;
    QStackedWidget* stack_ = nullptr;
    QLineEdit* search_ = nullptr;
    QTreeWidget* list_ = nullptr;
    QLabel* title_ = nullptr;
    QLabel* description_ = nullptr;
    QWidget* formHost_ = nullptr;
    QFormLayout* form_ = nullptr;
    QPushButton* run_ = nullptr;
    QLabel* status_ = nullptr;
    QPlainTextEdit* report_ = nullptr;
    const ToolSpec* tool_ = nullptr;
    std::map<QString, QWidget*> editors_;
    bool running_ = false;
};

}
