#include "TakReplay.h"

#include <QAction>
#include <QDateTime>
#include <QDesktopServices>
#include <QDialog>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QSettings>
#include <QStandardPaths>
#include <QTimeZone>
#include <QUrl>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>
#include <variant>

#include "Icons.h"
#include "MapRadial.h"
#include "ReplayPanes.h"
#include "ServerApi.h"
#include "TacticalMarkers.h"
#include "Theme.h"
#include "sa/cot/Cot.h"

namespace sa::app {
namespace {

constexpr const char* kFolderKey = "tools/takreplay/databaseDirectory";
constexpr const char* kAutoKey = "tools/takreplay/autoRecord";
constexpr const char* kPanKey = "tools/takreplay/panToMapEvents";
const QColor kRecordRed{0xFF, 0x2D, 0x2D};

QString qs(const std::string& s) { return QString::fromStdString(s); }

QString defaultFolder() {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/Databases/TakReplay");
}

QPushButton* dialogButton(const QString& text) {
    auto* b = new QPushButton(text);
    b->setObjectName(QStringLiteral("MapDialogButton"));
    b->setMinimumSize(132, 30);
    b->setAutoDefault(false);
    return b;
}

void describeAction(QAction* a, const QString& icon, const QString& name, const QString& tip, const QColor& ink) {
    a->setIcon(icons::icon(icon, ink, ink == theme::kIconInk ? theme::kText : ink, theme::kAccent));
    a->setText(name);
    a->setIconText(name);
    a->setToolTip(tip);
}

}  // namespace

TakReplay::TakReplay(ReplayHooks hooks, QObject* parent) : QObject(parent), hooks_(std::move(hooks)) {
    QSettings settings;
    panTo_ = settings.value(QString::fromLatin1(kPanKey), false).toBool();

    actRecord = new QAction(this);
    actStop = new QAction(this);
    actRecordings = new QAction(this);
    actRecordings->setCheckable(true);
    describeAction(actRecordings, QStringLiteral("replay"), QStringLiteral("Recordings"), QStringLiteral("TAK Replay Recordings"),
                   theme::kIconInk);
    describeAction(actStop, QStringLiteral("stop_circle"), QStringLiteral("Stop"), QStringLiteral("Stop Recording"), theme::kIconInk);
    connect(actRecord, &QAction::triggered, this, [this] {
        if (state_ == State::Recording) {
            pauseRecording();
        } else if (state_ == State::Paused) {
            resumeRecording();
        } else if (replaying()) {
            if (hooks_.notify) {
                hooks_.notify(QStringLiteral("Cannot begin a recording while replaying history"));
            }
        } else {
            create(Creating::Local);
        }
    });
    connect(actStop, &QAction::triggered, this, &TakReplay::stopRecording);
    connect(actRecordings, &QAction::triggered, this, [this] {
        if (hooks_.openPane) {
            hooks_.openPane(pane_);
        }
    });

    counterTimer_.setInterval(1000);
    connect(&counterTimer_, &QTimer::timeout, this, &TakReplay::countersChanged);
    playTimer_.setInterval(kTickMs);
    connect(&playTimer_, &QTimer::timeout, this, &TakReplay::tick);

    pane_ = new ReplayPane(this);
    timeline_ = new ReplayTimeline(this);
    refreshActions();
    refreshRecordings();
}

TakReplay::~TakReplay() {
    db_.reset();
    delete pane_;
    delete timeline_;
}

QString TakReplay::folder() const {
    const QString chosen = QSettings().value(QString::fromLatin1(kFolderKey)).toString();
    return chosen.isEmpty() ? defaultFolder() : chosen;
}

void TakReplay::setFolder(const QString& folder) {
    QSettings().setValue(QString::fromLatin1(kFolderKey), QDir::cleanPath(folder));
    refreshRecordings();
}

void TakReplay::resetFolder() {
    QSettings().remove(QString::fromLatin1(kFolderKey));
    refreshRecordings();
}

bool TakReplay::autoRecord() const { return QSettings().value(QString::fromLatin1(kAutoKey), false).toBool(); }

void TakReplay::setAutoRecord(bool on) { QSettings().setValue(QString::fromLatin1(kAutoKey), on); }

TakReplay::Counters TakReplay::counters() const {
    Counters c;
    c.elapsedMs = state_ == State::Idle ? 0 : recordClock_.elapsed();
    c.events = recordedEvents_;
    c.mapItems = recordedUids_.size();
    c.chats = recordedChats_;
    return c;
}

void TakReplay::setState(State state) {
    state_ = state;
    if (state_ == State::Idle) {
        counterTimer_.stop();
    } else if (!counterTimer_.isActive()) {
        counterTimer_.start();
    }
    refreshActions();
    emit stateChanged();
}

void TakReplay::refreshActions() {
    if (state_ == State::Recording) {
        describeAction(actRecord, QStringLiteral("pause_circle"), QStringLiteral("Pause"), QStringLiteral("Pause Recording"),
                       theme::kIconInk);
    } else if (state_ == State::Paused) {
        describeAction(actRecord, QStringLiteral("radio_button_checked"), QStringLiteral("Record"),
                       QStringLiteral("Resume Recording"), kRecordRed);
    } else {
        describeAction(actRecord, QStringLiteral("radio_button_checked"), QStringLiteral("Record"),
                       QStringLiteral("Begin New Local Replay Recording"), kRecordRed);
    }
    actStop->setEnabled(state_ != State::Idle);
}

void TakReplay::create(Creating kind) {
    if (state_ != State::Idle) {
        return;
    }
    if (kind == Creating::Local && replaying()) {
        if (hooks_.notify) {
            hooks_.notify(QStringLiteral("Cannot begin a recording while replaying history"));
        }
        return;
    }
    creating_ = kind;
    emit stateChanged();
    if (hooks_.openPane) {
        hooks_.openPane(pane_);
    }
}

void TakReplay::cancelCreate() {
    creating_ = Creating::None;
    emit stateChanged();
}

std::optional<QString> TakReplay::askTitle(const QString& suggested) {
    QWidget* window = hooks_.window;
    QVBoxLayout* body = nullptr;
    QDialog* dialog = mapDialog(window, QStringLiteral("Replay Title"), body);
    auto* row = new QHBoxLayout;
    row->setContentsMargins(0, 10, 0, 0);
    auto* name = new QLineEdit(suggested);
    name->setToolTip(QStringLiteral("Replay Title"));
    auto* reset = new QPushButton(QStringLiteral("Reset"));
    reset->setFlat(true);
    reset->setCursor(Qt::PointingHandCursor);
    reset->setToolTip(QStringLiteral("Use Default"));
    reset->setStyleSheet(QStringLiteral("QPushButton { border: none; background: transparent; color: #F1F1F1; padding: 0 4px; }"));
    row->addWidget(name, 1);
    row->addWidget(reset);
    body->addLayout(row);
    auto* problem = new QLabel;
    problem->setStyleSheet(QStringLiteral("color: #FF483B;"));
    problem->hide();
    body->addWidget(problem);
    body->addSpacing(40);
    auto* buttons = new QHBoxLayout;
    auto* ok = dialogButton(QStringLiteral("OK"));
    auto* cancel = dialogButton(QStringLiteral("Cancel"));
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    body->addLayout(buttons);
    connect(reset, &QPushButton::clicked, name, [name, suggested] { name->setText(suggested); });
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(name, &QLineEdit::returnPressed, ok, &QPushButton::click);
    connect(ok, &QPushButton::clicked, dialog, [this, dialog, name, problem] {
        const QString title = name->text().trimmed();
        if (!replay::validTitle(title.toStdString())) {
            problem->setText(QStringLiteral("A title cannot be empty or use < > : \" / \\ | ? *"));
            problem->show();
            return;
        }
        const QString file = qs(replay::fileName(title.toStdString()));
        if (QFileInfo::exists(folder() + QLatin1Char('/') + file)) {
            problem->setText(QStringLiteral("%1 already exists").arg(file));
            problem->show();
            return;
        }
        dialog->accept();
    });
    dialog->setFixedWidth(340);
    name->setFocus();
    name->selectAll();
    const bool accepted = runCentred(window, dialog) == QDialog::Accepted;
    const QString title = name->text().trimmed();
    dialog->deleteLater();
    if (!accepted) {
        return std::nullopt;
    }
    return title;
}

void TakReplay::startLocal(std::vector<ReplayPoint> region) {
    if (state_ != State::Idle) {
        return;
    }
    const auto title = askTitle(qs(replay::defaultTitle(QDateTime::currentMSecsSinceEpoch())));
    if (!title) {
        return;
    }
    QDir().mkpath(folder());
    const QString path = folder() + QLatin1Char('/') + qs(replay::fileName(title->toStdString()));
    std::string error;
    db_ = replay::Database::open(QDir::toNativeSeparators(path).toStdString(), &error);
    if (!db_) {
        if (hooks_.notify) {
            hooks_.notify(QStringLiteral("Could not start the recording: %1").arg(qs(error)));
        }
        return;
    }
    recordingPath_ = path;
    region_ = std::move(region);
    recordedEvents_ = 0;
    recordedChats_ = 0;
    recordedUids_.clear();
    recordedChatIds_.clear();
    recordClock_.start();
    creating_ = Creating::None;
    setState(State::Recording);
    if (hooks_.notify) {
        hooks_.notify(QStringLiteral("Recording TAK Messages"));
    }
    if (hooks_.log) {
        hooks_.log(QStringLiteral("TAK Replay: recording to %1").arg(QDir::toNativeSeparators(path)));
    }
}

void TakReplay::autoStart() {
    if (!autoRecord() || state_ != State::Idle) {
        return;
    }
    QDir().mkpath(folder());
    const QString path = folder() + QLatin1Char('/') + qs(replay::fileName(replay::defaultTitle(QDateTime::currentMSecsSinceEpoch())));
    db_ = replay::Database::open(QDir::toNativeSeparators(path).toStdString());
    if (!db_) {
        return;
    }
    recordingPath_ = path;
    region_.clear();
    recordedEvents_ = 0;
    recordedChats_ = 0;
    recordedUids_.clear();
    recordedChatIds_.clear();
    recordClock_.start();
    setState(State::Recording);
    if (hooks_.notify) {
        hooks_.notify(QStringLiteral("Recording TAK Messages"));
    }
}

void TakReplay::pauseRecording() {
    if (state_ != State::Recording) {
        return;
    }
    setState(State::Paused);
    if (hooks_.notify) {
        hooks_.notify(QStringLiteral("Paused Recording TAK Messages"));
    }
}

void TakReplay::resumeRecording() {
    if (state_ != State::Paused) {
        return;
    }
    setState(State::Recording);
    if (hooks_.notify) {
        hooks_.notify(QStringLiteral("Resumed Recording TAK Events"));
    }
}

void TakReplay::stopRecording() {
    if (state_ == State::Idle) {
        return;
    }
    db_.reset();
    setState(State::Idle);
    if (hooks_.notify) {
        hooks_.notify(QStringLiteral("Stopped Recording TAK Messages"));
    }
    refreshRecordings();
    const QString path = recordingPath_;
    recordingPath_.clear();
    if (!replaying() && QFileInfo::exists(path)) {
        open(path);
    }
}

QString TakReplay::sourceFor(const QString& via) const {
    if (via == QLatin1String("server")) {
        const QString server = hooks_.serverName ? hooks_.serverName() : QString();
        return server.isEmpty() ? QStringLiteral("server") : server;
    }
    if (via == QLatin1String("nearby")) {
        return QStringLiteral("*:6969:udp");
    }
    return via;
}

void TakReplay::record(replay::Event event) {
    if (!db_ || state_ != State::Recording) {
        return;
    }
    if (!db_->append(event)) {
        return;
    }
    ++recordedEvents_;
    if (event.type == replay::kChat) {
        ++recordedChats_;
    } else if (replay::rootAttribute(event.message, "type").value_or(std::string()) != "t-x-d-d") {
        recordedUids_.insert(event.uid);
    }
}

void TakReplay::incoming(const QByteArray& bytes, const QString& via) {
    if (state_ != State::Recording) {
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const auto xml = replay::eventXml(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())), now);
    if (!xml) {
        return;
    }
    const std::string type = replay::rootAttribute(*xml, "type").value_or(std::string());
    if (replay::isChat(type)) {
        const auto chat = replay::chatFromCot(*xml, now);
        if (chat && recordedChatIds_.insert(chat->id).second) {
            record(replay::chatEvent(*chat, now));
        }
        return;
    }
    if (!replay::recordable(type)) {
        return;
    }
    if (!region_.empty() && type != "t-x-d-d") {
        const auto at = replay::pointOf(*xml);
        if (at && !(at->first == 0.0 && at->second == 0.0) && !replay::inside(region_, at->first, at->second)) {
            return;
        }
    }
    if (auto event = replay::cotEvent(*xml, sourceFor(via).toStdString(), now)) {
        record(std::move(*event));
    }
}

