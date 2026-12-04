#pragma once

#include <QWidget>

class QNetworkAccessManager;
class QVBoxLayout;

namespace sa::app {

class PluginManager;

class PluginsPane : public QWidget {
    Q_OBJECT

public:
    explicit PluginsPane(PluginManager* manager, QWidget* parent = nullptr);

    void getPlugins();
    void installFromDialog();
    void createFromDialog();
    void openFolder();
    void refresh();

private:
    void showLog(const QString& id);

    PluginManager* manager_;
    QVBoxLayout* list_ = nullptr;
    QNetworkAccessManager* net_ = nullptr;
};

}
