#include <catch2/catch_test_macros.hpp>
#include "Product.h"

#include <QAction>
#include <QApplication>
#include <QCheckBox>
#include <QComboBox>
#include <QElapsedTimer>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QKeyEvent>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QMouseEvent>
#include <QPixmap>
#include <QPushButton>
#include <QStandardPaths>
#include <QStatusBar>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QToolButton>
#include <QVBoxLayout>

#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <memory>

#include "ChatPane.h"
#include "CommandBar.h"
#include "Icons.h"
#include "LayersPanel.h"
#include "MapFurniture.h"
#include "PanelKit.h"
#include "Ribbon.h"
#include "SidePanel.h"
#include "Theme.h"
#include "StartLocation.h"
#include "Updater.h"

#include <QDateTime>
#include <QProcess>
#include <QProcessEnvironment>
#include "VehicleIcons.h"

using namespace sa::app;

namespace {

QApplication& app() {
    static int argc = 1;
    static char name[] = "chrome_test";
    static char* argv[] = {name, nullptr};
    static QApplication* a = new QApplication(argc, argv);
    return *a;
}

QAction* action(QObject* owner, const QString& text, const char* icon) {
    return new QAction(icons::icon(QString::fromLatin1(icon)), text, owner);
}

QWidget* samplePage() {
    auto* page = new QWidget;
    auto* column = new QVBoxLayout(page);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(4);
    column->addWidget(kit::sectionHeading(QStringLiteral("Session")));
    auto* form = new QWidget;
    auto* rows = new QVBoxLayout(form);
    rows->setContentsMargins(10, 0, 10, 0);
    rows->addWidget(kit::caption(QStringLiteral("Session code")));
    auto* code = new QLineEdit(QStringLiteral("ALPHA-7"));
    rows->addWidget(code);
    rows->addWidget(kit::caption(QStringLiteral("Transport")));
    auto* combo = new QComboBox;
    combo->addItem(QStringLiteral("Internet relay"));
    rows->addWidget(combo);
    rows->addWidget(new QCheckBox(QStringLiteral("Share my position")));
    rows->addWidget(kit::hint(QStringLiteral("Everyone on the same code sees each other's position and markers.")));
    auto* join = new QPushButton(QStringLiteral("Join"));
    join->setProperty("role", "primary");
    rows->addWidget(join);
    column->addWidget(form);
    column->addWidget(kit::sectionHeading(QStringLiteral("Position")));
    auto* value = kit::value(QStringLiteral("43.74100°, -110.80240°"));
    value->setContentsMargins(10, 0, 10, 0);
    column->addWidget(value);
    column->addStretch(1);
    return page;
}

}  // namespace

