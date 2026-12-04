#pragma once

#include <QElapsedTimer>
#include <QObject>
#include <QString>
#include <QTimer>

#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "LiveLayers.h"
#include "sa/replay/Replay.h"

class QAction;
class QWidget;

namespace sa::app {

class ReplayPane;
class ReplayTimeline;
class ServerApi;

using ReplayPoint = std::pair<double, double>;

struct ReplayHooks {
    std::function<QString()> selfUid;
    std::function<QString()> callsign;
    std::function<std::optional<std::pair<ReplayPoint, ReplayPoint>>()> viewBounds;
    std::function<void(bool rectangle, std::function<void(std::vector<ReplayPoint>)>)> sketch;
    std::function<void(std::function<void(std::vector<ReplayPoint>)>)> pickShape;
    std::function<void(const std::vector<LivePoint>&, const std::vector<LiveLine>&)> show;
    std::function<void(bool on)> maskLive;
    std::function<void(double south, double west, double north, double east)> fit;
    std::function<void(QWidget* pane)> openPane;
    std::function<void(QWidget* timeline, const QString& title)> showTimeline;
    std::function<QString(double lat, double lon)> formatLocation;
    std::function<QString()> serverName;
    std::function<void(const QString& line)> notify;
    std::function<void(const QString& line)> log;
    QWidget* window = nullptr;
    std::function<ServerApi*()> api;
};

class TakReplay : public QObject {
    Q_OBJECT

public:
    enum class State { Idle, Recording, Paused };
    enum class Creating { None, Local, Server };

    static constexpr const char* kLayerName = "TAK Replay";
    static constexpr int kTickMs = 100;
    static constexpr int kHistogramBins = 160;

    struct Recording {
        QString path;
        QString name;
        qint64 events = 0;
        qint64 startMs = 0;
    };

    struct Counters {
        qint64 elapsedMs = 0;
        std::size_t events = 0;
        std::size_t mapItems = 0;
        std::size_t chats = 0;
    };

    explicit TakReplay(ReplayHooks hooks, QObject* parent = nullptr);
    ~TakReplay() override;

    const ReplayHooks& hooks() const { return hooks_; }
    ReplayPane* pane() const { return pane_; }
    ReplayTimeline* timeline() const { return timeline_; }

    QAction* actRecord = nullptr;
    QAction* actStop = nullptr;
    QAction* actRecordings = nullptr;

    State state() const { return state_; }
    Creating creating() const { return creating_; }
    bool replaying() const { return !openPath_.isEmpty(); }
    Counters counters() const;
    const std::vector<Recording>& recordings() const { return recordings_; }
    QString folder() const;
    void setFolder(const QString& folder);
    void resetFolder();
    bool autoRecord() const;
    void setAutoRecord(bool on);

    void create(Creating kind);
    void cancelCreate();
    void startLocal(std::vector<ReplayPoint> region);
    void download(std::vector<ReplayPoint> region, qint64 startMs, qint64 endMs);
    void pauseRecording();
    void resumeRecording();
    void stopRecording();
    void autoStart();
    void incoming(const QByteArray& bytes, const QString& via);
    void outgoing(const QByteArray& bytes);

    void refreshRecordings();
    void openFolder();
    void remove(const QString& path);
    bool import(const QString& path);

    void open(const QString& path);
    void close();
    QString openName() const;
    const replay::Summary& summary() const { return summary_; }
    const std::vector<replay::Event>& events() const { return events_; }
    const std::vector<int>& bins() const { return bins_; }
    qint64 playerTime() const { return playerTime_; }
    double speed() const { return speed_; }
    bool playing() const { return playing_; }
    bool panTo() const { return panTo_; }
    std::vector<replay::ChatMessage> chatHistory() const;

    void play();
    void pause();
    void rewind();
    void fastForward();
    void seek(qint64 time);
    void setPanTo(bool on);

signals:
    void stateChanged();
    void countersChanged();
    void recordingsChanged();
    void playerChanged();
    void chatChanged();
    void opened();

private:
    struct Decoded {
        bool contact = false;
        LivePoint point;
        std::optional<LiveLine> line;
        std::vector<ReplayPoint> extent;
    };

    struct Meta {
        std::string cotType;
        std::string deletes;
        std::optional<qint64> staleAfter;
    };

    std::optional<QString> askTitle(const QString& suggested);
    void setState(State state);
    void refreshActions();
    void record(replay::Event event);
    QString sourceFor(const QString& via) const;
    void enterReplay();
    void leaveReplay();
    void rebuild(qint64 time);
    void advance(qint64 to);
    void dropStale();
    void tick();
    void render();
    const Decoded& decoded(std::size_t index);
    std::size_t chatCount(qint64 time) const;

    ReplayHooks hooks_;
    State state_ = State::Idle;
    Creating creating_ = Creating::None;
    std::unique_ptr<replay::Database> db_;
    QString recordingPath_;
    std::vector<ReplayPoint> region_;
    QElapsedTimer recordClock_;
    std::size_t recordedEvents_ = 0;
    std::size_t recordedChats_ = 0;
    std::set<std::string> recordedUids_;
    std::set<std::string> recordedChatIds_;
    QTimer counterTimer_;
    std::vector<Recording> recordings_;
    ReplayPane* pane_ = nullptr;
    ReplayTimeline* timeline_ = nullptr;

    QString openPath_;
    std::vector<replay::Event> events_;
    std::vector<Meta> meta_;
    std::map<std::size_t, Decoded> decoded_;
    replay::Summary summary_;
    std::vector<int> bins_;
    std::map<std::string, std::size_t> live_;
    std::size_t cursor_ = 0;
    std::size_t chatsShown_ = 0;
    qint64 playerTime_ = 0;
    double speed_ = 1.0;
    bool playing_ = false;
    bool active_ = false;
    bool panTo_ = false;
    QTimer playTimer_;
    QElapsedTimer playClock_;
    qint64 lastPanMs_ = 0;
};

}  // namespace sa::app
