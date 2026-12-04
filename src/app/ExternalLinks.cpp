#include "ExternalLinks.h"
#include "Product.h"

#include <QCoreApplication>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QProcess>
#include <QStandardPaths>

#if defined(SA_LAUNCH_ACTIVATION)
#include <QGuiApplication>
#include <QSysInfo>
#include <QTimer>
#include <QWindow>
#include <qpa/qplatformnativeinterface.h>
#include <qpa/qplatformwindow_p.h>
#endif

#include <array>
#include <memory>
#include <optional>
#include <utility>

namespace sa::app {
namespace {

constexpr std::array kOwnedVariables{"SSL_CERT_FILE", "QT_QPA_PLATFORM"};

constexpr std::array kBundleVariables{"QT_PLUGIN_PATH", "QT_QPA_PLATFORM_PLUGIN_PATH", "QML2_IMPORT_PATH",
                                      "QML_IMPORT_PATH", "QT_QPA_PLATFORMTHEME_PLUGIN_PATH", "PYTHONHOME",
                                      "PYTHONPATH", "PERLLIB", "GSETTINGS_SCHEMA_DIR", "GDK_PIXBUF_MODULE_FILE",
                                      "GIO_MODULE_DIR", "GTK_PATH", "LD_PRELOAD"};

std::array<std::optional<QByteArray>, kOwnedVariables.size()>& originals() {
    static std::array<std::optional<QByteArray>, kOwnedVariables.size()> values;
    return values;
}

bool& noted() {
    static bool value = false;
    return value;
}

QString stripPaths(const QString& list, const QStringList& prefixes) {
    QStringList keep;
    for (const QString& entry : list.split(QLatin1Char(':'), Qt::SkipEmptyParts)) {
        bool owned = false;
        for (const QString& prefix : prefixes) {
            if (!prefix.isEmpty() && (entry == prefix || entry.startsWith(prefix + QLatin1Char('/')))) {
                owned = true;
                break;
            }
        }
        if (!owned) {
            keep << entry;
        }
    }
    return keep.join(QLatin1Char(':'));
}

}  // namespace

void noteLaunchEnvironment() {
    if (noted()) {
        return;
    }
    noted() = true;
    for (std::size_t i = 0; i < kOwnedVariables.size(); ++i) {
        if (qEnvironmentVariableIsSet(kOwnedVariables[i])) {
            originals()[i] = qgetenv(kOwnedVariables[i]);
        }
    }
}

QProcessEnvironment launchEnvironment(const QProcessEnvironment& current, const QString& appDir) {
    QProcessEnvironment env = current;
    if (noted()) {
        for (std::size_t i = 0; i < kOwnedVariables.size(); ++i) {
            const QString key = QString::fromLatin1(kOwnedVariables[i]);
            if (originals()[i]) {
                env.insert(key, QString::fromLocal8Bit(*originals()[i]));
            } else {
                env.remove(key);
            }
        }
    }
    for (const char* key : kBundleVariables) {
        env.remove(QString::fromLatin1(key));
    }
    QStringList prefixes;
    if (!appDir.isEmpty()) {
        const QDir dir(appDir);
        prefixes << QDir::cleanPath(dir.absolutePath());
        prefixes << QDir::cleanPath(dir.absoluteFilePath(QStringLiteral("..")));
    }
    const QString appImageDir = env.value(QStringLiteral("APPDIR"));
    if (!appImageDir.isEmpty()) {
        prefixes << QDir::cleanPath(appImageDir);
    }
    for (const QString& key : {QStringLiteral("LD_LIBRARY_PATH"), QStringLiteral("XDG_DATA_DIRS")}) {
        if (!env.contains(key)) {
            continue;
        }
        const QString cleaned = stripPaths(env.value(key), prefixes);
        if (cleaned.isEmpty()) {
            env.remove(key);
        } else {
            env.insert(key, cleaned);
        }
    }
    return env;
}

QStringList openerCandidates() {
    return {QStringLiteral("xdg-open"),         QStringLiteral("gio"),          QStringLiteral("kde-open"),
            QStringLiteral("kde-open5"),        QStringLiteral("gnome-open"),   QStringLiteral("exo-open"),
            QStringLiteral("sensible-browser"), QStringLiteral("x-www-browser"), QStringLiteral("firefox"),
            QStringLiteral("chromium"),         QStringLiteral("chromium-browser"), QStringLiteral("google-chrome"),
            QStringLiteral("brave-browser"),    QStringLiteral("microsoft-edge")};
}

#if defined(__linux__)
bool launchOpeners(const QString& target, const QProcessEnvironment& env, const QUrl& url);
#endif

#if defined(SA_LAUNCH_ACTIVATION)
QString x11StartupId() {
    QPlatformNativeInterface* native = QGuiApplication::platformNativeInterface();
    if (native == nullptr) {
        return {};
    }
    const auto time = static_cast<quint32>(reinterpret_cast<quintptr>(native->nativeResourceForIntegration("appusertime")));
    if (time == 0) {
        return {};
    }
    return QStringLiteral(SA_EXECUTABLE "-%1-%2-_TIME%3")
        .arg(QCoreApplication::applicationPid())
        .arg(QSysInfo::machineHostName())
        .arg(time);
}
#endif

bool openExternal(const QUrl& url) {
    if (const QString sink = qEnvironmentVariable("SA_LINK_SINK"); !sink.isEmpty()) {
        QFile f(sink);
        if (f.open(QIODevice::Append | QIODevice::Text)) {
            f.write(url.toString(QUrl::FullyEncoded).toUtf8() + '\n');
        }
        return true;
    }
#if defined(__linux__)
    const QString target = url.toString(QUrl::FullyEncoded);
    const QProcessEnvironment env = launchEnvironment(QProcessEnvironment::systemEnvironment(), QCoreApplication::applicationDirPath());
#if defined(SA_LAUNCH_ACTIVATION)
    // A browser opened without an activation token stays behind this window.
    if (QGuiApplication::platformName() == QLatin1String("xcb")) {
        QProcessEnvironment withId = env;
        if (const QString id = x11StartupId(); !id.isEmpty()) {
            withId.insert(QStringLiteral("DESKTOP_STARTUP_ID"), id);
        }
        return launchOpeners(target, withId, url);
    }
#if QT_CONFIG(wayland)
    QWindow* window = QGuiApplication::focusWindow();
    auto* surface = window != nullptr ? window->nativeInterface<QNativeInterface::Private::QWaylandWindow>() : nullptr;
    auto* wayland = qGuiApp != nullptr ? qGuiApp->nativeInterface<QNativeInterface::QWaylandApplication>() : nullptr;
    if (surface != nullptr && wayland != nullptr) {
        auto launched = std::make_shared<bool>(false);
        auto connection = std::make_shared<QMetaObject::Connection>();
        const auto launch = [target, env, url, launched, connection](const QString& token) {
            if (*launched) {
                return;
            }
            *launched = true;
            QObject::disconnect(*connection);
            QProcessEnvironment withToken = env;
            if (!token.isEmpty()) {
                withToken.insert(QStringLiteral("XDG_ACTIVATION_TOKEN"), token);
                withToken.insert(QStringLiteral("DESKTOP_STARTUP_ID"), token);
            }
            launchOpeners(target, withToken, url);
        };
        *connection = QObject::connect(surface, &QNativeInterface::Private::QWaylandWindow::xdgActivationTokenCreated,
                                       surface, launch);
        QTimer::singleShot(1000, surface, [launch] { launch(QString()); });
        surface->requestXdgActivationToken(wayland->lastInputSerial());
        return true;
    }
#endif
#endif
    return launchOpeners(target, env, url);
#else
    return QDesktopServices::openUrl(url);
#endif
}

#if defined(__linux__)
bool launchOpeners(const QString& target, const QProcessEnvironment& env, const QUrl& url) {
    for (const QString& name : openerCandidates()) {
        const QString path = QStandardPaths::findExecutable(name);
        if (path.isEmpty()) {
            continue;
        }
        QStringList args;
        if (name == QStringLiteral("gio")) {
            args << QStringLiteral("open");
        }
        args << target;
        auto* process = new QProcess;
        process->setProcessEnvironment(env);
        process->setProgram(path);
        process->setArguments(args);
        process->setStandardInputFile(QProcess::nullDevice());
        process->setStandardOutputFile(QProcess::nullDevice());
        process->setStandardErrorFile(QProcess::nullDevice());
        process->start();
        if (!process->waitForStarted(3000)) {
            qWarning("open link: %s did not start", qPrintable(name));
            delete process;
            continue;
        }
        if (process->waitForFinished(2500)) {
            const bool ok = process->exitStatus() == QProcess::NormalExit && process->exitCode() == 0;
            delete process;
            if (ok) {
                qInfo("open link: opened with %s", qPrintable(name));
                return true;
            }
            qWarning("open link: %s failed", qPrintable(name));
            continue;
        }
        QObject::connect(process, &QProcess::finished, process, &QObject::deleteLater);
        qInfo("open link: opened with %s", qPrintable(name));
        return true;
    }
    const bool ok = QDesktopServices::openUrl(url);
    if (!ok) {
        qWarning("open link: no browser could be started");
    }
    return ok;
}
#endif

}  // namespace sa::app