TEST_CASE("the chrome renders: title bar, ribbon, docked panes, status strip") {
    app();
    QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/AtkinsonHyperlegible-Regular.ttf"));
    QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/AtkinsonHyperlegible-Bold.ttf"));
    app().setStyleSheet(theme::styleSheet());
    QObject owner;
    QMenu appMenu;
    QMenu basemaps;
    basemaps.addAction(QStringLiteral("OpenStreetMap"));

    QWidget window;
    window.setObjectName(QStringLiteral("Window"));
    auto* column = new QVBoxLayout(&window);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);

    auto* bar = new CommandBar(&appMenu);
    bar->setTitle(QStringLiteral(SA_PRODUCT_NAME));
    auto* ribbon = new Ribbon;
    ribbon->addTab(QStringLiteral("Home"));
    RibbonGroup* mapGroup = ribbon->addGroup(QStringLiteral("Map"));
    mapGroup->add(action(&owner, QStringLiteral("Lock View"), "lock"));
    RibbonGroup* overlays = ribbon->addGroup(QStringLiteral("Overlays"));
    overlays->add(action(&owner, QStringLiteral("Overlays"), "layers"));
    overlays->addMenu(QStringLiteral("Elevation Tools"), QStringLiteral("landscape"), QStringLiteral("Elevation"), &basemaps);
    overlays->addMenu(QStringLiteral("Select"), QStringLiteral("lasso_select"), QStringLiteral("Select"), &basemaps);
    RibbonGroup* layers = ribbon->addGroup(QStringLiteral("Layers"));
    layers->add(action(&owner, QStringLiteral("Maps && Favorites"), "map"));
    RibbonGroup* placement = ribbon->addGroup(QStringLiteral("Placement"));
    placement->add(action(&owner, QStringLiteral("Emergency"), "warning"));
    placement->add(action(&owner, QStringLiteral("Point Dropper"), "add_location_alt"));
    placement->addMenu(QStringLiteral("Drawing Tools"), QStringLiteral("edit_square"), QStringLiteral("Draw"), &basemaps);
    placement->add(action(&owner, QStringLiteral("GoTo"), "travel_explore"));
    ribbon->addTab(QStringLiteral("Digital Pointer"));
    ribbon->addTab(QStringLiteral("Plugins"));
    ribbon->addTab(QStringLiteral("Range & Bearing"));
    bar->setTabs(ribbon->tabStrip());
    bar->setUnread(3);
    bar->setConnected(0);
    column->addWidget(bar);
    column->addWidget(ribbon);

    auto* middle = new QHBoxLayout;
    middle->setSpacing(0);
    auto* map = new QWidget;
    map->setAttribute(Qt::WA_StyledBackground);
    map->setStyleSheet(QStringLiteral("background: #3b4a3c;"));
    auto* task = new SidePanel(QStringLiteral("right"));
    auto* chat = new ChatPane([](const QString&) { return true; });
    chat->appendMessage(QStringLiteral("BRAVO-2"), QStringLiteral("At the trailhead, heading north."), false);
    chat->appendMessage(QStringLiteral("You"), QStringLiteral("Copy, meet at the bridge."), true);
    chat->setConnected(2);
    const int chatPage = task->addPage(QStringLiteral("TAK Chat"), chat, QStringLiteral("chat"));
    const int syncPage = task->addPage(QStringLiteral("Contacts"), samplePage(), QStringLiteral("share_location"));
    task->showPage(syncPage);
    task->showPage(chatPage);
    task->setFixedWidth(320);
    auto* contents = new SidePanel(QStringLiteral("left"));
    contents->addPage(QStringLiteral("Overlay Manager"), samplePage(), QStringLiteral("layers"));
    contents->showPage(0);
    contents->setFixedWidth(320);
    middle->addWidget(contents);
    middle->addWidget(map, 1);
    middle->addWidget(task);
    column->addLayout(middle, 1);

    auto* status = new QStatusBar;
    status->setSizeGripEnabled(false);
    status->setFixedHeight(24);
    for (const QString& text : {QStringLiteral("12T WP 15911 43126"), QStringLiteral("6,512  ft MSL")}) {
        auto* l = new QLabel(text);
        l->setProperty("role", "value");
        l->setFont(theme::mono(11));
        status->addWidget(l);
    }
    status->addPermanentWidget(bar->bell());
    status->addPermanentWidget(bar->connected());
    column->addWidget(status);

    window.resize(1400, 760);
    window.show();
    app().processEvents();

    CHECK(bar->search() != nullptr);
    CHECK(bar->bell()->height() <= status->height());
    CHECK(task->openCount() == 2);
    task->closePage(chatPage);
    CHECK(task->openCount() == 1);
    CHECK(task->currentPage() == syncPage);

    if (const QString shot = qEnvironmentVariable("SA_CHROME_SHOT"); !shot.isEmpty()) {
        window.grab().save(shot);
    }
}

class FakeServer : public QObject {
public:
    FakeServer() {
        server_.listen(QHostAddress::LocalHost);
        connect(&server_, &QTcpServer::newConnection, this, [this] {
            while (QTcpSocket* s = server_.nextPendingConnection()) {
                connect(s, &QTcpSocket::readyRead, this, [this, s] { serve(s); });
                connect(s, &QTcpSocket::disconnected, s, &QObject::deleteLater);
                if (s->bytesAvailable() > 0) {
                    serve(s);
                }
            }
        });
    }

