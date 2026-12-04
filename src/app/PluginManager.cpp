#include "PluginManager.h"
#include "Product.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QSet>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMessageBox>
#include <QPushButton>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QTemporaryDir>

#include <cpl_string.h>
#include <cpl_vsi.h>

#include <algorithm>
#include <cmath>

#include "sa/plugin/Items.h"

namespace sa::app {

namespace {

QString settingsKey(const char* what, const std::string& id) {
    return QStringLiteral("plugins/%1/%2").arg(QString::fromLatin1(what), QString::fromStdString(id));
}

bool copyTree(const QString& from, const QString& to) {
    QDir src(from);
    if (!QDir().mkpath(to)) {
        return false;
    }
    QDirIterator it(from, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot | QDir::Hidden, QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        const QString rel = src.relativeFilePath(path);
        const QString target = QDir(to).filePath(rel);
        if (it.fileInfo().isDir()) {
            QDir().mkpath(target);
        } else {
            QDir().mkpath(QFileInfo(target).absolutePath());
            QFile::remove(target);
            if (!QFile::copy(path, target)) {
                return false;
            }
        }
    }
    return true;
}

QString slug(const QString& name) {
    QString s = name.toLower();
    s.replace(QRegularExpression(QStringLiteral("[^a-z0-9]+")), QStringLiteral("-"));
    s.remove(QRegularExpression(QStringLiteral("^-+|-+$")));
    return s.isEmpty() ? QStringLiteral("my-plugin") : s.left(40);
}

QStringList zipNames(const QString& zip, bool* ok) {
    *ok = false;
    QFile f(zip);
    if (!f.open(QIODevice::ReadOnly) || f.size() < 22) {
        return {};
    }
    const qint64 tail = std::min<qint64>(f.size(), 22 + 65535);
    f.seek(f.size() - tail);
    const QByteArray end = f.read(tail);
    const auto u16 = [](const QByteArray& b, qsizetype at) {
        return static_cast<quint32>(static_cast<quint8>(b[at])) | (static_cast<quint32>(static_cast<quint8>(b[at + 1])) << 8);
    };
    const auto u32 = [&](const QByteArray& b, qsizetype at) { return u16(b, at) | (u16(b, at + 2) << 16); };
    qsizetype eocd = -1;
    for (qsizetype i = end.size() - 22; i >= 0; --i) {
        if (u32(end, i) == 0x06054b50U) {
            eocd = i;
            break;
        }
    }
    if (eocd < 0) {
        return {};
    }
    const quint32 count = u16(end, eocd + 10);
    const quint32 size = u32(end, eocd + 12);
    const quint32 offset = u32(end, eocd + 16);
    if (!f.seek(offset)) {
        return {};
    }
    const QByteArray dir = f.read(size);
    QStringList names;
    qsizetype at = 0;
    for (quint32 i = 0; i < count; ++i) {
        if (at + 46 > dir.size() || u32(dir, at) != 0x02014b50U) {
            return {};
        }
        const quint32 nameLen = u16(dir, at + 28);
        const quint32 extraLen = u16(dir, at + 30);
        const quint32 commentLen = u16(dir, at + 32);
        if (at + 46 + nameLen > dir.size()) {
            return {};
        }
        names << QString::fromUtf8(dir.mid(at + 46, nameLen));
        at += 46 + nameLen + extraLen + commentLen;
    }
    *ok = true;
    return names;
}

}

PluginManager::PluginManager(PluginHost host, QObject* parent) : QObject(parent), host_(std::move(host)) {
    pluginsDir_ = QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)).filePath(QStringLiteral("plugins"));
    reloadTimer_.setSingleShot(true);
    reloadTimer_.setInterval(kReloadDelayMs);
    connect(&reloadTimer_, &QTimer::timeout, this, [this] {
        const QSet<QString> dirs = pendingReload_;
        pendingReload_.clear();
        if (pendingRescan_) {
            pendingRescan_ = false;
            rescan();
        }
        for (const QString& dir : dirs) {
            for (Entry& e : entries_) {
                if (e.dir == dir && e.manifest && e.runtime != nullptr && e.runtime->running()) {
                    reload(QString::fromStdString(e.manifest->id));
                    break;
                }
            }
        }
        watch();
    });
    connect(&watcher_, &QFileSystemWatcher::directoryChanged, this, [this](const QString& path) {
        if (QDir(path) == QDir(pluginsDir_)) {
            pendingRescan_ = true;
            reloadTimer_.start();
            return;
        }
        scheduleReload(path);
    });
    connect(&watcher_, &QFileSystemWatcher::fileChanged, this, &PluginManager::scheduleReload);
    positionTimer_.setInterval(kPositionPollMs);
    connect(&positionTimer_, &QTimer::timeout, this, &PluginManager::pollPosition);
}

