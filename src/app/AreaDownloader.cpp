#include "AreaDownloader.h"
#include "Product.h"
#include "sa/basemaps/Basemap.h"

#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QTimer>
#include <QUrl>

#include <algorithm>
#include <cmath>

namespace sa::app {

AreaDownloader::AreaDownloader(QObject* parent) : QObject(parent), network_(new QNetworkAccessManager(this)) {}

AreaDownloader::~AreaDownloader() { cancel(); }

bool AreaDownloader::start(const DownloadJob& job, QString* error) {
    if (busy()) {
        if (error != nullptr) {
            *error = QStringLiteral("A download is already running.");
        }
        return false;
    }
    job_ = job;
    offline::ArchiveSpec spec;
    spec.tileType = job.tileType;
    spec.minZoom = job.minZoom;
    spec.maxZoom = job.maxZoom;
    spec.bounds = job.area;
    spec.name = job.name.toStdString();
    spec.attribution = job.attribution.toStdString();
    auto writer = std::make_unique<offline::PmTilesWriter>();
    std::string why;
    if (!writer->open(job.path.toStdWString(), spec, &why)) {
        if (error != nullptr) {
            *error = QString::fromStdString(why);
        }
        return false;
    }
    writer_ = std::move(writer);
    ++generation_;
    queue_.clear();
    for (const offline::PlannedTile& t :
         offline::planTiles(job.area, job.minZoom, job.maxZoom, basemaps::withoutBlankTiles(job.urlTemplate.toStdString()))) {
        queue_.push_back(Task{t.z, t.x, t.y, QString::fromStdString(t.url), 0});
    }
    total_ = static_cast<qint64>(queue_.size());
    done_ = 0;
    waiting_ = 0;
    emit progress(0, total_, 0);
    QTimer::singleShot(0, this, [this, generation = generation_] {
        if (generation == generation_) {
            pump();
        }
    });
    return true;
}

void AreaDownloader::cancel() {
    ++generation_;
    queue_.clear();
    const std::vector<QNetworkReply*> replies = std::move(inFlight_);
    inFlight_.clear();
    for (QNetworkReply* r : replies) {
        r->disconnect(this);
        r->abort();
        r->deleteLater();
    }
    waiting_ = 0;
    if (writer_) {
        writer_->abort();
        writer_.reset();
    }
}

void AreaDownloader::pump() {
    while (writer_ && static_cast<int>(inFlight_.size()) + waiting_ < kConcurrency && !queue_.empty()) {
        Task task = queue_.front();
        queue_.pop_front();
        fetch(std::move(task));
    }
    if (writer_ && queue_.empty() && inFlight_.empty() && waiting_ == 0) {
        complete();
    }
}

void AreaDownloader::fetch(Task task) {
    QNetworkRequest request{QUrl(task.url)};
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral(SA_USER_AGENT));
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::PreferCache);
    request.setTransferTimeout(30000);
    QNetworkReply* reply = network_->get(request);
    inFlight_.push_back(reply);
    connect(reply, &QNetworkReply::finished, this, [this, reply, task] { landed(reply, task); });
}

void AreaDownloader::landed(QNetworkReply* reply, Task task) {
    inFlight_.erase(std::remove(inFlight_.begin(), inFlight_.end(), reply), inFlight_.end());
    reply->deleteLater();
    if (!writer_) {
        return;
    }
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if ((status == 429 || status == 503) && task.attempt < kRetries) {
        bool numeric = false;
        const int retryAfter = QString::fromLatin1(reply->rawHeader("Retry-After")).trimmed().toInt(&numeric);
        const int waitMs = numeric ? std::min(retryAfter * 1000, 30000)
                                   : static_cast<int>(800.0 * std::pow(2.0, task.attempt));
        ++task.attempt;
        ++waiting_;
        QTimer::singleShot(waitMs, this, [this, task, generation = generation_] {
            if (generation != generation_) {
                return;
            }
            --waiting_;
            fetch(task);
        });
        return;
    }
    const QByteArray body = reply->error() == QNetworkReply::NoError ? reply->readAll() : QByteArray();
    const std::string_view bytes(body.constData(), static_cast<std::size_t>(body.size()));
    if (!bytes.empty() && writer_->tileType() == offline::TileType::Unknown) {
        writer_->setTileType(offline::sniffTileType(bytes));
    }
    if (!writer_->add(task.z, task.x, task.y, bytes)) {
        const QString path = job_.path;
        cancel();
        emit failed(QStringLiteral("Could not write %1 — is the disk full?").arg(path));
        return;
    }
    ++done_;
    emit progress(done_, total_, static_cast<qint64>(writer_->bytes()));
    pump();
}

void AreaDownloader::complete() {
    std::unique_ptr<offline::PmTilesWriter> writer = std::move(writer_);
    if (writer->written() == 0) {
        writer->abort();
        emit failed(QStringLiteral("No tiles downloaded — check your connection and try again."));
        return;
    }
    std::string why;
    const auto result = writer->finish(&why);
    if (!result) {
        emit failed(QString::fromStdString(why));
        return;
    }
    emit finished(DownloadOutcome{job_, *result, static_cast<std::uint64_t>(total_)});
}

}  // namespace sa::app