    QString base() const { return QStringLiteral("http://127.0.0.1:%1").arg(server_.serverPort()); }
    QStringList paths;
    QHash<QString, QByteArray> files;
    QJsonObject lastBody;

private:
    void serve(QTcpSocket* s) {
        buffers_[s] += s->readAll();
        while (serveOne(s)) {
        }
    }

    bool serveOne(QTcpSocket* s) {
        QByteArray& buf = buffers_[s];
        const qsizetype head = buf.indexOf("\r\n\r\n");
        if (head < 0) {
            return false;
        }
        const QList<QByteArray> lines = buf.left(head).split('\n');
        qsizetype length = 0;
        for (const QByteArray& line : lines) {
            if (line.toLower().startsWith("content-length:")) {
                length = line.mid(15).trimmed().toLongLong();
            }
        }
        if (buf.size() < head + 4 + length) {
            return false;
        }
        const QList<QByteArray> request = lines.value(0).split(' ');
        const QString path = QString::fromLatin1(request.value(1));
        lastBody = QJsonDocument::fromJson(buf.mid(head + 4, length)).object();
        buf.remove(0, head + 4 + length);
        paths << path;
        if (files.contains(path)) {
            const QByteArray raw = files.value(path);
            s->write("HTTP/1.1 200 OK\r\nContent-Length: " + QByteArray::number(raw.size()) + "\r\n\r\n" + raw);
            return true;
        }
        int status = 200;
        QJsonObject out;
        if (path == QStringLiteral("/health")) {
            out = {{QStringLiteral("ok"), true}};
        } else {
            status = 404;
        }
        const QByteArray body = QJsonDocument(out).toJson(QJsonDocument::Compact);
        s->write("HTTP/1.1 " + QByteArray::number(status) + " X\r\nContent-Type: application/json\r\nContent-Length: " +
                 QByteArray::number(body.size()) + "\r\nConnection: keep-alive\r\n\r\n" + body);
        return true;
    }

    QTcpServer server_;
    QHash<QTcpSocket*, QByteArray> buffers_;
};

TEST_CASE("the updater compares versions, reads sums and knows which installs it can replace") {
    CHECK(Updater::newer(QStringLiteral("1.0.15"), QStringLiteral("1.0.14")));
    CHECK(Updater::newer(QStringLiteral("1.1.0"), QStringLiteral("1.0.19")));
    CHECK_FALSE(Updater::newer(QStringLiteral("1.0.14"), QStringLiteral("1.0.14")));
    CHECK_FALSE(Updater::newer(QStringLiteral("1.0.9"), QStringLiteral("1.0.14")));
    CHECK_FALSE(Updater::newer(QStringLiteral("garbage"), QStringLiteral("1.0.14")));
    const QByteArray sums = "fbe985bf2718f53286b3de32be67e249cde7cb4f96daa6d31f03e1c0f7d3f810  " SA_EXECUTABLE "-1.0.14-linux-amd64.deb\n"
                            "FF63D267A70BEDD34BA1406CBE2D09513BB78D600FAD0A1B5FA29958FF9A8841 *" SA_EXECUTABLE "-1.0.14-win-x64-setup.exe\n";
    CHECK(Updater::sumFor(sums, QStringLiteral(SA_EXECUTABLE "-1.0.14-win-x64-setup.exe")) ==
          QStringLiteral("ff63d267a70bedd34ba1406cbe2d09513bb78d600fad0a1b5fa29958ff9a8841"));
    CHECK(Updater::sumFor(sums, QStringLiteral(SA_EXECUTABLE "-1.0.14-win-x64.msi")).isEmpty());
    CHECK(Updater::kindFor(QStringLiteral("C:/Users/a/AppData/Local/Programs/" SA_PRODUCT_SHORT),
                           QStringLiteral("C:\\Users\\A\\AppData\\Local"), QString()) == Updater::Kind::WindowsSetup);
    CHECK(Updater::kindFor(QStringLiteral("C:/Program Files/" SA_PRODUCT_SHORT), QStringLiteral("C:/Users/a/AppData/Local"),
                           QString()) == Updater::Kind::None);
    CHECK(Updater::kindFor(QString(), QString(), QStringLiteral("/nonexistent/" SA_EXECUTABLE ".AppImage")) == Updater::Kind::None);
    CHECK(Updater::assetFor(Updater::Kind::AppImage, QStringLiteral("1.0.15")) ==
          QStringLiteral(SA_EXECUTABLE "-1.0.15-linux-x86_64.AppImage"));
}