PluginManager::~PluginManager() { stopAll(); }

void PluginManager::setPluginsDir(const QString& dir) { pluginsDir_ = dir; }

QString PluginManager::dataRoot() const { return QDir(pluginsDir_).filePath(QStringLiteral("../plugin-data")); }

void PluginManager::scheduleReload(const QString& path) {
    for (const Entry& e : entries_) {
        if (path == e.dir || path.startsWith(e.dir + QLatin1Char('/'))) {
            pendingReload_.insert(e.dir);
            reloadTimer_.start();
            return;
        }
    }
}

PluginManager::Entry PluginManager::readEntry(const QString& dir) const {
    Entry e;
    e.dir = QDir(dir).absolutePath();
    QFile f(QDir(dir).filePath(QString::fromLatin1(plugin::kManifestFile.data())));
    if (!f.open(QIODevice::ReadOnly)) {
        e.errors << QStringLiteral("No plugin.json in %1").arg(QDir::toNativeSeparators(dir));
        return e;
    }
    const QByteArray bytes = f.readAll();
    const auto parsed = plugin::parseManifest(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
    for (const std::string& err : parsed.errors) {
        e.errors << QString::fromStdString(err);
    }
    for (const std::string& w : parsed.warnings) {
        e.warnings << QString::fromStdString(w);
    }
    if (parsed.ok()) {
        e.manifest = parsed.manifest;
    }
    return e;
}

const PluginManager::Entry* PluginManager::find(const QString& id) const {
    for (const Entry& e : entries_) {
        if (e.manifest && QString::fromStdString(e.manifest->id) == id) {
            return &e;
        }
    }
    return nullptr;
}

PluginManager::Entry* PluginManager::findMutable(const QString& id) {
    return const_cast<Entry*>(find(id));
}

bool PluginManager::enabled(const QString& id) const {
    return QSettings().value(settingsKey("enabled", id.toStdString()), true).toBool();
}

bool PluginManager::consented(const plugin::Manifest& m) const {
    if (m.permissions.empty() || allowedThisRun_.contains(QString::fromStdString(m.id))) {
        return true;
    }
    return QSettings().value(settingsKey("consent", m.id)).toString() == QString::fromStdString(plugin::consentKey(m));
}

void PluginManager::grant(const plugin::Manifest& m) {
    QSettings().setValue(settingsKey("consent", m.id), QString::fromStdString(plugin::consentKey(m)));
}

PluginManager::State PluginManager::state(const Entry& e) const {
    if (!e.manifest) {
        return State::Invalid;
    }
    if (e.runtime != nullptr && e.runtime->running()) {
        return State::Running;
    }
    if (e.runtime != nullptr && !e.runtime->lastError().isEmpty()) {
        return State::Error;
    }
    if (enabled(QString::fromStdString(e.manifest->id)) && !consented(*e.manifest)) {
        return State::NeedsApproval;
    }
    return State::Off;
}

QString PluginManager::stateText(const Entry& e) const {
    switch (state(e)) {
        case State::Running: return QStringLiteral("Running");
        case State::Off: return QStringLiteral("Off");
        case State::NeedsApproval: return QStringLiteral("Waiting for you to allow it");
        case State::Error: return QStringLiteral("Stopped: %1").arg(e.runtime->lastError());
        case State::Invalid: return QStringLiteral("Cannot load: %1").arg(e.errors.join(QStringLiteral("; ")));
    }
    return {};
}

bool PluginManager::askConsent(const plugin::Manifest& m) {
    if (consented(m)) {
        return true;
    }
    if (!interactive_) {
        return false;
    }
    QString text = QStringLiteral("<b>%1</b> %2").arg(QString::fromStdString(m.name).toHtmlEscaped(),
                                                       QString::fromStdString(m.version).toHtmlEscaped());
    if (!m.author.empty()) {
        text += QStringLiteral(" by %1").arg(QString::fromStdString(m.author).toHtmlEscaped());
    }
    text += QStringLiteral("<br><br>This plugin asks to:<ul>");
    for (const plugin::Permission p : m.permissions) {
        QString line = QString::fromStdString(plugin::permissionDescription(p)).toHtmlEscaped();
        if (p == plugin::Permission::Network) {
            line += m.hosts.empty() ? QStringLiteral(" (any address)")
                                    : QStringLiteral(" (only %1)").arg(QString::fromStdString([&] {
                                          std::string h;
                                          for (const auto& x : m.hosts) {
                                              h += (h.empty() ? "" : ", ") + x;
                                          }
                                          return h;
                                      }()).toHtmlEscaped());
        }
        text += QStringLiteral("<li>%1</li>").arg(line);
    }
    text += QStringLiteral("</ul>Plugins come from their authors. Allow it only if you trust where it came from.");
    QMessageBox box(host_.window ? host_.window() : nullptr);
    box.setWindowTitle(QStringLiteral("Allow plugin?"));
    box.setTextFormat(Qt::RichText);
    box.setText(text);
    QPushButton* allow = box.addButton(QStringLiteral("Allow"), QMessageBox::AcceptRole);
    box.addButton(QStringLiteral("Not now"), QMessageBox::RejectRole);
    box.setDefaultButton(allow);
    box.exec();
    if (box.clickedButton() != allow) {
        return false;
    }
    grant(m);
    return true;
}

bool PluginManager::start(Entry& e, bool ask) {
    if (!e.manifest) {
        return false;
    }
    if (e.runtime != nullptr && e.runtime->running()) {
        return true;
    }
    if (!consented(*e.manifest) && !(ask && askConsent(*e.manifest))) {
        emit changed();
        return false;
    }
    if (e.runtime != nullptr) {
        e.runtime->deleteLater();
        e.runtime = nullptr;
    }
    const QString id = QString::fromStdString(e.manifest->id);
    e.runtime = new PluginRuntime(*e.manifest, e.dir, QDir(dataRoot()).filePath(id), &host_, &bus_, this);
    connect(e.runtime, &PluginRuntime::logged, this, [this, id](const QString& line) { emit logged(id, line); });
    connect(e.runtime, &PluginRuntime::stateChanged, this, &PluginManager::changed);
    connect(e.runtime, &PluginRuntime::listenersChanged, this, &PluginManager::refreshWatchers);
    const bool ok = e.runtime->start();
    emit changed();
    return ok;
}

void PluginManager::stop(Entry& e) {
    if (e.runtime != nullptr) {
        e.runtime->stop();
    }
}

void PluginManager::loadAll() {
    QDir().mkpath(pluginsDir_);
    rescan();
}

void PluginManager::rescan() {
    QDir().mkpath(pluginsDir_);
    const QFileInfoList dirs = QDir(pluginsDir_).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    QStringList seen;
    for (const QFileInfo& d : dirs) {
        const QString dir = d.absoluteFilePath();
        if (!QFileInfo::exists(QDir(dir).filePath(QString::fromLatin1(plugin::kManifestFile.data())))) {
            continue;
        }
        seen << dir;
        const auto existing = std::find_if(entries_.begin(), entries_.end(), [&](const Entry& e) { return e.dir == dir; });
        if (existing != entries_.end()) {
            continue;
        }
        Entry e = readEntry(dir);
        if (e.manifest && find(QString::fromStdString(e.manifest->id)) != nullptr) {
            e.errors << QStringLiteral("Another installed plugin already uses the id %1").arg(QString::fromStdString(e.manifest->id));
            e.manifest.reset();
        }
        entries_.push_back(std::move(e));
        Entry& added = entries_.back();
        if (added.manifest && enabled(QString::fromStdString(added.manifest->id))) {
            start(added, true);
        }
    }
    for (auto it = entries_.begin(); it != entries_.end();) {
        if (!seen.contains(it->dir)) {
            stop(*it);
            if (it->runtime != nullptr) {
                it->runtime->deleteLater();
            }
            it = entries_.erase(it);
        } else {
            ++it;
        }
    }
    watch();
    emit changed();
}

void PluginManager::stopAll() {
    for (Entry& e : entries_) {
        stop(e);
    }
}

void PluginManager::watch() {
    QSet<QString> wanted{pluginsDir_};
    for (const Entry& e : entries_) {
        QStringList paths{e.dir};
        QDirIterator it(e.dir, QDir::Files | QDir::Dirs | QDir::NoDotAndDotDot, QDirIterator::Subdirectories);
        while (it.hasNext() && paths.size() < 400) {
            const QString p = it.next();
            if (p.contains(QLatin1String("/node_modules/")) || p.contains(QLatin1String("/.git/"))) {
                continue;
            }
            paths << p;
        }
        wanted.unite(QSet<QString>(paths.begin(), paths.end()));
    }
    const QStringList current = watcher_.files() + watcher_.directories();
    const QSet<QString> watched(current.begin(), current.end());
    const QSet<QString> gone = watched - wanted;
    if (!gone.isEmpty()) {
        watcher_.removePaths(gone.values());
    }
    const QSet<QString> fresh = wanted - watched;
    if (!fresh.isEmpty()) {
        watcher_.addPaths(fresh.values());
    }
}

bool PluginManager::reload(const QString& id) {
    Entry* e = findMutable(id);
    if (e == nullptr) {
        return false;
    }
    stop(*e);
    const QString dir = e->dir;
    PluginRuntime* old = e->runtime;
    *e = readEntry(dir);
    if (old != nullptr) {
        old->deleteLater();
    }
    if (!e->manifest) {
        emit changed();
        return false;
    }
    const bool ok = enabled(id) && start(*e, true);
    if (e->runtime != nullptr) {
        e->runtime->addLog(QStringLiteral("info"), QStringLiteral("Reloaded"));
    }
    emit changed();
    return ok;
}

bool PluginManager::setEnabled(const QString& id, bool on) {
    Entry* e = findMutable(id);
    if (e == nullptr || !e->manifest) {
        return false;
    }
    QSettings().setValue(settingsKey("enabled", e->manifest->id), on);
    if (on) {
        return start(*e, true);
    }
    stop(*e);
    emit changed();
    return true;
}

bool PluginManager::remove(const QString& id) {
    Entry* e = findMutable(id);
    if (e == nullptr) {
        return false;
    }
    stop(*e);
    const QString dir = e->dir;
    if (e->runtime != nullptr) {
        e->runtime->deleteLater();
        e->runtime = nullptr;
    }
    entries_.erase(std::remove_if(entries_.begin(), entries_.end(), [&](const Entry& x) { return x.dir == dir; }), entries_.end());
    QSettings s;
    s.remove(settingsKey("enabled", id.toStdString()));
    s.remove(settingsKey("consent", id.toStdString()));
    const bool ok = QDir(dir).removeRecursively();
    watch();
    emit changed();
    return ok;
}

bool PluginManager::extractZip(const QString& zip, const QString& dest, QString* error) {
    bool listed = false;
    const QStringList names = zipNames(zip, &listed);
    if (!listed) {
        if (error != nullptr) {
            *error = QStringLiteral("%1 is not a plugin package (" SA_PACKAGE_SUFFIX " is a zip file).").arg(QFileInfo(zip).fileName());
        }
        return false;
    }
    for (const QString& name : names) {
        QString n = name;
        n.replace(QLatin1Char(0x5C), QLatin1Char(0x2F));
        if (n.endsWith(QLatin1Char('/'))) {
            n.chop(1);
        }
        if (n.isEmpty() || !plugin::safeRelativePath(n.toStdString())) {
            if (error != nullptr) {
                *error = QStringLiteral("The package contains a path outside its folder: %1").arg(name);
            }
            return false;
        }
    }
    const QByteArray root = (QStringLiteral("/vsizip/{") + QDir::fromNativeSeparators(QFileInfo(zip).absoluteFilePath()) + QStringLiteral("}")).toUtf8();
    char** list = VSIReadDirRecursive(root.constData());
    if (list == nullptr) {
        if (error != nullptr) {
            *error = QStringLiteral("%1 is not a plugin package (" SA_PACKAGE_SUFFIX " is a zip file).").arg(QFileInfo(zip).fileName());
        }
        return false;
    }
    bool ok = true;
    for (char** it = list; *it != nullptr && ok; ++it) {
        const QString rel = QString::fromUtf8(*it);
        if (rel.isEmpty() || rel.endsWith(QLatin1Char('/'))) {
            continue;
        }
        if (!plugin::safeRelativePath(rel.toStdString())) {
            ok = false;
            if (error != nullptr) {
                *error = QStringLiteral("The package contains a path outside its folder: %1").arg(rel);
            }
            break;
        }
        const QByteArray src = root + "/" + rel.toUtf8();
        VSIStatBufL st;
        if (VSIStatL(src.constData(), &st) != 0 || VSI_ISDIR(st.st_mode)) {
            continue;
        }
        const QString target = QDir(dest).filePath(rel);
        QDir().mkpath(QFileInfo(target).absolutePath());
        VSILFILE* in = VSIFOpenL(src.constData(), "rb");
        QFile out(target);
        if (in == nullptr || !out.open(QIODevice::WriteOnly)) {
            ok = false;
        } else {
            char buffer[65536];
            std::size_t n = 0;
            while ((n = VSIFReadL(buffer, 1, sizeof buffer, in)) > 0) {
                if (out.write(buffer, static_cast<qint64>(n)) != static_cast<qint64>(n)) {
                    ok = false;
                    break;
                }
            }
        }
        if (in != nullptr) {
            VSIFCloseL(in);
        }
        if (!ok && error != nullptr && error->isEmpty()) {
            *error = QStringLiteral("Could not unpack %1").arg(rel);
        }
    }
    CSLDestroy(list);
    return ok;
}

bool PluginManager::install(const QString& path, QString* error) {
    QString err;
    QFileInfo fi(path);
    QTemporaryDir temp;
    QString source;
    if (fi.isDir()) {
        source = fi.absoluteFilePath();
    } else if (fi.fileName() == QLatin1String("plugin.json")) {
        source = fi.absolutePath();
    } else if (fi.isFile()) {
        if (!temp.isValid() || !extractZip(fi.absoluteFilePath(), temp.path(), &err)) {
            if (error != nullptr) {
                *error = err.isEmpty() ? QStringLiteral("Could not unpack %1").arg(fi.fileName()) : err;
            }
            return false;
        }
        source = temp.path();
        if (!QFileInfo::exists(QDir(source).filePath(QStringLiteral("plugin.json")))) {
            const QFileInfoList subs = QDir(source).entryInfoList(QDir::Dirs | QDir::NoDotAndDotDot);
            for (const QFileInfo& s : subs) {
                if (QFileInfo::exists(QDir(s.absoluteFilePath()).filePath(QStringLiteral("plugin.json")))) {
                    source = s.absoluteFilePath();
                    break;
                }
            }
        }
    } else {
        if (error != nullptr) {
            *error = QStringLiteral("%1 does not exist").arg(path);
        }
        return false;
    }
    Entry probe = readEntry(source);
    if (!probe.manifest) {
        if (error != nullptr) {
            *error = probe.errors.join(QStringLiteral("\n"));
        }
        return false;
    }
    const QString id = QString::fromStdString(probe.manifest->id);
    const QString target = QDir(pluginsDir_).filePath(id);
    if (QDir(target).absolutePath() == QDir(source).absolutePath()) {
        rescan();
        return true;
    }
    if (Entry* existing = findMutable(id)) {
        stop(*existing);
        if (existing->runtime != nullptr) {
            existing->runtime->deleteLater();
        }
        const QString oldDir = existing->dir;
        entries_.erase(std::remove_if(entries_.begin(), entries_.end(), [&](const Entry& x) { return x.dir == oldDir; }),
                       entries_.end());
        QDir(oldDir).removeRecursively();
    }
    QDir(target).removeRecursively();
    if (!copyTree(source, target)) {
        if (error != nullptr) {
            *error = QStringLiteral("Could not copy the plugin into %1").arg(QDir::toNativeSeparators(target));
        }
        return false;
    }
    QSettings().setValue(settingsKey("enabled", probe.manifest->id), true);
    rescan();
    return true;
}

QString PluginManager::createPlugin(const QString& name, QString* error) {
    const QString title = name.trimmed().isEmpty() ? QStringLiteral("My Plugin") : name.trimmed();
    const QString base = slug(title);
    QString dir = QDir(pluginsDir_).filePath(base);
    for (int n = 2; QFileInfo::exists(dir); ++n) {
        dir = QDir(pluginsDir_).filePath(QStringLiteral("%1-%2").arg(base).arg(n));
    }
    QDir().mkpath(dir);
    const QString id = QStringLiteral("local.%1").arg(QFileInfo(dir).fileName());
    const QString manifest = QStringLiteral(
                                 "{\n"
                                 "  \"$schema\": \"./plugin.schema.json\",\n"
                                 "  \"id\": \"%1\",\n"
                                 "  \"name\": \"%2\",\n"
                                 "  \"version\": \"0.1.0\",\n"
                                 "  \"author\": \"\",\n"
                                 "  \"description\": \"A plugin.\",\n"
                                 "  \"main\": \"main.js\",\n"
                                 "  \"apiLevel\": %3,\n"
                                 "  \"permissions\": []\n"
                                 "}\n")
                                 .arg(id, QString(title).replace(QLatin1Char('"'), QLatin1Char(0x27)))
                                 .arg(plugin::kApiLevel);
    QString main = QStringLiteral(R"JS(export function activate() {
    const pane = app.ui.pane({ title: '%1', icon: 'extension' });
    pane.heading('%1');
    pane.hint('This is main.js in the plugin folder. Save a change and the plugin reloads straight away.');
    pane.label('where', 'Picked', '-');
    pane.button('pick', {
        label: 'Pick a point',
        primary: true,
        onClick: async () => {
            const at = await app.map.pick('Click anywhere on the map');
            app.map.points('Picked', [{ lat: at.lat, lon: at.lon, name: 'Picked', colour: '#f97316' }]);
            const [metres] = await app.map.elevation([[at.lat, at.lon]]);
            const height = metres == null ? '' : ` at ${Math.round(metres)} m`;
            pane.set('where', `${at.lat.toFixed(5)}, ${at.lon.toFixed(5)}${height}`);
        },
    });
    app.ui.button({ label: '%1', icon: 'extension', tooltip: 'Open %1', onClick: () => pane.show() });
    console.log('%1 is running');
}

export function deactivate() {}
)JS");
    main = main.arg(QString(title).replace(QLatin1Char(0x27), QStringLiteral("\\'")));
    const QString jsconfig = QStringLiteral(
        "{\n  \"compilerOptions\": { \"checkJs\": true, \"target\": \"es2022\", \"module\": \"es2022\" },\n"
        "  \"include\": [\"**/*.js\", \"plugin-api.d.ts\"]\n}\n");
    const auto resource = [](const QString& path) {
        QFile f(path);
        return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
    };
    const auto write = [&](const QString& file, const QString& text) {
        QSaveFile f(QDir(dir).filePath(file));
        return f.open(QIODevice::WriteOnly) && f.write(text.toUtf8()) >= 0 && f.commit();
    };
    const QString types = resource(QStringLiteral(":/sdk/plugin-api.d.ts"));
    const QString schema = resource(QStringLiteral(":/sdk/plugin.schema.json"));
    if (!types.isEmpty()) {
        write(QStringLiteral("plugin-api.d.ts"), types);
        write(QStringLiteral("jsconfig.json"), jsconfig);
    }
    if (!schema.isEmpty()) {
        write(QStringLiteral("plugin.schema.json"), schema);
    }
    if (!write(QStringLiteral("plugin.json"), manifest) || !write(QStringLiteral("main.js"), main)) {
        if (error != nullptr) {
            *error = QStringLiteral("Could not write the new plugin into %1").arg(QDir::toNativeSeparators(dir));
        }
        return {};
    }
    rescan();
    return dir;
}

