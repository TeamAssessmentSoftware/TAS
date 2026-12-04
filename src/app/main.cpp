
#include <QAbstractScrollArea>
#include <QAbstractSpinBox>
#include <QApplication>
#include <QComboBox>
#include <QPalette>
#include <QDialog>
#include <QCommandLineParser>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QFontDatabase>
#include <QIcon>
#include <QImage>
#include <QMessageBox>
#include <QOpenGLContext>
#include <QPixmap>
#include <QScroller>
#include <QSettings>
#include <QStandardPaths>
#include <QSurfaceFormat>
#include <QTemporaryDir>
#include <QTimer>

#include <algorithm>
#include <algorithm>
#include <cstdlib>

#if !defined(_WIN32)
#include <climits>
#include <sys/resource.h>
#include <unistd.h>
#endif
#include <memory>
#include <optional>

#include "AppLog.h"
#include "Product.h"
#include "MainWindow.h"
#include "Resilience.h"
#include "Theme.h"
#include "ExternalLinks.h"
#include "sa/net/Certificates.h"
#ifdef SA_HAS_ENGINE
#include "EngineView.h"
#include "sa/gis/VectorIO.h"
#include "sa/map/MapFacade.h"
#endif

namespace {

class TouchScrolling final : public QObject {
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() == QEvent::Polish) {
            if (auto* area = qobject_cast<QAbstractScrollArea*>(watched);
                area != nullptr && !area->property("touchScroll").toBool()) {
                area->setProperty("touchScroll", true);
                QScroller::grabGesture(area->viewport(), QScroller::TouchGesture);
            }
        }
        return false;
    }
};

// Sends the wheel past a dropdown or number box that has no focus.
class WheelGuard final : public QObject {
public:
    using QObject::QObject;

protected:
    bool eventFilter(QObject* watched, QEvent* event) override {
        if (event->type() != QEvent::Wheel) {
            return false;
        }
        auto* widget = qobject_cast<QWidget*>(watched);
        if (widget == nullptr || widget->hasFocus() ||
            (qobject_cast<QComboBox*>(widget) == nullptr && qobject_cast<QAbstractSpinBox*>(widget) == nullptr)) {
            return false;
        }
        if (QWidget* parent = widget->parentWidget()) {
            QCoreApplication::sendEvent(parent, event);
        }
        return true;
    }
};

void raiseOpenFileLimit() {
#if !defined(_WIN32)
    rlimit limit{};
    if (getrlimit(RLIMIT_NOFILE, &limit) != 0) {
        return;
    }
    rlim_t wanted = limit.rlim_max;
#if defined(__APPLE__)
    wanted = std::min<rlim_t>(wanted, OPEN_MAX);
#endif
    if (wanted > limit.rlim_cur) {
        limit.rlim_cur = wanted;
        setrlimit(RLIMIT_NOFILE, &limit);
    }
#endif
}

void adoptEarlierName(const QString& earlier) {
    QSettings now;
    if (!now.allKeys().isEmpty()) {
        return;
    }
    QSettings before(QStringLiteral(SA_ORGANIZATION), earlier);
    for (const QString& key : before.allKeys()) {
        now.setValue(key, before.value(key));
    }
    now.sync();
    for (const auto location : {QStandardPaths::AppDataLocation, QStandardPaths::AppLocalDataLocation}) {
        const QString dir = QStandardPaths::writableLocation(location);
        const QString old = QFileInfo(dir).dir().filePath(earlier);
        if (!dir.isEmpty() && !QFileInfo::exists(dir) && QFileInfo::exists(old)) {
            QDir().rename(old, dir);
        }
    }
}

}  // namespace