TEST_CASE("the updater reads GitHub releases, knows every install kind and retries a version only after a day") {
    CHECK(Updater::latestFrom("{\"tag_name\":\"v0.1.8\",\"draft\":false}") == QStringLiteral("0.1.8"));
    CHECK(Updater::latestFrom("{\"" SA_EXECUTABLE "\":\"9.0.1\"}") == QStringLiteral("9.0.1"));
    CHECK(Updater::latestFrom("{\"tag_name\":\"nightly\"}").isEmpty());
    CHECK(Updater::latestFrom("not json").isEmpty());
    CHECK(Updater::kindFor(QStringLiteral("/opt/" SA_EXECUTABLE "/bin"), QString(), QString(), QStringLiteral("/home/u")) ==
          Updater::Kind::LinuxPackage);
    CHECK(Updater::kindFor(QStringLiteral("/home/u/.local/opt/" SA_EXECUTABLE), QString(), QString(), QStringLiteral("/home/u")) ==
          Updater::Kind::LinuxUser);
    CHECK(Updater::kindFor(QStringLiteral("/home/u/src/build/app"), QString(), QString(), QStringLiteral("/home/u")) ==
          Updater::Kind::None);
    CHECK(Updater::kindFor(QStringLiteral("/Applications/" SA_PRODUCT_SHORT ".app/Contents/MacOS"), QString(), QString(),
                           QStringLiteral("/Users/u")) == Updater::Kind::MacApp);
    CHECK(Updater::posixCommand(Updater::Kind::None, 1, QStringLiteral("b"), QStringLiteral("a")).isEmpty());
    const QStringList win = Updater::windowsCommand(42, QStringLiteral("C:/Users/o'brien/setup.exe"), QStringLiteral("C:/x/tas.exe"));
    CHECK(win.first() == QStringLiteral("powershell.exe"));
    CHECK(win.last().contains(QStringLiteral("$p = 42;")));
    CHECK(win.last().contains(QStringLiteral("'C:/Users/o''brien/setup.exe'")));
    QTemporaryDir dir;
    const QString state = dir.filePath(QStringLiteral("s/update-attempt"));
    const QDateTime now = QDateTime::fromSecsSinceEpoch(1764590400);
    CHECK_FALSE(Updater::triedRecently(state, QStringLiteral("0.1.8"), now));
    Updater::markTried(state, QStringLiteral("0.1.8"), now);
    CHECK(Updater::triedRecently(state, QStringLiteral("0.1.8"), now.addSecs(23 * 3600)));
    CHECK_FALSE(Updater::triedRecently(state, QStringLiteral("0.1.9"), now));
    CHECK_FALSE(Updater::triedRecently(state, QStringLiteral("0.1.8"), now.addSecs(25 * 3600)));
}

