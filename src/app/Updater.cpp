#include "Updater.h"
#include "Product.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QTimer>
#include <QUrl>

#include <cstdio>

namespace sa::app {
namespace {

constexpr int kCheckTimeoutMs = 20000;
constexpr int kDownloadStallMs = 120000;

QString envOr(const char* name, const char* fallback) {
    const QString v = qEnvironmentVariable(name);
    return v.isEmpty() ? QString::fromLatin1(fallback) : v;
}

QString updateRoot() {
    QString root = envOr("SA_UPDATE_URL", SA_UPDATE_URL);
    while (root.endsWith(QLatin1Char('/'))) {
        root.chop(1);
    }
    return root;
}

QString versionUrl() {
    const QString direct = qEnvironmentVariable("SA_UPDATE_VERSION_URL");
    if (!direct.isEmpty()) {
        return direct;
    }
    const QString root = updateRoot();
    return root.isEmpty() ? QStringLiteral("https://api.github.com/repos/" SA_RELEASES_REPO "/releases/latest")
                          : root + QStringLiteral("/version.json");
}

QString downloadsBase(const QString& version) {
    QString base = qEnvironmentVariable("SA_UPDATE_BASE");
    if (base.isEmpty()) {
        const QString root = updateRoot();
        base = root.isEmpty() ? QStringLiteral("https://github.com/" SA_RELEASES_REPO "/releases/download/v%1").arg(version)
                              : root + QStringLiteral("/downloads");
    }
    while (base.endsWith(QLatin1Char('/'))) {
        base.chop(1);
    }
    return base;
}

QString installScriptUrl() {
    return envOr("SA_UPDATE_SCRIPT", "https://raw.githubusercontent.com/" SA_RELEASES_REPO "/main/install.sh");
}

QString kindName(Updater::Kind kind) {
    switch (kind) {
    case Updater::Kind::LinuxPackage:
        return QStringLiteral("LinuxPackage");
    case Updater::Kind::LinuxUser:
        return QStringLiteral("LinuxUser");
    case Updater::Kind::MacApp:
        return QStringLiteral("MacApp");
    case Updater::Kind::None:
    case Updater::Kind::WindowsSetup:
    case Updater::Kind::AppImage:
        break;
    }
    return {};
}

// Waits for TAS to close, runs install.sh for the install kind, logs the result and starts TAS again.
constexpr const char* kPosixScript = R"SH(kind=$1; pid=$2; base=$3; app=$4; script=$5
while kill -0 "$pid" 2>/dev/null; do sleep 1; done
echo "$(date) installing TAS from $base ($kind)"
dir=$(mktemp -d)
if command -v curl >/dev/null 2>&1; then curl -fsSL "$script" -o "$dir/install.sh"; else wget -qO "$dir/install.sh" "$script"; fi
status=1
if [ -s "$dir/install.sh" ]; then
    case "$kind" in
        LinuxPackage)
            if command -v pkexec >/dev/null 2>&1; then
                pkexec env TAS_BASE_URL="$base" sh "$dir/install.sh" && status=0
            else
                echo "pkexec is missing; run: curl -fsSL $script | sh"
            fi ;;
        LinuxUser) TAS_BASE_URL="$base" sh "$dir/install.sh" --user && status=0 ;;
        MacApp) TAS_BASE_URL="$base" sh "$dir/install.sh" && status=0 ;;
    esac
fi
rm -rf "$dir"
echo "$(date) update finished with status $status"
if [ "$kind" = MacApp ]; then open -a TAS; else nohup "$app" >/dev/null 2>&1 & fi
)SH";

QString psQuote(QString s) {
    return QStringLiteral("'") + s.replace(QLatin1Char('\''), QStringLiteral("''")) + QStringLiteral("'");
}

QNetworkRequest request(const QString& url, int timeoutMs) {
    QNetworkRequest r{QUrl(url)};
    r.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral(SA_USER_AGENT));
    r.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    r.setTransferTimeout(timeoutMs);
    return r;
}

}  // namespace

Updater::Updater(QString current, std::function<void(const QString&)> log, QObject* parent)
    : QObject(parent), current_(std::move(current)), log_(std::move(log)), network_(new QNetworkAccessManager(this)) {}