void PluginManager::deliverCot(const QByteArray& xml, const QString& via) {
    for (Entry& e : entries_) {
        if (e.runtime != nullptr) {
            e.runtime->deliverCot(xml, via);
        }
    }
}

void PluginManager::deliverOutgoing(const QJsonObject& traffic) {
    for (Entry& e : entries_) {
        if (e.runtime != nullptr && e.runtime->running() && e.runtime->wantsOutgoing()) {
            e.runtime->deliverOutgoing(traffic);
        }
    }
}

void PluginManager::deliverMapEvent(const QString& event, const QJsonObject& payload) {
    for (Entry& e : entries_) {
        if (e.runtime != nullptr && e.runtime->running() && e.runtime->wantsMapEvent(event)) {
            e.runtime->deliverMapEvent(event, payload);
        }
    }
}

bool PluginManager::wantsMapEvent(const QString& event) const {
    return std::any_of(entries_.begin(), entries_.end(), [&](const Entry& e) {
        return e.runtime != nullptr && e.runtime->running() && e.runtime->wantsMapEvent(event);
    });
}

std::map<std::string, std::string> PluginManager::itemSnapshot() const {
    std::map<std::string, std::string> out;
    if (!host_.itemsList) {
        return out;
    }
    for (const nlohmann::json& o : host_.itemsList()) {
        const nlohmann::json item = plugin::itemFromObject(o);
        if (item.contains("id") && item["id"].is_string()) {
            out[item["id"].get<std::string>()] = item.dump();
        }
    }
    return out;
}