void TakReplay::outgoing(const QByteArray& bytes) { incoming(bytes, QString::fromLatin1(replay::kInternal.data())); }

void TakReplay::download(std::vector<ReplayPoint> region, qint64 startMs, qint64 endMs) {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (const auto problem = replay::rangeError(startMs, endMs, now)) {
        if (hooks_.notify) {
            hooks_.notify(qs(*problem));
        }
        return;
    }
    ServerApi* api = hooks_.api ? hooks_.api() : nullptr;
    if (api == nullptr || !api->configured()) {
        if (hooks_.notify) {
            hooks_.notify(QStringLiteral("Set the TAK server in Data Sync to download its history"));
        }
        return;
    }
    std::optional<replay::Box> box;
    if (region.size() >= 3) {
        box = replay::bounds(region);
    }
    pane_->setDownloading(true);
    const QString source = api->base().toString(QUrl::RemovePath | QUrl::RemoveQuery);
    api->cotHistory(QString::fromStdString(replay::historyQuery(startMs, endMs, box)),
                           [this, source, region](bool ok, const QByteArray& body, const QString& error) {
        pane_->setDownloading(false);
        if (!ok) {
            if (hooks_.notify) {
                hooks_.notify(QStringLiteral("Could not download the TAK server's history: %1").arg(error));
            }
            return;
        }
        const qint64 receivedMs = QDateTime::currentMSecsSinceEpoch();
        std::vector<replay::Event> events =
            replay::parseHistory(std::string_view(body.constData(), static_cast<std::size_t>(body.size())), source.toStdString(), receivedMs);
        if (region.size() >= 3) {
            events.erase(std::remove_if(events.begin(), events.end(),
                                        [&region](const replay::Event& e) {
                                            if (e.type != replay::kCot) {
                                                return false;
                                            }
                                            const auto at = replay::pointOf(e.message);
                                            return at && !replay::inside(region, at->first, at->second);
                                        }),
                         events.end());
        }
        if (events.empty()) {
            if (hooks_.notify) {
                hooks_.notify(QStringLiteral("The TAK server has no history for that time and region"));
            }
            return;
        }
        const auto title = askTitle(qs(replay::defaultTitle(receivedMs)));
        if (!title) {
            return;
        }
        QDir().mkpath(folder());
        const QString path = folder() + QLatin1Char('/') + qs(replay::fileName(title->toStdString()));
        auto db = replay::Database::open(QDir::toNativeSeparators(path).toStdString());
        if (!db || !db->appendAll(events)) {
            if (hooks_.notify) {
                hooks_.notify(QStringLiteral("Could not save %1").arg(QFileInfo(path).fileName()));
            }
            return;
        }
        db.reset();
        creating_ = Creating::None;
        emit stateChanged();
        refreshRecordings();
        if (hooks_.notify) {
            hooks_.notify(QStringLiteral("Downloaded %1 events from the TAK server").arg(events.size()));
        }
    });
}