Updater::~Updater() = default;

bool Updater::newer(const QString& candidate, const QString& current) {
    const QStringList a = candidate.trimmed().split(QLatin1Char('.'));
    const QStringList b = current.trimmed().split(QLatin1Char('.'));
    for (qsizetype i = 0; i < std::max(a.size(), b.size()); ++i) {
        bool okA = true;
        bool okB = true;
        const int x = i < a.size() ? a[i].toInt(&okA) : 0;
        const int y = i < b.size() ? b[i].toInt(&okB) : 0;
        if (!okA || !okB) {
            return false;
        }
        if (x != y) {
            return x > y;
        }
    }
    return false;
}

QString Updater::sumFor(const QByteArray& sums, const QString& file) {
    static const QRegularExpression line(QStringLiteral("^([0-9a-fA-F]{64})\\s+\\*?(\\S+)\\s*$"));
    for (const QByteArray& raw : sums.split('\n')) {
        const QRegularExpressionMatch m = line.match(QString::fromUtf8(raw).trimmed());
        if (m.hasMatch() && m.captured(2) == file) {
            return m.captured(1).toLower();
        }
    }
    return {};
}

Updater::Kind Updater::kindFor(const QString& appDir, const QString& localAppData, const QString& appImage,
                               const QString& home) {
    if (!appImage.isEmpty()) {
        const QFileInfo image(appImage);
        const QFileInfo dir(image.absolutePath());
        return image.isFile() && image.isWritable() && dir.isWritable() ? Kind::AppImage : Kind::None;
    }
    const auto clean = [](QString p) { return QDir::cleanPath(p.replace(QLatin1Char('\\'), QLatin1Char('/'))); };
    const QString dir = clean(appDir);
    if (!localAppData.isEmpty() && !appDir.isEmpty()) {
        const QString expected = clean(localAppData + QStringLiteral("/Programs/" SA_PRODUCT_SHORT));
        if (dir.compare(expected, Qt::CaseInsensitive) == 0) {
            return Kind::WindowsSetup;
        }
    }
    if (dir == QStringLiteral("/opt/" SA_EXECUTABLE "/bin")) {
        return Kind::LinuxPackage;
    }
    if (!home.isEmpty() && dir == clean(home + QStringLiteral("/.local/opt/" SA_EXECUTABLE))) {
        return Kind::LinuxUser;
    }
    if (dir.endsWith(QStringLiteral("/" SA_PRODUCT_SHORT ".app/Contents/MacOS"))) {
        return Kind::MacApp;
    }
    return Kind::None;
}

QString Updater::latestFrom(const QByteArray& json) {
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    QString tag = o.value(QStringLiteral("tag_name")).toString();
    if (tag.isEmpty()) {
        tag = o.value(QStringLiteral(SA_EXECUTABLE)).toString();
    }
    if (tag.startsWith(QLatin1Char('v')) || tag.startsWith(QLatin1Char('V'))) {
        tag.remove(0, 1);
    }
    static const QRegularExpression dotted(QStringLiteral("^[0-9]+(\\.[0-9]+)*$"));
    return dotted.match(tag).hasMatch() && !o.value(QStringLiteral("draft")).toBool() ? tag : QString();
}

QStringList Updater::posixCommand(Kind kind, qint64 pid, const QString& base, const QString& app) {
    const QString name = kindName(kind);
    if (name.isEmpty()) {
        return {};
    }
    return {QStringLiteral("sh"), QStringLiteral("-c"), QString::fromUtf8(kPosixScript), QStringLiteral(SA_EXECUTABLE "-update"),
            name, QString::number(pid), base, app, installScriptUrl()};
}

QStringList Updater::windowsCommand(qint64 pid, const QString& setup, const QString& exe) {
    const QString script = QStringLiteral(
        "$p = %1; $setup = %2; $exe = %3\n"
        "Wait-Process -Id $p -ErrorAction SilentlyContinue\n"
        "Start-Sleep -Seconds 1\n"
        "\"$(Get-Date) installing $setup\"\n"
        "$r = Start-Process -FilePath $setup -ArgumentList '/S' -Wait -PassThru\n"
        "\"installer exit code $($r.ExitCode)\"\n"
        "Start-Process -FilePath $exe\n").arg(QString::number(pid), psQuote(setup), psQuote(exe));
    return {QStringLiteral("powershell.exe"), QStringLiteral("-NoProfile"), QStringLiteral("-NonInteractive"),
            QStringLiteral("-ExecutionPolicy"), QStringLiteral("Bypass"), QStringLiteral("-WindowStyle"),
            QStringLiteral("Hidden"), QStringLiteral("-Command"), script};
}

