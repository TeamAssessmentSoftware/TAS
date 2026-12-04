#include "DataSyncPane.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDialog>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QPushButton>
#include <QRegularExpression>
#include <QScrollArea>
#include <QSettings>
#include <QStackedWidget>
#include <QToolButton>
#include <QVBoxLayout>

#include "Hashtags.h"
#include "Icons.h"
#include "MapRadial.h"
#include "TacticalMarkers.h"
#include "Theme.h"
#include "sa/cot/Cot.h"
#include "sa/tak/Event.h"

namespace sa::app {
namespace {

constexpr const char* kAutoKey = "datasync/autopublish";

QToolButton* rowButton(const QString& icon, const QString& tip, const QColor& ink = theme::kText) {
    auto* b = new QToolButton;
    b->setProperty("role", "rowAction");
    b->setIcon(icons::icon(icon, ink, ink, ink));
    b->setIconSize(QSize(20, 20));
    b->setToolTip(tip);
    b->setFocusPolicy(Qt::TabFocus);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

QLabel* small(const QString& text) {
    auto* l = new QLabel(text);
    l->setFont(theme::ui(9));
    l->setStyleSheet(QStringLiteral("color: #9E9E9E;"));
    l->setWordWrap(true);
    return l;
}

void clear(QVBoxLayout* layout, int keep) {
    while (layout->count() > keep) {
        QLayoutItem* item = layout->takeAt(0);
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
}

QString when(const QString& iso) {
    const QDateTime t = QDateTime::fromString(iso, Qt::ISODateWithMs);
    return t.isValid() ? t.toLocalTime().toString(QStringLiteral("dd MMMM yyyy HH:mm")) : iso;
}

QPushButton* dialogButton(const QString& text) {
    auto* b = new QPushButton(text);
    b->setObjectName(QStringLiteral("MapDialogButton"));
    b->setMinimumSize(150, 30);
    b->setAutoDefault(false);
    return b;
}

}  // namespace

DataSyncPane::DataSyncPane(DataSyncHooks hooks, ServerApi* api, QWidget* parent) : QWidget(parent), hooks_(std::move(hooks)), api_(api) {
    setStyleSheet(QStringLiteral("#FeedRow { background: #2D2D30; border-bottom: 1px solid #3F3F46; }"
                                 "#FeedItemRow { background: #252526; border-bottom: 1px solid #333337; }"));
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(8, 8, 8, 0);
    column->setSpacing(6);

    auto* form = new QFormLayout;
    form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    form->setHorizontalSpacing(8);
    form->setVerticalSpacing(6);
    QSettings settings;
    address_ = new QLineEdit(settings.value(QStringLiteral("datasync/server")).toString());
    address_->setPlaceholderText(QStringLiteral("http://tak.example.org:8080"));
    address_->setToolTip(QStringLiteral("The TAK server's web address for data packages and feeds. Filled in from your TAK server connection."));
    user_ = new QLineEdit(settings.value(QStringLiteral("datasync/user")).toString());
    user_->setPlaceholderText(QStringLiteral("Optional"));
    password_ = new QLineEdit;
    password_->setEchoMode(QLineEdit::Password);
    password_->setPlaceholderText(QStringLiteral("Optional"));
    form->addRow(QStringLiteral("Server"), address_);
    form->addRow(QStringLiteral("User"), user_);
    form->addRow(QStringLiteral("Password"), password_);
    column->addLayout(form);
    auto* top = new QHBoxLayout;
    status_ = small(QString());
    top->addWidget(status_, 1);
    auto* refreshButton = rowButton(QStringLiteral("refresh"), QStringLiteral("Refresh the feeds"));
    auto* add = rowButton(QStringLiteral("rss_feed"), QStringLiteral("Create a new feed"));
    top->addWidget(refreshButton);
    top->addWidget(add);
    column->addLayout(top);
    connect(refreshButton, &QToolButton::clicked, this, [this] {
        applyServer();
        refresh();
    });
    connect(add, &QToolButton::clicked, this, &DataSyncPane::newFeed);
    for (QLineEdit* e : {address_, user_, password_}) {
        connect(e, &QLineEdit::returnPressed, refreshButton, &QToolButton::click);
    }

    pages_ = new QStackedWidget;
    auto* listScroll = new QScrollArea;
    listScroll->setWidgetResizable(true);
    listScroll->setFrameShape(QFrame::NoFrame);
    auto* listHolder = new QWidget;
    listRows_ = new QVBoxLayout(listHolder);
    listRows_->setContentsMargins(0, 0, 0, 0);
    listRows_->setSpacing(0);
    listRows_->addStretch(1);
    listScroll->setWidget(listHolder);
    pages_->addWidget(listScroll);
    auto* feedScroll = new QScrollArea;
    feedScroll->setWidgetResizable(true);
    feedScroll->setFrameShape(QFrame::NoFrame);
    feedPage_ = new QWidget;
    feedRows_ = new QVBoxLayout(feedPage_);
    feedRows_->setContentsMargins(0, 0, 0, 0);
    feedRows_->setSpacing(0);
    feedRows_->addStretch(1);
    feedScroll->setWidget(feedPage_);
    pages_->addWidget(feedScroll);
    column->addWidget(pages_, 1);

    for (const QString& name : settings.value(QStringLiteral("datasync/subscribed")).toStringList()) {
        subscribed_.insert(name);
    }
    timer_.setInterval(kRefreshMs);
    connect(&timer_, &QTimer::timeout, this, &DataSyncPane::refresh);
    soon_.setSingleShot(true);
    soon_.setInterval(1500);
    connect(&soon_, &QTimer::timeout, this, &DataSyncPane::refresh);
    applyServer();
    rebuildList();
    if (api_->configured()) {
        timer_.start();
        QTimer::singleShot(2000, this, &DataSyncPane::refresh);
    }
}

void DataSyncPane::applyServer() {
    QString address = address_->text().trimmed();
    if (address.isEmpty() && hooks_.serverHost) {
        if (const QString host = hooks_.serverHost(); !host.isEmpty()) {
            address = QStringLiteral("http://%1:8080").arg(host);
            address_->setText(address);
        }
    }
    if (!address.isEmpty() && !address.contains(QStringLiteral("://"))) {
        address = QStringLiteral("http://") + address;
    }
    QUrl url(address);
    if (url.isValid() && url.port() < 0 && url.scheme() == QLatin1String("http")) {
        url.setPort(8080);
    }
    const bool changed = url != api_->base() || user_->text().trimmed() != api_->user();
    api_->setBase(url);
    api_->setCredentials(user_->text().trimmed(), password_->text());
    api_->setClientUid(hooks_.selfUid ? hooks_.selfUid() : QString());
    QSettings settings;
    settings.setValue(QStringLiteral("datasync/server"), address_->text().trimmed());
    settings.setValue(QStringLiteral("datasync/user"), user_->text().trimmed());
    if (api_->configured()) {
        if (!timer_.isActive()) {
            timer_.start();
        }
    } else {
        timer_.stop();
        setStatus(QStringLiteral("Enter your TAK server, or connect to one in Contacts."));
    }
    if (changed) {
        emit serverChanged();
    }
}

void DataSyncPane::setStatus(const QString& text) { status_->setText(text); }

void DataSyncPane::refresh() {
    if (!api_->configured() || loading_) {
        return;
    }
    loading_ = true;
    setStatus(QStringLiteral("Loading feeds from %1…").arg(api_->base().host()));
    api_->missions([this](bool ok, const QList<Mission>& list, const QString& error) {
        loading_ = false;
        if (!ok) {
            setStatus(QStringLiteral("Unable to load feeds: %1").arg(error));
            return;
        }
        missions_.clear();
        for (const Mission& m : list) {
            if (m.tool.isEmpty() || m.tool.compare(QLatin1String("public"), Qt::CaseInsensitive) == 0) {
                missions_ << m;
            }
        }
        std::sort(missions_.begin(), missions_.end(), [](const Mission& a, const Mission& b) {
            return a.name.compare(b.name, Qt::CaseInsensitive) < 0;
        });
        std::set<QString> live;
        for (const Mission& m : missions_) {
            live.insert(m.name);
        }
        for (auto it = subscribed_.begin(); it != subscribed_.end();) {
            it = live.count(*it) != 0 ? std::next(it) : subscribed_.erase(it);
        }
        setStatus(missions_.isEmpty() ? QStringLiteral("No Feeds on %1").arg(api_->base().host())
                                      : QStringLiteral("%1 feeds on %2 · updated %3")
                                            .arg(missions_.size())
                                            .arg(api_->base().host(), QTime::currentTime().toString(QStringLiteral("HH:mm"))));
        rebuildList();
        if (!open_.isEmpty()) {
            rebuildFeed();
        }
        loadItems();
        autoPublish();
    });
}

void DataSyncPane::rebuildList() {
    clear(listRows_, 1);
    int at = 0;
    if (missions_.isEmpty()) {
        auto* none = small(api_->configured() ? QStringLiteral("No Feeds") : QStringLiteral("No server set"));
        none->setContentsMargins(6, 10, 6, 10);
        listRows_->insertWidget(at++, none);
        return;
    }
    const QString self = hooks_.selfUid ? hooks_.selfUid() : QString();
    for (const Mission& m : missions_) {
        auto* row = new QWidget;
        row->setObjectName(QStringLiteral("FeedRow"));
        row->setAttribute(Qt::WA_StyledBackground);
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(6, 6, 4, 6);
        line->setSpacing(4);
        auto* icon = new QLabel;
        const QColor ink = subscribed(m.name) ? theme::kTabLine : theme::kTextMuted;
        icon->setPixmap(icons::icon(QStringLiteral("sync"), ink, ink, ink).pixmap(22, 22));
        line->addWidget(icon);
        auto* text = new QVBoxLayout;
        text->setSpacing(0);
        auto* name = new QLabel(m.name);
        name->setFont(theme::ui(12, QFont::DemiBold));
        text->addWidget(name);
        QStringList facts;
        if (!m.description.isEmpty()) {
            facts << m.description;
        }
        facts << QStringLiteral("%1 items · %2 files").arg(m.uids.size()).arg(m.files.size());
        if (!m.keywords.isEmpty()) {
            QStringList tags;
            for (const QString& k : m.keywords) {
                tags << (k.startsWith(QLatin1Char('#')) ? k : QStringLiteral("#") + k);
            }
            facts << tags.join(QLatin1Char(' '));
        }
        text->addWidget(small(facts.join(QStringLiteral("  ·  "))));
        line->addLayout(text, 1);
        auto* sub = rowButton(subscribed(m.name) ? QStringLiteral("check_box") : QStringLiteral("check_box_outline_blank"),
                              subscribed(m.name) ? QStringLiteral("Subscribed. Click to unsubscribe.")
                                                 : QStringLiteral("Subscribe to see this feed on the map"));
        auto* openButton = rowButton(QStringLiteral("chevron_right"), QStringLiteral("Open the feed"));
        line->addWidget(sub);
        if (m.creatorUid == self && !self.isEmpty()) {
            auto* drop = rowButton(QStringLiteral("delete"), QStringLiteral("Delete this feed from the server"), theme::kDanger);
            connect(drop, &QToolButton::clicked, this, [this, n = m.name] { removeFeed(n); });
            line->addWidget(drop);
        }
        line->addWidget(openButton);
        connect(sub, &QToolButton::clicked, this, [this, n = m.name] { subscribe(n, !subscribed(n)); });
        connect(openButton, &QToolButton::clicked, this, [this, n = m.name] { showFeed(n); });
        listRows_->insertWidget(at++, row);
    }
}

void DataSyncPane::showList() {
    open_.clear();
    pages_->setCurrentIndex(0);
}

void DataSyncPane::showFeed(const QString& name) {
    open_ = name;
    rebuildFeed();
    pages_->setCurrentIndex(1);
}

void DataSyncPane::rebuildFeed() {
    clear(feedRows_, 1);
    const auto it = std::find_if(missions_.begin(), missions_.end(), [this](const Mission& m) { return m.name == open_; });
    if (it == missions_.end()) {
        showList();
        return;
    }
    const Mission m = *it;
    int at = 0;
    auto* head = new QWidget;
    auto* headLine = new QHBoxLayout(head);
    headLine->setContentsMargins(0, 0, 0, 4);
    auto* back = rowButton(QStringLiteral("arrow_back"), QStringLiteral("Back to the feeds"));
    connect(back, &QToolButton::clicked, this, &DataSyncPane::showList);
    auto* title = new QLabel(m.name);
    title->setFont(theme::ui(15, QFont::DemiBold));
    headLine->addWidget(back);
    headLine->addWidget(title, 1);
    feedRows_->insertWidget(at++, head);
    QStringList facts;
    if (!m.description.isEmpty()) {
        facts << m.description;
    }
    facts << QStringLiteral("Created: %1").arg(when(m.createTime));
    if (!m.creatorUid.isEmpty()) {
        facts << QStringLiteral("By: %1").arg(m.creatorUid);
    }
    if (!m.groups.isEmpty()) {
        facts << QStringLiteral("Group: %1").arg(m.groups.join(QStringLiteral(", ")));
    }
    if (!m.keywords.isEmpty()) {
        facts << QStringLiteral("Hashtags: %1").arg(m.keywords.join(QStringLiteral(", ")));
    }
    auto* about = small(facts.join(QLatin1Char('\n')));
    about->setContentsMargins(6, 0, 6, 8);
    feedRows_->insertWidget(at++, about);

    auto* actions = new QWidget;
    auto* actionLine = new QHBoxLayout(actions);
    actionLine->setContentsMargins(4, 0, 4, 8);
    actionLine->setSpacing(6);
    auto* subscribeBox = new QCheckBox(QStringLiteral("Subscribed"));
    subscribeBox->setChecked(subscribed(m.name));
    subscribeBox->setToolTip(QStringLiteral("Show this feed's map items and keep them up to date"));
    auto* autoBox = new QCheckBox(QStringLiteral("Auto-publish"));
    autoBox->setChecked(QSettings().value(QLatin1String(kAutoKey)).toStringList().contains(m.name));
    autoBox->setToolTip(QStringLiteral("Add what you put on the map to this feed"));
    actionLine->addWidget(subscribeBox);
    actionLine->addWidget(autoBox);
    actionLine->addStretch(1);
    auto* addItemButton = rowButton(QStringLiteral("add_location"), QStringLiteral("Add a map item to this feed"));
    auto* addFileButton = rowButton(QStringLiteral("attach_file"), QStringLiteral("Add files to this feed"));
    actionLine->addWidget(addItemButton);
    actionLine->addWidget(addFileButton);
    feedRows_->insertWidget(at++, actions);
    connect(subscribeBox, &QCheckBox::toggled, this, [this, n = m.name](bool on) { subscribe(n, on); });
    connect(autoBox, &QCheckBox::toggled, this, [this, n = m.name](bool on) {
        QStringList list = QSettings().value(QLatin1String(kAutoKey)).toStringList();
        list.removeAll(n);
        if (on) {
            list << n;
            if (!subscribed(n)) {
                subscribe(n, true);
            }
        }
        QSettings().setValue(QLatin1String(kAutoKey), list);
        if (on) {
            autoPublish();
        }
    });
    connect(addItemButton, &QToolButton::clicked, this, [this, n = m.name] { addItem(n); });
    connect(addFileButton, &QToolButton::clicked, this, [this, n = m.name] { addFiles(n); });

    auto* itemsHeading = new QLabel(QStringLiteral("Map Items (%1)").arg(m.uids.size()));
    itemsHeading->setFont(theme::ui(11, QFont::DemiBold));
    itemsHeading->setContentsMargins(6, 6, 6, 4);
    feedRows_->insertWidget(at++, itemsHeading);
    std::map<std::string, FeedItem> known;
    for (const MissionItem& item : m.items) {
        if (!item.callsign.isEmpty() || item.lat != 0.0 || item.lon != 0.0) {
            known[item.uid.toStdString()] = FeedItem{item.uid.toStdString(), item.callsign, item.type, item.lat, item.lon};
        }
    }
    if (const auto found = items_.find(m.name); found != items_.end()) {
        for (const FeedItem& item : found->second) {
            known[item.uid] = item;
        }
    }
    for (const QString& uid : m.uids) {
        auto* row = new QWidget;
        row->setObjectName(QStringLiteral("FeedItemRow"));
        row->setAttribute(Qt::WA_StyledBackground);
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(14, 3, 4, 3);
        const auto k = known.find(uid.toStdString());
        auto* icon = new QLabel;
        const auto affiliation = k != known.end() ? tactical::affiliationOf(k->second.type) : std::nullopt;
        icon->setPixmap((affiliation ? tactical::icon(*affiliation, 22) : icons::icon(QStringLiteral("location_on"))).pixmap(22, 22));
        line->addWidget(icon);
        auto* label = new QLabel(k != known.end() && !k->second.name.isEmpty() ? k->second.name : uid);
        label->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        label->setToolTip(uid);
        line->addWidget(label, 1);
        if (k != known.end() && (k->second.lat != 0.0 || k->second.lon != 0.0)) {
            auto* go = rowButton(QStringLiteral("center_focus_strong"), QStringLiteral("Pan to this item"));
            connect(go, &QToolButton::clicked, this, [this, lat = k->second.lat, lon = k->second.lon] {
                if (hooks_.goTo) {
                    hooks_.goTo(lat, lon);
                }
            });
            line->addWidget(go);
        }
        auto* drop = rowButton(QStringLiteral("delete"), QStringLiteral("Remove from the feed"), theme::kDanger);
        connect(drop, &QToolButton::clicked, this, [this, n = m.name, uid] {
            api_->removeContent(n, uid, QString(), [this](bool ok, const QString& error) {
                if (!ok && hooks_.notify) {
                    hooks_.notify(QStringLiteral("Unable to remove from the feed: %1").arg(error));
                }
                refresh();
            });
        });
        line->addWidget(drop);
        feedRows_->insertWidget(at++, row);
    }
    auto* filesHeading = new QLabel(QStringLiteral("Files (%1)").arg(m.files.size()));
    filesHeading->setFont(theme::ui(11, QFont::DemiBold));
    filesHeading->setContentsMargins(6, 10, 6, 4);
    feedRows_->insertWidget(at++, filesHeading);
    for (const ServerFile& file : m.files) {
        auto* row = new QWidget;
        row->setObjectName(QStringLiteral("FeedItemRow"));
        row->setAttribute(Qt::WA_StyledBackground);
        auto* line = new QHBoxLayout(row);
        line->setContentsMargins(14, 3, 4, 3);
        auto* icon = new QLabel;
        icon->setPixmap(icons::icon(file.keywords.contains(QStringLiteral("missionpackage")) ? QStringLiteral("package_2")
                                                                                              : QStringLiteral("description"))
                            .pixmap(22, 22));
        line->addWidget(icon);
        auto* fileLabel = new QLabel(file.name);
        fileLabel->setSizePolicy(QSizePolicy::Ignored, QSizePolicy::Preferred);
        fileLabel->setToolTip(file.name);
        line->addWidget(fileLabel, 1);
        auto* get = rowButton(QStringLiteral("download"), QStringLiteral("Download and import"));
        connect(get, &QToolButton::clicked, this, [this, file] {
            api_->download(api_->contentUrl(file.hash.isEmpty() ? file.uid : file.hash), [this, file](bool ok, const QByteArray& bytes, const QString& error) {
                if (!ok) {
                    if (hooks_.notify) {
                        hooks_.notify(QStringLiteral("Unable to download %1: %2").arg(file.name, error));
                    }
                    return;
                }
                const QString from = file.submitter.isEmpty() ? api_->base().host() : file.submitter;
                if (hooks_.importPackage && hooks_.importPackage(bytes, from, file.name)) {
                    return;
                }
                const QString path = QFileDialog::getSaveFileName(this, QStringLiteral("Save %1").arg(file.name), file.name);
                if (!path.isEmpty()) {
                    QFile out(path);
                    if (out.open(QIODevice::WriteOnly)) {
                        out.write(bytes);
                    }
                }
            });
        });
        auto* drop = rowButton(QStringLiteral("delete"), QStringLiteral("Remove from the feed"), theme::kDanger);
        connect(drop, &QToolButton::clicked, this, [this, n = m.name, hash = file.hash] {
            api_->removeContent(n, QString(), hash, [this](bool ok, const QString& error) {
                if (!ok && hooks_.notify) {
                    hooks_.notify(QStringLiteral("Unable to remove from the feed: %1").arg(error));
                }
                refresh();
            });
        });
        line->addWidget(get);
        line->addWidget(drop);
        feedRows_->insertWidget(at++, row);
    }
}

void DataSyncPane::subscribe(const QString& name, bool on) {
    api_->subscribe(name, on, [this, name, on](bool ok, const QString& error) {
        if (!ok) {
            if (hooks_.notify) {
                hooks_.notify(QStringLiteral("Unable to %1 %2: %3").arg(on ? QStringLiteral("subscribe to") : QStringLiteral("unsubscribe from"), name, error));
            }
            rebuildList();
            return;
        }
        if (on) {
            subscribed_.insert(name);
        } else {
            subscribed_.erase(name);
            items_.erase(name);
        }
        QStringList list;
        for (const QString& n : subscribed_) {
            list << n;
        }
        QSettings().setValue(QStringLiteral("datasync/subscribed"), list);
        if (hooks_.log) {
            hooks_.log(QStringLiteral("Data Sync: %1 %2").arg(on ? QStringLiteral("subscribed to") : QStringLiteral("unsubscribed from"), name));
        }
        rebuildList();
        loadItems();
    });
}

void DataSyncPane::removeFeed(const QString& name) {
    if (!confirmAction(window(), QStringLiteral("Are You Sure?"), QStringLiteral("Delete the feed %1 from the server for everyone?").arg(name))) {
        return;
    }
    api_->deleteMission(name, [this, name](bool ok, const QString& error) {
        if (hooks_.notify) {
            hooks_.notify(ok ? QStringLiteral("Mission deleted: %1").arg(name) : QStringLiteral("Unable to delete %1: %2").arg(name, error));
        }
        if (ok) {
            subscribed_.erase(name);
            items_.erase(name);
            if (open_ == name) {
                showList();
            }
        }
        refresh();
    });
}

void DataSyncPane::addItem(const QString& name) {
    if (!hooks_.pickItem) {
        return;
    }
    if (!hooks_.streaming || !hooks_.streaming()) {
        if (hooks_.notify) {
            hooks_.notify(QStringLiteral("Connect to the TAK server in Contacts to add map items to a feed"));
        }
        return;
    }
    if (hooks_.banner) {
        hooks_.banner(QStringLiteral("Click a map item to add to %1").arg(name));
    }
    hooks_.pickItem([this, name](std::optional<PackageItem> item) {
        if (!item) {
            if (hooks_.notify) {
                hooks_.notify(QStringLiteral("Cannot select this item."));
            }
            return;
        }
        if (hooks_.shareCot) {
            hooks_.shareCot(item->cot);
        }
        const QString uid = QString::fromStdString(item->uid);
        QTimer::singleShot(1200, this, [this, name, uid, label = item->name] {
            api_->addContents(name, {uid}, {}, [this, name, label](bool ok, const QString& error) {
                if (hooks_.notify) {
                    hooks_.notify(ok ? QStringLiteral("Added %1 to %2").arg(label, name)
                                     : QStringLiteral("Unable to add content to mission: %1").arg(error));
                }
                refresh();
            });
        });
    });
}

void DataSyncPane::addFiles(const QString& name) {
    const QStringList paths = QFileDialog::getOpenFileNames(this, QStringLiteral("Add files to %1").arg(name), QString(),
                                                            QStringLiteral("All Files (*.*)"));
    for (const QString& path : paths) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly) || f.size() > DataPackagePane::kMaxBytes) {
            continue;
        }
        const QByteArray bytes = f.readAll();
        const bool package = path.endsWith(QLatin1String(".zip"), Qt::CaseInsensitive);
        const QString fileName = QFileInfo(path).fileName();
        const auto attach = [this, name, fileName](bool ok, const QString& hashOrError) {
            if (!ok) {
                if (hooks_.notify) {
                    hooks_.notify(QStringLiteral("Unable to upload content: %1").arg(hashOrError));
                }
                return;
            }
            api_->addContents(name, {}, {hashOrError}, [this, name, fileName](bool added, const QString& error) {
                if (hooks_.notify) {
                    hooks_.notify(added ? QStringLiteral("Added %1 to %2").arg(fileName, name)
                                        : QStringLiteral("Unable to add content to mission: %1").arg(error));
                }
                refresh();
            });
        };
        const QString sha = QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
        if (package) {
            api_->uploadPackage(bytes, fileName, sha, [attach, sha](bool ok, const QString& result) { attach(ok, ok ? sha : result); });
        } else {
            api_->uploadFile(bytes, fileName, [attach](bool ok, const QString& hashOrError) { attach(ok, hashOrError); });
        }
    }
}

