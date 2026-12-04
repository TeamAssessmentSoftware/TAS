#include <catch2/catch_test_macros.hpp>
#include "Product.h"
#include "sa/plugin/Manifest.h"

#include <QAction>
#include <QApplication>
#include <QBuffer>
#include <QImage>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QHostAddress>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QPushButton>
#include <QSettings>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QVBoxLayout>
#include <QWebSocket>
#include <QWebSocketServer>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <tuple>
#include <vector>

#include <nlohmann/json.hpp>

#include "PluginManager.h"

using sa::app::LivePoint;
using sa::app::PluginHost;
using sa::app::PluginManager;

namespace {

QApplication& app() {
    static int argc = 1;
    static char name[] = "plugin_test";
    static char* argv[] = {name, nullptr};
    static QApplication* a = new QApplication(argc, argv);
    QCoreApplication::setOrganizationName(QStringLiteral("sa-test"));
    QCoreApplication::setApplicationName(QStringLiteral("plugin-test"));
    return *a;
}

bool waitUntil(const std::function<bool()>& done, int ms = 8000) {
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

void write(const QString& path, const QString& text) {
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    REQUIRE(f.open(QIODevice::WriteOnly | QIODevice::Truncate));
    f.write(text.toUtf8());
}

void plugin(const QString& root, const QString& folder, const QString& manifest, const QString& main) {
    write(QDir(root).filePath(folder + QStringLiteral("/plugin.json")), manifest);
    write(QDir(root).filePath(folder + QStringLiteral("/main.js")), main);
}

QString stored(const char* id, const char* key) {
    QSettings s;
    return s.value(QStringLiteral("pluginData/%1/%2").arg(QString::fromLatin1(id), QString::fromLatin1(key))).toString();
}

struct Stub {
    std::vector<QString> groups;
    std::vector<QAction*> actions;
    std::vector<QWidget*> panes;
    std::map<QString, std::vector<LivePoint>> points;
    std::map<QString, std::size_t> lines;
    std::vector<std::string> sent;
    std::vector<std::pair<std::string, QString>> injected;
    std::map<QString, bool> links;
    std::vector<QString> logs;
    std::map<QString, std::pair<sa::app::LiveShapeKind, std::size_t>> shapes;
    std::map<QString, QString> tiles;
    std::vector<QString> videos;
    std::vector<nlohmann::json> items;
    std::optional<sa::app::PluginPosition> position;
    std::vector<std::tuple<double, double, std::optional<double>>> flights;
    QWidget window;

    PluginHost host() {
        PluginHost h;
        h.addRibbonGroup = [this](const QString& name) -> QWidget* {
            groups.push_back(name);
            auto* w = new QWidget(&window);
            w->setObjectName(name);
            return w;
        };
        h.addRibbonAction = [this](QWidget*, QAction* a) { actions.push_back(a); };
        h.removeRibbonGroup = [this](QWidget* g) {
            groups.erase(std::remove(groups.begin(), groups.end(), g->objectName()), groups.end());
            g->deleteLater();
        };
        h.acquirePane = [this](const QString&, const QString&) -> QWidget* {
            auto* w = new QWidget(&window);
            panes.push_back(w);
            return w;
        };
        h.releasePane = [this](QWidget* w) {
            panes.erase(std::remove(panes.begin(), panes.end(), w), panes.end());
            w->deleteLater();
        };
        h.showPane = [](QWidget*) {};
        h.showPoints = [this](const QString& layer, const std::vector<LivePoint>& p) { points[layer] = p; };
        h.removeLayer = [this](const QString& layer) {
            points.erase(layer);
            lines.erase(layer);
            shapes.erase(layer);
            tiles.erase(layer);
        };
        h.showLines = [this](const QString& layer, const std::vector<sa::app::LiveLine>& l, const QColor&, double) { lines[layer] = l.size(); };
        h.pickPoint = [](const QString&, std::function<void(double, double)> done) {
            QTimer::singleShot(10, [done] { done(43.75, -110.8); });
        };
        h.elevations = [](std::vector<std::pair<double, double>> pts, double, std::function<void(std::vector<double>)> done) {
            const std::size_t n = pts.size();
            QTimer::singleShot(10, [n, done] { done(std::vector<double>(n, 2100.0)); });
        };
        h.sendCot = [this](const std::string& xml) {
            sent.push_back(xml);
            return true;
        };
        h.cotConnected = [] { return true; };
        h.injectCot = [this](const std::string& xml, const QString& via, bool) {
            injected.emplace_back(xml, via);
            return true;
        };
        h.self = [] { return QJsonObject{{QStringLiteral("uid"), QStringLiteral("me-1")}, {QStringLiteral("callsign"), QStringLiteral("ZT-7")}}; };
        h.setLink = [this](const QString&, const QString& name, bool connected, const QString&) { links[name] = connected; };
        h.log = [this](const QString& l) { logs.push_back(l); };
        h.playVideo = [this](const QString& url, const QString& title) {
            videos.push_back(url + QStringLiteral(" | ") + title);
            return true;
        };
        h.metric = [] { return true; };
        h.window = [this]() -> QWidget* { return &window; };
        h.showShapes = [this](const QString& layer, sa::app::LiveShapeKind kind, const std::vector<sa::app::LiveShape>& s,
                              const sa::app::LiveShapeStyle&) { shapes[layer] = {kind, s.size()}; };
        h.showTiles = [this](const QString& layer, const QString& url, int, double) { tiles[layer] = url; };
        h.goTo = [this](double lat, double lon, std::optional<double> zoom) { flights.emplace_back(lat, lon, zoom); };
        h.view = []() -> std::optional<sa::app::PluginMapView> {
            sa::app::PluginMapView v;
            v.lat = 43.7;
            v.lon = -110.8;
            v.zoom = 12.5;
            v.north = 43.8;
            v.south = 43.6;
            v.east = -110.7;
            v.west = -110.9;
            return v;
        };
        h.itemsList = [this] { return items; };
        h.itemApply = [this](const nlohmann::json& o) {
            for (nlohmann::json& existing : items) {
                if (existing["id"] == o["id"]) {
                    existing = o;
                    return true;
                }
            }
            items.push_back(o);
            return true;
        };
        h.itemRemove = [this](const std::string& id) {
            const auto before = items.size();
            items.erase(std::remove_if(items.begin(), items.end(), [&](const nlohmann::json& o) { return o["id"] == id; }), items.end());
            return items.size() != before;
        };
        h.position = [this] { return position; };
        h.confirm = [](const QString&, const QString&) { return true; };
        h.prompt = [](const QString&, const QString&, const QString& value) -> std::optional<QString> {
            return QStringLiteral("typed after ") + value;
        };
        return h;
    }
};

}

TEST_CASE("Plugins load, add buttons and panes, use the map, timers and promises, talk to each other, and stop cleanly") {
    app();
    QSettings().clear();
    QTemporaryDir root;
    REQUIRE(root.isValid());
    const QString dir = QDir(root.path()).filePath(QStringLiteral("plugins"));

    plugin(dir, QStringLiteral("provider"),
           QStringLiteral(R"({"id":"test.provider","name":"Provider","version":"1.0.0"})"),
           QStringLiteral(R"JS(
export function activate(app) {
    app.bus.provide('math.add', (a, b) => a + b);
    app.bus.provide('math.slow', (a) => new Promise((ok) => setTimeout(() => ok(a * 2), 20)));
}
)JS"));
    plugin(dir, QStringLiteral("consumer"),
           QStringLiteral(R"({"id":"test.consumer","name":"Consumer","version":"1.0.0"})"),
           QStringLiteral(R"JS(
export async function activate(app) {
    const pane = app.ui.pane({ title: 'Consumer' });
    pane.heading('Hello');
    pane.label('out', 'Result', '-');
    pane.text('name', { label: 'Name', value: 'abc' });
    pane.number('n', { label: 'N', value: 5, min: 0, max: 9 });
    pane.list('items', { items: [{ label: 'One', value: 1 }, 'Two'] });
    app.ui.button({ label: 'Go', icon: 'extension', onClick: () => app.storage.set('clicked', true) });
    setTimeout(() => app.storage.set('timer', 'fired'), 30);
    const at = await app.map.pick('x');
    app.map.points('picked', [{ lat: at.lat, lon: at.lon, name: 'P' }]);
    const [h] = await app.map.elevation([[at.lat, at.lon]]);
    const sum = await app.bus.call('math.add', 2, 3);
    const twice = await app.bus.call('math.slow', 21);
    pane.set('out', `${sum},${twice},${h}`);
    app.storage.set('result', { sum, twice, h, name: pane.get('name'), n: pane.get('n') });
    try { await app.bus.call('nobody.home'); } catch (e) { app.storage.set('missing', String(e)); }
    try { await app.net.fetch('https://example.com/'); } catch (e) { app.storage.set('net', String(e)); }
}
export function deactivate() { app.storage.set('deactivated', 'yes'); }
)JS"));

    Stub stub;
    PluginManager manager(stub.host());
    manager.setPluginsDir(dir);
    manager.setInteractive(false);
    manager.loadAll();
    REQUIRE(manager.entries().size() == 2);
    REQUIRE(waitUntil([] { return !stored("test.consumer", "result").isEmpty(); }));
    CHECK(stored("test.consumer", "result") == QStringLiteral(R"({"sum":5,"twice":42,"h":2100,"name":"abc","n":5})"));
    CHECK(waitUntil([] { return stored("test.consumer", "timer") == QStringLiteral("\"fired\""); }));
    CHECK(stored("test.consumer", "missing").contains(QStringLiteral("nobody.home")));
    CHECK(stored("test.consumer", "net").contains(QStringLiteral("network")));
    CHECK(stub.points.count(QStringLiteral("Consumer: picked")) == 1);
    REQUIRE(stub.actions.size() == 1);
    CHECK(stub.actions[0]->iconText() == QStringLiteral("Go"));
    stub.actions[0]->trigger();
    CHECK(stored("test.consumer", "clicked") == QStringLiteral("true"));
    REQUIRE(stub.panes.size() == 1);
    const auto labels = stub.panes[0]->findChildren<QLabel*>();
    CHECK(std::any_of(labels.begin(), labels.end(), [](QLabel* l) { return l->text() == QStringLiteral("5,42,2100"); }));

    CHECK(manager.setEnabled(QStringLiteral("test.consumer"), false));
    CHECK(stored("test.consumer", "deactivated") == QStringLiteral("\"yes\""));
    CHECK(stub.points.count(QStringLiteral("Consumer: picked")) == 0);
    CHECK(waitUntil([&] { return stub.panes.empty(); }));
    CHECK(manager.state(*manager.find(QStringLiteral("test.consumer"))) == PluginManager::State::Off);
    manager.stopAll();
    QSettings().clear();
}

TEST_CASE("Permissions wait for the user, CoT flows both ways once allowed, and plugins cannot overreach") {
    app();
    QSettings().clear();
    QTemporaryDir root;
    const QString dir = QDir(root.path()).filePath(QStringLiteral("plugins"));
    plugin(dir, QStringLiteral("cot"),
           QStringLiteral(R"({"id":"test.cot","name":"Cot","permissions":["cot"]})"),
           QStringLiteral(R"JS(
export function activate(app) {
    app.cot.on((m) => {
        app.storage.set('heard', { kind: m.kind, uid: m.uid, callsign: m.callsign, via: m.via });
        app.cot.send(app.cot.marker({ uid: 'reply-1', callsign: 'Reply', lat: m.lat, lon: m.lon }));
    });
    try { app.files.write('../escape.txt', 'x'); app.storage.set('files', 'escaped'); } catch (e) { app.storage.set('files', 'kept in'); }
    try { app.location.current(); app.storage.set('loc', 'leaked'); } catch (e) { app.storage.set('loc', e.message); }
}
)JS"));
    Stub stub;
    PluginManager manager(stub.host());
    manager.setPluginsDir(dir);
    manager.setInteractive(false);
    manager.loadAll();
    const auto* e = manager.find(QStringLiteral("test.cot"));
    REQUIRE(e != nullptr);
    CHECK(manager.state(*e) == PluginManager::State::NeedsApproval);
    manager.grant(*e->manifest);
    REQUIRE(manager.setEnabled(QStringLiteral("test.cot"), true));
    CHECK(manager.state(*manager.find(QStringLiteral("test.cot"))) == PluginManager::State::Running);
    CHECK(stored("test.cot", "files") == QStringLiteral("\"kept in\""));
    CHECK(stored("test.cot", "loc").contains(QStringLiteral("needs the \\\"location\\\" permission")));
    const QByteArray xml = R"(<event version="2.0" uid="ANDROID-1" type="a-f-G-U-C" how="m-g" time="2026-10-02T00:00:00Z" start="2026-10-02T00:00:00Z" stale="2099-10-02T00:00:00Z"><point lat="43.7" lon="-110.8" hae="0" ce="9" le="9"/><detail><contact callsign="Viper"/></detail></event>)";
    manager.deliverCot(xml, QStringLiteral("nearby"));
    CHECK(stored("test.cot", "heard") == QStringLiteral(R"({"kind":"item","uid":"ANDROID-1","callsign":"Viper","via":"nearby"})"));
    REQUIRE(stub.sent.size() == 1);
    CHECK(stub.sent[0].find("uid=\"reply-1\"") != std::string::npos);
    manager.stopAll();
    QSettings().clear();
}

TEST_CASE("Broken and runaway plugins are stopped with a reason, and the rest keep running") {
    app();
    QSettings().clear();
    QTemporaryDir root;
    const QString dir = QDir(root.path()).filePath(QStringLiteral("plugins"));
    plugin(dir, QStringLiteral("syntax"), QStringLiteral(R"({"id":"test.syntax","name":"Syntax"})"),
           QStringLiteral("export function activate( {\n"));
    plugin(dir, QStringLiteral("loop"), QStringLiteral(R"({"id":"test.loop","name":"Loop"})"),
           QStringLiteral("export function activate(app) { app.ui.button({ label: 'Spin', onClick: () => { for (;;) {} } }); }\n"));
    plugin(dir, QStringLiteral("bad"), QStringLiteral(R"({"id":"Bad Id","name":"Bad"})"), QStringLiteral(""));
    Stub stub;
    PluginManager manager(stub.host());
    manager.setPluginsDir(dir);
    manager.setInteractive(false);
    manager.loadAll();
    REQUIRE(manager.entries().size() == 3);
    const auto* syntax = manager.find(QStringLiteral("test.syntax"));
    REQUIRE(syntax != nullptr);
    CHECK(manager.state(*syntax) == PluginManager::State::Error);
    CHECK(manager.stateText(*syntax).contains(QStringLiteral("did not load")));
    CHECK(std::any_of(manager.entries().begin(), manager.entries().end(),
                      [&](const PluginManager::Entry& x) { return manager.state(x) == PluginManager::State::Invalid; }));
    REQUIRE(stub.actions.size() == 1);
    QElapsedTimer t;
    t.start();
    stub.actions[0]->trigger();
    CHECK(t.elapsed() < 8000);
    const auto* loop = manager.find(QStringLiteral("test.loop"));
    CHECK(manager.state(*loop) == PluginManager::State::Error);
    CHECK(manager.stateText(*loop).contains(QStringLiteral("more than")));
    CHECK(waitUntil([&] { return stub.groups.empty(); }));
    manager.stopAll();
    QSettings().clear();
}

TEST_CASE("Packages install, unsafe packages are refused, new plugins are scaffolded, and edits reload") {
    app();
    QSettings().clear();
    QTemporaryDir root;
    const QString dir = QDir(root.path()).filePath(QStringLiteral("plugins"));
    Stub stub;
    PluginManager manager(stub.host());
    manager.setPluginsDir(dir);
    manager.setInteractive(false);
    manager.loadAll();
    QString error;
    const bool installed = manager.install(QStringLiteral(SA_TEST_DATA_DIR "/hello.plugin"), &error);
    INFO(error.toStdString());
    REQUIRE(installed);
    CHECK(QFileInfo::exists(QDir(dir).filePath(QStringLiteral("test.hello-zip/main.js"))));
    REQUIRE(manager.find(QStringLiteral("test.hello-zip")) != nullptr);
    INFO(manager.stateText(*manager.find(QStringLiteral("test.hello-zip"))).toStdString());
    CHECK(stored("test.hello-zip", "hello") == QStringLiteral(R"({"ok":true,"n":3})"));
    CHECK_FALSE(manager.install(QStringLiteral(SA_TEST_DATA_DIR "/slip.plugin"), &error));
    CHECK(error.contains(QStringLiteral("outside")));
    CHECK_FALSE(QFileInfo::exists(QDir(root.path()).filePath(QStringLiteral("escape.js"))));

    const QString made = manager.createPlugin(QStringLiteral("Trail Notes"), &error);
    REQUIRE_FALSE(made.isEmpty());
    CHECK(QFileInfo::exists(QDir(made).filePath(QStringLiteral("plugin-api.d.ts"))));
    CHECK(QFileInfo::exists(QDir(made).filePath(QStringLiteral("plugin.schema.json"))));
    const auto* scaffold = manager.find(QStringLiteral("local.trail-notes"));
    REQUIRE(scaffold != nullptr);
    CHECK(manager.state(*scaffold) == PluginManager::State::Running);
    CHECK(std::find(stub.groups.begin(), stub.groups.end(), QStringLiteral("Trail Notes")) != stub.groups.end());

    write(QDir(made).filePath(QStringLiteral("main.js")),
          QStringLiteral("export function activate(app) { app.storage.set('edited', 1); }\n"));
    REQUIRE(waitUntil([] { return stored("local.trail-notes", "edited") == QStringLiteral("1"); }, 10000));
    CHECK(manager.remove(QStringLiteral("local.trail-notes")));
    CHECK_FALSE(QFileInfo::exists(made));
    manager.stopAll();
    QSettings().clear();
}

TEST_CASE("The SDK samples load as shipped, and a sample imports its own module and draws rings") {
    app();
    QSettings().clear();
    QTemporaryDir root;
    const QString dir = QDir(root.path()).filePath(QStringLiteral("plugins"));
    Stub stub;
    PluginManager manager(stub.host());
    manager.setPluginsDir(dir);
    manager.setInteractive(false);
    manager.loadAll();
    for (const char* sample : {"weather-at-point", "tak-contacts", "range-rings"}) {
        QString error;
        INFO(sample);
        REQUIRE(manager.install(QStringLiteral(SA_SDK_DIR "/samples/") + QString::fromLatin1(sample), &error));
    }
    for (const auto& e : manager.entries()) {
        if (!e.manifest) {
            continue;
        }
        manager.grant(*e.manifest);
        manager.setEnabled(QString::fromStdString(e.manifest->id), true);
    }
    for (const auto& e : manager.entries()) {
        INFO(manager.stateText(e).toStdString());
        CHECK(manager.state(e) == PluginManager::State::Running);
    }
    CHECK(stub.actions.size() == 3);
    QPushButton* place = nullptr;
    for (QWidget* pane : stub.panes) {
        for (QPushButton* b : pane->findChildren<QPushButton*>()) {
            if (b->text() == QStringLiteral("Place rings")) {
                place = b;
            }
        }
    }
    REQUIRE(place != nullptr);
    place->click();
    REQUIRE(waitUntil([&] { return stub.lines.count(QStringLiteral("Quick Range Rings: Rings lines")) == 1; }));
    CHECK(stub.lines[QStringLiteral("Quick Range Rings: Rings lines")] == 4);
    manager.stopAll();
    QSettings().clear();
}

TEST_CASE("API level 2: menus, map events, items, location, GeoJSON, tiles, dialogs, panes, fetch and sockets") {
    app();
    QSettings().clear();
    QTemporaryDir root;
    const QString dir = QDir(root.path()).filePath(QStringLiteral("plugins"));

    QWebSocketServer echo(QStringLiteral("echo"), QWebSocketServer::NonSecureMode);
    REQUIRE(echo.listen(QHostAddress::LocalHost, 0));
    QObject::connect(&echo, &QWebSocketServer::newConnection, [&echo] {
        QWebSocket* s = echo.nextPendingConnection();
        QObject::connect(s, &QWebSocket::textMessageReceived, s, [s](const QString& t) { s->sendTextMessage(QStringLiteral("echo:") + t); });
    });
    QTcpServer http;
    REQUIRE(http.listen(QHostAddress::LocalHost, 0));
    QObject::connect(&http, &QTcpServer::newConnection, [&http] {
        QTcpSocket* c = http.nextPendingConnection();
        auto buffer = std::make_shared<QByteArray>();
        QObject::connect(c, &QTcpSocket::readyRead, c, [c, buffer] {
            buffer->append(c->readAll());
            const qsizetype end = buffer->indexOf("\r\n\r\n");
            if (end < 0) {
                return;
            }
            const QByteArray head = buffer->left(end);
            qsizetype length = 0;
            for (const QByteArray& line : head.split('\n')) {
                if (line.toLower().startsWith("content-length:")) {
                    length = line.mid(15).trimmed().toLongLong();
                }
            }
            if (buffer->size() < end + 4 + length) {
                return;
            }
            const QByteArray method = head.left(head.indexOf(' '));
            const QByteArray body = buffer->mid(end + 4, length);
            const QByteArray reply = "{\"method\":\"" + method + "\",\"body\":" + (body.isEmpty() ? QByteArray("null") : body) + "}";
            c->write("HTTP/1.1 201 Created\r\nContent-Type: application/json\r\nX-Test: yes\r\nConnection: close\r\nContent-Length: " +
                     QByteArray::number(reply.size()) + "\r\n\r\n" + reply);
            c->disconnectFromHost();
        });
    });

    plugin(dir, QStringLiteral("level2"),
           QStringLiteral(R"({"id":"test.level2","name":"L2","apiLevel":2,"permissions":["items","location"],"hosts":["tile.example.com","127.0.0.1"]})"),
           QStringLiteral(R"JS(
export async function activate(app) {
    const out = {};
    const save = () => app.storage.set('out', out);
    out.info = { id: app.plugin.id, level: app.apiLevel, app: app.plugin.app, perms: app.plugin.permissions };
    app.ui.menu({ label: 'Mark here', icon: 'flag', onSelect: (at) => { out.menu = at; save(); } });
    app.map.on('click', (e) => { out.click = e; save(); });
    app.map.on('longpress', (e) => { out.longpress = e; save(); });
    app.map.on('moveend', (v) => { out.moveend = v.zoom; save(); });
    const dropped = app.map.on('click', () => { out.dropped = true; save(); });
    dropped.off();
    app.items.on((c) => { (out.changes = out.changes || []).push(c.change + ':' + (c.item ? c.item.name : c.id)); save(); });
    const id = app.items.add({ kind: 'point', name: 'Camp', lat: 43.7, lon: -110.8, colour: '#22c55e' });
    app.items.update(id, { name: 'Base' });
    out.item = app.items.get(id);
    out.count = app.items.list().length;
    try { app.items.add({ kind: 'line', points: [[1, 2]] }); } catch (e) { out.badItem = e.message; }
    out.itemId = id;
    out.shapes = app.map.geojson('Area', { type: 'FeatureCollection', features: [
        { type: 'Feature', properties: { name: 'P' }, geometry: { type: 'Point', coordinates: [-110.8, 43.7] } },
        { type: 'Feature', properties: {}, geometry: { type: 'LineString', coordinates: [[-110.8, 43.7], [-110.7, 43.8]] } },
        { type: 'Feature', properties: {}, geometry: { type: 'Polygon', coordinates: [[[-110.8, 43.7], [-110.7, 43.7], [-110.7, 43.8], [-110.8, 43.7]]] } },
    ] }, { colour: '#ff0000' });
    app.map.tiles('Topo', { url: 'https://tile.example.com/{z}/{x}/{y}.png', maxZoom: 15 });
    try { app.map.tiles('Evil', { url: 'https://evil.example.org/{z}/{x}/{y}.png' }); } catch (e) { out.evil = e.message; }
    app.map.goTo(43.7, -110.8, 14);
    out.view = app.map.view();
    app.location.watch((p) => { out.position = p; save(); });
    out.prompt = await app.ui.prompt('Name', 'What is it?', 'x');
    out.confirm = await app.ui.confirm('Sure?', 'Really?');
    const pane = app.ui.pane({ title: 'Level 2' });
    pane.text('t', { label: 'Text', value: 'hello' }).number('n', { value: 3 })
        .select('s', { options: ['a', { value: 'b', label: 'Bee' }], value: 'b' })
        .check('c', { label: 'Check', value: true }).progress('p', { value: 0.25 })
        .list('l', { items: ['x', { label: 'Y', value: 7 }] });
    pane.set('n', 4).set('p', 0.5);
    out.pane = { t: pane.get('t'), n: pane.get('n'), s: pane.get('s'), c: pane.get('c'), p: pane.get('p') };
    const fetched = await app.net.fetch('http://127.0.0.1:%1/echo', { method: 'POST', body: { a: 1 } });
    out.fetch = { status: fetched.status, ok: fetched.ok, header: fetched.headers['x-test'], body: fetched.json() };
    const socket = app.net.socket('ws://127.0.0.1:%2');
    socket.on('open', () => socket.send('ping'));
    socket.on('message', (m) => { out.socket = m; save(); socket.close(); });
    save();
}
)JS")
               .arg(http.serverPort())
               .arg(echo.serverPort()));

    Stub stub;
    sa::app::PluginPosition here;
    here.lat = 1.5;
    here.lon = 2.5;
    here.source = "receiver";
    stub.position = here;
    PluginManager manager(stub.host());
    manager.setPluginsDir(dir);
    manager.setInteractive(false);
    manager.loadAll();
    const auto* entry = manager.find(QStringLiteral("test.level2"));
    REQUIRE(entry != nullptr);
    manager.grant(*entry->manifest);
    REQUIRE(manager.setEnabled(QStringLiteral("test.level2"), true));
    const auto out = [] { return QJsonDocument::fromJson(stored("test.level2", "out").toUtf8()).object(); };
    REQUIRE(waitUntil([&] { return out().contains(QStringLiteral("socket")) && out().contains(QStringLiteral("position")); }, 10000));

    QJsonObject o = out();
    CHECK(o[QStringLiteral("info")].toObject()[QStringLiteral("id")].toString() == QStringLiteral("test.level2"));
    CHECK(o[QStringLiteral("info")].toObject()[QStringLiteral("level")].toInt() == sa::plugin::kApiLevel);
    CHECK(o[QStringLiteral("info")].toObject()[QStringLiteral("app")].toString() == QStringLiteral(SA_PRODUCT_SHORT));
    CHECK(o[QStringLiteral("info")].toObject()[QStringLiteral("perms")].toArray().size() == 3);
    const QJsonObject item = o[QStringLiteral("item")].toObject();
    CHECK(item[QStringLiteral("name")].toString() == QStringLiteral("Base"));
    CHECK(item[QStringLiteral("kind")].toString() == QStringLiteral("point"));
    CHECK(item[QStringLiteral("colour")].toString() == QStringLiteral("#22c55e"));
    CHECK(item[QStringLiteral("lat")].toDouble() == 43.7);
    CHECK(o[QStringLiteral("count")].toInt() == 1);
    CHECK(o[QStringLiteral("badItem")].toString() == QStringLiteral("a line needs at least 2 points"));
    CHECK(o[QStringLiteral("shapes")].toInt() == 3);
    CHECK(stub.shapes[QStringLiteral("L2: Area")] == std::make_pair(sa::app::LiveShapeKind::Point, std::size_t{1}));
    CHECK(stub.shapes[QStringLiteral("L2: Area lines")] == std::make_pair(sa::app::LiveShapeKind::Line, std::size_t{1}));
    CHECK(stub.shapes[QStringLiteral("L2: Area areas")] == std::make_pair(sa::app::LiveShapeKind::Area, std::size_t{1}));
    CHECK(stub.tiles[QStringLiteral("L2: Topo tiles")] == QStringLiteral("https://tile.example.com/{z}/{x}/{y}.png"));
    CHECK(o[QStringLiteral("evil")].toString().contains(QStringLiteral("evil.example.org")));
    REQUIRE(stub.flights.size() == 1);
    CHECK(stub.flights[0] == std::make_tuple(43.7, -110.8, std::optional<double>(14.0)));
    CHECK(o[QStringLiteral("view")].toObject()[QStringLiteral("zoom")].toDouble() == 12.5);
    CHECK(o[QStringLiteral("view")].toObject()[QStringLiteral("bounds")].toObject()[QStringLiteral("north")].toDouble() == 43.8);
    CHECK(o[QStringLiteral("position")].toObject() ==
          QJsonObject{{QStringLiteral("lat"), 1.5}, {QStringLiteral("lon"), 2.5}, {QStringLiteral("source"), QStringLiteral("receiver")}});
    CHECK(o[QStringLiteral("prompt")].toString() == QStringLiteral("typed after x"));
    CHECK(o[QStringLiteral("confirm")].toBool());
    CHECK(o[QStringLiteral("pane")].toObject() == QJsonObject{{QStringLiteral("t"), QStringLiteral("hello")},
                                                               {QStringLiteral("n"), 4},
                                                               {QStringLiteral("s"), QStringLiteral("b")},
                                                               {QStringLiteral("c"), true},
                                                               {QStringLiteral("p"), 0.5}});
    const QJsonObject fetched = o[QStringLiteral("fetch")].toObject();
    CHECK(fetched[QStringLiteral("status")].toInt() == 201);
    CHECK(fetched[QStringLiteral("ok")].toBool());
    CHECK(fetched[QStringLiteral("header")].toString() == QStringLiteral("yes"));
    CHECK(fetched[QStringLiteral("body")].toObject() ==
          QJsonObject{{QStringLiteral("method"), QStringLiteral("POST")}, {QStringLiteral("body"), QJsonObject{{QStringLiteral("a"), 1}}}});
    CHECK(o[QStringLiteral("socket")].toString() == QStringLiteral("echo:ping"));

    CHECK(manager.wantsMapEvent(QStringLiteral("click")));
    manager.deliverMapEvent(QStringLiteral("click"), QJsonObject{{QStringLiteral("lat"), 1.0}, {QStringLiteral("lon"), 2.0}});
    manager.deliverMapEvent(QStringLiteral("longpress"), QJsonObject{{QStringLiteral("lat"), 5.0}, {QStringLiteral("lon"), 6.0}});
    manager.deliverMapEvent(QStringLiteral("moveend"), QJsonObject{{QStringLiteral("zoom"), 9.0}});
    const auto menus = manager.menuEntries();
    REQUIRE(menus.size() == 1);
    CHECK(menus[0].label == QStringLiteral("Mark here"));
    menus[0].runtime->selectMenu(menus[0].handle, 3.5, 4.5);
    manager.itemsChanged();
    stub.items.clear();
    manager.itemsChanged();
    o = out();
    CHECK(o[QStringLiteral("click")].toObject() == QJsonObject{{QStringLiteral("lat"), 1.0}, {QStringLiteral("lon"), 2.0}});
    CHECK_FALSE(o.contains(QStringLiteral("dropped")));
    CHECK(o[QStringLiteral("longpress")].toObject()[QStringLiteral("lat")].toDouble() == 5.0);
    CHECK(o[QStringLiteral("moveend")].toDouble() == 9.0);
    CHECK(o[QStringLiteral("menu")].toObject() == QJsonObject{{QStringLiteral("lat"), 3.5}, {QStringLiteral("lon"), 4.5}});
    CHECK(o[QStringLiteral("changes")].toArray() ==
          QJsonArray{QStringLiteral("add:Base"), QStringLiteral("remove:") + o[QStringLiteral("itemId")].toString()});

    REQUIRE(manager.setEnabled(QStringLiteral("test.level2"), false));
    CHECK(manager.menuEntries().empty());
    CHECK_FALSE(manager.wantsMapEvent(QStringLiteral("click")));
    CHECK(stub.shapes.empty());
    CHECK(stub.tiles.empty());
    manager.stopAll();
    QSettings().clear();
}

TEST_CASE("API level 3: image rows show a picture fetched as binary, only web links open, and video plays from allowed hosts") {
    app();
    QSettings().clear();
    QTemporaryDir root;
    const QString dir = QDir(root.path()).filePath(QStringLiteral("plugins"));

    QImage picture(8, 6, QImage::Format_RGB32);
    picture.fill(QColor(0x22, 0xc5, 0x5e));
    QByteArray png;
    QBuffer sink(&png);
    sink.open(QIODevice::WriteOnly);
    picture.save(&sink, "PNG");

    QTcpServer http;
    REQUIRE(http.listen(QHostAddress::LocalHost, 0));
    QObject::connect(&http, &QTcpServer::newConnection, [&http, png] {
        QTcpSocket* c = http.nextPendingConnection();
        QObject::connect(c, &QTcpSocket::readyRead, c, [c, png] {
            c->readAll();
            c->write("HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nConnection: close\r\nContent-Length: " + QByteArray::number(png.size()) +
                     "\r\n\r\n" + png);
            c->disconnectFromHost();
        });
    });

    plugin(dir, QStringLiteral("level3"),
           QStringLiteral(R"({"id":"test.level3","name":"L3","apiLevel":3,"hosts":["127.0.0.1"]})"),
           QStringLiteral(R"JS(
export async function activate(app) {
    const out = { level: app.apiLevel };
    const pane = app.ui.pane({ title: 'Level 3' });
    pane.image('pic', { label: 'Camera', height: 40, placeholder: 'loading' });
    const r = await app.net.fetch('http://127.0.0.1:%1/still.png', { binary: true });
    out.status = r.status;
    out.base64 = r.base64;
    out.text = r.text;
    pane.set('pic', 'data:image/png;base64,' + r.base64);
    try { app.ui.openUrl('file:///etc/passwd'); } catch (e) { out.refused = e.message; }
    out.played = app.ui.playVideo('http://127.0.0.1:%1/live/playlist.m3u8', { title: 'Bridge cam' });
    try { app.ui.playVideo('https://elsewhere.example/live.m3u8'); } catch (e) { out.videoHost = e.message; }
    try { app.ui.playVideo('ftp://127.0.0.1/clip.mp4'); } catch (e) { out.videoScheme = e.message; }
    app.storage.set('out', out);
}
)JS")
               .arg(http.serverPort()));

    Stub stub;
    PluginManager manager(stub.host());
    manager.setPluginsDir(dir);
    manager.setInteractive(false);
    manager.loadAll();
    const auto* entry = manager.find(QStringLiteral("test.level3"));
    REQUIRE(entry != nullptr);
    manager.grant(*entry->manifest);
    REQUIRE(manager.setEnabled(QStringLiteral("test.level3"), true));
    const auto out = [] { return QJsonDocument::fromJson(stored("test.level3", "out").toUtf8()).object(); };
    REQUIRE(waitUntil([&] { return out().contains(QStringLiteral("base64")); }, 10000));

    const QJsonObject o = out();
    CHECK(o[QStringLiteral("level")].toInt() == sa::plugin::kApiLevel);
    CHECK(o[QStringLiteral("status")].toInt() == 200);
    CHECK(o[QStringLiteral("text")].toString().isEmpty());
    CHECK(QByteArray::fromBase64(o[QStringLiteral("base64")].toString().toLatin1()) == png);
    CHECK(o[QStringLiteral("refused")].toString().contains(QStringLiteral("http and https")));
    CHECK(o[QStringLiteral("played")].toBool());
    REQUIRE(stub.videos.size() == 1);
    CHECK(stub.videos[0] == QStringLiteral("http://127.0.0.1:%1/live/playlist.m3u8 | Bridge cam").arg(http.serverPort()));
    CHECK(o[QStringLiteral("videoHost")].toString().contains(QStringLiteral("elsewhere.example")));
    CHECK(o[QStringLiteral("videoScheme")].toString().contains(QStringLiteral("rtsp")));
    QLabel* shown = nullptr;
    for (QWidget* w : QApplication::allWidgets()) {
        if (auto* l = qobject_cast<QLabel*>(w); l != nullptr && l->property("pluginImage").toBool()) {
            shown = l;
        }
    }
    REQUIRE(shown != nullptr);
    CHECK_FALSE(shown->pixmap().isNull());
    CHECK(shown->pixmap().width() >= 8);
    manager.stopAll();
    QSettings().clear();
}

TEST_CASE("net.fetch follows a redirect only to a host the plugin lists") {
    app();
    QSettings().clear();
    QTemporaryDir root;
    const QString dir = QDir(root.path()).filePath(QStringLiteral("plugins"));

    QTcpServer http;
    REQUIRE(http.listen(QHostAddress::LocalHost, 0));
    const QByteArray port = QByteArray::number(http.serverPort());
    QObject::connect(&http, &QTcpServer::newConnection, [&http, port] {
        QTcpSocket* c = http.nextPendingConnection();
        QObject::connect(c, &QTcpSocket::readyRead, c, [c, port] {
            const QByteArray path = c->readAll().split(' ').value(1);
            QByteArray response = "HTTP/1.1 200 OK\r\nContent-Type: text/plain\r\nContent-Length: 6\r\nConnection: close\r\n\r\nlanded";
            if (path == "/hop") {
                response = "HTTP/1.1 302 Found\r\nLocation: http://127.0.0.1:" + port + "/landed\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            } else if (path == "/away") {
                response = "HTTP/1.1 302 Found\r\nLocation: http://localhost:" + port + "/landed\r\nContent-Length: 0\r\nConnection: close\r\n\r\n";
            }
            c->write(response);
            c->disconnectFromHost();
        });
    });

    plugin(dir, QStringLiteral("redirects"),
           QStringLiteral(R"({"id":"test.redirects","name":"Redirects","apiLevel":3,"permissions":["network"],"hosts":["127.0.0.1"]})"),
           QStringLiteral(R"JS(
export async function activate(app) {
    const out = {};
    const hop = await app.net.fetch('http://127.0.0.1:%1/hop');
    out.hopStatus = hop.status;
    out.hopText = hop.text;
    try { await app.net.fetch('http://127.0.0.1:%1/away'); out.away = 'followed'; } catch (e) { out.away = String(e); }
    app.storage.set('out', out);
}
)JS")
               .arg(http.serverPort()));

    Stub stub;
    PluginManager manager(stub.host());
    manager.setPluginsDir(dir);
    manager.setInteractive(false);
    manager.loadAll();
    const auto* entry = manager.find(QStringLiteral("test.redirects"));
    REQUIRE(entry != nullptr);
    manager.grant(*entry->manifest);
    REQUIRE(manager.setEnabled(QStringLiteral("test.redirects"), true));
    const auto out = [] { return QJsonDocument::fromJson(stored("test.redirects", "out").toUtf8()).object(); };
    REQUIRE(waitUntil([&] { return out().contains(QStringLiteral("away")); }, 10000));

    const QJsonObject o = out();
    CHECK(o[QStringLiteral("hopStatus")].toInt() == 200);
    CHECK(o[QStringLiteral("hopText")].toString() == QStringLiteral("landed"));
    CHECK(o[QStringLiteral("away")].toString().contains(QStringLiteral("is not in the plugin's \"hosts\" list")));
    CHECK(o[QStringLiteral("away")].toString().contains(QStringLiteral("localhost")));
    manager.stopAll();
    QSettings().clear();
}

TEST_CASE("API level 4: a plugin talks to a network device in base64, injects CoT, hears our own traffic and reports its link") {
    app();
    QSettings().clear();
    QTemporaryDir root;
    const QString dir = QDir(root.path()).filePath(QStringLiteral("plugins"));
    QTcpServer radio;
    REQUIRE(radio.listen(QHostAddress::LocalHost, 0));
    QByteArray heard;
    QObject::connect(&radio, &QTcpServer::newConnection, [&radio, &heard] {
        QTcpSocket* c = radio.nextPendingConnection();
        QObject::connect(c, &QTcpSocket::readyRead, c, [c, &heard] {
            heard += c->readAll();
            if (heard.contains("ping")) {
                c->write(QByteArray("Ãpong", 6));
            }
        });
    });

    plugin(dir, QStringLiteral("level4"),
           QStringLiteral(R"({"id":"test.level4","name":"L4","apiLevel":4,"permissions":["devices","cot"]})"),
           QStringLiteral(R"JS(
export function activate(app) {
    const out = { level: app.apiLevel, kinds: app.device.kinds(), self: app.self() };
    const ch = app.device.open({ kind: 'tcp', host: '127.0.0.1', port: %1 });
    ch.on('open', (info) => { out.opened = info.name; ch.write('cGluZw=='); });
    ch.on('data', (b64) => { out.data = (out.data || '') + b64; app.storage.set('out', out); });
    out.injected = app.cot.inject('<event uid="MESHTASTIC-A1B2C3D4" type="a-f-G-U-C"><point lat="47.1" lon="-122.7"/></event>', { via: 'Meshtastic radio' });
    try { app.cot.inject('not cot'); } catch (e) { out.badInject = e.message; }
    app.cot.link({ name: 'Meshtastic radio', connected: true });
    app.cot.outgoing((t) => { out.outgoing = t; app.storage.set('out', out); });
    try { app.device.open({ kind: 'ble', id: 'x' }); } catch (e) { out.ble = e.message; }
    app.device.serialPorts().then((p) => { out.ports = Array.isArray(p); app.storage.set('out', out); });
    app.storage.set('out', out);
}
)JS")
               .arg(radio.serverPort()));
    plugin(dir, QStringLiteral("nodevices"),
           QStringLiteral(R"({"id":"test.nodevices","name":"No devices","apiLevel":4,"permissions":["cot"]})"),
           QStringLiteral(R"JS(
export function activate(app) {
    const out = {};
    try { app.device.open({ kind: 'tcp', host: '127.0.0.1', port: 1 }); } catch (e) { out.refused = e.message; }
    app.storage.set('out', out);
}
)JS"));

    Stub stub;
    PluginManager manager(stub.host());
    manager.setPluginsDir(dir);
    manager.setInteractive(false);
    manager.loadAll();
    for (const char* id : {"test.level4", "test.nodevices"}) {
        const auto* entry = manager.find(QString::fromLatin1(id));
        REQUIRE(entry != nullptr);
        REQUIRE(entry->manifest.has_value());
        manager.grant(*entry->manifest);
        REQUIRE(manager.setEnabled(QString::fromLatin1(id), true));
    }
    const auto out = [] { return QJsonDocument::fromJson(stored("test.level4", "out").toUtf8()).object(); };
    REQUIRE(waitUntil([&] { return out().contains(QStringLiteral("data")) && out().contains(QStringLiteral("ports")); }, 10000));
    CHECK(heard == QByteArray("ping"));
    const QJsonObject o = out();
    CHECK(o[QStringLiteral("level")].toInt() == 4);
    CHECK(o[QStringLiteral("kinds")].toArray().contains(QStringLiteral("serial")));
    CHECK(o[QStringLiteral("kinds")].toArray().contains(QStringLiteral("tcp")));
    CHECK(o[QStringLiteral("self")].toObject()[QStringLiteral("callsign")].toString() == QStringLiteral("ZT-7"));
    CHECK(o[QStringLiteral("opened")].toString() == QStringLiteral("127.0.0.1:%1").arg(radio.serverPort()));
    CHECK(QByteArray::fromBase64(o[QStringLiteral("data")].toString().toLatin1()) == QByteArray("Ãpong", 6));
    CHECK(o[QStringLiteral("injected")].toBool());
    CHECK(o[QStringLiteral("badInject")].toString().contains(QStringLiteral("<event")));
    CHECK(o[QStringLiteral("ble")].toString().contains(QStringLiteral("Bluetooth")));
    REQUIRE(stub.injected.size() == 1);
    CHECK(stub.injected[0].second == QStringLiteral("Meshtastic radio"));
    CHECK(stub.links[QStringLiteral("Meshtastic radio")]);

    manager.deliverOutgoing(QJsonObject{{QStringLiteral("kind"), QStringLiteral("pli")}, {QStringLiteral("lat"), 47.1}});
    REQUIRE(waitUntil([&] { return out().contains(QStringLiteral("outgoing")); }, 5000));
    CHECK(out()[QStringLiteral("outgoing")].toObject()[QStringLiteral("kind")].toString() == QStringLiteral("pli"));

    const QJsonObject refused = QJsonDocument::fromJson(stored("test.nodevices", "out").toUtf8()).object();
    CHECK(refused[QStringLiteral("refused")].toString().contains(QStringLiteral("\"devices\" permission")));

    manager.stopAll();
    CHECK_FALSE(stub.links[QStringLiteral("Meshtastic radio")]);
    QSettings().clear();
}
