#include "ReplayPanes.h"

#include <QCheckBox>
#include <QDateTime>
#include <QDateTimeEdit>
#include <QDir>
#include <QFileDialog>
#include <QGridLayout>
#include <QGroupBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QPainter>
#include <QPainterPath>
#include <QPushButton>
#include <QScrollArea>
#include <QStackedWidget>
#include <QTimeZone>
#include <QToolButton>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "Icons.h"
#include "ReportPanes.h"
#include "ServerApi.h"
#include "TakReplay.h"
#include "Theme.h"

namespace sa::app {
namespace {

const QColor kRecordRed{0xFF, 0x2D, 0x2D};

QToolButton* paneTool(const QString& icon, const QString& tip, const QColor& ink) {
    auto* b = new QToolButton;
    b->setObjectName(QStringLiteral("ReportTool"));
    b->setIcon(icons::icon(icon, ink, ink, theme::kTextDisabled));
    b->setIconSize(QSize(24, 24));
    b->setFixedSize(34, 34);
    b->setToolTip(tip);
    b->setFocusPolicy(Qt::TabFocus);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

QPushButton* wideButton(const QString& text) {
    auto* b = new QPushButton(text);
    b->setObjectName(QStringLiteral("MapDialogButton"));
    b->setMinimumHeight(38);
    b->setAutoDefault(false);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

QLabel* text(const QString& value, int px = 12, const QColor& ink = theme::kText, QFont::Weight weight = QFont::Normal) {
    auto* l = new QLabel(value);
    l->setFont(theme::ui(px, weight));
    QPalette p = l->palette();
    p.setColor(QPalette::WindowText, ink);
    l->setPalette(p);
    return l;
}

QString degrees(double lat, double lon) {
    return QStringLiteral("%1 %2°  %3 %4°")
        .arg(lat >= 0 ? QStringLiteral("N") : QStringLiteral("S"))
        .arg(std::fabs(lat), 0, 'f', 5)
        .arg(lon >= 0 ? QStringLiteral("E") : QStringLiteral("W"))
        .arg(std::fabs(lon), 0, 'f', 5);
}

QString startedText(qint64 ms) {
    const QDateTime at = QDateTime::fromMSecsSinceEpoch(ms);
    if (at.date() == QDate::currentDate()) {
        return at.toString(QStringLiteral("HH:mm:ss"));
    }
    return at.toString(QStringLiteral("M/d/yyyy HH:mm:ss"));
}

QString clock(qint64 ms) {
    const qint64 s = std::max<qint64>(0, ms / 1000);
    return QStringLiteral("%1:%2:%3")
        .arg(s / 3600, 2, 10, QLatin1Char('0'))
        .arg(s / 60 % 60, 2, 10, QLatin1Char('0'))
        .arg(s % 60, 2, 10, QLatin1Char('0'));
}

}  // namespace

ReplayRegionPreview::ReplayRegionPreview(QWidget* parent) : QWidget(parent) { setFixedSize(84, 44); }

void ReplayRegionPreview::setRegion(const std::vector<std::pair<double, double>>& region) {
    region_ = region;
    update();
}

void ReplayRegionPreview::paintEvent(QPaintEvent*) {
    if (region_.size() < 3) {
        return;
    }
    double south = region_.front().first;
    double north = south;
    double west = region_.front().second;
    double east = west;
    for (const auto& [lat, lon] : region_) {
        south = std::min(south, lat);
        north = std::max(north, lat);
        west = std::min(west, lon);
        east = std::max(east, lon);
    }
    const QRectF box = QRectF(rect()).adjusted(6, 6, -6, -6);
    const double w = std::max(1e-9, east - west);
    const double h = std::max(1e-9, north - south);
    const double scale = std::min(box.width() / w, box.height() / h);
    const QPointF origin(box.center().x() - w * scale / 2, box.center().y() + h * scale / 2);
    QPainterPath path;
    for (std::size_t i = 0; i < region_.size(); ++i) {
        const QPointF p(origin.x() + (region_[i].second - west) * scale, origin.y() - (region_[i].first - south) * scale);
        if (i == 0) {
            path.moveTo(p);
        } else {
            path.lineTo(p);
        }
    }
    path.closeSubpath();
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(QPen(theme::kText, 2.0));
    painter.setBrush(QColor(0, 0, 0, 160));
    painter.drawPath(path);
}

ReplayPane::ReplayPane(TakReplay* replay, QWidget* parent) : QWidget(parent), replay_(replay) {
    setStyleSheet(QStringLiteral(
        "QToolButton#ReportTool { background: #1E1E1E; border: 1px solid #55555A; border-radius: 3px; }"
        "QToolButton#ReportTool:hover { background: #3E3E40; }"
        "QToolButton#ReportTool:disabled { background: #3A3A3C; border-color: #3F3F46; }"
        "QToolButton#ReplayRowTool { background: #1E1E1E; border: 1px solid #55555A; border-radius: 3px; }"
        "QToolButton#ReplayRowTool:hover { background: #3E3E40; }"
        "QPushButton#ReplayOpen { background: #1E1E1E; border: 1px solid #55555A; border-radius: 3px; padding: 3px 6px; color: #F1F1F1; }"
        "QPushButton#ReplayOpen:hover { background: #3E3E40; }"
        "QPushButton#ReplayPick { background: #1E1E1E; border: 1px solid #55555A; border-radius: 3px; padding: 5px 8px; color: #F1F1F1; }"
        "QPushButton#ReplayPick:hover { background: #3E3E40; }"
        "QPushButton#ReplayPick:disabled { background: #5A5A5E; color: #C8C8C8; border-color: #5A5A5E; }"
        "QGroupBox { border: 1px solid #9E9E9E; margin-top: 10px; padding-top: 6px; }"
        "QGroupBox::title { subcontrol-origin: margin; left: 6px; padding: 0 3px; color: #F1F1F1; }"));
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);

    auto* bar = new QWidget;
    auto* tools = new QHBoxLayout(bar);
    tools->setContentsMargins(6, 6, 6, 6);
    tools->setSpacing(6);
    tools->addStretch(1);
    record_ = paneTool(QStringLiteral("radio_button_checked"), QStringLiteral("Begin New Local Replay Recording"), kRecordRed);
    stop_ = paneTool(QStringLiteral("stop_circle"), QStringLiteral("Stop Recording"), theme::kText);
    cloud_ = paneTool(QStringLiteral("cloud_download"), QStringLiteral("Download Server Replay Recording"), theme::kText);
    folder_ = paneTool(QStringLiteral("folder_open"), QStringLiteral("Open recordings folder"), theme::kText);
    settings_ = paneTool(QStringLiteral("settings"), QStringLiteral("TAK Replay Settings"), theme::kText);
    for (QToolButton* b : {record_, stop_, cloud_, folder_, settings_}) {
        tools->addWidget(b);
    }
    column->addWidget(bar);
    auto* rule = new QFrame;
    rule->setFixedHeight(1);
    rule->setStyleSheet(QStringLiteral("background: #3F3F46;"));
    column->addWidget(rule);

    pages_ = new QStackedWidget;
    column->addWidget(pages_, 1);

    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    listPage_ = new QWidget;
    listColumn_ = new QVBoxLayout(listPage_);
    listColumn_->setContentsMargins(4, 6, 4, 6);
    listColumn_->setSpacing(4);
    listColumn_->addStretch(1);
    scroll->setWidget(listPage_);
    pages_->addWidget(scroll);

    createPage_ = new QWidget;
    auto* create = new QVBoxLayout(createPage_);
    create->setContentsMargins(4, 4, 4, 6);
    create->setSpacing(6);
    auto* group = new QGroupBox(QStringLiteral("Select Region:"));
    auto* groupRow = new QHBoxLayout(group);
    groupRow->setContentsMargins(6, 8, 6, 6);
    auto* buttons = new QVBoxLayout;
    buttons->setSpacing(6);
    const QStringList pickNames{QStringLiteral("Select Map View"), QStringLiteral("Select Polygon Region"),
                                QStringLiteral("Select Rectangular Region"), QStringLiteral("Select Existing Shape")};
    for (const QString& name : pickNames) {
        auto* b = new QPushButton(name);
        b->setObjectName(QStringLiteral("ReplayPick"));
        b->setCursor(Qt::PointingHandCursor);
        b->setMinimumWidth(160);
        buttons->addWidget(b);
        pickers_.push_back(b);
    }
    reset_ = new QPushButton(QStringLiteral("Reset Region Selection"));
    reset_->setObjectName(QStringLiteral("ReplayPick"));
    reset_->setCursor(Qt::PointingHandCursor);
    buttons->addWidget(reset_);
    groupRow->addLayout(buttons);
    auto* previewColumn = new QVBoxLayout;
    previewColumn->addStretch(1);
    preview_ = new ReplayRegionPreview;
    previewColumn->addWidget(preview_, 0, Qt::AlignHCenter);
    previewColumn->addSpacing(18);
    centre_ = text(QString(), 11);
    centre_->setAlignment(Qt::AlignCenter);
    centre_->setWordWrap(true);
    previewColumn->addWidget(centre_);
    previewColumn->addStretch(1);
    groupRow->addLayout(previewColumn, 1);
    create->addWidget(group);

    serverRows_ = new QWidget;
    auto* grid = new QGridLayout(serverRows_);
    grid->setContentsMargins(0, 4, 0, 0);
    grid->setHorizontalSpacing(8);
    grid->setVerticalSpacing(8);
    const auto stamp = [](QDateTimeEdit* e) {
        e->setTimeZone(QTimeZone::UTC);
        e->setDisplayFormat(QStringLiteral("dddd, MMMM d, yyyy h:mm:ss AP"));
        e->setCalendarPopup(true);
        e->setMinimumHeight(30);
    };
    const QDateTime now = QDateTime::currentDateTimeUtc();
    from_ = new QDateTimeEdit(now.addSecs(-2 * 3600));
    to_ = new QDateTimeEdit(now);
    stamp(from_);
    stamp(to_);
    grid->addWidget(text(QStringLiteral("Start Time:")), 0, 0, Qt::AlignRight);
    grid->addWidget(from_, 0, 1);
    grid->addWidget(text(QStringLiteral("End Time:")), 1, 0, Qt::AlignRight);
    grid->addWidget(to_, 1, 1);
    grid->addWidget(text(QStringLiteral("Time Span:")), 2, 0, Qt::AlignRight);
    span_ = text(QString(), 16);
    grid->addWidget(span_, 2, 1);
    spanError_ = text(QString(), 11, QColor(0xFF, 0x48, 0x3B));
    spanError_->setWordWrap(true);
    grid->addWidget(spanError_, 3, 1);
    grid->addWidget(text(QStringLiteral("Server")), 4, 0, Qt::AlignRight);
    server_ = text(QString(), 12);
    server_->setStyleSheet(QStringLiteral("QLabel { background: #1E1E1E; border: 1px solid #55555A; padding: 6px; }"));
    grid->addWidget(server_, 4, 1);
    grid->setColumnStretch(1, 1);
    create->addWidget(serverRows_);
    create->addStretch(1);
    auto* actions = new QHBoxLayout;
    actions->setSpacing(6);
    start_ = wideButton(QStringLiteral("Start Recording"));
    download_ = wideButton(QStringLiteral("Download"));
    auto* cancel = wideButton(QStringLiteral("Cancel"));
    actions->addWidget(start_, 1);
    actions->addWidget(download_, 1);
    actions->addWidget(cancel, 1);
    create->addLayout(actions);
    pages_->addWidget(createPage_);

    activePage_ = new QWidget;
    auto* active = new QVBoxLayout(activePage_);
    active->setContentsMargins(6, 8, 6, 6);
    active->setSpacing(2);
    elapsed_ = text(QString(), 12);
    eventCount_ = text(QString(), 12);
    itemCount_ = text(QString(), 12);
    chatCount_ = text(QString(), 12);
    for (QLabel* l : {elapsed_, eventCount_, itemCount_, chatCount_}) {
        active->addWidget(l);
    }
    active->addStretch(1);
    pages_->addWidget(activePage_);

    busyPage_ = new QWidget;
    auto* busy = new QVBoxLayout(busyPage_);
    busy->addStretch(1);
    auto* busyText = text(QStringLiteral("Downloading History..."), 14);
    busyText->setAlignment(Qt::AlignCenter);
    busy->addWidget(busyText);
    busy->addStretch(2);
    pages_->addWidget(busyPage_);

    connect(record_, &QToolButton::clicked, this, [this] { replay_->create(TakReplay::Creating::Local); });
    connect(stop_, &QToolButton::clicked, replay_, &TakReplay::stopRecording);
    connect(cloud_, &QToolButton::clicked, this, [this] {
        const QDateTime utcNow = QDateTime::currentDateTimeUtc();
        from_->setDateTime(utcNow.addSecs(-2 * 3600));
        to_->setDateTime(utcNow);
        replay_->create(TakReplay::Creating::Server);
    });
    connect(folder_, &QToolButton::clicked, replay_, &TakReplay::openFolder);
    connect(settings_, &QToolButton::clicked, this, &ReplayPane::showSettings);
    connect(pickers_[0], &QPushButton::clicked, this, [this] {
        const auto& hooks = replay_->hooks();
        if (!hooks.viewBounds) {
            return;
        }
        if (const auto view = hooks.viewBounds()) {
            const auto [sw, ne] = *view;
            setRegion({{sw.first, sw.second}, {sw.first, ne.second}, {ne.first, ne.second}, {ne.first, sw.second}});
        }
    });
    connect(pickers_[1], &QPushButton::clicked, this, [this] {
        if (replay_->hooks().sketch) {
            replay_->hooks().sketch(false, [this](std::vector<std::pair<double, double>> region) { setRegion(std::move(region)); });
        }
    });
    connect(pickers_[2], &QPushButton::clicked, this, [this] {
        if (replay_->hooks().sketch) {
            replay_->hooks().sketch(true, [this](std::vector<std::pair<double, double>> region) { setRegion(std::move(region)); });
        }
    });
    connect(pickers_[3], &QPushButton::clicked, this, [this] {
        if (replay_->hooks().pickShape) {
            replay_->hooks().pickShape([this](std::vector<std::pair<double, double>> region) { setRegion(std::move(region)); });
        }
    });
    connect(reset_, &QPushButton::clicked, this, [this] { setRegion({}); });
    connect(start_, &QPushButton::clicked, this, [this] {
        auto region = region_;
        setRegion({});
        replay_->startLocal(std::move(region));
    });
    connect(download_, &QPushButton::clicked, this, [this] {
        replay_->download(region_, from_->dateTime().toMSecsSinceEpoch(), to_->dateTime().toMSecsSinceEpoch());
    });
    connect(cancel, &QPushButton::clicked, this, [this] {
        setRegion({});
        replay_->cancelCreate();
    });
    connect(from_, &QDateTimeEdit::dateTimeChanged, this, &ReplayPane::refreshCreate);
    connect(to_, &QDateTimeEdit::dateTimeChanged, this, &ReplayPane::refreshCreate);
    connect(replay_, &TakReplay::stateChanged, this, &ReplayPane::refresh);
    connect(replay_, &TakReplay::recordingsChanged, this, &ReplayPane::refreshList);
    connect(replay_, &TakReplay::countersChanged, this, &ReplayPane::refreshCounters);
    refreshList();
    refresh();
}

void ReplayPane::setDownloading(bool on) {
    downloading_ = on;
    refresh();
}

void ReplayPane::refresh() {
    const bool idle = replay_->state() == TakReplay::State::Idle;
    const bool creating = replay_->creating() != TakReplay::Creating::None;
    record_->setEnabled(idle && !creating && !replay_->replaying() && !downloading_);
    stop_->setEnabled(!idle);
    cloud_->setEnabled(idle && !creating && !downloading_);
    if (downloading_) {
        pages_->setCurrentWidget(busyPage_);
    } else if (!idle) {
        pages_->setCurrentWidget(activePage_);
        refreshCounters();
    } else if (creating) {
        const bool server = replay_->creating() == TakReplay::Creating::Server;
        serverRows_->setVisible(server);
        start_->setVisible(!server);
        download_->setVisible(server);
        pages_->setCurrentWidget(createPage_);
        refreshCreate();
    } else {
        pages_->setCurrentIndex(0);
    }
}

void ReplayPane::refreshList() {
    while (listColumn_->count() > 1) {
        QLayoutItem* item = listColumn_->takeAt(0);
        delete item->widget();
        delete item;
    }
    int at = 0;
    for (const TakReplay::Recording& r : replay_->recordings()) {
        auto* row = new QWidget;
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(2, 2, 2, 2);
        line->setSpacing(6);
        auto* words = new QVBoxLayout;
        words->setSpacing(0);
        auto* name = text(r.name, 13, theme::kText, QFont::Bold);
        name->setToolTip(QDir::toNativeSeparators(r.path));
        words->addWidget(name);
        words->addWidget(text(QStringLiteral("%1 Events (%2)").arg(r.events).arg(startedText(r.startMs)), 11, theme::kTextDim));
        line->addLayout(words, 1);
        auto* open = new QPushButton(QStringLiteral("Open"));
        open->setObjectName(QStringLiteral("ReplayOpen"));
        open->setCursor(Qt::PointingHandCursor);
        auto* remove = new QToolButton;
        remove->setObjectName(QStringLiteral("ReplayRowTool"));
        remove->setIcon(icons::icon(QStringLiteral("delete"), QColor(0xFF, 0x48, 0x3B), QColor(0xFF, 0x6B, 0x60), theme::kTextDisabled));
        remove->setIconSize(QSize(18, 18));
        remove->setFixedSize(28, 28);
        remove->setToolTip(QStringLiteral("Delete"));
        remove->setCursor(Qt::PointingHandCursor);
        line->addWidget(open, 0, Qt::AlignVCenter);
        line->addWidget(remove, 0, Qt::AlignVCenter);
        const QString path = r.path;
        connect(open, &QPushButton::clicked, replay_, [this, path] { replay_->open(path); });
        connect(remove, &QToolButton::clicked, replay_, [this, path] { replay_->remove(path); });
        listColumn_->insertWidget(at++, row);
    }
}

void ReplayPane::refreshCounters() {
    const TakReplay::Counters c = replay_->counters();
    const QString paused = replay_->state() == TakReplay::State::Paused ? QStringLiteral("Paused · ") : QString();
    elapsed_->setText(paused + QStringLiteral("Recording for %1").arg(clock(c.elapsedMs)));
    eventCount_->setText(QStringLiteral("%1 Events").arg(c.events));
    itemCount_->setText(QStringLiteral("%1 Map Items").arg(c.mapItems));
    chatCount_->setText(QStringLiteral("%1 Chat Messages").arg(c.chats));
}

void ReplayPane::refreshCreate() {
    const bool chosen = region_.size() >= 3;
    for (QPushButton* b : pickers_) {
        b->setEnabled(!chosen);
    }
    reset_->setEnabled(chosen);
    preview_->setRegion(region_);
    if (chosen) {
        double lat = 0.0;
        double lon = 0.0;
        for (const auto& [a, b] : region_) {
            lat += a;
            lon += b;
        }
        lat /= static_cast<double>(region_.size());
        lon /= static_cast<double>(region_.size());
        centre_->setText(degrees(lat, lon));
    } else {
        centre_->clear();
    }
    start_->setEnabled(chosen);
    const qint64 from = from_->dateTime().toMSecsSinceEpoch();
    const qint64 to = to_->dateTime().toMSecsSinceEpoch();
    const qint64 minutes = std::max<qint64>(0, (to - from) / 60000);
    span_->setText(QStringLiteral("%1:%2").arg(minutes / 60).arg(minutes % 60, 2, 10, QLatin1Char('0')));
    const auto problem = replay::rangeError(from, to, QDateTime::currentMSecsSinceEpoch());
    spanError_->setText(problem ? QString::fromStdString(*problem) : QString());
    spanError_->setVisible(problem.has_value());
    const ServerApi* api = replay_->hooks().api ? replay_->hooks().api() : nullptr;
    const bool server = api != nullptr && api->configured();
    server_->setText(server ? api->base().host() : QStringLiteral("No TAK server — set one in Data Sync"));
    download_->setEnabled(chosen && server && !problem);
}

void ReplayPane::setRegion(std::vector<std::pair<double, double>> region) {
    region_ = std::move(region);
    refreshCreate();
}

void ReplayPane::showSettings() {
    auto* content = new QWidget;
    content->setMinimumWidth(320);
    auto* column = new QVBoxLayout(content);
    column->setContentsMargins(4, 4, 4, 4);
    column->setSpacing(6);
    column->addWidget(text(QStringLiteral("TAK Replay Settings"), 14, theme::kText, QFont::DemiBold));
    auto* autoRow = new QHBoxLayout;
    auto* autoWords = new QVBoxLayout;
    autoWords->setSpacing(0);
    autoWords->addWidget(text(QStringLiteral("Auto Record"), 13));
    auto* autoHelp = text(QStringLiteral("Automatically begin a recording of CoT events on startup"), 11, theme::kTextDim);
    autoHelp->setWordWrap(true);
    autoWords->addWidget(autoHelp);
    autoRow->addLayout(autoWords, 1);
    auto* autoBox = new QCheckBox;
    autoBox->setChecked(replay_->autoRecord());
    autoRow->addWidget(autoBox, 0, Qt::AlignTop);
    column->addLayout(autoRow);
    column->addSpacing(6);
    column->addWidget(text(QStringLiteral("Recordings Directory"), 13, theme::kText, QFont::DemiBold));
    auto* dirRow = new QHBoxLayout;
    auto* path = text(QDir::toNativeSeparators(replay_->folder()), 11);
    path->setWordWrap(true);
    path->setToolTip(QStringLiteral("Directory of TAK Replay recording files"));
    dirRow->addWidget(path, 1);
    auto* change = paneTool(QStringLiteral("edit"), QStringLiteral("Change the recordings directory"), theme::kText);
    auto* reset = paneTool(QStringLiteral("delete"), QStringLiteral("Use the default directory"), QColor(0xFF, 0x48, 0x3B));
    dirRow->addWidget(change, 0, Qt::AlignTop);
    dirRow->addWidget(reset, 0, Qt::AlignTop);
    column->addLayout(dirRow);
    QWidget* popup = popupFrame(settings_, content);
    popup->setAttribute(Qt::WA_DeleteOnClose);
    connect(autoBox, &QCheckBox::toggled, replay_, &TakReplay::setAutoRecord);
    connect(change, &QToolButton::clicked, popup, [this, path, popup] {
        popup->hide();
        const QString dir = QFileDialog::getExistingDirectory(window(), QStringLiteral("Recordings Directory"), replay_->folder());
        if (!dir.isEmpty()) {
            replay_->setFolder(dir);
            path->setText(QDir::toNativeSeparators(replay_->folder()));
        }
        popup->close();
    });
    connect(reset, &QToolButton::clicked, popup, [this, path] {
        replay_->resetFolder();
        path->setText(QDir::toNativeSeparators(replay_->folder()));
    });
    popup->adjustSize();
    const QPoint anchor = settings_->mapToGlobal(QPoint(settings_->width(), settings_->height() + 2));
    popup->move(anchor - QPoint(popup->width(), 0));
    popup->show();
}

}  // namespace sa::app