void DataSyncPane::showAll() {
    std::vector<LivePoint> points;
    std::vector<LiveLine> lines;
    for (const auto& [feed, shown] : shown_) {
        if (!subscribed(feed)) {
            continue;
        }
        points.insert(points.end(), shown.first.begin(), shown.first.end());
        lines.insert(lines.end(), shown.second.begin(), shown.second.end());
    }
    if (hooks_.showItems) {
        hooks_.showItems(points, lines);
    }
}

void DataSyncPane::loadItems() {
    for (auto it = shown_.begin(); it != shown_.end();) {
        it = subscribed(it->first) ? std::next(it) : shown_.erase(it);
    }
    showAll();
    for (const QString& name : subscribed_) {
        api_->missionCot(name, [this, name](bool ok, const QByteArray& xml, const QString&) {
            if (!ok || !subscribed(name)) {
                return;
            }
            std::vector<FeedItem> list;
            std::vector<LivePoint> points;
            std::vector<LiveLine> lines;
            const auto root = tak::parseXml(std::string_view(xml.constData(), static_cast<std::size_t>(xml.size())));
            std::vector<std::string> events;
            if (root && root->name == "event") {
                events.push_back(root->xml());
            } else if (root) {
                for (const tak::Node* e : root->all("event")) {
                    events.push_back(e->xml());
                }
            }
            const qint64 now = QDateTime::currentMSecsSinceEpoch();
            for (const std::string& event : events) {
                const auto decoded = cot::decodeFrame(event, now);
                const auto* d = decoded ? std::get_if<cot::Detection>(&*decoded) : nullptr;
                if (d == nullptr || !d->hasPosition) {
                    continue;
                }
                FeedItem item;
                item.uid = d->uid;
                item.name = QString::fromStdString(d->callsign.empty() ? d->uid : d->callsign);
                item.type = QString::fromStdString(d->cotType);
                item.lat = d->lat;
                item.lon = d->lon;
                list.push_back(item);
                if (hooks_.isLocal && hooks_.isLocal(d->uid)) {
                    continue;
                }
                const auto object = cot::takObjectFrom(*d);
                if (object && object->shape != cot::TakShape::Point && object->points.size() >= 2) {
                    LiveLine line;
                    line.name = item.name;
                    line.parts.push_back(object->points);
                    if (object->shape != cot::TakShape::Line) {
                        line.parts.back().push_back(object->points.front());
                    }
                    lines.push_back(std::move(line));
                    list.back().lat = object->points.front().first;
                    list.back().lon = object->points.front().second;
                } else {
                    points.push_back(LivePoint{d->lat, d->lon, item.name, QStringLiteral("Feed: %1").arg(name), QStringLiteral("#2DDAFF"),
                                               tactical::affiliationOf(item.type) ? QStringLiteral("cot_") + item.type : QString()});
                }
            }
            items_[name] = std::move(list);
            shown_[name] = std::make_pair(std::move(points), std::move(lines));
            showAll();
            if (open_ == name) {
                rebuildFeed();
            }
        });
    }
}

