#pragma once

#include <QString>
#include <QWidget>

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "sa/datapkg/DataPackage.h"

class QLineEdit;
class QToolButton;
class QVBoxLayout;

namespace sa::app {

class PackageServer;
class ServerApi;

struct PackageItem {
    std::string uid;
    QString name;
    std::string cot;
};

struct PackageContact {
    QString uid;
    QString callsign;
    QString via;
    bool direct = false;
    QString address;
};

struct DataPackageHooks {
    std::function<QString()> selfUid;
    std::function<QString()> callsign;
    std::function<QString()> lanAddress;
    std::function<void(std::function<void(std::optional<PackageItem>)>)> pickItem;
    std::function<void(std::function<void(std::vector<PackageItem>)>)> lassoItems;
    std::function<void(std::function<void(std::vector<PackageItem>)>)> chooseItems;
    std::function<std::vector<PackageContact>()> contacts;
    std::function<bool(const QString& uid, const std::string& xml)> sendTo;
    std::function<int(const std::vector<std::string>& cot, const QString& from)> importCot;
    std::function<bool(const QString& path)> openFile;
    std::function<void(double lat, double lon)> goTo;
    std::function<void(const QString& line)> notify;
    std::function<void(const QString& title, const QString& text)> alert;
    std::function<void(const QString& line)> log;
    std::function<void(const QString& text)> banner;
    ServerApi* api = nullptr;
};

class DataPackagePane : public QWidget {
    Q_OBJECT

public:
    static constexpr qint64 kMaxBytes = 512LL << 20;
    static constexpr int kMaxLog = 500;

    DataPackagePane(DataPackageHooks hooks, QWidget* parent = nullptr);

    void received(const QByteArray& bytes);
    bool importFile(const QString& path);
    bool importData(const QByteArray& bytes, const QString& from, const QString& name) {
        return importBytes(bytes, from, name, true).has_value();
    }
    QString folder() const { return folder_; }
    int count() const { return static_cast<int>(packages_.size()); }
    void startCreate();
    void refreshServer();

private:
    struct Entry {
        QString path;
        datapkg::Package pkg;
        QString modifiedBy;
        qint64 size = 0;
        bool expanded = true;
    };
    struct Transfer {
        qint64 atMs = 0;
        bool outgoing = false;
        QString name;
        QString peer;
        QString status;
        QString ackUid;
    };

    void load();
    void saveIndex() const;
    void loadLog();
    void saveLog() const;
    void addLog(Transfer t);
    void rebuild();
    QWidget* packageRow(const QString& uid);
    QWidget* contentRow(const QString& uid, const datapkg::Content& content);
    Entry* entry(const QString& uid);
    QString uniquePath(const QString& name, const QString& except) const;
    bool write(Entry& e);
    QString create(const QString& name);
    void addItems(const QString& uid, const std::vector<PackageItem>& items);
    void addFiles(const QString& uid);
    void addMenu(const QString& uid, QToolButton* anchor);
    void sendMenu(const QString& uid, QToolButton* anchor);
    void edit(const QString& uid);
    void remove(const QString& uid);
    void removeContent(const QString& uid, const std::string& zipEntry);
    void openContent(const QString& uid, const datapkg::Content& content);
    void chooseContacts(const QString& uid, bool deleteAfter);
    void sendToContacts(const QString& uid, const std::vector<PackageContact>& to, bool deleteAfter);
    void sendToServer(const QString& uid);
    void downloadFromServer();
    void quicksend(const QString& name);
    std::optional<QString> importBytes(const QByteArray& bytes, const QString& from, const QString& fileName, bool announce);
    void importContents(const Entry& e, const QString& from);
    void showLog();
    void onShare(const datapkg::FileShare& share);
    void onAck(const tak::Event& event);

    DataPackageHooks hooks_;
    PackageServer* server_ = nullptr;
    QString folder_;
    std::map<QString, Entry> packages_;
    std::vector<QString> order_;
    std::vector<Transfer> log_;
    std::set<std::string> seenShares_;
    QWidget* createRow_ = nullptr;
    QLineEdit* createName_ = nullptr;
    QToolButton* download_ = nullptr;
    QVBoxLayout* rows_ = nullptr;
};

}  // namespace sa::app