int main(int argc, char** argv) {
    if (const int code = sa::app::resilience::supervise(argc, argv); code >= 0) {
        return code;
    }
    raiseOpenFileLimit();
    sa::app::noteLaunchEnvironment();
#if defined(__linux__) || defined(__APPLE__)
    if (std::getenv("SSL_CERT_FILE") == nullptr) {
        if (const auto bundle = sa::net::systemCertificateBundle()) {
            setenv("SSL_CERT_FILE", bundle->c_str(), 0);
        }
    }
#endif
#if defined(__linux__)
    if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
        const bool wayland = !qEnvironmentVariableIsEmpty("WAYLAND_DISPLAY") || qgetenv("XDG_SESSION_TYPE") == "wayland";
        qputenv("QT_QPA_PLATFORM", wayland ? "wayland;xcb" : "xcb;wayland");
    }
#endif
    // Asks for a core profile before the app exists.
    QSurfaceFormat fmt;
    fmt.setRenderableType(QSurfaceFormat::OpenGL);
    fmt.setProfile(QSurfaceFormat::CoreProfile);
    fmt.setVersion(4, 1);
    fmt.setDepthBufferSize(24);
    fmt.setStencilBufferSize(8);
    QSurfaceFormat::setDefaultFormat(fmt);

    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral(SA_PRODUCT_SHORT));
    app.setDesktopFileName(QStringLiteral(SA_EXECUTABLE));
    app.setOrganizationName(QStringLiteral(SA_ORGANIZATION));
    app.setApplicationVersion(QStringLiteral(SA_VERSION));
    adoptEarlierName(QStringLiteral(SA_EARLIER_SHORT));
    app.setWindowIcon(QIcon(QStringLiteral(":/ui/app-icon.png")));
    sa::app::installLogFile();
    app.setStyle(sa::app::theme::makeStyle());
    app.setStyleSheet(sa::app::theme::styleSheet());
    app.installEventFilter(new TouchScrolling(&app));
    app.installEventFilter(new WheelGuard(&app));
    {
        QPalette palette = app.palette();
        palette.setColor(QPalette::PlaceholderText, QColor(0xD2, 0xD6, 0xDA));
        app.setPalette(palette);
    }
    for (const char* face : {":/fonts/AtkinsonHyperlegible-Regular.ttf", ":/fonts/AtkinsonHyperlegible-Bold.ttf",
                             ":/fonts/AtkinsonHyperlegible-Italic.ttf"}) {
        QFontDatabase::addApplicationFont(QString::fromLatin1(face));
    }
#ifdef SA_HAS_ENGINE
    if (QFile labelFont(QStringLiteral(":/fonts/AtkinsonHyperlegible-Regular.ttf")); labelFont.open(QIODevice::ReadOnly)) {
        const QByteArray bytes = labelFont.readAll();
        const auto* data = reinterpret_cast<const std::uint8_t*>(bytes.constData());
        sa::map::setLabelFont(std::vector<std::uint8_t>(data, data + bytes.size()));
    }