void TakReplay::refreshRecordings() {
    recordings_.clear();
    const QDir dir(folder());
    const QFileInfoList files = dir.entryInfoList({QStringLiteral("*.cpr")}, QDir::Files);
    for (const QFileInfo& f : files) {
        if (!recordingPath_.isEmpty() && QFileInfo(recordingPath_) == f) {
            continue;
        }
        auto db = replay::Database::open(QDir::toNativeSeparators(f.absoluteFilePath()).toStdString());
        if (!db) {
            continue;
        }
        Recording r;
        r.path = f.absoluteFilePath();
        r.name = f.fileName();
        r.events = db->count();
        const auto events = db->events();
        r.startMs = events.empty() ? f.lastModified().toMSecsSinceEpoch() : replay::summarize(events).start;
        recordings_.push_back(std::move(r));
    }
    std::sort(recordings_.begin(), recordings_.end(), [](const Recording& a, const Recording& b) { return a.startMs > b.startMs; });
    emit recordingsChanged();
}

void TakReplay::openFolder() {
    QDir().mkpath(folder());
    QDesktopServices::openUrl(QUrl::fromLocalFile(folder()));
}

void TakReplay::remove(const QString& path) {
    if (!confirmAction(hooks_.window, QStringLiteral("Are You Sure?"), QStringLiteral("Delete TAK Replay Database?"))) {
        return;
    }
    if (QFileInfo(openPath_) == QFileInfo(path)) {
        close();
    }
    QFile::remove(path);
    refreshRecordings();
}

