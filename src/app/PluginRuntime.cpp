#include "PluginRuntime.h"

#include <QAction>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QIODevice>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QTimer>
#include <QWebSocket>

#include <chrono>
#include <cstring>
#include <utility>

#include "PluginJs.h"
#include "sa/cot/Cot.h"

namespace sa::app {

using namespace pluginjs;

namespace {

qint64 nowMs() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

int interruptHandler(JSRuntime*, void* opaque) { return static_cast<PluginRuntime*>(opaque)->interruptNow() ? 1 : 0; }

void rejectionTracker(JSContext* c, JSValueConst, JSValueConst reason, bool handled, void* opaque) {
    if (!handled) {
        static_cast<PluginRuntime*>(opaque)->addLog(QStringLiteral("error"),
                                                    QStringLiteral("Unhandled promise rejection: %1").arg(describeError(c, reason)));
    }
}

char* normalizeModule(JSContext* c, const char* base, const char* name, void* opaque) {
    auto* self = static_cast<PluginRuntime*>(opaque);
    const QString n = QString::fromUtf8(name);
    if (!n.startsWith(QLatin1String("./")) && !n.startsWith(QLatin1String("../"))) {
        JS_ThrowReferenceError(c, "Plugins can import only their own files, with a path starting ./ or ../ (not \"%s\")", name);
        return nullptr;
    }
    const QString resolved = QDir::cleanPath(QFileInfo(QString::fromUtf8(base)).absolutePath() + QLatin1Char('/') + n);
    const QString root = QDir::cleanPath(QDir(self->dir()).absolutePath());
    if (!resolved.startsWith(root + QLatin1Char('/'))) {
        JS_ThrowReferenceError(c, "\"%s\" is outside the plugin's folder", name);
        return nullptr;
    }
    return js_strdup(c, resolved.toUtf8().constData());
}

JSModuleDef* loadModule(JSContext* c, const char* name, void*) {
    QFile f(QString::fromUtf8(name));
    if (!f.open(QIODevice::ReadOnly)) {
        JS_ThrowReferenceError(c, "Cannot find module \"%s\"", name);
        return nullptr;
    }
    const QByteArray src = f.readAll();
    JSValue fn = JS_Eval(c, src.constData(), static_cast<std::size_t>(src.size()), name, JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
    if (JS_IsException(fn)) {
        return nullptr;
    }
    auto* m = static_cast<JSModuleDef*>(JS_VALUE_GET_PTR(fn));
    JS_FreeValue(c, fn);
    return m;
}

JSValue hostTrampoline(JSContext* c, JSValueConst, int argc, JSValueConst* argv, int, void* opaque);

QByteArray runtimeSource() {
    QFile f(QStringLiteral(":/sdk/plugin-runtime.js"));
    return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
}

}

int PluginBus::on(PluginRuntime* who, const QString& topic, int fn) {
    const int handle = ++nextHandle_;
    listeners_.push_back(Listener{who, topic, fn, handle});
    return handle;
}

void PluginBus::off(PluginRuntime* who, int handle) {
    for (auto it = listeners_.begin(); it != listeners_.end(); ++it) {
        if (it->who == who && it->handle == handle) {
            if (!it->who.isNull()) {
                it->who->release(it->fn);
            }
            listeners_.erase(it);
            return;
        }
    }
}

void PluginBus::emitTopic(PluginRuntime* from, const QString& topic, const QJsonValue& data) {
    QJsonObject meta;
    meta.insert(QStringLiteral("from"), from != nullptr ? QString::fromStdString(from->manifest().id) : QStringLiteral("host"));
    meta.insert(QStringLiteral("topic"), topic);
    const std::vector<Listener> copy = listeners_;
    for (const Listener& l : copy) {
        if (!l.who.isNull() && l.who->running() && l.topic == topic) {
            l.who->dispatch(l.fn, QJsonArray{data, meta}, QStringLiteral("bus %1").arg(topic));
        }
    }
}

bool PluginBus::provide(PluginRuntime* who, const QString& name, int fn, QString* error) {
    const auto it = services_.find(name);
    if (it != services_.end() && !it->second.who.isNull() && it->second.who != who && it->second.who->running()) {
        if (error != nullptr) {
            *error = QStringLiteral("The service \"%1\" is already provided by %2").arg(name, QString::fromStdString(it->second.who->manifest().name));
        }
        return false;
    }
    services_[name] = Service{who, fn};
    return true;
}

bool PluginBus::call(PluginRuntime* caller, const QString& name, const QJsonArray& args, int promise) {
    const auto it = services_.find(name);
    if (it == services_.end() || it->second.who.isNull() || !it->second.who->running()) {
        return false;
    }
    const int request = ++nextRequest_;
    pending_[request] = Pending{caller, promise};
    QPointer<PluginRuntime> provider = it->second.who;
    const int fn = it->second.fn;
    QTimer::singleShot(0, provider, [provider, fn, args, request] {
        if (!provider.isNull() && provider->running()) {
            provider->serve(fn, args, request);
        }
    });
    return true;
}

void PluginBus::reply(int request, bool ok, const QJsonValue& value) {
    const auto it = pending_.find(request);
    if (it == pending_.end()) {
        return;
    }
    const Pending p = it->second;
    pending_.erase(it);
    QPointer<PluginRuntime> caller = p.caller;
    if (!caller.isNull() && caller->running()) {
        QTimer::singleShot(0, caller, [caller, p, ok, value] {
            if (!caller.isNull() && caller->running()) {
                caller->settle(p.promise, ok, value);
            }
        });
    }
}

void PluginBus::forget(PluginRuntime* who) {
    listeners_.erase(std::remove_if(listeners_.begin(), listeners_.end(),
                                    [&](const Listener& l) { return l.who == who || l.who.isNull(); }),
                     listeners_.end());
    for (auto it = services_.begin(); it != services_.end();) {
        it = (it->second.who == who || it->second.who.isNull()) ? services_.erase(it) : std::next(it);
    }
    for (auto it = pending_.begin(); it != pending_.end();) {
        it = (it->second.caller == who || it->second.caller.isNull()) ? pending_.erase(it) : std::next(it);
    }
}

QStringList PluginBus::services() const {
    QStringList out;
    for (const auto& [name, s] : services_) {
        if (!s.who.isNull() && s.who->running()) {
            out << name;
        }
    }
    return out;
}

PluginRuntime::PluginRuntime(plugin::Manifest manifest, QString dir, QString dataDir, PluginHost* host, PluginBus* bus,
                             QObject* parent)
    : QObject(parent), manifest_(std::move(manifest)), dir_(std::move(dir)), dataDir_(std::move(dataDir)), host_(host), bus_(bus) {}

PluginRuntime::~PluginRuntime() {
    depth_ = 0;
    teardown();
}

QNetworkAccessManager* PluginRuntime::network() {
    if (network_ == nullptr) {
        network_ = new QNetworkAccessManager(this);
    }
    return network_;
}

QString PluginRuntime::layerName(const QString& layer) const {
    return QStringLiteral("%1: %2").arg(QString::fromStdString(manifest_.name), layer.isEmpty() ? QStringLiteral("Layer") : layer);
}

QWidget* PluginRuntime::ribbonGroup() {
    if (ribbonGroup_ == nullptr && host_->addRibbonGroup) {
        ribbonGroup_ = host_->addRibbonGroup(QString::fromStdString(manifest_.name));
    }
    return ribbonGroup_;
}

void PluginRuntime::addLog(const QString& level, const QString& text) {
    const QString line = QStringLiteral("%1 %2 %3").arg(QDateTime::currentDateTime().toString(QStringLiteral("HH:mm:ss")), level.toUpper(), text);
    log_.push_back(line);
    while (log_.size() > static_cast<std::size_t>(kLogLines)) {
        log_.pop_front();
    }
    emit logged(line);
    if (level != QLatin1String("info") && host_ != nullptr && host_->log) {
        host_->log(QStringLiteral("Plugin %1: %2").arg(QString::fromStdString(manifest_.name), text));
    }
}

bool PluginRuntime::interruptNow() {
    if (busySinceMs_ > 0 && nowMs() - busySinceMs_ > kCallBudgetMs) {
        interrupted_ = true;
        return true;
    }
    return false;
}

namespace {

JSValue hostTrampoline(JSContext* c, JSValueConst, int argc, JSValueConst* argv, int, void* opaque) {
    auto* self = static_cast<PluginRuntime*>(opaque);
    const QString op = argc > 0 ? qstr(c, argv[0]) : QString();
    const QByteArray json = argc > 1 ? qstr(c, argv[1]).toUtf8() : QByteArrayLiteral("null");
    return jstr(c, self->bridge(op, json));
}

void reportException(PluginRuntime* self, JSContext* c, const QString& what) {
    JSValue e = JS_GetException(c);
    const QString text = describeError(c, e);
    JS_FreeValue(c, e);
    self->addLog(QStringLiteral("error"), QStringLiteral("%1: %2").arg(what.isEmpty() ? QStringLiteral("Error") : what, text));
}

}

QByteArray PluginRuntime::bridge(const QString& op, const QByteArray& json) {
    QString error;
    const QJsonValue result = running_ ? hostCall(op, parseJson(json), &error) : QJsonValue();
    QJsonArray envelope;
    if (!running_) {
        envelope = QJsonArray{false, QStringLiteral("the plugin has stopped")};
    } else if (!error.isEmpty()) {
        envelope = QJsonArray{false, error};
    } else {
        envelope = QJsonArray{true, result};
    }
    return QJsonDocument(envelope).toJson(QJsonDocument::Compact);
}

QJsonValue PluginRuntime::hostCall(const QString& op, const QJsonValue& args, QString* error) {
    const auto it = ops_.find(op);
    if (it == ops_.end()) {
        *error = QStringLiteral("%1 is not part of plugin API level %2").arg(op).arg(plugin::kApiLevel);
        return {};
    }
    return it->second(args.toObject(), error);
}

void PluginRuntime::drainJobs(const QString& what) {
    JSContext* jobCtx = nullptr;
    while (running_ && js_ && !interrupted_ && JS_IsJobPending(js_->rt)) {
        if (JS_ExecutePendingJob(js_->rt, &jobCtx) < 0) {
            if (interrupted_) {
                JS_FreeValue(jobCtx, JS_GetException(jobCtx));
                break;
            }
            reportException(this, jobCtx, what);
        }
    }
}

void PluginRuntime::finishCall() {
    if (interrupted_) {
        interrupted_ = false;
        fail(QStringLiteral("Stopped: a call ran for more than %1 seconds without letting the map draw. Use setTimeout, "
                            "promises or async functions to split long work.")
                 .arg(kCallBudgetMs / 1000));
        return;
    }
    if (pendingTeardown_) {
        pendingTeardown_ = false;
        teardown();
        emit stateChanged();
    }
}

void PluginRuntime::Js::call(PluginRuntime& self, const char* name, std::vector<JSValue> argv, const QString& what) {
    if (!self.js_) {
        return;
    }
    JSContext* c = self.js_->ctx;
    if (!self.running_) {
        for (JSValue& v : argv) {
            JS_FreeValue(c, v);
        }
        return;
    }
    JSValue global = JS_GetGlobalObject(c);
    JSValue fn = JS_GetPropertyStr(c, global, name);
    JS_FreeValue(c, global);
    if (!JS_IsFunction(c, fn)) {
        JS_FreeValue(c, fn);
        for (JSValue& v : argv) {
            JS_FreeValue(c, v);
        }
        return;
    }
    if (self.depth_++ == 0) {
        self.busySinceMs_ = nowMs();
    }
    JSValue r = JS_Call(c, fn, JS_UNDEFINED, static_cast<int>(argv.size()), argv.data());
    JS_FreeValue(c, fn);
    for (JSValue& v : argv) {
        JS_FreeValue(c, v);
    }
    if (JS_IsException(r)) {
        if (self.interrupted_) {
            JS_FreeValue(c, JS_GetException(c));
        } else {
            reportException(&self, c, what);
        }
    }
    JS_FreeValue(c, r);
    if (self.depth_ == 1) {
        self.drainJobs(what);
    }
    if (--self.depth_ == 0) {
        self.busySinceMs_ = 0;
        self.finishCall();
    }
}

void PluginRuntime::dispatch(int fn, const QJsonArray& args, const QString& what) {
    if (!running_ || !js_ || fn <= 0) {
        return;
    }
    JSContext* c = js_->ctx;
    Js::call(*this, "__hostDispatch", {JS_NewInt32(c, fn), jstr(c, QJsonDocument(args).toJson(QJsonDocument::Compact))}, what);
}

void PluginRuntime::settle(int promise, bool ok, const QJsonValue& value) {
    if (!running_ || !js_ || promise <= 0) {
        return;
    }
    JSContext* c = js_->ctx;
    Js::call(*this, "__hostSettle", {JS_NewInt32(c, promise), JS_NewBool(c, ok), jstr(c, jsonText(value))}, QStringLiteral("promise"));
}

void PluginRuntime::release(int fn) {
    if (!running_ || !js_ || fn <= 0) {
        return;
    }
    JSContext* c = js_->ctx;
    Js::call(*this, "__hostRelease", {JS_NewInt32(c, fn)}, QStringLiteral("release"));
}

void PluginRuntime::serve(int fn, const QJsonArray& args, int request) {
    if (!running_ || !js_) {
        return;
    }
    JSContext* c = js_->ctx;
    Js::call(*this, "__hostServe",
               {JS_NewInt32(c, fn), jstr(c, QJsonDocument(args).toJson(QJsonDocument::Compact)), JS_NewInt32(c, request)},
               QStringLiteral("service"));
}

bool PluginRuntime::start() {
    if (running_) {
        return true;
    }
    error_.clear();
    interrupted_ = false;
    QDir().mkpath(dataDir_);
    const QByteArray runtime = runtimeSource();
    if (runtime.isEmpty()) {
        error_ = QStringLiteral("The plugin runtime is missing from this installation.");
        addLog(QStringLiteral("error"), error_);
        emit stateChanged();
        return false;
    }
    js_ = std::make_unique<Js>();
    js_->rt = JS_NewRuntime();
    JS_SetMemoryLimit(js_->rt, kMemoryLimit);
    JS_SetMaxStackSize(js_->rt, kStackLimit);
    JS_SetInterruptHandler(js_->rt, interruptHandler, this);
    JS_SetModuleLoaderFunc(js_->rt, normalizeModule, loadModule, this);
    JS_SetHostPromiseRejectionTracker(js_->rt, rejectionTracker, this);
    js_->ctx = JS_NewContext(js_->rt);
    JS_SetContextOpaque(js_->ctx, this);
    running_ = true;
    installOps();
    JSContext* c = js_->ctx;

    QString loadError;
    ++depth_;
    busySinceMs_ = nowMs();
    JSValue boot = JS_Eval(c, runtime.constData(), static_cast<std::size_t>(runtime.size()), "plugin-runtime.js", JS_EVAL_TYPE_GLOBAL);
    if (JS_IsException(boot)) {
        JSValue e = JS_GetException(c);
        loadError = QStringLiteral("runtime: %1").arg(describeError(c, e));
        JS_FreeValue(c, e);
    } else {
        JSValue host = JS_NewCClosure(c, hostTrampoline, "__hostHost", nullptr, 2, 0, this);
        JSValue global = JS_GetGlobalObject(c);
        JSValue argv[2] = {host, global};
        JSValue r = JS_Call(c, boot, JS_UNDEFINED, 2, argv);
        if (JS_IsException(r)) {
            JSValue e = JS_GetException(c);
            loadError = QStringLiteral("runtime: %1").arg(describeError(c, e));
            JS_FreeValue(c, e);
        } else {
            js_->api = JS_GetPropertyStr(c, global, "app");
        }
        JS_FreeValue(c, r);
        JS_FreeValue(c, host);
        JS_FreeValue(c, global);
    }
    JS_FreeValue(c, boot);

    if (loadError.isEmpty()) {
        const QString main = QDir::cleanPath(QDir(dir_).absoluteFilePath(QString::fromStdString(manifest_.main)));
        QFile f(main);
        if (!f.open(QIODevice::ReadOnly)) {
            loadError = QStringLiteral("the main file %1 is missing").arg(QString::fromStdString(manifest_.main));
        } else {
            const QByteArray src = f.readAll();
            const QByteArray mainName = main.toUtf8();
            JSValue fn = JS_Eval(c, src.constData(), static_cast<std::size_t>(src.size()), mainName.constData(),
                                 JS_EVAL_TYPE_MODULE | JS_EVAL_FLAG_COMPILE_ONLY);
            if (JS_IsException(fn)) {
                JSValue e = JS_GetException(c);
                loadError = describeError(c, e);
                JS_FreeValue(c, e);
            } else {
                auto* m = static_cast<JSModuleDef*>(JS_VALUE_GET_PTR(fn));
                JSValue result = JS_EvalFunction(c, fn);
                drainJobs(QStringLiteral("Loading"));
                if (JS_IsException(result)) {
                    JSValue e = JS_GetException(c);
                    loadError = describeError(c, e);
                    JS_FreeValue(c, e);
                } else if (JS_PromiseState(c, result) == JS_PROMISE_REJECTED) {
                    JSValue e = JS_PromiseResult(c, result);
                    loadError = describeError(c, e);
                    JS_FreeValue(c, e);
                }
                JS_FreeValue(c, result);
                if (loadError.isEmpty() && !interrupted_) {
                    js_->module = JS_GetModuleNamespace(c, m);
                }
            }
        }
    }
    --depth_;
    busySinceMs_ = 0;
    if (interrupted_) {
        interrupted_ = false;
        fail(QStringLiteral("Stopped: loading took more than %1 seconds.").arg(kCallBudgetMs / 1000));
        return false;
    }
    if (!loadError.isEmpty()) {
        fail(QStringLiteral("The plugin did not load: %1").arg(loadError));
        return false;
    }
    JSValue activate = JS_GetPropertyStr(c, js_->module, "activate");
    QString activateError;
    if (JS_IsFunction(c, activate)) {
        ++depth_;
        busySinceMs_ = nowMs();
        JSValue argv[1] = {JS_DupValue(c, js_->api)};
        JSValue r = JS_Call(c, activate, JS_UNDEFINED, 1, argv);
        JS_FreeValue(c, argv[0]);
        if (JS_IsException(r)) {
            JSValue e = JS_GetException(c);
            activateError = describeError(c, e);
            JS_FreeValue(c, e);
        }
        drainJobs(QStringLiteral("activate()"));
        if (activateError.isEmpty() && JS_IsPromise(r) && JS_PromiseState(c, r) == JS_PROMISE_REJECTED) {
            JSValue e = JS_PromiseResult(c, r);
            activateError = describeError(c, e);
            JS_FreeValue(c, e);
        }
        JS_FreeValue(c, r);
        --depth_;
        busySinceMs_ = 0;
    }
    JS_FreeValue(c, activate);
    if (interrupted_) {
        interrupted_ = false;
        fail(QStringLiteral("Stopped: activate() ran for more than %1 seconds.").arg(kCallBudgetMs / 1000));
        return false;
    }
    if (!activateError.isEmpty()) {
        fail(QStringLiteral("activate() failed: %1").arg(activateError));
        return false;
    }
    if (!running_) {
        return false;
    }
    addLog(QStringLiteral("info"), QStringLiteral("Started %1 %2").arg(QString::fromStdString(manifest_.name), QString::fromStdString(manifest_.version)));
    emit stateChanged();
    return true;
}

void PluginRuntime::fail(const QString& why) {
    error_ = why;
    addLog(QStringLiteral("error"), why);
    teardown();
    emit stateChanged();
}

void PluginRuntime::stop() {
    if (!running_ || stopping_) {
        return;
    }
    stopping_ = true;
    if (js_ && !JS_IsUndefined(js_->module)) {
        JSContext* c = js_->ctx;
        JSValue deactivate = JS_GetPropertyStr(c, js_->module, "deactivate");
        if (JS_IsFunction(c, deactivate)) {
            if (depth_++ == 0) {
                busySinceMs_ = nowMs();
            }
            JSValue r = JS_Call(c, deactivate, JS_UNDEFINED, 0, nullptr);
            if (JS_IsException(r) && !interrupted_) {
                reportException(this, c, QStringLiteral("deactivate()"));
            }
            JS_FreeValue(c, r);
            if (depth_ == 1) {
                drainJobs(QStringLiteral("deactivate()"));
            }
            --depth_;
            busySinceMs_ = 0;
            interrupted_ = false;
        }
        JS_FreeValue(c, deactivate);
    }
    stopping_ = false;
    teardown();
    emit stateChanged();
}

void PluginRuntime::teardown() {
    if (!js_ && !running_) {
        return;
    }
    if (depth_ > 0) {
        running_ = false;
        pendingTeardown_ = true;
        return;
    }
    running_ = false;
    for (auto& [id, t] : timers_) {
        t->stop();
        t->deleteLater();
    }
    timers_.clear();
    for (auto& [id, socket] : sockets_) {
        if (!socket.isNull()) {
            socket->disconnect(this);
            socket->abort();
            socket->deleteLater();
        }
    }
    sockets_.clear();
    for (auto& [id, io] : devices_) {
        if (!io.isNull()) {
            io->disconnect(this);
            io->close();
            io->deleteLater();
        }
    }
    devices_.clear();
    outgoingListeners_.clear();
    if (host_->setLink) {
        for (const QString& name : std::as_const(links_)) {
            host_->setLink(QString::fromStdString(manifest_.id) + QLatin1Char('/') + name, name, false, QString());
        }
    }
    links_.clear();
    if (bus_ != nullptr) {
        bus_->forget(this);
    }
    cotListeners_.clear();
    mapListeners_.clear();
    itemListeners_.clear();
    positionListeners_.clear();
    busHandles_.clear();
    const bool hadMenus = !menus_.empty();
    menus_.clear();
    menuFns_.clear();
    if (network_ != nullptr) {
        for (QNetworkReply* r : network_->findChildren<QNetworkReply*>()) {
            r->disconnect(this);
            r->abort();
        }
    }
    if (host_ != nullptr) {
        for (const QString& layer : layers_) {
            if (host_->removeLayer) {
                host_->removeLayer(layer);
            }
        }
        for (auto& [id, pane] : panes_) {
            if (pane->hostWidget() != nullptr && host_->releasePane) {
                host_->releasePane(pane->hostWidget());
            }
            pane->deleteLater();
        }
        if (ribbonGroup_ != nullptr && host_->removeRibbonGroup) {
            host_->removeRibbonGroup(ribbonGroup_);
        }
    }
    layers_.clear();
    panes_.clear();
    buttons_.clear();
    ribbonGroup_ = nullptr;
    ops_.clear();
    if (js_) {
        JSContext* c = js_->ctx;
        JS_FreeValue(c, js_->module);
        JS_FreeValue(c, js_->api);
        js_->module = JS_UNDEFINED;
        js_->api = JS_UNDEFINED;
        JS_FreeContext(c);
        JS_FreeRuntime(js_->rt);
        js_.reset();
    }
    if (hadMenus) {
        emit menusChanged();
    }
    emit listenersChanged();
}

void PluginRuntime::deliverCot(const QByteArray& xml, const QString& via) {
    if (!running_ || cotListeners_.empty() || !allows(plugin::Permission::Cot)) {
        return;
    }
    QJsonObject msg;
    msg.insert(QStringLiteral("xml"), QString::fromUtf8(xml));
    msg.insert(QStringLiteral("via"), via);
    msg.insert(QStringLiteral("kind"), QStringLiteral("other"));
    const std::string_view view(xml.constData(), static_cast<std::size_t>(xml.size()));
    if (const auto event = cot::decodeFrame(view, QDateTime::currentMSecsSinceEpoch())) {
        if (const auto* d = std::get_if<cot::Detection>(&*event); d != nullptr && d->hasPosition) {
            msg.insert(QStringLiteral("kind"), QStringLiteral("item"));
            msg.insert(QStringLiteral("uid"), QString::fromStdString(d->uid));
            msg.insert(QStringLiteral("type"), QString::fromStdString(d->cotType));
            msg.insert(QStringLiteral("callsign"), QString::fromStdString(d->callsign));
            msg.insert(QStringLiteral("lat"), d->lat);
            msg.insert(QStringLiteral("lon"), d->lon);
            msg.insert(QStringLiteral("hae"), d->hae);
            msg.insert(QStringLiteral("how"), QString::fromStdString(d->how));
            msg.insert(QStringLiteral("remarks"), QString::fromStdString(d->remarks));
            msg.insert(QStringLiteral("stale"), QString::fromStdString(d->stale));
            if (d->courseDeg) {
                msg.insert(QStringLiteral("course"), *d->courseDeg);
            }
        } else if (const auto* ch = std::get_if<cot::Chat>(&*event)) {
            msg.insert(QStringLiteral("kind"), QStringLiteral("chat"));
            msg.insert(QStringLiteral("uid"), QString::fromStdString(ch->uid));
            msg.insert(QStringLiteral("from"), QString::fromStdString(ch->from));
            msg.insert(QStringLiteral("room"), QString::fromStdString(ch->room));
            msg.insert(QStringLiteral("text"), QString::fromStdString(ch->text));
        } else if (const auto* del = std::get_if<cot::Delete>(&*event)) {
            msg.insert(QStringLiteral("kind"), QStringLiteral("delete"));
            msg.insert(QStringLiteral("uid"), QString::fromStdString(del->uid));
        }
    }
    const auto listeners = cotListeners_;
    for (const auto& [handle, fn] : listeners) {
        dispatch(fn, QJsonArray{msg}, QStringLiteral("cot.on"));
    }
}

void PluginRuntime::deliverOutgoing(const QJsonObject& traffic) {
    if (!running_ || outgoingListeners_.empty() || !allows(plugin::Permission::Cot)) {
        return;
    }
    const auto listeners = outgoingListeners_;
    for (const auto& [handle, fn] : listeners) {
        dispatch(fn, QJsonArray{traffic}, QStringLiteral("cot.outgoing"));
    }
}

bool PluginRuntime::wantsMapEvent(const QString& event) const {
    for (const auto& [handle, entry] : mapListeners_) {
        if (entry.first == event) {
            return true;
        }
    }
    return false;
}

void PluginRuntime::deliverMapEvent(const QString& event, const QJsonObject& payload) {
    if (!running_) {
        return;
    }
    const auto listeners = mapListeners_;
    for (const auto& [handle, entry] : listeners) {
        if (entry.first == event) {
            dispatch(entry.second, QJsonArray{payload}, QStringLiteral("map.on %1").arg(event));
        }
    }
}

void PluginRuntime::deliverItemsChange(const QJsonObject& change) {
    if (!running_ || !allows(plugin::Permission::Items)) {
        return;
    }
    const auto listeners = itemListeners_;
    for (const auto& [handle, fn] : listeners) {
        dispatch(fn, QJsonArray{change}, QStringLiteral("items.on"));
    }
}

void PluginRuntime::deliverPosition(const QJsonObject& position) {
    if (!running_ || !allows(plugin::Permission::Location)) {
        return;
    }
    const auto listeners = positionListeners_;
    for (const auto& [handle, fn] : listeners) {
        dispatch(fn, QJsonArray{position}, QStringLiteral("location.watch"));
    }
}

void PluginRuntime::selectMenu(int handle, double lat, double lon) {
    const auto it = menuFns_.find(handle);
    if (it == menuFns_.end()) {
        return;
    }
    QJsonObject at;
    at.insert(QStringLiteral("lat"), lat);
    at.insert(QStringLiteral("lon"), lon);
    dispatch(it->second, QJsonArray{at}, QStringLiteral("menu onSelect"));
}

}