#if defined(Q_OS_LINUX)
namespace {

// Runs the update script against a fake release and returns what its install.sh recorded.
QString runUpdateScript(Updater::Kind kind, bool withPkexec) {
    app();
    FakeServer server;
    QTemporaryDir dir;
    const QString record = dir.filePath(QStringLiteral("record"));
    server.files.insert(QStringLiteral("/install.sh"),
                        QStringLiteral("echo \"$TAS_BASE_URL $*\" > '%1'\n").arg(record).toUtf8());
    const QString bin = dir.filePath(QStringLiteral("bin"));
    QDir().mkpath(bin);
    if (withPkexec) {
        QFile stub(bin + QStringLiteral("/pkexec"));
        REQUIRE(stub.open(QIODevice::WriteOnly));
        stub.write("#!/bin/sh\nexec \"$@\"\n");
        stub.close();
        stub.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner);
    }
    qputenv("SA_UPDATE_SCRIPT", (server.base() + QStringLiteral("/install.sh")).toUtf8());
    const QStringList cmd = Updater::posixCommand(kind, 999999999, QStringLiteral("https://example.invalid/v0.1.8"),
                                                  QStringLiteral("/bin/true"));
    qunsetenv("SA_UPDATE_SCRIPT");
    QProcess p;
    QProcessEnvironment env = QProcessEnvironment::systemEnvironment();
    env.insert(QStringLiteral("PATH"), bin + QStringLiteral(":/usr/bin:/bin"));
    p.setProcessEnvironment(env);
    p.start(cmd.first(), cmd.mid(1));
    QElapsedTimer t;
    t.start();
    while (p.state() != QProcess::NotRunning && t.elapsed() < 30000) {
        app().processEvents(QEventLoop::AllEvents, 20);
        p.waitForFinished(20);
    }
    QFile f(record);
    return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).trimmed() : QString();
}

}  // namespace

TEST_CASE("the update script installs a package through pkexec and a user install with --user") {
    CHECK(runUpdateScript(Updater::Kind::LinuxPackage, true) == QStringLiteral("https://example.invalid/v0.1.8"));
    CHECK(runUpdateScript(Updater::Kind::LinuxPackage, false).isEmpty());
    CHECK(runUpdateScript(Updater::Kind::LinuxUser, false) == QStringLiteral("https://example.invalid/v0.1.8 --user"));
}
#endif

#if defined(Q_OS_LINUX)
TEST_CASE("the updater replaces the AppImage it runs from with a verified newer one") {
    app();
    QStandardPaths::setTestModeEnabled(true);
    FakeServer server;
    QTemporaryDir dir;
    const QString image = dir.filePath(QStringLiteral(SA_EXECUTABLE ".AppImage"));
    {
        QFile f(image);
        REQUIRE(f.open(QIODevice::WriteOnly));
        f.write("old");
    }
    const QByteArray fresh = QByteArray(300000, 'z') + "new";
    const QString sum = QString::fromLatin1(QCryptographicHash::hash(fresh, QCryptographicHash::Sha256).toHex());
    server.files.insert(QStringLiteral("/version.json"), "{\"" SA_EXECUTABLE "\":\"9.0.1\"}");
    server.files.insert(QStringLiteral("/dl/SHA256SUMS-" SA_EXECUTABLE "-9.0.1.txt"),
                        (sum + QStringLiteral("  " SA_EXECUTABLE "-9.0.1-linux-x86_64.AppImage\n")).toUtf8());
    server.files.insert(QStringLiteral("/dl/" SA_EXECUTABLE "-9.0.1-linux-x86_64.AppImage"), fresh);
    qputenv("SA_UPDATE_VERSION_URL", (server.base() + QStringLiteral("/version.json")).toUtf8());
    qputenv("SA_UPDATE_BASE", (server.base() + QStringLiteral("/dl")).toUtf8());
    qputenv("APPIMAGE", image.toUtf8());
    QStringList lines;
    Updater updater(QStringLiteral("1.0.14"), [&lines](const QString& l) { lines << l; });
    updater.start(0);
    QElapsedTimer t;
    t.start();
    while (lines.isEmpty() && t.elapsed() < 15000) {
        app().processEvents(QEventLoop::AllEvents, 20);
    }
    qunsetenv("APPIMAGE");
    qunsetenv("SA_UPDATE_VERSION_URL");
    qunsetenv("SA_UPDATE_BASE");
    REQUIRE(lines.size() == 1);
    CHECK(lines.first().contains(QStringLiteral("9.0.1")));
    QFile f(image);
    REQUIRE(f.open(QIODevice::ReadOnly));
    CHECK(f.readAll() == fresh);
    CHECK((QFileInfo(image).permissions() & QFileDevice::ExeOwner));
}
#endif

