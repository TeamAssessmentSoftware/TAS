#pragma once

#include <QStringList>
#include <QTimer>
#include <QWidget>

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "DataPackagePane.h"
#include "LiveLayers.h"
#include "ServerApi.h"

class QLabel;
class QLineEdit;
class QStackedWidget;
class QToolButton;
class QVBoxLayout;

namespace sa::app {

struct DataSyncHooks {
    std::function<QString()> selfUid;
    std::function<QString()> callsign;
    std::function<QString()> serverHost;
    std::function<void(std::function<void(std::optional<PackageItem>)>)> pickItem;
    std::function<std::vector<std::pair<std::string, std::string>>()> myItems;
    std::function<bool(const std::string& xml)> shareCot;
    std::function<bool()> streaming;
    std::function<bool(const std::string& uid)> isLocal;
    std::function<void(const std::vector<LivePoint>&, const std::vector<LiveLine>&)> showItems;
    std::function<void(double lat, double lon)> goTo;
    std::function<void(const QString& line)> notify;
    std::function<void(const QString& line)> log;
    std::function<void(const QString& text)> banner;
    std::function<bool(const QByteArray& zip, const QString& from, const QString& name)> importPackage;
};

class DataSyncPane : public QWidget {
    Q_OBJECT

public:
    static constexpr int kRefreshMs = 30000;
    static constexpr const char* kLayerName = "Data Sync";

    DataSyncPane(DataSyncHooks hooks, ServerApi* api, QWidget* parent = nullptr);

    void received(const QByteArray& bytes);
    void newFeed();
    void refresh();
    void applyServer();

signals:
    void serverChanged();

private:
    struct FeedItem {
        std::string uid;
        QString name;
        QString type;
        double lat = 0.0;
        double lon = 0.0;
    };

    void showList();
    void showFeed(const QString& name);
    void rebuildList();
    void rebuildFeed();
    void subscribe(const QString& name, bool on);
    void removeFeed(const QString& name);
    void addItem(const QString& name);
    void addFiles(const QString& name);
    void loadItems();
    void showAll();
    void autoPublish();
    void setStatus(const QString& text);
    bool subscribed(const QString& name) const { return subscribed_.count(name) != 0; }

    DataSyncHooks hooks_;
    ServerApi* api_ = nullptr;
    QLineEdit* address_ = nullptr;
    QLineEdit* user_ = nullptr;
    QLineEdit* password_ = nullptr;
    QLabel* status_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    QVBoxLayout* listRows_ = nullptr;
    QWidget* feedPage_ = nullptr;
    QVBoxLayout* feedRows_ = nullptr;
    QList<Mission> missions_;
    std::set<QString> subscribed_;
    std::map<QString, std::vector<FeedItem>> items_;
    std::map<QString, std::pair<std::vector<LivePoint>, std::vector<LiveLine>>> shown_;
    QString open_;
    QTimer timer_;
    QTimer soon_;
    std::map<std::string, std::size_t> published_;
    bool loading_ = false;
};

}  // namespace sa::app
