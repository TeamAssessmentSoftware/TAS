#include "MapData.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QStandardPaths>

#include "Product.h"

namespace sa::app {
namespace {

constexpr int kSumLength = 64;

QFileInfoList copies(const QString& folder, const QString& name) {
    return QDir(folder).entryInfoList({QStringLiteral("*-") + name}, QDir::Files, QDir::Time);
}

}  // namespace

MapData::MapData(QObject* parent) : MapData(QUrl(QStringLiteral(SA_API_URL "/data/")), defaultFolder(), parent) {}

MapData::MapData(const QUrl& base, const QString& folder, QObject* parent)
    : QObject(parent), net_(new QNetworkAccessManager(this)), base_(base), folder_(folder) {}

QString MapData::defaultFolder() {
    return QDir(QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation)).filePath(QStringLiteral("map-data"));
}

QString MapData::path(const QString& name, const QString& fallback, const QString& folder) {
    const QFileInfoList found = copies(folder, name);
    return found.isEmpty() ? fallback : found.first().absoluteFilePath();
}

void MapData::update() {
    QNetworkReply* reply = net_->get(QNetworkRequest(base_.resolved(QUrl(QStringLiteral("index.json")))));
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            emit message(QStringLiteral("The map data list could not be loaded (%1).").arg(reply->errorString()));
            return;
        }
        const QJsonArray files = QJsonDocument::fromJson(reply->readAll()).object().value(QStringLiteral("files")).toArray();
        for (const QJsonValue& v : files) {
            const QString name = v.toObject().value(QStringLiteral("file")).toString();
            const QString sum = v.toObject().value(QStringLiteral("sha256")).toString();
            const bool known = name == QLatin1String("overlays.pmtiles") || name == QLatin1String("boundaries.geojson");
            if (known && sum.size() == kSumLength && !sum.contains(QLatin1Char('/'))
                && !QFile::exists(QDir(folder_).filePath(sum + QLatin1Char('-') + name))) {
                fetch(name, sum);
            }
        }
    });
}

void MapData::fetch(const QString& name, const QString& sha256) {
    QNetworkReply* reply = net_->get(QNetworkRequest(base_.resolved(QUrl(name))));
    connect(reply, &QNetworkReply::finished, this, [this, reply, name, sha256] {
        reply->deleteLater();
        const QByteArray body = reply->readAll();
        if (reply->error() != QNetworkReply::NoError) {
            emit message(QStringLiteral("%1 could not be downloaded (%2).").arg(name, reply->errorString()));
            return;
        }
        if (QCryptographicHash::hash(body, QCryptographicHash::Sha256).toHex() != sha256.toLatin1()) {
            emit message(QStringLiteral("%1 does not match its checksum.").arg(name));
            return;
        }
        const QFileInfoList old = copies(folder_, name);
        QDir().mkpath(folder_);
        QSaveFile file(QDir(folder_).filePath(sha256 + QLatin1Char('-') + name));
        if (!file.open(QIODevice::WriteOnly) || file.write(body) != body.size() || !file.commit()) {
            emit message(QStringLiteral("%1 could not be saved.").arg(name));
            return;
        }
        emit updated(name);
        for (const QFileInfo& f : old) {
            QFile::remove(f.absoluteFilePath());
        }
    });
}

}  // namespace sa::app
