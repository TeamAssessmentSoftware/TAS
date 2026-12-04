#include "AppLog.h"
#include "Product.h"
#include "Resilience.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QDir>
#include <QFile>
#include <QMutex>
#include <QStandardPaths>
#include <QtGlobal>

#include <cstdlib>

namespace sa::app {
namespace {

QtMessageHandler previous = nullptr;
QMutex logMutex;
constexpr qint64 kMaxBytes = 2 * 1024 * 1024;

const char* levelName(QtMsgType type) {
    switch (type) {
        case QtDebugMsg: return "debug";
        case QtInfoMsg: return "info";
        case QtWarningMsg: return "warning";
        case QtCriticalMsg: return "critical";
        case QtFatalMsg: return "fatal";
    }
    return "message";
}

struct Repeat {
    QString message;
    QtMsgType type = QtWarningMsg;
    int count = 0;
    QElapsedTimer since;
};

Repeat& repeat() {
    static Repeat r;
    return r;
}

void writeLine(QtMsgType type, const QString& message) {
    QFile file(logFilePath());
    if (file.open(QIODevice::Append | QIODevice::Text)) {
        const QString line = QStringLiteral("%1 %2 %3\n")
                                 .arg(QDateTime::currentDateTimeUtc().toString(Qt::ISODate),
                                      QString::fromLatin1(levelName(type)), message);
        file.write(line.toUtf8());
    }
}

void flushRepeat(Repeat& r) {
    if (r.count > 0) {
        writeLine(r.type, QStringLiteral("(last message repeated %1 more times)").arg(r.count));
        r.count = 0;
    }
}

bool logLine(QtMsgType type, const QString& message) {
    const QMutexLocker lock(&logMutex);
    Repeat& r = repeat();
    if (message == r.message && type == r.type && r.since.isValid() && r.since.elapsed() < 10000) {
        ++r.count;
        return false;
    }
    flushRepeat(r);
    writeLine(type, message);
    r.message = message;
    r.type = type;
    r.since.start();
    return true;
}

void handler(QtMsgType type, const QMessageLogContext& context, const QString& message) {
    resilience::noteMessage(message);
    bool fresh = true;
    if (type != QtDebugMsg && type != QtInfoMsg) {
        fresh = logLine(type, message);
    }
    if (previous != nullptr && (fresh || type == QtFatalMsg)) {
        previous(type, context, message);
    }
}

void restoreHandler() {
    {
        const QMutexLocker lock(&logMutex);
        flushRepeat(repeat());
    }
    qInstallMessageHandler(previous);
}

}  // namespace

QString logFilePath() {
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    QDir().mkpath(dir);
    return QDir(dir).filePath(QStringLiteral(SA_EXECUTABLE ".log"));
}

void installLogFile() {
    QFile file(logFilePath());
    if (file.exists() && file.size() > kMaxBytes) {
        file.remove();
    }
    previous = qInstallMessageHandler(handler);
    std::atexit(restoreHandler);
    qAddPostRoutine(restoreHandler);
}

}  // namespace sa::app