bool Updater::triedRecently(const QString& stateFile, const QString& version, const QDateTime& now) {
    QFile f(stateFile);
    if (!f.open(QIODevice::ReadOnly)) {
        return false;
    }
    const QStringList parts = QString::fromUtf8(f.readAll()).simplified().split(QLatin1Char(' '));
    bool ok = false;
    const qint64 when = parts.size() == 2 ? parts[1].toLongLong(&ok) : 0;
    return ok && parts[0] == version && QDateTime::fromSecsSinceEpoch(when).secsTo(now) < 24 * 3600;
}

void Updater::markTried(const QString& stateFile, const QString& version, const QDateTime& now) {
    QDir().mkpath(QFileInfo(stateFile).absolutePath());
    QFile f(stateFile);
    if (f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        f.write(QStringLiteral("%1 %2").arg(version).arg(now.toSecsSinceEpoch()).toUtf8());
    }
}

QString Updater::assetFor(Kind kind, const QString& version) {
    switch (kind) {
    case Kind::WindowsSetup:
        return QStringLiteral(SA_EXECUTABLE "-%1-win-x64-setup.exe").arg(version);
    case Kind::AppImage:
        return QStringLiteral(SA_EXECUTABLE "-%1-linux-x86_64.AppImage").arg(version);
    case Kind::LinuxPackage:
    case Kind::LinuxUser:
    case Kind::MacApp:
    case Kind::None:
        break;
    }
    return {};
}

void Updater::start(int delayMs) {
    if (qEnvironmentVariableIsSet("SA_NO_UPDATE")) {
        return;
    }
    const QString appDir = QCoreApplication::applicationDirPath();
    const QString home = QDir::homePath();
#if defined(Q_OS_WIN)
    kind_ = kindFor(appDir, qEnvironmentVariable("LOCALAPPDATA"), QString(), home);
#elif defined(Q_OS_LINUX)
    kind_ = kindFor(appDir, QString(), qEnvironmentVariable("APPIMAGE"), home);
#else
    kind_ = kindFor(appDir, QString(), QString(), home);
#endif
    QTimer::singleShot(delayMs, this, &Updater::check);
}

QString Updater::updatesDir() const {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)).filePath(QStringLiteral("updates"));
}

void Updater::note(const QString& line) const {
    if (log_) {
        log_(line);
    }
}

void Updater::check() {
    QNetworkReply* reply = network_->get(request(versionUrl(), kCheckTimeoutMs));
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            return;
        }
        const QString latest = latestFrom(reply->readAll());
        if (latest.isEmpty() || !newer(latest, current_)) {
            QDir(updatesDir()).removeRecursively();
            return;
        }
        const QString state = QDir(updatesDir()).filePath(QStringLiteral("../update-attempt"));
        if (kind_ == Kind::None || triedRecently(state, latest, QDateTime::currentDateTimeUtc())) {
            note(QStringLiteral(SA_PRODUCT_NAME " %1 is available at github.com/" SA_RELEASES_REPO "/releases.").arg(latest));
            return;
        }
        markTried(state, latest, QDateTime::currentDateTimeUtc());
        if (kind_ == Kind::LinuxPackage || kind_ == Kind::LinuxUser || kind_ == Kind::MacApp) {
            runDetached(posixCommand(kind_, QCoreApplication::applicationPid(), downloadsBase(latest),
                                     QCoreApplication::applicationFilePath()),
                        latest);
            return;
        }
        fetchSums(latest, assetFor(kind_, latest));
    });
}

