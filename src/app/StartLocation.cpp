#include "StartLocation.h"
#include "Product.h"

#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStringList>
#include <QTimeZone>
#include <QUrl>

#include <cmath>

namespace sa::app {
namespace {

QString whereAmIUrl() {
    const QString over = qEnvironmentVariable("SA_WHEREAMI_URL");
    return over.isEmpty() ? QStringLiteral(SA_SITE_URL "/api/whereami") : over;
}

}  // namespace

StartLocation::StartLocation(QObject* parent) : QObject(parent), network_(new QNetworkAccessManager(this)) {}

std::optional<StartPlace> StartLocation::fromWhereAmI(const QByteArray& json) {
    const QJsonObject o = QJsonDocument::fromJson(json).object();
    const QJsonValue latValue = o.value(QStringLiteral("lat"));
    const QJsonValue lonValue = o.value(QStringLiteral("lon"));
    if (!latValue.isDouble() || !lonValue.isDouble()) {
        return std::nullopt;
    }
    const double lat = latValue.toDouble();
    const double lon = lonValue.toDouble();
    if (!std::isfinite(lat) || !std::isfinite(lon) || std::abs(lat) > 90.0 || std::abs(lon) > 180.0 ||
        (lat == 0.0 && lon == 0.0)) {
        return std::nullopt;
    }
    QStringList parts;
    for (const char* key : {"city", "region", "country"}) {
        const QString part = o.value(QLatin1String(key)).toString().trimmed();
        if (!part.isEmpty() && !parts.contains(part)) {
            parts << part;
        }
    }
    return StartPlace{lat, lon, kNetworkRangeM, parts.join(QStringLiteral(", "))};
}

std::optional<StartPlace> StartLocation::fromSystemTimeZone() { return fromTimeZone(QTimeZone::systemTimeZoneId()); }

void StartLocation::locate(std::function<void(std::optional<StartPlace>)> done, int timeoutMs) {
    if (qEnvironmentVariableIsSet("SA_NO_START_LOCATION")) {
        done(std::nullopt);
        return;
    }
    QNetworkRequest request{QUrl(whereAmIUrl())};
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral(SA_USER_AGENT));
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    request.setTransferTimeout(timeoutMs);
    QNetworkReply* reply = network_->get(request);
    connect(reply, &QNetworkReply::finished, this, [reply, done = std::move(done)] {
        reply->deleteLater();
        std::optional<StartPlace> place;
        if (reply->error() == QNetworkReply::NoError) {
            place = fromWhereAmI(reply->readAll());
        }
        if (!place) {
            place = fromSystemTimeZone();
        }
        done(place);
    });
}

}  // namespace sa::app
