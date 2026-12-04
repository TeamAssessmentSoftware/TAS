#pragma once

#include <QCryptographicHash>
#include <QDateTime>
#include <QObject>
#include <QString>
#include <QStringList>

#include <functional>
#include <memory>

class QFile;
class QNetworkAccessManager;
class QNetworkReply;

namespace sa::app {

// Checks for a newer TAS at start and installs it.
class Updater : public QObject {
    Q_OBJECT

public:
    enum class Kind { None, WindowsSetup, AppImage, LinuxPackage, LinuxUser, MacApp };

    Updater(QString current, std::function<void(const QString&)> log, QObject* parent = nullptr);
    ~Updater() override;

    void start(int delayMs = 3000);

    static bool newer(const QString& candidate, const QString& current);
    static QString sumFor(const QByteArray& sums, const QString& file);
    static QString latestFrom(const QByteArray& json);
    static Kind kindFor(const QString& appDir, const QString& localAppData, const QString& appImage,
                        const QString& home = QString());
    static QString assetFor(Kind kind, const QString& version);
    static QStringList posixCommand(Kind kind, qint64 pid, const QString& base, const QString& app);
    static QStringList windowsCommand(qint64 pid, const QString& setup, const QString& exe);
    static bool triedRecently(const QString& stateFile, const QString& version, const QDateTime& now);
    static void markTried(const QString& stateFile, const QString& version, const QDateTime& now);

signals:
    void quitRequested();

private:
    void check();
    void fetchSums(const QString& version, const QString& file);
    void download(const QString& version, const QString& file, const QString& sum);
    void finished(const QString& version, const QString& path);
    void runDetached(const QStringList& command, const QString& version);
    QString updatesDir() const;
    void note(const QString& line) const;

    QString current_;
    std::function<void(const QString&)> log_;
    QNetworkAccessManager* network_;
    Kind kind_ = Kind::None;
    std::unique_ptr<QFile> part_;
    std::unique_ptr<QCryptographicHash> hash_;
};

}  // namespace sa::app
