#pragma once

#include <QObject>
#include <QString>

#include <cstdint>
#include <deque>
#include <memory>
#include <vector>

#include "sa/offline/PmTilesWriter.h"
#include "sa/offline/TilePlan.h"

class QNetworkAccessManager;
class QNetworkReply;

namespace sa::app {

struct DownloadJob {
    QString name;
    QString urlTemplate;
    offline::Area area;
    int minZoom = 0;
    int maxZoom = 0;
    QString attribution;
    QString path;
    bool terrain = false;
    offline::TileType tileType = offline::TileType::Unknown;
};

struct DownloadOutcome {
    DownloadJob job;
    offline::WriteResult result;
    std::uint64_t planned = 0;
};

class AreaDownloader : public QObject {
    Q_OBJECT

public:
    static constexpr int kConcurrency = 4;
    static constexpr int kRetries = 3;

    explicit AreaDownloader(QObject* parent = nullptr);
    ~AreaDownloader() override;

    bool start(const DownloadJob& job, QString* error = nullptr);
    void cancel();
    bool busy() const { return writer_ != nullptr; }
    const DownloadJob& job() const { return job_; }

signals:
    void progress(qint64 done, qint64 total, qint64 bytes);
    void finished(const sa::app::DownloadOutcome& outcome);
    void failed(const QString& reason);

private:
    struct Task {
        int z = 0;
        int x = 0;
        int y = 0;
        QString url;
        int attempt = 0;
    };

    void pump();
    void fetch(Task task);
    void landed(QNetworkReply* reply, Task task);
    void complete();

    QNetworkAccessManager* network_ = nullptr;
    DownloadJob job_;
    std::unique_ptr<offline::PmTilesWriter> writer_;
    std::deque<Task> queue_;
    std::vector<QNetworkReply*> inFlight_;
    int waiting_ = 0;
    qint64 total_ = 0;
    qint64 done_ = 0;
    std::uint64_t generation_ = 0;
};

}  // namespace sa::app
