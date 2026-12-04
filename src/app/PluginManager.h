#pragma once

#include <QFileSystemWatcher>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "PluginHost.h"
#include "PluginRuntime.h"
#include "sa/plugin/Manifest.h"

namespace sa::app {

class PluginManager : public QObject {
    Q_OBJECT

public:
    enum class State { Off, Running, NeedsApproval, Error, Invalid };

    struct Entry {
        QString dir;
        std::optional<plugin::Manifest> manifest;
        QStringList errors;
        QStringList warnings;
        PluginRuntime* runtime = nullptr;
    };

    static constexpr int kReloadDelayMs = 400;
    static constexpr int kPositionPollMs = 1000;

    explicit PluginManager(PluginHost host, QObject* parent = nullptr);
    ~PluginManager() override;

    void setPluginsDir(const QString& dir);
    void setInteractive(bool on) { interactive_ = on; }
    void allowForThisRun(const QString& id) { allowedThisRun_.insert(id); }
    QString pluginsDir() const { return pluginsDir_; }
    QString dataRoot() const;

    void loadAll();
    void rescan();
    void stopAll();

    bool install(const QString& path, QString* error = nullptr);
    bool remove(const QString& id);
    bool setEnabled(const QString& id, bool on);
    bool reload(const QString& id);
    QString createPlugin(const QString& name, QString* error = nullptr);

    const std::vector<Entry>& entries() const { return entries_; }
    const Entry* find(const QString& id) const;
    State state(const Entry& e) const;
    QString stateText(const Entry& e) const;
    bool enabled(const QString& id) const;
    bool consented(const plugin::Manifest& m) const;
    void grant(const plugin::Manifest& m);

    void deliverCot(const QByteArray& xml, const QString& via);
    void deliverOutgoing(const QJsonObject& traffic);
    void deliverMapEvent(const QString& event, const QJsonObject& payload);
    bool wantsMapEvent(const QString& event) const;
    void itemsChanged();
    void pollPosition();
    std::vector<PluginMenuEntry> menuEntries() const;
    void publish(const QString& topic, const QVariant& data);
    PluginHost* host() { return &host_; }

    static bool extractZip(const QString& zip, const QString& dest, QString* error);

signals:
    void changed();
    void logged(const QString& id, const QString& line);
    void listenersChanged();

private:
    Entry* findMutable(const QString& id);
    Entry readEntry(const QString& dir) const;
    bool start(Entry& e, bool ask);
    void stop(Entry& e);
    bool askConsent(const plugin::Manifest& m);
    void watch();
    void scheduleReload(const QString& path);
    void refreshWatchers();
    std::map<std::string, std::string> itemSnapshot() const;

    PluginHost host_;
    PluginBus bus_;
    QString pluginsDir_;
    bool interactive_ = true;
    QSet<QString> allowedThisRun_;
    std::vector<Entry> entries_;
    QFileSystemWatcher watcher_;
    QTimer reloadTimer_;
    QSet<QString> pendingReload_;
    bool pendingRescan_ = false;
    std::optional<std::map<std::string, std::string>> items_;
    QTimer positionTimer_;
    std::optional<PluginPosition> lastPosition_;
    int positionWatchers_ = 0;
};

}