void PluginManager::itemsChanged() {
    const bool wanted = std::any_of(entries_.begin(), entries_.end(), [](const Entry& e) {
        return e.runtime != nullptr && e.runtime->running() && e.runtime->wantsItems();
    });
    if (!wanted) {
        items_.reset();
        return;
    }
    std::map<std::string, std::string> now = itemSnapshot();
    if (!items_) {
        items_ = std::move(now);
        return;
    }
    std::vector<QJsonObject> changes;
    const auto change = [&](const char* what, const std::string& id, const std::string* item) {
        QJsonObject c;
        c.insert(QStringLiteral("change"), QString::fromLatin1(what));
        c.insert(QStringLiteral("id"), QString::fromStdString(id));
        c.insert(QStringLiteral("item"),
                 item == nullptr ? QJsonValue() : QJsonValue(QJsonDocument::fromJson(QByteArray::fromStdString(*item)).object()));
        changes.push_back(c);
    };
    for (const auto& [id, item] : now) {
        const auto old = items_->find(id);
        if (old == items_->end()) {
            change("add", id, &item);
        } else if (old->second != item) {
            change("update", id, &item);
        }
    }
    for (const auto& [id, item] : *items_) {
        if (now.count(id) == 0) {
            change("remove", id, nullptr);
        }
    }
    items_ = std::move(now);
    for (const QJsonObject& c : changes) {
        for (Entry& e : entries_) {
            if (e.runtime != nullptr && e.runtime->running() && e.runtime->wantsItems()) {
                e.runtime->deliverItemsChange(c);
            }
        }
    }
}

