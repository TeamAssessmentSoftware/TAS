#pragma once

#include <QObject>
#include <QString>
#include <QTimer>
#include <QUrl>

#include "TakStream.h"
#include "sa/cot/Cot.h"

class QWebSocket;

namespace sa::app {

class TakLink : public QObject {
    Q_OBJECT

public:
    enum class Status { Closed, Connecting, Open, Reconnecting };

    static constexpr int kBaseDelayMs = 1000;
    static constexpr int kMaxDelayMs = 30000;
    static constexpr int kTimeoutMs = 10000;

    explicit TakLink(QObject* parent = nullptr);
    ~TakLink() override;

    static QString normaliseUrl(const QString& typed);
    static int backoffDelay(int attempt, double random);

    void start(const QUrl& url);
    // Connects to a TAK Server's TCP or TLS streaming port.
    void startStream(const TakServer& server, const QString& selfUid);
    void stop();
    bool streaming() const { return stream_ != nullptr; }
    bool send(const QString& xml);
    Status status() const { return status_; }
    QUrl url() const { return url_; }

signals:
    void statusChanged(sa::app::TakLink::Status status);
    void opened();
    void firstAttemptFailed(const QString& reason);
    void received(const sa::cot::Event& event);
    void raw(const QByteArray& bytes);
    void untrustedServer(const QString& sha256, const QString& subject);

private:
    void open();
    void onBytes(const QByteArray& bytes);
    void scheduleRetry();
    void setStatus(Status status);

    void onStreamState(TakStream::State state);

    QWebSocket* socket_ = nullptr;
    TakStream* stream_ = nullptr;
    QUrl url_;
    Status status_ = Status::Closed;
    int attempt_ = 0;
    bool everOpened_ = false;
    bool stopping_ = false;
    QTimer retry_;
    QTimer timeout_;
};

}  // namespace sa::app
