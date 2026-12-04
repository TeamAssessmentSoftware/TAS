#pragma once

#include <QByteArray>
#include <QIcon>
#include <QJsonArray>
#include <QJsonObject>
#include <QJsonValue>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>

#include <deque>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <vector>

#include "PluginHost.h"
#include "sa/plugin/Manifest.h"

class QAction;
class QNetworkAccessManager;
class QTimer;
class QIODevice;
class QWebSocket;

namespace sa::app {

class PluginRuntime;
class PluginPane;

class PluginBus {
public:
    int on(PluginRuntime* who, const QString& topic, int fn);
    void off(PluginRuntime* who, int handle);
    void emitTopic(PluginRuntime* from, const QString& topic, const QJsonValue& data);
    bool provide(PluginRuntime* who, const QString& name, int fn, QString* error);
    bool call(PluginRuntime* caller, const QString& name, const QJsonArray& args, int promise);
    void reply(int request, bool ok, const QJsonValue& value);
    void forget(PluginRuntime* who);
    QStringList services() const;

private:
    struct Listener {
        QPointer<PluginRuntime> who;
        QString topic;
        int fn = 0;
        int handle = 0;
    };
    struct Service {
        QPointer<PluginRuntime> who;
        int fn = 0;
    };
    struct Pending {
        QPointer<PluginRuntime> caller;
        int promise = 0;
    };
    std::vector<Listener> listeners_;
    std::map<QString, Service> services_;
    std::map<int, Pending> pending_;
    int nextRequest_ = 0;
    int nextHandle_ = 0;
};

struct PluginMenuEntry {
    QPointer<PluginRuntime> runtime;
    int handle = 0;
    QString label;
    QIcon icon;
};

class PluginRuntime : public QObject {
    Q_OBJECT

public:
    static constexpr int kCallBudgetMs = 5000;
    static constexpr int kLogLines = 300;
    static constexpr std::size_t kMemoryLimit = 256u * 1024u * 1024u;
    static constexpr std::size_t kStackLimit = 1024u * 1024u;

    PluginRuntime(plugin::Manifest manifest, QString dir, QString dataDir, PluginHost* host, PluginBus* bus,
                  QObject* parent = nullptr);
    ~PluginRuntime() override;

    bool start();
    void stop();
    bool running() const { return running_; }
    const plugin::Manifest& manifest() const { return manifest_; }
    QString dir() const { return dir_; }
    QString dataDir() const { return dataDir_; }
    QString lastError() const { return error_; }
    const std::deque<QString>& logLines() const { return log_; }
    bool allows(plugin::Permission p) const { return manifest_.permissions.count(p) != 0; }
    PluginHost* host() const { return host_; }
    PluginBus* bus() const { return bus_; }

    void dispatch(int fn, const QJsonArray& args, const QString& what);
    void settle(int promise, bool ok, const QJsonValue& value);
    void release(int fn);
    void serve(int fn, const QJsonArray& args, int request);

    void deliverCot(const QByteArray& xml, const QString& via);
    void deliverOutgoing(const QJsonObject& traffic);
    bool wantsOutgoing() const { return !outgoingListeners_.empty(); }
    void deliverMapEvent(const QString& event, const QJsonObject& payload);
    void deliverItemsChange(const QJsonObject& change);
    void deliverPosition(const QJsonObject& position);
    bool wantsMapEvent(const QString& event) const;
    bool wantsItems() const { return !itemListeners_.empty(); }
    bool wantsPosition() const { return !positionListeners_.empty(); }
    const std::map<int, PluginMenuEntry>& menuEntries() const { return menus_; }
    void selectMenu(int handle, double lat, double lon);

    void addLog(const QString& level, const QString& text);
    void fail(const QString& why);
    QString layerName(const QString& layer) const;

    bool interruptNow();
    QByteArray bridge(const QString& op, const QByteArray& json);

signals:
    void logged(const QString& line);
    void stateChanged();
    void menusChanged();
    void listenersChanged();

private:
    struct Js;
    friend struct Js;

    QJsonValue hostCall(const QString& op, const QJsonValue& args, QString* error);
    void teardown();
    void finishCall();
    void drainJobs(const QString& what);
    void installOps();
    void closeDevice(int id);
    QWidget* ribbonGroup();
    QNetworkAccessManager* network();

    using Op = std::function<QJsonValue(const QJsonObject& args, QString* error)>;

    plugin::Manifest manifest_;
    QString dir_;
    QString dataDir_;
    PluginHost* host_ = nullptr;
    PluginBus* bus_ = nullptr;
    std::unique_ptr<Js> js_;
    std::map<QString, Op> ops_;
    QNetworkAccessManager* network_ = nullptr;
    bool running_ = false;
    bool stopping_ = false;
    bool pendingTeardown_ = false;
    bool interrupted_ = false;
    int depth_ = 0;
    qint64 busySinceMs_ = 0;
    QString error_;
    std::deque<QString> log_;
    QSet<QString> layers_;
    QWidget* ribbonGroup_ = nullptr;
    std::map<int, QPointer<QAction>> buttons_;
    std::map<int, PluginPane*> panes_;
    std::map<int, QTimer*> timers_;
    std::map<int, int> cotListeners_;
    std::map<int, std::pair<QString, int>> mapListeners_;
    std::map<int, int> itemListeners_;
    std::map<int, int> positionListeners_;
    std::map<int, PluginMenuEntry> menus_;
    std::map<int, int> menuFns_;
    std::map<int, QPointer<QWebSocket>> sockets_;
    std::map<int, QPointer<QIODevice>> devices_;
    std::map<int, int> outgoingListeners_;
    QSet<QString> links_;
    std::map<int, int> busHandles_;
    int nextId_ = 0;
};

}