void PluginManager::refreshWatchers() {
    int watchers = 0;
    bool items = false;
    for (const Entry& e : entries_) {
        if (e.runtime != nullptr && e.runtime->running()) {
            watchers += e.runtime->wantsPosition() ? 1 : 0;
            items = items || e.runtime->wantsItems();
        }
    }
    if (items && !items_) {
        items_ = itemSnapshot();
    } else if (!items) {
        items_.reset();
    }
    const bool more = watchers > positionWatchers_;
    positionWatchers_ = watchers;
    if (watchers == 0) {
        positionTimer_.stop();
        lastPosition_.reset();
    } else {
        if (!positionTimer_.isActive()) {
            positionTimer_.start();
        }
        if (more) {
            lastPosition_.reset();
            QTimer::singleShot(0, this, &PluginManager::pollPosition);
        }
    }
    emit listenersChanged();
}

void PluginManager::pollPosition() {
    if (positionWatchers_ == 0 || !host_.position) {
        return;
    }
    const auto at = host_.position();
    if (!at) {
        return;
    }
    const auto same = [](const std::optional<double>& a, const std::optional<double>& b) {
        return a.has_value() == b.has_value() && (!a || std::abs(*a - *b) < 1e-6);
    };
    if (lastPosition_ && std::abs(lastPosition_->lat - at->lat) < 1e-7 && std::abs(lastPosition_->lon - at->lon) < 1e-7 &&
        same(lastPosition_->altitude, at->altitude) && same(lastPosition_->heading, at->heading) &&
        same(lastPosition_->speed, at->speed) && same(lastPosition_->accuracy, at->accuracy) &&
        lastPosition_->source == at->source) {
        return;
    }
    lastPosition_ = at;
    const QJsonObject position = positionJson(*at);
    for (Entry& e : entries_) {
        if (e.runtime != nullptr && e.runtime->running() && e.runtime->wantsPosition()) {
            e.runtime->deliverPosition(position);
        }
    }
}

std::vector<PluginMenuEntry> PluginManager::menuEntries() const {
    std::vector<PluginMenuEntry> out;
    for (const Entry& e : entries_) {
        if (e.runtime != nullptr && e.runtime->running()) {
            for (const auto& [handle, entry] : e.runtime->menuEntries()) {
                out.push_back(entry);
            }
        }
    }
    return out;
}

void PluginManager::publish(const QString& topic, const QVariant& data) {
    bus_.emitTopic(nullptr, topic, QJsonValue::fromVariant(data));
}

}
