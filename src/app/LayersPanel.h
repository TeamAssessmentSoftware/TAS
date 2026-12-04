// The Contents pane

#pragma once

#include <QString>
#include <QWidget>

#include <functional>
#include <map>

class QAction;
class QLabel;
class QMenu;
class QVBoxLayout;

namespace sa::app {

class LayersPanel : public QWidget {
    Q_OBJECT

public:
    explicit LayersPanel(QWidget* parent = nullptr);

    // A group's heading, with `add` behind a button at its right when given.
    void addGroup(const QString& title, QAction* add = nullptr);
    void addWidget(QWidget* w) { add(w); }
    // A layer's row.
    void addLayer(const QString& label, QAction* action, const QString& tooltip = QString(),
                  const QString& icon = QString());
    // An opacity slider under the row just added, shown while `action` is on.
    void addOpacity(QAction* action, int percent, const std::function<void(int)>& changed);

    // The basemap in use, as a row that opens `basemaps`.
    void addBasemapPicker(QMenu* basemaps);
    void setBasemap(const QString& label, const QString& detail);
    // The elevation the scene stands on.
    void addElevationSource(const QString& label, const QString& detail);

    // An archive's row
    void addArchive(const QString& path, const QString& basemapId, const QString& label, const QString& detail);
    void removeArchive(const QString& path);
    void addTilesetList();
    void addTileset(const QString& uri, const QString& label);

signals:
    void basemapChosen(const QString& id);
    // An archive row's remove button.
    void archiveRemoveRequested(const QString& path);

private:
    void add(QWidget* w);

    QVBoxLayout* column_ = nullptr;
    QLabel* basemapName_ = nullptr;
    QLabel* basemapDetail_ = nullptr;
    QVBoxLayout* mapArchives_ = nullptr;
    QVBoxLayout* terrainArchives_ = nullptr;
    QVBoxLayout* tilesets_ = nullptr;
    std::map<QString, QWidget*> archives_;  // by path
};

}  // namespace sa::app