#endif
    app.setFont(sa::app::theme::ui());

    // Saves a picture of the window and exits.
    QCommandLineParser parser;
    parser.setApplicationDescription(QStringLiteral(SA_PRODUCT_NAME));
    parser.addHelpOption();
    parser.addVersionOption();
    const QCommandLineOption shot({QStringLiteral("shot")},
                                  QStringLiteral("Render one frame to <file> and exit."),
                                  QStringLiteral("file"));
    const QCommandLineOption night({QStringLiteral("night")}, QStringLiteral("Night mode for this run: off, dim or red."),
                                   QStringLiteral("mode"));
    const QCommandLineOption legend({QStringLiteral("legend")}, QStringLiteral("Show the map legend of the GIS layers."));
    const QCommandLineOption printPdf({QStringLiteral("print")},

                                      QStringLiteral("With --shot, also save the Print Layout of the map to <file>."),
                                      QStringLiteral("file"));
    const QCommandLineOption shotSize({QStringLiteral("shot-size")},
                                      QStringLiteral("Window size for --shot, e.g. 1600x900."),
                                      QStringLiteral("WxH"), QStringLiteral("1600x900"));
    const QCommandLineOption shotFrames({QStringLiteral("shot-frames")},
                                        QStringLiteral("With --shot, also save <n> half-size frames after it, --shot-every apart."),
                                        QStringLiteral("n"), QStringLiteral("0"));
    const QCommandLineOption shotEvery({QStringLiteral("shot-every")},
                                       QStringLiteral("Milliseconds between --shot-frames (default 100)."), QStringLiteral("ms"),
                                       QStringLiteral("100"));
    const QCommandLineOption shotDelay(
        {QStringLiteral("shot-delay")},
        QStringLiteral("Milliseconds to settle before capturing (default 1200)."),
        QStringLiteral("ms"), QStringLiteral("1200"));
    const QCommandLineOption basemap({QStringLiteral("basemap")},
                                     QStringLiteral("Basemap id to open with, e.g. topo."),
                                     QStringLiteral("id"));
    // An external receiver from the command line.
    const QCommandLineOption gnssReplay({QStringLiteral("gnss-replay")},
                                        QStringLiteral("Replay an NMEA log as a connected receiver."),
                                        QStringLiteral("file"));
    const QCommandLineOption myLocation({QStringLiteral("location")},
                                        QStringLiteral("Set your location by hand for this run, e.g. \"47.05 -104.78\" or MGRS."),
                                        QStringLiteral("text"));
    const QCommandLineOption gpsType({QStringLiteral("gps")},
                                     QStringLiteral("GPS type: off, external (search for a receiver) or internal (Windows location)."),
                                     QStringLiteral("type"));
    const QCommandLineOption gnssPort({QStringLiteral("gnss-port")},
                                      QStringLiteral("Connect a serial receiver, e.g. COM3."),
                                      QStringLiteral("port"));
    const QCommandLineOption gnssBaud({QStringLiteral("gnss-baud")},
                                      QStringLiteral("Baud rate for --gnss-port; 0 finds it (default)."),
                                      QStringLiteral("rate"), QStringLiteral("0"));
    // What the search box does, from the command line.
    const QCommandLineOption goTo({QStringLiteral("goto")},
                                  QStringLiteral("Go to a coordinate, e.g. \"12T 514739 4949332\"."),
                                  QStringLiteral("text"));
    // The Contents pane's boxes and the ribbon's tools, from the command line.
    const QCommandLineOption overlay({QStringLiteral("overlay")},
                                     QStringLiteral("Switch an overlay on: graticule, utm, slopeAngle, slopeAspect, "
                                                    "buildings, trees or sky. Repeatable."),
                                     QStringLiteral("key"));
    const QCommandLineOption viewshed({QStringLiteral("viewshed")},
                                      QStringLiteral("Compute the viewshed from a coordinate, as if it had been "
                                                     "clicked."),
                                      QStringLiteral("text"));
    const QCommandLineOption downloadArea({QStringLiteral("download-area")},
                                          QStringLiteral("Save an area for offline use: \"south, west, north, east\". "
                                                         "With --shot, the picture waits for it to finish."),
                                          QStringLiteral("box"));
    const QCommandLineOption downloadZoom({QStringLiteral("download-zoom")},
                                          QStringLiteral("The map zoom range for --download-area, e.g. 0-13."),
                                          QStringLiteral("range"));
    const QCommandLineOption downloadBasemap({QStringLiteral("download-basemap")},
                                             QStringLiteral("The basemap --download-area saves, or none."),
                                             QStringLiteral("id"));
    const QCommandLineOption downloadTerrain({QStringLiteral("download-terrain")},
                                             QStringLiteral("The deepest terrain zoom --download-area saves, or off."),
                                             QStringLiteral("zoom"));
    const QCommandLineOption downloadTo({QStringLiteral("download-to")},
                                        QStringLiteral("The folder --download-area saves into."),
                                        QStringLiteral("dir"));
    const QCommandLineOption tak({QStringLiteral("tak")},
                                 QStringLiteral("Connect to a TAK server's relay."),
                                 QStringLiteral("url"));
    const QCommandLineOption link({QStringLiteral("open-link")},
                                  QStringLiteral("Open a geo: link."),
                                  QStringLiteral("url"));
    const QCommandLineOption pointInfo({QStringLiteral("point-info")},
                                       QStringLiteral("Show Point Info for a coordinate, as if it had been clicked."),
                                       QStringLiteral("text"));
    const QCommandLineOption measure({QStringLiteral("measure")},
                                     QStringLiteral("Measure along coordinates separated by semicolons, after the "
                                                    "tool's name: \"area; 43.70, -110.80; 43.72, -110.75; 43.69, "
                                                    "-110.74\". Distance, area or bearing."),
                                     QStringLiteral("tool; points"));
    const QCommandLineOption profile({QStringLiteral("profile")},
                                     QStringLiteral("Take the elevation profile along two or more coordinates "
                                                    "separated by semicolons, as if the line had been drawn."),
                                     QStringLiteral("points"));
    // Opens archives from the command line.
    const QCommandLineOption mapArchive({QStringLiteral("map-archive")},
                                        QStringLiteral("Open a PMTiles map archive as the basemap."),
                                        QStringLiteral("file"));
    const QCommandLineOption terrainArchive(
        {QStringLiteral("terrain-archive")},
        QStringLiteral("Open a terrarium DEM archive as elevation. Repeatable."), QStringLiteral("file"));
    const QCommandLineOption tileset({QStringLiteral("tileset")},
                                     QStringLiteral("Add a 3D Tiles tileset: a tileset.json URL or path. Repeatable."),
                                     QStringLiteral("uri"));
    // The camera's distance and tilt.
    const QCommandLineOption range({QStringLiteral("range")},
                                   QStringLiteral("Camera distance in meters, after --goto."),
                                   QStringLiteral("meters"));
    const QCommandLineOption pitch({QStringLiteral("pitch")},
                                   QStringLiteral("Camera tilt in degrees; -90 looks straight down."),
                                   QStringLiteral("degrees"));
    // Which panes a screenshot shows, whatever the last session left open.
    const QCommandLineOption panel({QStringLiteral("panel")},
                                   QStringLiteral("Show a pane: %1.").arg(sa::app::MainWindow::panelNames().join(QStringLiteral(", "))),
                                   QStringLiteral("name"));
    const QCommandLineOption uas({QStringLiteral("uas")},
                                 QStringLiteral("Connect the UAS Tool: udp[:port], udpout:host[:port], tcp:host[:port] "
                                                "or serial:port[:baud]."),
                                 QStringLiteral("link"));
    const QCommandLineOption open({QStringLiteral("open")},
                                  QStringLiteral("Add GIS data: GeoJSON, KML, GPX, Shapefile, GeoPackage, CSV and more. "
                                                 "Repeatable."),
                                  QStringLiteral("file"));
    const QCommandLineOption project({QStringLiteral("project")}, QStringLiteral("Open a project file."),
                                     QStringLiteral("file"));
    const QCommandLineOption tab({QStringLiteral("tab")}, QStringLiteral("Show a ribbon tab: home, digital, plugins, range, analysis or offline."),
                                 QStringLiteral("name"));
    const QCommandLineOption tool({QStringLiteral("tool")}, QStringLiteral("Open a geoprocessing tool by id, e.g. buffer."),
                                  QStringLiteral("id"));
    const QCommandLineOption runTool({QStringLiteral("run-tool")},
                                     QStringLiteral("Open a geoprocessing tool by id and run it with its defaults."),
                                     QStringLiteral("id"));
    const QCommandLineOption style({QStringLiteral("symbolise")},
                                   QStringLiteral("Style the last layer added: graduated:<field>[:ramp], "
                                                  "categories:<field>[:ramp], single, or labels:<field>. Repeatable."),
                                   QStringLiteral("spec"));
    const QCommandLineOption addressAt({QStringLiteral("address-at")},
                                       QStringLiteral("With --shot, print the address point nearest a coordinate."),
                                       QStringLiteral("text"));
    const QCommandLineOption allowPlugin({QStringLiteral("allow-plugin")},
                                         QStringLiteral("With --shot, let a plugin run without asking. Repeatable."),
                                         QStringLiteral("id"));
    parser.addOption(allowPlugin);
    parser.addOption(addressAt);
    parser.addOption(style);
    parser.addOption(open);
    parser.addOption(project);
    parser.addOption(tab);
    parser.addOption(tool);
    parser.addOption(runTool);
    parser.addOption(panel);
    parser.addOption(goTo);
    parser.addOption(range);
    parser.addOption(pitch);
    parser.addOption(overlay);
    parser.addOption(viewshed);
    parser.addOption(profile);
    parser.addOption(measure);
    parser.addOption(pointInfo);
    parser.addOption(downloadArea);
    parser.addOption(tak);
    parser.addOption(downloadZoom);
    parser.addOption(downloadBasemap);
    parser.addOption(downloadTerrain);
    const QCommandLineOption downloadAddresses({QStringLiteral("download-addresses")},
                                               QStringLiteral("Whether --download-area also saves address points: on or off."),
                                               QStringLiteral("on|off"));
    parser.addOption(downloadAddresses);
    parser.addOption(downloadTo);
    parser.addOption(mapArchive);
    parser.addOption(terrainArchive);
    parser.addOption(tileset);
    parser.addOption(gnssReplay);
    parser.addOption(myLocation);
    parser.addOption(gpsType);
    parser.addOption(gnssPort);
    parser.addOption(gnssBaud);
    parser.addOption(shot);
    parser.addOption(uas);
    parser.addOption(shotSize);
    parser.addOption(printPdf);
    parser.addOption(night);
    parser.addOption(legend);
    parser.addOption(shotDelay);
    parser.addOption(shotFrames);
    parser.addOption(shotEvery);
    parser.addOption(basemap);
    parser.addOption(link);
    parser.addPositionalArgument(QStringLiteral("link"),
                                 QStringLiteral("A geo: link to open, as a URL handler passes one."));
    parser.process(app);

    // A screenshot starts from a clean slate and leaves nothing behind.
    std::optional<QTemporaryDir> shotSettings;
    if (parser.isSet(shot)) {
        shotSettings.emplace();
        QSettings::setDefaultFormat(QSettings::IniFormat);
        QSettings::setPath(QSettings::IniFormat, QSettings::UserScope, shotSettings->path());
    }

