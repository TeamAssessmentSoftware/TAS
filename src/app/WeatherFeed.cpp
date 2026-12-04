#include "WeatherFeed.h"

#include <QDateTime>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPainter>
#include <QSettings>
#include <QSvgRenderer>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <map>

namespace sa::app {
namespace {

constexpr qint64 kFreshMs = 5 * 60 * 1000;
constexpr qint64 kMinBackoffMs = 60 * 1000;
constexpr qint64 kMaxBackoffMs = 10 * 60 * 1000;

}  // namespace

QPixmap weatherGlyph(const std::string& glyph, int px, const QColor& colour) {
    static const std::map<std::string, QString> kSvg{
        {"sun", QStringLiteral(R"svg(<circle cx="12" cy="12" r="4.5"/><path d="M12 2v2M12 20v2M4.9 4.9l1.3 1.3M17.8 17.8l1.3 1.3M2 12h2M20 12h2M4.9 19.1l1.3-1.3M17.8 6.2l1.3-1.3"/>)svg")},
        {"partly", QStringLiteral(R"svg(<circle cx="8" cy="8" r="3"/><path d="M8 2v1M3 8H2M4.3 4.3l-.7-.7M12.4 4.3l.7-.7"/><path d="M7 19h9a3.5 3.5 0 0 0 .3-7 5 5 0 0 0-9.4 1.3A3 3 0 0 0 7 19z"/>)svg")},
        {"cloud", QStringLiteral(R"svg(<path d="M7 18h10a4 4 0 0 0 .4-8 6 6 0 0 0-11.5 1.6A3.5 3.5 0 0 0 7 18z"/>)svg")},
        {"rain", QStringLiteral(R"svg(<path d="M7 14h10a4 4 0 0 0 .4-8 6 6 0 0 0-11.5 1.6A3.5 3.5 0 0 0 7 14z"/><path d="M8 19l-1 2M12 19l-1 2M16 19l-1 2"/>)svg")},
        {"snow", QStringLiteral(R"svg(<path d="M7 14h10a4 4 0 0 0 .4-8 6 6 0 0 0-11.5 1.6A3.5 3.5 0 0 0 7 14z"/><path d="M8 19h.01M12 20h.01M16 19h.01M10 22h.01M14 22h.01"/>)svg")},
        {"fog", QStringLiteral(R"svg(<path d="M3 9h18M5 13h14M4 17h16"/>)svg")},
        {"storm", QStringLiteral(R"svg(<path d="M7 13h10a4 4 0 0 0 .4-8 6 6 0 0 0-11.5 1.6A3.5 3.5 0 0 0 7 13z"/><path d="M12 12l-2 4h3l-2 4"/>)svg")},
    };
    const auto it = kSvg.find(glyph);
    const QString body = it != kSvg.end() ? it->second : kSvg.at("cloud");
    const QByteArray svg = QStringLiteral(R"svg(<svg xmlns="http://www.w3.org/2000/svg" viewBox="0 0 24 24" fill="none" stroke="%1" stroke-width="2" stroke-linecap="round" stroke-linejoin="round">%2</svg>)svg")
                               .arg(colour.name(), body)
                               .toUtf8();
    constexpr qreal kScale = 2.0;
    QPixmap out(static_cast<int>(px * kScale), static_cast<int>(px * kScale));
    out.fill(Qt::transparent);
    QSvgRenderer renderer(svg);
    QPainter painter(&out);
    painter.setRenderHint(QPainter::Antialiasing);
    renderer.render(&painter);
    painter.end();
    out.setDevicePixelRatio(kScale);
    return out;
}

WeatherFeed::WeatherFeed(QObject* parent)
    : QObject(parent), network_(new QNetworkAccessManager(this)), debounce_(new QTimer(this)), periodic_(new QTimer(this)) {
    debounce_->setSingleShot(true);
    debounce_->setInterval(600);
    connect(debounce_, &QTimer::timeout, this, &WeatherFeed::settle);
    periodic_->setInterval(static_cast<int>(kFreshMs));
    connect(periodic_, &QTimer::timeout, this, &WeatherFeed::refresh);
    periodic_->start();
}

QString WeatherFeed::keyOf(double lat, double lon) {
    return QStringLiteral("%1,%2").arg(lat, 0, 'f', 2).arg(lon, 0, 'f', 2);
}

void WeatherFeed::follow(double lat, double lon) {
    target_ = std::make_pair(lat, lon);
    if (key_.isEmpty() && atMs_ == 0 && generation_ == 0) {
        settle();
        return;
    }
    if (keyOf(lat, lon) != key_) {
        debounce_->start();
    }
}

void WeatherFeed::settle() {
    if (!target_) {
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (keyOf(target_->first, target_->second) == key_ && now - atMs_ < kFreshMs) {
        return;
    }
    if (now < retryAtMs_) {
        return;
    }
    fetch(target_->first, target_->second);
}

void WeatherFeed::refresh() {
    if (target_) {
        retryAtMs_ = 0;
        fetch(target_->first, target_->second);
    }
}

void WeatherFeed::get(const QString& url, int timeoutMs, std::function<void(const QByteArray&)> done) {
    QNetworkRequest request{QUrl(url)};
    request.setTransferTimeout(timeoutMs);
    QNetworkReply* reply = network_->get(request);
    connect(reply, &QNetworkReply::finished, this, [reply, done = std::move(done)] {
        reply->deleteLater();
        done(reply->error() == QNetworkReply::NoError ? reply->readAll() : QByteArray());
    });
}

void WeatherFeed::fetch(double lat, double lon) {
    const quint64 generation = ++generation_;
    const bool imperial = !QSettings().value(QStringLiteral("display/metric"), false).toBool();
    const QString key = keyOf(lat, lon);
    const auto land = [this, generation, key](std::optional<gis::CurrentWeather> w) {
        if (generation != generation_) {
            return;
        }
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        if (w) {
            current_ = w;
            key_ = key;
            atMs_ = now;
            backoffMs_ = 0;
            retryAtMs_ = 0;
            unavailable_ = false;
        } else {
            backoffMs_ = std::clamp(backoffMs_ * 2, kMinBackoffMs, kMaxBackoffMs);
            retryAtMs_ = now + backoffMs_;
            unavailable_ = !current_.has_value();
        }
        emit updated();
    };
    get(QString::fromStdString(gis::openMeteoCurrentUrl(lat, lon, imperial)), 8000,
        [this, lat, lon, imperial, generation, land](const QByteArray& body) {
            if (generation != generation_) {
                return;
            }
            if (auto w = gis::parseOpenMeteoCurrent(body.toStdString(), imperial)) {
                land(w);
                return;
            }
            get(QString::fromStdString(gis::metNoUrl(lat, lon)), 10000, [imperial, land](const QByteArray& fallback) {
                land(gis::parseMetNo(fallback.toStdString(), imperial));
            });
        });
}

}  // namespace sa::app