bool TakReplay::import(const QString& path) {
    auto probe = replay::Database::open(QDir::toNativeSeparators(path).toStdString());
    if (!probe) {
        return false;
    }
    probe.reset();
    QDir().mkpath(folder());
    const QString base = QFileInfo(path).completeBaseName();
    QString target = folder() + QLatin1Char('/') + qs(replay::fileName(base.toStdString()));
    for (int n = 2; QFileInfo::exists(target); ++n) {
        target = folder() + QLatin1Char('/') + qs(replay::fileName(QStringLiteral("%1 (%2)").arg(base).arg(n).toStdString()));
    }
    if (!QFile::copy(path, target)) {
        return false;
    }
    refreshRecordings();
    if (hooks_.notify) {
        hooks_.notify(QStringLiteral("Imported %1 successfully as %2").arg(QFileInfo(path).fileName(), QFileInfo(target).fileName()));
    }
    return true;
}

QString TakReplay::openName() const { return QFileInfo(openPath_).fileName(); }

void TakReplay::open(const QString& path) {
    if (replaying()) {
        close();
    }
    auto db = replay::Database::open(QDir::toNativeSeparators(path).toStdString());
    if (!db) {
        if (hooks_.notify) {
            hooks_.notify(QStringLiteral("Could not open %1").arg(QFileInfo(path).fileName()));
        }
        return;
    }
    events_ = db->events();
    db.reset();
    replay::sortByTime(events_);
    meta_.clear();
    meta_.reserve(events_.size());
    for (const replay::Event& e : events_) {
        Meta m;
        if (e.type == replay::kCot) {
            m.cotType = replay::rootAttribute(e.message, "type").value_or(std::string());
            if (m.cotType == "t-x-d-d") {
                m.deletes = replay::deletedUid(e.message);
            }
            const auto time = replay::rootAttribute(e.message, "time");
            const auto stale = replay::rootAttribute(e.message, "stale");
            const auto t = time ? cot::msFromIso(*time) : std::nullopt;
            const auto s = stale ? cot::msFromIso(*stale) : std::nullopt;
            if (t && s) {
                m.staleAfter = *s - *t;
            }
        }
        meta_.push_back(std::move(m));
    }
    summary_ = replay::summarize(events_);
    bins_ = replay::histogram(events_, summary_.start, summary_.end, kHistogramBins);
    decoded_.clear();
    live_.clear();
    cursor_ = 0;
    chatsShown_ = 0;
    playerTime_ = summary_.start;
    speed_ = 1.0;
    playing_ = false;
    active_ = false;
    openPath_ = path;
    if (hooks_.showTimeline) {
        hooks_.showTimeline(timeline_, QStringLiteral("TAK Replay Timeline (%1)").arg(openName()));
    }
    emit opened();
    emit playerChanged();
    emit chatChanged();
    emit stateChanged();
}