#ifdef SA_HAS_ENGINE
#if defined(__linux__)
    if (QOpenGLContext probe; !probe.create() && QGuiApplication::platformName() == QLatin1String("wayland") &&
                              !qEnvironmentVariableIsEmpty("DISPLAY") && qEnvironmentVariableIsEmpty("SA_TRIED_XCB")) {
        qWarning("desktop OpenGL is not available on Wayland here; starting on X11 instead");
        setenv("QT_QPA_PLATFORM", "xcb", 1);
        setenv("SA_TRIED_XCB", "1", 1);
        char self[PATH_MAX];
        const ssize_t n = readlink("/proc/self/exe", self, sizeof self - 1);
        if (n > 0) {
            self[n] = '\0';
            sa::app::resilience::keepForExec();
            execv(self, argv);
        }
    }
#endif
    if (QOpenGLContext probe; !probe.create()) {
        qCritical(SA_PRODUCT_NAME " needs OpenGL 4.1; the graphics driver offered no usable OpenGL");
        if (!parser.isSet(shot)) {
            QMessageBox::critical(nullptr, QStringLiteral(SA_PRODUCT_NAME),
                                  sa::app::EngineView::openGlRequirement(QStringLiteral("no usable OpenGL")));
        }
        return 1;
    }
    sa::gis::initialiseGdal(QDir(QCoreApplication::applicationDirPath()).filePath(QStringLiteral("data")).toStdString());
    struct StopEngineThreads {
        StopEngineThreads() = default;
        StopEngineThreads(const StopEngineThreads&) = delete;
        StopEngineThreads& operator=(const StopEngineThreads&) = delete;
        ~StopEngineThreads() { sa::map::shutdownEngine(); }
    } stopEngineThreads;