void Updater::fetchSums(const QString& version, const QString& file) {
    const QString url = QStringLiteral("%1/SHA256SUMS-" SA_EXECUTABLE "-%2.txt").arg(downloadsBase(version), version);
    QNetworkReply* reply = network_->get(request(url, kCheckTimeoutMs));
    connect(reply, &QNetworkReply::finished, this, [this, reply, version, file] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            return;
        }
        const QString sum = sumFor(reply->readAll(), file);
        if (sum.isEmpty()) {
            return;
        }
        const QString path = QDir(updatesDir()).filePath(file);
        QFile existing(path);
        if (existing.open(QIODevice::ReadOnly)) {
            QCryptographicHash h(QCryptographicHash::Sha256);
            h.addData(&existing);
            existing.close();
            if (QString::fromLatin1(h.result().toHex()) == sum) {
                finished(version, path);
                return;
            }
            QFile::remove(path);
        }
        download(version, file, sum);
    });
}

void Updater::download(const QString& version, const QString& file, const QString& sum) {
    QDir().mkpath(updatesDir());
    const QString path = QDir(updatesDir()).filePath(file);
    part_ = std::make_unique<QFile>(path + QStringLiteral(".part"));
    if (!part_->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        part_.reset();
        return;
    }
    hash_ = std::make_unique<QCryptographicHash>(QCryptographicHash::Sha256);
    QNetworkReply* reply = network_->get(request(QStringLiteral("%1/%2").arg(downloadsBase(version), file), kDownloadStallMs));
    connect(reply, &QNetworkReply::readyRead, this, [this, reply] {
        const QByteArray chunk = reply->readAll();
        hash_->addData(chunk);
        part_->write(chunk);
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, version, path, sum] {
        reply->deleteLater();
        const QByteArray rest = reply->readAll();
        hash_->addData(rest);
        part_->write(rest);
        part_->close();
        const QString partPath = part_->fileName();
        const bool good = reply->error() == QNetworkReply::NoError && QString::fromLatin1(hash_->result().toHex()) == sum;
        part_.reset();
        hash_.reset();
        if (!good) {
            QFile::remove(partPath);
            return;
        }
        QFile::remove(path);
        if (!QFile::rename(partPath, path)) {
            QFile::remove(partPath);
            return;
        }
        finished(version, path);
    });
}

void Updater::finished(const QString& version, const QString& path) {
    if (kind_ == Kind::WindowsSetup) {
        runDetached(windowsCommand(QCoreApplication::applicationPid(), path, QCoreApplication::applicationFilePath()), version);
        return;
    }
    if (kind_ == Kind::AppImage) {
        const QString target = qEnvironmentVariable("APPIMAGE");
        const QString staged = target + QStringLiteral(".new");
        QFile::remove(staged);
        if (!QFile::copy(path, staged)) {
            return;
        }
        QFile::setPermissions(staged, QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner |
                                          QFileDevice::ReadGroup | QFileDevice::ExeGroup | QFileDevice::ReadOther |
                                          QFileDevice::ExeOther);
        if (std::rename(QFile::encodeName(staged).constData(), QFile::encodeName(target).constData()) != 0) {
            QFile::remove(staged);
            return;
        }
        QFile::remove(path);
        note(QStringLiteral(SA_PRODUCT_NAME " %1 is installed and starts the next time you open the app.").arg(version));
    }
}

void Updater::runDetached(const QStringList& command, const QString& version) {
    if (command.isEmpty()) {
        return;
    }
    QDir().mkpath(updatesDir());
    const QString logFile = QDir(updatesDir()).filePath(QStringLiteral("../update.log"));
    QProcess p;
    p.setProgram(command.first());
    p.setArguments(command.mid(1));
    p.setStandardInputFile(QProcess::nullDevice());
    p.setStandardOutputFile(logFile, QIODevice::Append);
    p.setStandardErrorFile(logFile, QIODevice::Append);
    if (!p.startDetached()) {
        note(QStringLiteral(SA_PRODUCT_NAME " %1 is available, but its installer did not start.").arg(version));
        return;
    }
    note(QStringLiteral("Updating to " SA_PRODUCT_NAME " %1. " SA_PRODUCT_NAME
                        " closes now and opens again when the install is done.").arg(version));
    QTimer::singleShot(5000, this, &Updater::quitRequested);
}

}  // namespace sa::app