void TakReplay::close() {
    if (!replaying()) {
        return;
    }
    pause();
    leaveReplay();
    openPath_.clear();
    events_.clear();
    meta_.clear();
    decoded_.clear();
    bins_.clear();
    summary_ = replay::Summary{};
    if (hooks_.showTimeline) {
        hooks_.showTimeline(nullptr, QString());
    }
    emit chatChanged();
    emit stateChanged();
    if (hooks_.openPane) {
        hooks_.openPane(pane_);
    }
}

void TakReplay::enterReplay() {
    if (active_) {
        return;
    }
    active_ = true;
    if (hooks_.maskLive) {
        hooks_.maskLive(true);
    }
    rebuild(playerTime_);
}

void TakReplay::leaveReplay() {
    if (!active_) {
        return;
    }
    active_ = false;
    live_.clear();
    if (hooks_.show) {
        hooks_.show({}, {});
    }
    if (hooks_.maskLive) {
        hooks_.maskLive(false);
    }
}

std::size_t TakReplay::chatCount(qint64 time) const {
    std::size_t n = 0;
    for (std::size_t i = 0; i < events_.size() && events_[i].time <= time; ++i) {
        if (events_[i].type == replay::kChat) {
            ++n;
        }
    }
    return n;
}

void TakReplay::rebuild(qint64 time) {
    live_.clear();
    for (const std::size_t i : replay::stateAt(events_, time)) {
        live_[events_[i].uid] = i;
    }
    cursor_ = replay::firstAfter(events_, time);
    playerTime_ = time;
    render();
    const std::size_t chats = chatCount(time);
    if (chats != chatsShown_) {
        chatsShown_ = chats;
        emit chatChanged();
    }
}