#endif
    sa::app::MainWindow window;
    // Screenshot settings are not saved.
    if (parser.isSet(shot)) window.setRemembering(false);
    if (parser.isSet(shot)) window.setScripted(true);
    if (!parser.isSet(shot)) window.restoreSession();
    if (parser.isSet(project)) window.openProject(parser.value(project));
    for (const QString& file : parser.values(open)) window.openData(file);
    for (const QString& spec : parser.values(style)) window.styleActive(spec);
    if (parser.isSet(tab)) window.showTab(parser.value(tab));
    if (parser.isSet(uas)) window.connectUas(parser.value(uas));
    if (parser.isSet(night)) window.setNightMode(parser.value(night));
    if (parser.isSet(legend)) window.showMapLegend(true);

    if (parser.isSet(shot)) {
        for (const QString& id : parser.values(allowPlugin)) window.allowPluginForThisRun(id);
    }
    if (parser.isSet(tool)) window.openTool(parser.value(tool), false);
    if (parser.isSet(basemap)) window.openBasemap(parser.value(basemap));
    for (const QString& file : parser.values(terrainArchive)) window.openTerrainArchive(file);
    for (const QString& uri : parser.values(tileset)) window.addTileset(uri);
    if (parser.isSet(mapArchive)) window.openMapArchive(parser.value(mapArchive));
    if (parser.isSet(goTo)) window.goToText(parser.value(goTo));
    for (const QString& url : parser.values(link)) window.openDeepLink(url);
    for (const QString& argument : parser.positionalArguments()) {
        if (argument.startsWith(QLatin1String("geo:"), Qt::CaseInsensitive)) {
            window.openDeepLink(argument);
        }
#ifdef SA_HAS_ENGINE
        if (argument.endsWith(QLatin1String(SA_PACKAGE_SUFFIX), Qt::CaseInsensitive)) {
            QTimer::singleShot(500, &window, [&window, argument] { window.installPlugin(argument); });
        }
#endif
    }
    if (parser.isSet(range) || parser.isSet(pitch)) {
        const auto number = [&parser](const QCommandLineOption& option) -> std::optional<double> {
            bool ok = false;
            const double value = parser.value(option).toDouble(&ok);
            return parser.isSet(option) && ok ? std::optional<double>(value) : std::nullopt;
        };
        window.setView(number(range), number(pitch));
    }
    for (const QString& key : parser.values(overlay)) window.setOverlay(key, true);
    if (parser.isSet(panel) && !window.showPanel(parser.value(panel))) {
        qWarning("--panel %s: no such pane; use one of %s", qPrintable(parser.value(panel)),
                 qPrintable(sa::app::MainWindow::panelNames().join(QStringLiteral(", "))));
    }
    if (parser.isSet(viewshed)) window.viewshedFromText(parser.value(viewshed));
    if (parser.isSet(profile)) window.profileFromText(parser.value(profile));
    if (parser.isSet(measure)) window.measureFromText(parser.value(measure));
    if (parser.isSet(pointInfo)) window.pointInfoFromText(parser.value(pointInfo));
    if (parser.isSet(runTool)) window.openTool(parser.value(runTool), true);
    if (parser.isSet(tak)) {
        window.connectTak(parser.value(tak));
    }
    if (parser.isSet(downloadArea)) {
        if (parser.isSet(downloadAddresses)) {
            window.setDownloadAddresses(parser.value(downloadAddresses) != QStringLiteral("off"));
        }
        const bool started = window.downloadAreaFromText(parser.value(downloadArea), parser.value(downloadZoom),
                                                         parser.value(downloadBasemap), parser.value(downloadTerrain),
                                                         parser.value(downloadTo));
        if (!started) {
            qWarning("the download did not start");
        }
    }
    if (parser.isSet(gpsType)) {
        window.setGpsType(parser.value(gpsType));
    }
    if (parser.isSet(myLocation) && !window.setMyLocation(parser.value(myLocation))) {
        qWarning("--location: not a coordinate");
    }
    if (parser.isSet(gnssReplay)) {
        window.replayGnssLog(parser.value(gnssReplay));
    } else if (parser.isSet(gnssPort)) {
        window.connectGnssPort(parser.value(gnssPort), parser.value(gnssBaud).toInt());
    }

    if (parser.isSet(shot)) {
        const QStringList wh = parser.value(shotSize).split(QLatin1Char('x'));
        if (wh.size() == 2) {
            window.resize(wh[0].toInt(), wh[1].toInt());
        }
        // Takes neither the focus nor the pointer.
        window.setAttribute(Qt::WA_ShowWithoutActivating);
        window.setWindowFlags(window.windowFlags() | Qt::WindowDoesNotAcceptFocus | Qt::WindowTransparentForInput |
                              Qt::WindowStaysOnBottomHint);
        window.show();

        // Waits until the map has loaded.
        const int minDelayMs = parser.value(shotDelay).toInt();
        constexpr qint64 kDeadlineMs = 120000;
        QElapsedTimer clock;
        clock.start();
        auto* poll = new QTimer(&app);
        QObject::connect(poll, &QTimer::timeout, &app, [&, poll] {
            const bool settled = window.mapSettled() && !window.downloading();
            if (clock.elapsed() < minDelayMs || (!settled && clock.elapsed() < kDeadlineMs)) {
                return;
            }
            poll->stop();
            if (!settled) {
                qWarning("the map was still loading after %lld s; capturing it anyway", kDeadlineMs / 1000);
            }
            if (parser.isSet(addressAt)) {
                QFile out(parser.value(shot) + QStringLiteral(".address.txt"));
                if (out.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                    out.write(window.addressAtText(parser.value(addressAt)).toUtf8());
                }
            }
            const QString path = parser.value(shot);
            QDir().mkpath(QFileInfo(path).absolutePath());
            // Includes the map in the picture.
            bool ok = window.grabWithMap().save(path);
            qInfo("%s %s", ok ? "wrote" : "FAILED to write", qUtf8Printable(path));
            for (QWidget* top : QApplication::topLevelWidgets()) {
                if (auto* dialog = qobject_cast<QDialog*>(top); dialog != nullptr && dialog->isVisible()) {
                    const QFileInfo info(path);
                    dialog->grab().save(info.dir().filePath(info.completeBaseName() + QStringLiteral("-dialog.png")));
                }
            }
            if (parser.isSet(printPdf)) {
                const bool printed = window.printLayout(parser.value(printPdf));
                qInfo("%s %s", printed ? "wrote" : "FAILED to write", qUtf8Printable(parser.value(printPdf)));
                ok = ok && printed;
            }
            const int frames = std::max(0, parser.value(shotFrames).toInt());
            if (frames == 0) {
                app.exit(ok ? 0 : 1);
                return;
            }
            auto* film = new QTimer(&app);
            auto taken = std::make_shared<int>(0);
            QObject::connect(film, &QTimer::timeout, &app, [&, film, taken, frames, path, ok] {
                const QFileInfo info(path);
                const QImage frame = window.grabWithMap().toImage();
                frame.scaled(frame.size() / 2, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                    .save(info.dir().filePath(QStringLiteral("%1-%2.png").arg(info.completeBaseName()).arg(*taken, 3, 10, QLatin1Char('0'))));
                if (++*taken >= frames) {
                    film->stop();
                    app.exit(ok ? 0 : 1);
                }
            });
            film->start(std::max(20, parser.value(shotEvery).toInt()));

        });
        poll->start(200);
        return app.exec();
    }

    if (window.startsMaximized()) {
        window.showMaximized();
    } else {
        window.show();
    }
    sa::app::resilience::watch(&window, [&window] {
        QGuiApplication::setQuitOnLastWindowClosed(false);
        window.close();
    });
    auto* autosave = new QTimer(&app);
    QObject::connect(autosave, &QTimer::timeout, &window, [&window] { window.autosave(); });
    autosave->start(60000);
    if (const auto recovered = sa::app::resilience::recoveredFrom(); recovered != sa::app::resilience::Recovery::None) {
        const QString notice = sa::app::resilience::recoveryNotice(recovered);
        qWarning("%s", qUtf8Printable(notice));
        QTimer::singleShot(1500, &window, [&window, notice] { window.announce(notice); });
    }
    window.startUpdater();
    return app.exec();
}