void DataSyncPane::autoPublish() {
    if (!hooks_.myItems || !hooks_.streaming || !hooks_.streaming() || !hooks_.shareCot) {
        return;
    }
    const QStringList feeds = QSettings().value(QLatin1String(kAutoKey)).toStringList();
    const std::vector<std::pair<std::string, std::string>> mine = hooks_.myItems();
    std::set<std::string> inFeeds;
    for (const Mission& m : missions_) {
        if (subscribed(m.name) || feeds.contains(m.name)) {
            for (const QString& uid : m.uids) {
                inFeeds.insert(uid.toStdString());
            }
        }
    }
    for (const auto& [uid, cot] : mine) {
        static const QRegularExpression stamps(QStringLiteral(R"("\d{4}-\d\d-\d\dT[^"]*")"));
        const std::size_t hash = qHash(QString::fromStdString(cot).remove(stamps));
        if (inFeeds.count(uid) != 0 && published_[uid] != hash) {
            hooks_.shareCot(cot);
            published_[uid] = hash;
        }
    }
    for (const Mission& m : missions_) {
        if (!feeds.contains(m.name)) {
            continue;
        }
        QStringList missing;
        for (const auto& [uid, cot] : mine) {
            if (!m.uids.contains(QString::fromStdString(uid))) {
                hooks_.shareCot(cot);
                missing << QString::fromStdString(uid);
            }
        }
        if (missing.isEmpty()) {
            continue;
        }
        QTimer::singleShot(1200, this, [this, name = m.name, missing] {
            api_->addContents(name, missing, {}, [this, name, count = missing.size()](bool ok, const QString& error) {
                if (hooks_.log) {
                    hooks_.log(ok ? QStringLiteral("Data Sync: published %1 items to %2").arg(count).arg(name)
                                  : QStringLiteral("Data Sync: could not publish to %1: %2").arg(name, error));
                }
                if (ok) {
                    soon_.start();
                }
            });
        });
    }
}

void DataSyncPane::received(const QByteArray& bytes) {
    if (bytes.contains("t-x-m-c") && api_->configured()) {
        soon_.start();
    }
}

void DataSyncPane::newFeed() {
    applyServer();
    QVBoxLayout* body = nullptr;
    QDialog* dialog = mapDialog(window(), QStringLiteral("Create new feed"), body);
    auto* form = new QFormLayout;
    form->setContentsMargins(12, 8, 12, 0);
    form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    form->setVerticalSpacing(10);
    auto* name = new QLineEdit;
    auto* server = new QComboBox;
    if (api_->configured()) {
        server->addItem(api_->base().host());
    }
    auto* group = new QComboBox;
    group->setEnabled(false);
    form->addRow(QStringLiteral("Name"), name);
    form->addRow(QStringLiteral("Server"), server);
    form->addRow(QStringLiteral("Group"), group);
    auto* optional = new QLabel(QStringLiteral("Optional Fields"));
    optional->setObjectName(QStringLiteral("MapDialogText"));
    optional->setFont(theme::ui(14));
    form->addRow(optional);
    auto* description = new QLineEdit;
    auto* chat = new QComboBox;
    chat->addItem(QStringLiteral("No XMPP chat rooms configured"));
    chat->setEnabled(false);
    auto* tags = new QLineEdit;
    tags->setPlaceholderText(QStringLiteral("Comma separated list"));
    form->addRow(QStringLiteral("Description"), description);
    form->addRow(QStringLiteral("Chat Room"), chat);
    form->addRow(QStringLiteral("Hashtags"), tags);
    auto* autoPublishBox = new QCheckBox(QStringLiteral("Auto-publish new content to this feed"));
    form->addRow(QString(), autoPublishBox);
    body->addLayout(form);
    body->addSpacing(24);
    auto* buttons = new QHBoxLayout;
    auto* ok = dialogButton(QStringLiteral("OK"));
    auto* cancel = dialogButton(QStringLiteral("Cancel"));
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    body->addLayout(buttons);
    const auto sync = [ok, name, server] { ok->setEnabled(!name->text().trimmed().isEmpty() && server->count() > 0); };
    connect(name, &QLineEdit::textChanged, dialog, sync);
    sync();
    connect(ok, &QPushButton::clicked, dialog, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    if (api_->configured()) {
        api_->groups([group](bool good, const QStringList& names, const QString&) {
            if (good && !names.isEmpty()) {
                group->addItems(names);
                group->setEnabled(true);
            }
        });
    }
    dialog->setFixedWidth(400);
    name->setFocus();
    const bool accepted = runCentred(window(), dialog) == QDialog::Accepted;
    const QString feed = name->text().trimmed();
    const QString about = description->text().trimmed();
    const QString chosenGroup = group->isEnabled() ? group->currentText() : QString();
    QStringList keywords;
    for (const QString& t : hashtags::fromList(tags->text())) {
        keywords << t.mid(1);
    }
    const bool publish = autoPublishBox->isChecked();
    dialog->deleteLater();
    if (!accepted || feed.isEmpty()) {
        return;
    }
    api_->createMission(feed, about, chosenGroup, keywords, [this, feed, publish](bool good, const QString& error) {
        if (!good) {
            if (hooks_.notify) {
                hooks_.notify(QStringLiteral("Unable to create the feed: %1").arg(error));
            }
            return;
        }
        if (hooks_.notify) {
            hooks_.notify(QStringLiteral("Mission created: %1").arg(feed));
        }
        if (publish) {
            QStringList list = QSettings().value(QLatin1String(kAutoKey)).toStringList();
            list.removeAll(feed);
            list << feed;
            QSettings().setValue(QLatin1String(kAutoKey), list);
        }
        subscribe(feed, true);
        soon_.start();
    });
}

}  // namespace sa::app