void TakReplay::dropStale() {
    bool changed = false;
    for (auto it = live_.begin(); it != live_.end();) {
        const Meta& m = meta_[it->second];
        if (m.staleAfter && playerTime_ - events_[it->second].time > *m.staleAfter) {
            it = live_.erase(it);
            changed = true;
        } else {
            ++it;
        }
    }
    if (changed) {
        render();
    }
}

void TakReplay::advance(qint64 to) {
    const std::size_t until = replay::firstAfter(events_, to);
    bool changed = false;
    bool chats = false;
    for (std::size_t i = cursor_; i < until; ++i) {
        const replay::Event& e = events_[i];
        if (e.type == replay::kChat) {
            chats = true;
            continue;
        }
        if (e.type != replay::kCot) {
            continue;
        }
        if (!meta_[i].deletes.empty()) {
            changed = live_.erase(meta_[i].deletes) > 0 || changed;
            continue;
        }
        live_[e.uid] = i;
        changed = true;
    }
    cursor_ = until;
    playerTime_ = to;
    if (changed) {
        render();
    }
    dropStale();
    if (chats) {
        chatsShown_ = chatCount(to);
        emit chatChanged();
    }
}

void TakReplay::tick() {
    if (!playing_ || events_.empty()) {
        return;
    }
    const qint64 dt = playClock_.restart();
    qint64 to = playerTime_ + static_cast<qint64>(std::llround(static_cast<double>(dt) * speed_));
    bool done = false;
    if (to >= summary_.end) {
        to = summary_.end;
        done = speed_ > 0.0;
    }
    if (to <= summary_.start) {
        to = summary_.start;
        done = speed_ < 0.0;
    }
    if (speed_ > 0.0) {
        advance(to);
    } else if (replay::firstAfter(events_, to) != cursor_) {
        rebuild(to);
    } else {
        playerTime_ = to;
        dropStale();
    }
    if (done) {
        pause();
    }
    emit playerChanged();
}

void TakReplay::play() {
    if (events_.empty()) {
        return;
    }
    const bool restart = (speed_ > 0.0 && playerTime_ >= summary_.end) || (speed_ < 0.0 && playerTime_ <= summary_.start);
    if (!active_) {
        enterReplay();
    }
    if (restart) {
        rebuild(speed_ > 0.0 ? summary_.start : summary_.end);
    }
    playing_ = true;
    playClock_.start();
    playTimer_.start();
    emit playerChanged();
}

void TakReplay::pause() {
    if (!playing_) {
        return;
    }
    playing_ = false;
    playTimer_.stop();
    emit playerChanged();
}

void TakReplay::rewind() {
    speed_ = replay::slower(speed_);
    emit playerChanged();
}

void TakReplay::fastForward() {
    speed_ = replay::faster(speed_);
    emit playerChanged();
}

void TakReplay::seek(qint64 time) {
    if (events_.empty()) {
        return;
    }
    time = std::clamp<qint64>(time, summary_.start, summary_.end);
    if (!active_) {
        playerTime_ = time;
        enterReplay();
    } else {
        rebuild(time);
    }
    if (playing_) {
        playClock_.restart();
    }
    emit playerChanged();
}

void TakReplay::setPanTo(bool on) {
    panTo_ = on;
    QSettings().setValue(QString::fromLatin1(kPanKey), on);
    lastPanMs_ = 0;
    if (on && active_) {
        render();
    }
}

std::vector<replay::ChatMessage> TakReplay::chatHistory() const {
    std::vector<replay::ChatMessage> out;
    if (!active_) {
        return out;
    }
    for (std::size_t i = 0; i < events_.size() && events_[i].time <= playerTime_; ++i) {
        if (events_[i].type != replay::kChat) {
            continue;
        }
        if (auto chat = replay::parseChat(events_[i].message)) {
            if (chat->timeMs == 0) {
                chat->timeMs = events_[i].time;
            }
            out.push_back(std::move(*chat));
        }
    }
    return out;
}