TEST_CASE("plugin vehicle markers draw every aircraft class, a helicopter, a drone, cameras and a ship") {
    app();
    CHECK(vehicleicons::markerId(QStringLiteral("flight"), QStringLiteral("#22c55e")) == QStringLiteral("vehicle-jet:#22c55e"));
    CHECK(vehicleicons::markerId(QStringLiteral("helicopter"), QStringLiteral("#22c55e")) ==
          QStringLiteral("vehicle-helicopter:#22c55e"));
    CHECK(vehicleicons::markerId(QStringLiteral("widebody"), QStringLiteral("#ffffff")) == QStringLiteral("vehicle-widebody:#ffffff"));
    CHECK(vehicleicons::markerId(QStringLiteral("fighter"), QStringLiteral("#ffb800")) == QStringLiteral("vehicle-fastjet:#ffb800"));
    CHECK(vehicleicons::markerId(QStringLiteral("vessel"), QStringLiteral("#3b82f6")) == QStringLiteral("vehicle-ship:#3b82f6"));
    CHECK(vehicleicons::markerId(QStringLiteral("cctv"), QStringLiteral("#22d3ee")) == QStringLiteral("vehicle-camera:#22d3ee"));
    CHECK(vehicleicons::markerId(QStringLiteral("tak-ball:#00ffff"), QString()) == QStringLiteral("tak-ball:#00ffff"));
    const std::array kinds{"widebody", "jet", "bizjet", "turboprop", "plane", "glider", "fastjet", "helicopter", "drone", "camera", "alpr", "ship"};
    QImage sheet(static_cast<int>(kinds.size()) * 64, 64, QImage::Format_ARGB32_Premultiplied);
    sheet.fill(QColor(0x33, 0x33, 0x33));
    QPainter p(&sheet);
    int i = 0;
    std::map<std::string, int> area;
    for (const char* kind : kinds) {
        const QImage img = vehicleicons::image(QStringLiteral("vehicle-%1:#f97316").arg(QLatin1String(kind)), 26.0, 2.0);
        int opaque = 0;
        for (int y = 0; y < img.height(); ++y) {
            for (int x = 0; x < img.width(); ++x) {
                opaque += qAlpha(img.pixel(x, y)) > 128 ? 1 : 0;
            }
        }
        INFO(kind);
        CHECK(opaque > img.width() * img.height() / 12);
        area[kind] = opaque;
        p.drawImage(i++ * 64 + 6, 6, img);
    }
    p.end();
    CHECK(area["widebody"] > area["jet"]);
    CHECK(area["jet"] > area["bizjet"]);
    if (const QString shot = qEnvironmentVariable("SA_VEHICLE_SHOT"); !shot.isEmpty()) {
        sheet.save(shot);
    }
}

