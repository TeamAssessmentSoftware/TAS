#include "GoogleTiles.h"

#include "MapKeys.h"
#include "sa/basemaps/Basemap.h"

#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>

namespace sa::app {
namespace {

constexpr qint64 kMarginMs = 10 * 60 * 1000;
const QString kProvider = QStringLiteral("google");

}  // namespace

GoogleTiles& GoogleTiles::instance() {
    static GoogleTiles* self = new GoogleTiles();
    return *self;
}

GoogleTiles::GoogleTiles(QObject* parent) : QObject(parent), net_(new QNetworkAccessManager(this)) {
    connect(&MapKeys::instance(), &MapKeys::changed, this, [this](const QString& provider) {
        if (provider == kProvider) {
            sessions_.clear();
        }
    });
}

QString GoogleTiles::key() const { return MapKeys::instance().key(kProvider); }

void GoogleTiles::setKey(const QString& key) { MapKeys::instance().setKey(kProvider, key); }

QString GoogleTiles::readyTemplate(const QString& type) const {
    const auto it = sessions_.constFind(type);
    if (it == sessions_.constEnd() || it->key != key() ||
        it->expiresMs - kMarginMs <= QDateTime::currentMSecsSinceEpoch()) {
        return {};
    }
    return QString::fromStdString(basemaps::googleTileTemplate(it->token.toStdString(), it->key.toStdString()));
}

void GoogleTiles::request(const QString& type) {
    const QString k = key();
    if (k.isEmpty()) {
        emit failed(type, QStringLiteral("No Google Maps Platform key has been entered."));
        return;
    }
    if (!readyTemplate(type).isEmpty()) {
        emit ready(type);
        return;
    }
    if (pending_.value(type)) {
        return;
    }
    pending_[type] = true;
    open(type, k, [this, type, k](const QString& token, qint64 expiresMs, const QString& error) {
        pending_.remove(type);
        if (!error.isEmpty()) {
            emit failed(type, error);
            return;
        }
        sessions_[type] = Session{token, k, expiresMs};
        emit ready(type);
    });
}

void GoogleTiles::check(const QString& key, std::function<void(const QString& error)> done) {
    open(QStringLiteral("satellite"), key.trimmed(),
         [done = std::move(done)](const QString&, qint64, const QString& error) { done(error); });
}

void GoogleTiles::open(const QString& type, const QString& key,
                       std::function<void(const QString& token, qint64 expiresMs, const QString& error)> done) {
    const QLocale locale;
    const QString language = locale.bcp47Name().contains(QLatin1Char('-')) ? locale.bcp47Name() : QStringLiteral("en-US");
    const QString region = QLocale::territoryToCode(locale.territory()).isEmpty()
                               ? QStringLiteral("US")
                               : QLocale::territoryToCode(locale.territory());
    QNetworkRequest req{QUrl(QStringLiteral("https://tile.googleapis.com/v1/createSession?key=%1")
                                 .arg(QString::fromLatin1(QUrl::toPercentEncoding(key))))};
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    const std::string payload =
        basemaps::googleSessionBody(type.toStdString(), language.toStdString(), region.toStdString());
    QNetworkReply* reply = net_->post(req, QByteArray::fromStdString(payload));
    connect(reply, &QNetworkReply::finished, this, [reply, done = std::move(done)] {
        reply->deleteLater();
        const QByteArray body = reply->readAll();
        const QJsonObject json = QJsonDocument::fromJson(body).object();
        const QString token = json.value(QStringLiteral("session")).toString();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (token.isEmpty() || status >= 400) {
            const QString fallback = status == 0 ? QStringLiteral("Could not reach Google: %1").arg(reply->errorString())
                                                 : QStringLiteral("Google refused the session");
            done({}, 0, MapKeys::googleRefusal(status, body, fallback));
            return;
        }
        bool ok = false;
        const qint64 expiry = json.value(QStringLiteral("expiry")).toString().toLongLong(&ok);
        done(token, ok && expiry > 0 ? expiry * 1000 : QDateTime::currentMSecsSinceEpoch() + 86400000, {});
    });
}

bool GoogleTiles::askForKey(QWidget* parent) { return MapKeys::instance().ask(kProvider, parent); }

}  // namespace sa::app