const TakReplay::Decoded& TakReplay::decoded(std::size_t index) {
    const auto found = decoded_.find(index);
    if (found != decoded_.end()) {
        return found->second;
    }
    Decoded d;
    const replay::Event& e = events_[index];
    const auto event = cot::decodeFrame(e.message, e.time);
    const auto* det = event ? std::get_if<cot::Detection>(&*event) : nullptr;
    if (det != nullptr && det->hasPosition) {
        const QString type = qs(det->cotType);
        if (det->cotType == "b-m-p-s-p-i") {
            const auto at = det->uid.rfind(".SPI");
            const QString n = at == std::string::npos ? QStringLiteral("1") : qs(det->uid.substr(at + 4));
            d.point = LivePoint{det->lat, det->lon, qs(det->callsign.empty() ? det->uid : det->callsign), QString(),
                                QStringLiteral("#ff2d2d"), QStringLiteral("dp:") + n};
            d.extent.emplace_back(det->lat, det->lon);
        } else if (const auto object = cot::takObjectFrom(*det)) {
            const QString name = qs(object->name.empty() ? det->uid : object->name);
            if (object->shape == cot::TakShape::Point && !object->points.empty()) {
                d.point = LivePoint{object->points.front().first, object->points.front().second, name, qs(object->remarks),
                                    qs(object->colorHex), tactical::affiliationOf(type) ? QStringLiteral("cot_") + type : QString()};
                d.extent.push_back(object->points.front());
            } else {
                constexpr double kPi = 3.14159265358979323846;
                LiveLine line;
                line.name = name;
                std::vector<std::pair<double, double>> part;
                if (object->shape == cot::TakShape::Circle && !object->points.empty()) {
                    const auto [lat, lon] = object->points.front();
                    for (int i = 0; i <= 48; ++i) {
                        const double a = 2.0 * kPi * i / 48.0;
                        const double dLat = object->radius / 111320.0 * std::cos(a);
                        const double dLon = object->radius / (111320.0 * std::max(0.01, std::cos(lat * kPi / 180.0))) * std::sin(a);
                        part.emplace_back(lon + dLon, lat + dLat);
                        d.extent.emplace_back(lat + dLat, lon + dLon);
                    }
                } else {
                    for (const auto& [lat, lon] : object->points) {
                        part.emplace_back(lon, lat);
                        d.extent.emplace_back(lat, lon);
                    }
                    if (object->shape == cot::TakShape::Polygon && !part.empty()) {
                        part.push_back(part.front());
                    }
                }
                line.parts.push_back(std::move(part));
                d.line = std::move(line);
                d.point.name.clear();
            }
        } else {
            d.contact = true;
            const cot::DetectionStyle style = cot::detectionStyle(det->score, det->cotType, det->thresholds);
            QString colour = qs(style.fill);
            const bool track = style.tier == "track";
            if (track) {
                colour = QStringLiteral("#00ffff");
            }
            const bool withBar = det->courseDeg.has_value() && !qs(det->takvPlatform).startsWith(QLatin1String("WinTAK"), Qt::CaseInsensitive);
            d.point = LivePoint{det->lat, det->lon, qs(det->callsign.empty() ? det->uid : det->callsign),
                                track ? QStringLiteral("Team member") : qs(det->affiliation), colour,
                                track ? QStringLiteral("%1:%2").arg(withBar ? QStringLiteral("tak-ball-bar") : QStringLiteral("tak-ball"), colour)
                                      : QString(),
                                withBar ? det->courseDeg : std::nullopt};
            d.extent.emplace_back(det->lat, det->lon);
        }
    }
    return decoded_.emplace(index, std::move(d)).first->second;
}

void TakReplay::render() {
    if (!active_) {
        return;
    }
    std::vector<LivePoint> points;
    std::vector<LiveLine> lines;
    std::vector<ReplayPoint> extent;
    for (const auto& [uid, index] : live_) {
        const Decoded& d = decoded(index);
        if (d.line) {
            lines.push_back(*d.line);
        } else if (!d.extent.empty()) {
            points.push_back(d.point);
        }
        extent.insert(extent.end(), d.extent.begin(), d.extent.end());
    }
    if (hooks_.show) {
        hooks_.show(points, lines);
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (panTo_ && hooks_.fit && !extent.empty() && now - lastPanMs_ > 1000) {
        lastPanMs_ = now;
        double south = extent.front().first;
        double north = south;
        double west = extent.front().second;
        double east = west;
        for (const auto& [lat, lon] : extent) {
            south = std::min(south, lat);
            north = std::max(north, lat);
            west = std::min(west, lon);
            east = std::max(east, lon);
        }
        hooks_.fit(south, west, north, east);
    }
}

}  // namespace sa::app