TEST_CASE("a first launch opens over the user's area from the location service, else from the time zone") {
    const auto place = StartLocation::fromWhereAmI(
        R"({"lat":39.73915,"lon":-104.9847,"city":"Denver","region":"Colorado","country":"US","timezone":"America/Denver"})");
    REQUIRE(place.has_value());
    CHECK(place->lat == 39.73915);
    CHECK(place->lon == -104.9847);
    CHECK(place->rangeM == StartLocation::kNetworkRangeM);
    CHECK(place->label == QStringLiteral("Denver, Colorado, US"));
    CHECK_FALSE(StartLocation::fromWhereAmI(R"({"lat":null,"lon":null,"country":"US"})").has_value());
    CHECK_FALSE(StartLocation::fromWhereAmI(R"({"lat":0,"lon":0})").has_value());
    CHECK_FALSE(StartLocation::fromWhereAmI("not json").has_value());

    const auto la = StartLocation::fromTimeZone("America/Los_Angeles");
    REQUIRE(la.has_value());
    CHECK(std::abs(la->lat - 34.05) < 0.01);
    CHECK(std::abs(la->lon + 118.24) < 0.01);
    CHECK(la->rangeM == StartLocation::kTimeZoneRangeM);
    CHECK(StartLocation::fromTimeZone("Europe/Berlin").has_value());
    CHECK(StartLocation::fromTimeZone("Australia/Sydney").has_value());
    CHECK_FALSE(StartLocation::fromTimeZone("Mars/Olympus_Mons").has_value());

    app();
    FakeServer server;
    server.files.insert(QStringLiteral("/whereami"), R"({"lat":44.06,"lon":-121.31,"city":"Bend","region":"Oregon","country":"US"})");
    const auto run = [](const QString& url) {
        qputenv("SA_WHEREAMI_URL", url.toUtf8());
        StartLocation locator;
        std::optional<StartPlace> got;
        bool done = false;
        locator.locate([&](std::optional<StartPlace> p) {
            got = std::move(p);
            done = true;
        });
        QElapsedTimer t;
        t.start();
        while (!done && t.elapsed() < 8000) {
            app().processEvents(QEventLoop::AllEvents, 20);
        }
        qunsetenv("SA_WHEREAMI_URL");
        return got;
    };
    const auto bend = run(server.base() + QStringLiteral("/whereami"));
    REQUIRE(bend.has_value());
    CHECK(bend->label == QStringLiteral("Bend, Oregon, US"));
    const auto fallback = run(server.base() + QStringLiteral("/missing"));
    CHECK(fallback.has_value() == StartLocation::fromSystemTimeZone().has_value());
}

TEST_CASE("the notifications box stays on the title bar when every notice is read, deleted or cleared") {
    app();
    app().setStyleSheet(theme::styleSheet());
    QMenu appMenu;
    CommandBar bar(&appMenu);
    bar.resize(1200, 40);
    bar.show();
    bar.setUnread(3);
    CHECK(bar.bell()->isVisible());
    CHECK(bar.bell()->text() == QStringLiteral("3"));
    bar.setUnread(0);
    CHECK(bar.bell()->isVisible());
    CHECK(bar.bell()->text() == QStringLiteral("0"));
    CHECK_FALSE(bar.bell()->property("unread").toBool());
}

TEST_CASE("a disabled primary button does not look like one you can press") {
    app();
    app().setStyleSheet(theme::styleSheet());
    auto fill = [](QPushButton& b) {
        b.resize(160, 30);
        b.ensurePolished();
        const QImage shot = b.grab().toImage();
        return QColor(shot.pixel(5, shot.height() / 2));
    };
    QPushButton on(QStringLiteral("Watch live video"));
    on.setProperty("role", "primary");
    QPushButton off(QStringLiteral("Watch live video"));
    off.setProperty("role", "primary");
    off.setEnabled(false);
    const QColor live = fill(on);
    const QColor dead = fill(off);
    const auto distance = [](const QColor& a, const QColor& b) {
        return std::abs(a.red() - b.red()) + std::abs(a.green() - b.green()) + std::abs(a.blue() - b.blue());
    };
    CHECK(distance(live, theme::kAccentWash) <= 12);
    CHECK(distance(dead, live) > 40);
}

TEST_CASE("every Contents toggle shows its check box, its kind and its name") {
    app();
    QFontDatabase::addApplicationFont(QStringLiteral(":/fonts/AtkinsonHyperlegible-Regular.ttf"));
    app().setStyleSheet(theme::styleSheet());
    QObject owner;
    LayersPanel panel;
    panel.addGroup(QStringLiteral("Points of interest"));
    const std::vector<std::pair<QString, QString>> rows{{QStringLiteral("Trailheads"), QStringLiteral("directions_walk")},
                                                        {QStringLiteral("Mountain peaks && summits"), QStringLiteral("mountain_flag")},
                                                        {QStringLiteral("Boat launches && marinas"), QStringLiteral("directions_boat")},
                                                        {QStringLiteral("Helipads && airstrips"), QStringLiteral("flight")}};
    for (const auto& [label, icon] : rows) {
        auto* a = new QAction(label, &owner);
        a->setCheckable(true);
        a->setChecked(label.startsWith(QLatin1String("Trail")));
        panel.addLayer(label, a, QString(), icon);
    }
    panel.addGroup(QStringLiteral("Overlays"));
    auto* grid = new QAction(&owner);
    grid->setCheckable(true);
    panel.addLayer(QStringLiteral("UTM / MGRS grid"), grid, QString(), QStringLiteral("grid_4x4"));
    panel.resize(300, 320);
    panel.show();
    app().processEvents();
    int rowsWithKind = 0;
    for (QPushButton* row : panel.findChildren<QPushButton*>()) {
        if (row->property("role").toString() == QLatin1String("layer")) {
            CHECK(row->findChildren<QLabel*>().size() == 3);
            ++rowsWithKind;
        }
    }
    CHECK(rowsWithKind == 5);
    if (const QString shot = qEnvironmentVariable("SA_CONTENTS_SHOT"); !shot.isEmpty()) {
        panel.grab().save(shot);
    }
}

namespace {

void mouse(QWidget& w, QEvent::Type type, const QPointF& at) {
    const Qt::MouseButton button = type == QEvent::MouseMove ? Qt::NoButton : Qt::LeftButton;
    const Qt::MouseButtons held = type == QEvent::MouseButtonRelease ? Qt::NoButton : Qt::LeftButton;
    QMouseEvent e(type, at, w.mapToGlobal(at), button, held, Qt::NoModifier);
    QApplication::sendEvent(&w, &e);
}

}  // namespace

TEST_CASE("the tilt gauge toggles on a click, follows a drag and stops when locked") {
    app();
    MapControls controls;
    std::vector<double> asked;
    QObject::connect(&controls, &MapControls::pitchRequested, [&](double pitch) { asked.push_back(pitch); });
    const QPointF pivot(8.0, 294.0);
    const QPointF up = pivot + QPointF(2.0, -24.0);
    mouse(controls, QEvent::MouseButtonPress, up);
    mouse(controls, QEvent::MouseButtonRelease, up);
    REQUIRE(asked.size() == 1);
    CHECK(asked.back() == -55.0);

    mouse(controls, QEvent::MouseButtonPress, up);
    mouse(controls, QEvent::MouseMove, pivot + QPointF(18.0, -18.0));
    CHECK(std::abs(asked.back() + 45.0) < 0.5);
    mouse(controls, QEvent::MouseMove, pivot + QPointF(24.0, 0.0));
    CHECK(asked.back() == -1.0);
    mouse(controls, QEvent::MouseButtonRelease, pivot + QPointF(24.0, 0.0));
    const std::size_t count = asked.size();

    controls.setLocked(true);
    mouse(controls, QEvent::MouseButtonPress, up);
    mouse(controls, QEvent::MouseButtonRelease, up);
    CHECK(asked.size() == count);
}

TEST_CASE("holding the location card turns the location off and a click does not") {
    app();
    LocationCard card;
    int cleared = 0;
    int centred = 0;
    QObject::connect(&card, &LocationCard::clearLocationRequested, [&] { ++cleared; });
    QObject::connect(&card, &LocationCard::centreRequested, [&] { ++centred; });
    const auto hold = [&](int ms) {
        mouse(card, QEvent::MouseButtonPress, {5.0, 5.0});
        QElapsedTimer t;
        t.start();
        while (t.elapsed() < ms) {
            QApplication::processEvents(QEventLoop::AllEvents, 20);
        }
        mouse(card, QEvent::MouseButtonRelease, {5.0, 5.0});
    };
    LocationCard::State s;
    s.located = true;
    s.noGps = true;
    card.setState(s);
    hold(20);
    CHECK(cleared == 0);
    CHECK(centred == 1);
    hold(900);
    CHECK(cleared == 1);
    CHECK(centred == 1);
    s.noGps = false;
    card.setState(s);
    hold(900);
    CHECK(cleared == 2);
    s.located = false;
    card.setState(s);
    hold(900);
    CHECK(cleared == 2);
}
