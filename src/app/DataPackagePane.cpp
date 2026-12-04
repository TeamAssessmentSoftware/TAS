#include "DataPackagePane.h"
#include "Product.h"

#include <QCheckBox>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDialog>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QMenu>
#include <QPushButton>
#include <QSaveFile>
#include <QScrollArea>
#include <QSettings>
#include <QStandardPaths>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>

#include "Icons.h"
#include "MapRadial.h"
#include "PackageServer.h"
#include "ServerApi.h"
#include "TacticalMarkers.h"
#include "Theme.h"

namespace sa::app {
namespace {

const QColor kSizeInk{0x2E, 0xB8, 0x2E};

QString humanSize(qint64 bytes) {
    if (bytes < 1024) {
        return QStringLiteral("%1 B").arg(bytes);
    }
    if (bytes < 1024 * 1024) {
        return QStringLiteral("%1 KB").arg(static_cast<double>(bytes) / 1024.0, 0, 'f', 1);
    }
    return QStringLiteral("%1 MB").arg(static_cast<double>(bytes) / (1024.0 * 1024.0), 0, 'f', 1);
}

QToolButton* rowButton(const QString& icon, const QString& tip, const QColor& ink = theme::kText, int px = 20) {
    auto* b = new QToolButton;
    b->setProperty("role", "rowAction");
    b->setIcon(icons::icon(icon, ink, ink, ink));
    b->setIconSize(QSize(px, px));
    b->setToolTip(tip);
    b->setFocusPolicy(Qt::TabFocus);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

QToolButton* toolButton(const QString& icon, const QString& tip) {
    auto* b = new QToolButton;
    b->setObjectName(QStringLiteral("PackageTool"));
    b->setIcon(icons::icon(icon, theme::kText, theme::kText, theme::kTextDisabled));
    b->setIconSize(QSize(24, 24));
    b->setFixedSize(34, 34);
    b->setToolTip(tip);
    b->setFocusPolicy(Qt::TabFocus);
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

QString sha256Of(const QByteArray& bytes) {
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex());
}

QString newUid() { return QUuid::createUuid().toString(QUuid::WithoutBraces); }

bool mapFile(const QString& name) {
    const QString ext = QFileInfo(name).suffix().toLower();
    return ext == QLatin1String("kml") || ext == QLatin1String("kmz") || ext == QLatin1String("gpx") ||
           ext == QLatin1String("geojson");
}

QIcon contentIcon(const datapkg::Content& c) {
    if (!c.isCot()) {
        return icons::icon(QStringLiteral("description"));
    }
    const auto event = tak::parseEvent(c.data, 0);
    const QString type = event ? QString::fromStdString(event->type) : QString();
    if (const auto affiliation = tactical::affiliationOf(type)) {
        return tactical::icon(*affiliation, 24);
    }
    if (type.startsWith(QLatin1String("u-d-f"))) {
        return icons::icon(QStringLiteral("polyline"));
    }
    if (type.startsWith(QLatin1String("u-d-r")) || type.startsWith(QLatin1String("u-d-c"))) {
        return icons::icon(QStringLiteral("pentagon"));
    }
    if (type.startsWith(QLatin1String("b-r-f-h-c"))) {
        return icons::icon(QStringLiteral("add_circle"));
    }
    return icons::icon(QStringLiteral("location_on"));
}

QPushButton* dialogButton(const QString& text) {
    auto* b = new QPushButton(text);
    b->setObjectName(QStringLiteral("MapDialogButton"));
    b->setMinimumSize(132, 30);
    b->setAutoDefault(false);
    return b;
}

}  // namespace

DataPackagePane::DataPackagePane(DataPackageHooks hooks, QWidget* parent)
    : QWidget(parent), hooks_(std::move(hooks)), server_(new PackageServer(this)) {
    folder_ = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/Data Packages");
    QDir().mkpath(folder_);
    setStyleSheet(QStringLiteral(
        "QToolButton#PackageTool { background: #1E1E1E; border: 1px solid #55555A; border-radius: 3px; }"
        "QToolButton#PackageTool:hover { background: #3E3E40; }"
        "QToolButton#PackageTool:disabled { background: #3A3A3C; border-color: #3F3F46; }"
        "#PackageRow { background: #2D2D30; border-bottom: 1px solid #3F3F46; }"
        "#ContentRow { background: #252526; border-bottom: 1px solid #333337; }"
        "#CreateRow { background: #2D2D30; border-bottom: 1px solid #3F3F46; }"
        "#PackageRow QLabel, #ContentRow QLabel, #CreateRow QLabel { background: transparent; }"));
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 6, 0, 0);
    column->setSpacing(6);

    auto* tools = new QHBoxLayout;
    tools->setContentsMargins(8, 0, 8, 0);
    tools->setSpacing(6);
    tools->addStretch(1);
    download_ = toolButton(QStringLiteral("cloud_download"), QStringLiteral("Download a data package from the TAK server"));
    auto* add = toolButton(QStringLiteral("add"), QStringLiteral("Create a new data package"));
    auto* log = toolButton(QStringLiteral("receipt_long"), QStringLiteral("Open the transfer log"));
    auto* import = toolButton(QStringLiteral("folder_open"), QStringLiteral("Import a data package from a file"));
    for (QToolButton* b : {download_, add, log, import}) {
        tools->addWidget(b);
    }
    column->addLayout(tools);
    connect(download_, &QToolButton::clicked, this, &DataPackagePane::downloadFromServer);
    connect(add, &QToolButton::clicked, this, &DataPackagePane::startCreate);
    connect(log, &QToolButton::clicked, this, &DataPackagePane::showLog);
    connect(import, &QToolButton::clicked, this, [this] {
        QSettings settings;
        const QStringList paths = QFileDialog::getOpenFileNames(
            this, QStringLiteral("Import Data Package"), settings.value(QStringLiteral("packages/importDir")).toString(),
            QStringLiteral("Data Packages (*.zip *.dpk);;All Files (*.*)"));
        for (const QString& path : paths) {
            settings.setValue(QStringLiteral("packages/importDir"), QFileInfo(path).absolutePath());
            importFile(path);
        }
    });

    createRow_ = new QWidget;
    createRow_->setObjectName(QStringLiteral("CreateRow"));
    createRow_->setAttribute(Qt::WA_StyledBackground);
    auto* createColumn = new QVBoxLayout(createRow_);
    createColumn->setContentsMargins(10, 8, 10, 10);
    createColumn->setSpacing(8);
    auto* nameRow = new QHBoxLayout;
    nameRow->addWidget(new QLabel(QStringLiteral("Data Package Name:")));
    createName_ = new QLineEdit;
    nameRow->addWidget(createName_, 1);
    createColumn->addLayout(nameRow);
    auto* createButtons = new QHBoxLayout;
    createButtons->setSpacing(6);
    auto* quick = new QPushButton(QStringLiteral("Quicksend"));
    quick->setToolTip(QStringLiteral("Pick a map item, choose who gets it, and send it now"));
    auto* buildButton = new QPushButton(QStringLiteral("Build"));
    buildButton->setToolTip(QStringLiteral("Create the package, then add map items and files to it"));
    auto* cancel = new QPushButton(QStringLiteral("Cancel"));
    createButtons->addStretch(1);
    for (QPushButton* b : {quick, buildButton, cancel}) {
        b->setObjectName(QStringLiteral("MapDialogButton"));
        b->setMinimumSize(78, 26);
        createButtons->addWidget(b);
    }
    createColumn->addLayout(createButtons);
    createRow_->hide();
    column->addWidget(createRow_);
    const auto takeName = [this] {
        const QString name = createName_->text().trimmed();
        createRow_->hide();
        return name;
    };
    connect(cancel, &QPushButton::clicked, createRow_, &QWidget::hide);
    connect(buildButton, &QPushButton::clicked, this, [this, takeName] {
        const QString name = takeName();
        if (!name.isEmpty()) {
            create(name);
        }
    });
    connect(createName_, &QLineEdit::returnPressed, buildButton, &QPushButton::click);
    connect(quick, &QPushButton::clicked, this, [this, takeName] {
        const QString name = takeName();
        if (!name.isEmpty()) {
            quicksend(name);
        }
    });

    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* holder = new QWidget;
    rows_ = new QVBoxLayout(holder);
    rows_->setContentsMargins(0, 0, 0, 0);
    rows_->setSpacing(0);
    rows_->addStretch(1);
    scroll->setWidget(holder);
    column->addWidget(scroll, 1);

    connect(server_, &PackageServer::served, this, [this](const QString& sha256, const QString& peer) {
        for (const auto& [uid, e] : packages_) {
            Q_UNUSED(uid);
            if (QFile f(e.path); f.open(QIODevice::ReadOnly) && sha256Of(f.readAll()) == sha256) {
                if (hooks_.log) {
                    hooks_.log(QStringLiteral("Data Package %1 downloaded by %2").arg(QString::fromStdString(e.pkg.name), peer));
                }
                return;
            }
        }
    });
    load();
    loadLog();
    rebuild();
    refreshServer();
}

void DataPackagePane::refreshServer() {
    const bool on = hooks_.api != nullptr && hooks_.api->configured();
    download_->setEnabled(on);
    download_->setToolTip(on ? QStringLiteral("Download a data package from %1").arg(hooks_.api->base().host())
                             : QStringLiteral("Download a data package from the TAK server — set the server in Data Sync first"));
}

void DataPackagePane::startCreate() {
    const QString callsign = hooks_.callsign ? hooks_.callsign() : QString();
    QString name = QStringLiteral("DP-%1").arg(callsign.isEmpty() ? QStringLiteral(SA_PRODUCT_SHORT) : callsign);
    const QString base = name;
    for (int n = 2; std::any_of(packages_.begin(), packages_.end(),
                                [&](const auto& p) { return QString::fromStdString(p.second.pkg.name) == name; });
         ++n) {
        name = QStringLiteral("%1-%2").arg(base).arg(n);
    }
    createName_->setText(name);
    createRow_->show();
    createName_->setFocus();
    createName_->selectAll();
}

DataPackagePane::Entry* DataPackagePane::entry(const QString& uid) {
    const auto it = packages_.find(uid);
    return it == packages_.end() ? nullptr : &it->second;
}

void DataPackagePane::load() {
    std::map<QString, QJsonObject> index;
    QStringList ordered;
    if (QFile f(folder_ + QStringLiteral("/index.json")); f.open(QIODevice::ReadOnly)) {
        for (const QJsonValue& v : QJsonDocument::fromJson(f.readAll()).object().value(QStringLiteral("packages")).toArray()) {
            const QJsonObject o = v.toObject();
            index[o.value(QStringLiteral("file")).toString()] = o;
            ordered << o.value(QStringLiteral("file")).toString();
        }
    }
    QStringList files = QDir(folder_).entryList({QStringLiteral("*.zip")}, QDir::Files, QDir::Time);
    std::stable_sort(files.begin(), files.end(), [&](const QString& a, const QString& b) {
        const qsizetype ia = ordered.indexOf(a);
        const qsizetype ib = ordered.indexOf(b);
        return (ia < 0 ? 1 << 30 : ia) < (ib < 0 ? 1 << 30 : ib);
    });
    for (const QString& file : files) {
        QFile f(folder_ + QLatin1Char('/') + file);
        if (!f.open(QIODevice::ReadOnly) || f.size() > kMaxBytes) {
            continue;
        }
        const QByteArray bytes = f.readAll();
        auto pkg = datapkg::read(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
        if (!pkg) {
            continue;
        }
        if (pkg->uid.empty()) {
            pkg->uid = newUid().toStdString();
        }
        if (pkg->name.empty()) {
            pkg->name = QFileInfo(file).completeBaseName().toStdString();
        }
        const QString uid = QString::fromStdString(pkg->uid);
        if (packages_.count(uid) != 0) {
            continue;
        }
        Entry e;
        e.path = f.fileName();
        e.pkg = std::move(*pkg);
        e.size = bytes.size();
        if (const auto it = index.find(file); it != index.end()) {
            e.modifiedBy = it->second.value(QStringLiteral("modifiedBy")).toString();
            e.expanded = it->second.value(QStringLiteral("expanded")).toBool(true);
        }
        packages_[uid] = std::move(e);
        order_.push_back(uid);
    }
}

void DataPackagePane::saveIndex() const {
    QJsonArray list;
    for (const QString& uid : order_) {
        const auto it = packages_.find(uid);
        if (it == packages_.end()) {
            continue;
        }
        list.append(QJsonObject{{QStringLiteral("uid"), uid},
                                {QStringLiteral("file"), QFileInfo(it->second.path).fileName()},
                                {QStringLiteral("modifiedBy"), it->second.modifiedBy},
                                {QStringLiteral("expanded"), it->second.expanded}});
    }
    QSaveFile f(folder_ + QStringLiteral("/index.json"));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(QJsonObject{{QStringLiteral("packages"), list}}).toJson());
        f.commit();
    }
}

void DataPackagePane::loadLog() {
    QFile f(folder_ + QStringLiteral("/transferlog.json"));
    if (!f.open(QIODevice::ReadOnly)) {
        return;
    }
    for (const QJsonValue& v : QJsonDocument::fromJson(f.readAll()).array()) {
        const QJsonObject o = v.toObject();
        log_.push_back(Transfer{static_cast<qint64>(o.value(QStringLiteral("at")).toDouble()), o.value(QStringLiteral("sent")).toBool(),
                                o.value(QStringLiteral("name")).toString(), o.value(QStringLiteral("peer")).toString(),
                                o.value(QStringLiteral("status")).toString(), o.value(QStringLiteral("ack")).toString()});
    }
}

void DataPackagePane::saveLog() const {
    QJsonArray list;
    for (const Transfer& t : log_) {
        list.append(QJsonObject{{QStringLiteral("at"), static_cast<double>(t.atMs)},
                                {QStringLiteral("sent"), t.outgoing},
                                {QStringLiteral("name"), t.name},
                                {QStringLiteral("peer"), t.peer},
                                {QStringLiteral("status"), t.status},
                                {QStringLiteral("ack"), t.ackUid}});
    }
    QSaveFile f(folder_ + QStringLiteral("/transferlog.json"));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(list).toJson(QJsonDocument::Compact));
        f.commit();
    }
}

void DataPackagePane::addLog(Transfer t) {
    if (t.atMs == 0) {
        t.atMs = QDateTime::currentMSecsSinceEpoch();
    }
    if (hooks_.log) {
        hooks_.log(QStringLiteral("Data Package %1 %2 %3: %4")
                       .arg(t.name, t.outgoing ? QStringLiteral("to") : QStringLiteral("from"), t.peer, t.status));
    }
    log_.push_back(std::move(t));
    if (log_.size() > static_cast<std::size_t>(kMaxLog)) {
        log_.erase(log_.begin(), log_.begin() + static_cast<std::ptrdiff_t>(log_.size() - kMaxLog));
    }
    saveLog();
}

QString DataPackagePane::uniquePath(const QString& name, const QString& except) const {
    const QString base = QString::fromStdString(datapkg::safeName(name.toStdString()));
    QString path = folder_ + QLatin1Char('/') + base + QStringLiteral(".zip");
    for (int n = 2; QFileInfo::exists(path) && QFileInfo(path) != QFileInfo(except); ++n) {
        path = folder_ + QLatin1Char('/') + base + QStringLiteral(" (%1).zip").arg(n);
    }
    return path;
}

bool DataPackagePane::write(Entry& e) {
    const QString target = uniquePath(QString::fromStdString(e.pkg.name), e.path);
    const std::string zip = datapkg::build(e.pkg);
    QSaveFile f(target);
    if (!f.open(QIODevice::WriteOnly) || f.write(zip.data(), static_cast<qint64>(zip.size())) != static_cast<qint64>(zip.size()) ||
        !f.commit()) {
        if (hooks_.notify) {
            hooks_.notify(QStringLiteral("Could not save %1").arg(QDir::toNativeSeparators(target)));
        }
        return false;
    }
    if (!e.path.isEmpty() && QFileInfo(e.path) != QFileInfo(target)) {
        QFile::remove(e.path);
    }
    e.path = target;
    e.size = static_cast<qint64>(zip.size());
    saveIndex();
    return true;
}

QString DataPackagePane::create(const QString& name) {
    Entry e;
    e.pkg.name = name.toStdString();
    e.pkg.uid = newUid().toStdString();
    e.modifiedBy = hooks_.callsign ? hooks_.callsign() : QString();
    const QString uid = QString::fromStdString(e.pkg.uid);
    if (!write(e)) {
        return {};
    }
    packages_[uid] = std::move(e);
    order_.insert(order_.begin(), uid);
    saveIndex();
    rebuild();
    return uid;
}

void DataPackagePane::rebuild() {
    while (rows_->count() > 1) {
        QLayoutItem* item = rows_->takeAt(0);
        if (QWidget* w = item->widget()) {
            w->hide();
            w->deleteLater();
        }
        delete item;
    }
    int at = 0;
    if (order_.empty()) {
        auto* empty = new QLabel(QStringLiteral("No data packages. Use + to build one, or the folder to import one."));
        empty->setWordWrap(true);
        empty->setContentsMargins(12, 12, 12, 12);
        empty->setStyleSheet(QStringLiteral("color: #9E9E9E;"));
        rows_->insertWidget(at++, empty);
        return;
    }
    for (const QString& uid : order_) {
        const Entry* e = entry(uid);
        if (e == nullptr) {
            continue;
        }
        rows_->insertWidget(at++, packageRow(uid));
        if (e->expanded) {
            for (const datapkg::Content& c : e->pkg.contents) {
                rows_->insertWidget(at++, contentRow(uid, c));
            }
        }
    }
}

QWidget* DataPackagePane::packageRow(const QString& uid) {
    Entry& e = packages_.at(uid);
    auto* row = new QWidget;
    row->setObjectName(QStringLiteral("PackageRow"));
    row->setAttribute(Qt::WA_StyledBackground);
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(2, 6, 6, 6);
    line->setSpacing(2);
    auto* expander = rowButton(e.expanded ? QStringLiteral("keyboard_arrow_down") : QStringLiteral("chevron_right"),
                               e.expanded ? QStringLiteral("Hide the contents") : QStringLiteral("Show the contents"),
                               theme::kTextMuted);
    connect(expander, &QToolButton::clicked, this, [this, uid] {
        if (Entry* x = entry(uid)) {
            x->expanded = !x->expanded;
            saveIndex();
            rebuild();
        }
    });
    line->addWidget(expander);
    auto* text = new QVBoxLayout;
    text->setSpacing(0);
    auto* name = new QLabel(QString::fromStdString(e.pkg.name));
    name->setFont(theme::ui(12, QFont::DemiBold));
    name->setToolTip(e.pkg.remarks.empty() ? QString::fromStdString(e.pkg.name) : QString::fromStdString(e.pkg.remarks));
    auto* by = new QLabel(QStringLiteral("Modified By: %1").arg(e.modifiedBy.isEmpty() ? QStringLiteral("—") : e.modifiedBy));
    by->setFont(theme::ui(8));
    by->setStyleSheet(QStringLiteral("color: #9E9E9E;"));
    text->addWidget(name);
    text->addWidget(by);
    line->addLayout(text, 1);
    auto* size = new QLabel(humanSize(e.size));
    size->setFont(theme::ui(9));
    size->setStyleSheet(QStringLiteral("color: %1;").arg(kSizeInk.name()));
    line->addWidget(size);
    line->addSpacing(4);
    auto* editButton = rowButton(QStringLiteral("edit"), QStringLiteral("Edit the name and remarks"));
    auto* addButton = rowButton(QStringLiteral("add"), QStringLiteral("Add map items or files"));
    auto* sendButton = rowButton(QStringLiteral("send"), QStringLiteral("Send to a TAK contact or the TAK server"));
    auto* deleteButton = rowButton(QStringLiteral("delete"), QStringLiteral("Delete this data package"), theme::kDanger);
    for (QToolButton* b : {editButton, addButton, sendButton, deleteButton}) {
        line->addWidget(b);
    }
    connect(editButton, &QToolButton::clicked, this, [this, uid] { edit(uid); });
    connect(addButton, &QToolButton::clicked, this, [this, uid, addButton] { addMenu(uid, addButton); });
    connect(sendButton, &QToolButton::clicked, this, [this, uid, sendButton] { sendMenu(uid, sendButton); });
    connect(deleteButton, &QToolButton::clicked, this, [this, uid] { remove(uid); });
    return row;
}

QWidget* DataPackagePane::contentRow(const QString& uid, const datapkg::Content& c) {
    auto* row = new QWidget;
    row->setObjectName(QStringLiteral("ContentRow"));
    row->setAttribute(Qt::WA_StyledBackground);
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(30, 4, 6, 4);
    line->setSpacing(6);
    auto* icon = new QLabel;
    icon->setPixmap(contentIcon(c).pixmap(QSize(24, 24)));
    icon->setFixedSize(26, 26);
    line->addWidget(icon);
    auto* name = new QLabel(QString::fromStdString(c.name.empty() ? c.zipEntry : c.name));
    name->setToolTip(QString::fromStdString(c.zipEntry));
    line->addWidget(name, 1);
    auto* size = new QLabel(humanSize(static_cast<qint64>(c.data.size())));
    size->setFont(theme::ui(9));
    size->setStyleSheet(QStringLiteral("color: #D0D0D0;"));
    line->addWidget(size);
    auto* open = c.isCot() ? rowButton(QStringLiteral("center_focus_strong"), QStringLiteral("Pan to this item"))
                           : rowButton(QStringLiteral("open_in_new"), QStringLiteral("Open this file"));
    auto* drop = rowButton(QStringLiteral("delete"), QStringLiteral("Remove from the package"), theme::kDanger);
    line->addWidget(open);
    line->addWidget(drop);
    const datapkg::Content copy = c;
    connect(open, &QToolButton::clicked, this, [this, uid, copy] { openContent(uid, copy); });
    connect(drop, &QToolButton::clicked, this, [this, uid, entryName = c.zipEntry] { removeContent(uid, entryName); });
    return row;
}

void DataPackagePane::addItems(const QString& uid, const std::vector<PackageItem>& items) {
    Entry* e = entry(uid);
    if (e == nullptr || items.empty()) {
        return;
    }
    int added = 0;
    for (const PackageItem& item : items) {
        if (item.cot.empty() || item.uid.empty()) {
            continue;
        }
        auto it = std::find_if(e->pkg.contents.begin(), e->pkg.contents.end(),
                               [&](const datapkg::Content& c) { return c.isCot() && c.uid == item.uid; });
        if (it != e->pkg.contents.end()) {
            it->data = item.cot;
            it->name = item.name.toStdString();
        } else {
            e->pkg.contents.push_back(datapkg::Content{datapkg::cotEntryName(item.uid), item.uid, item.name.toStdString(), item.cot, false});
        }
        ++added;
    }
    e->modifiedBy = hooks_.callsign ? hooks_.callsign() : e->modifiedBy;
    e->expanded = true;
    if (write(*e)) {
        rebuild();
        if (hooks_.notify) {
            hooks_.notify(added == 1 ? QStringLiteral("Added %1 to %2").arg(items.front().name, QString::fromStdString(e->pkg.name))
                                     : QStringLiteral("Added %1 items to %2").arg(added).arg(QString::fromStdString(e->pkg.name)));
        }
    }
}

void DataPackagePane::addFiles(const QString& uid) {
    QSettings settings;
    const QStringList paths = QFileDialog::getOpenFileNames(this, QStringLiteral("Add files"),
                                                            settings.value(QStringLiteral("packages/fileDir")).toString(),
                                                            QStringLiteral("All Files (*.*)"));
    Entry* e = entry(uid);
    if (e == nullptr || paths.isEmpty()) {
        return;
    }
    for (const QString& path : paths) {
        settings.setValue(QStringLiteral("packages/fileDir"), QFileInfo(path).absolutePath());
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly) || f.size() > kMaxBytes) {
            if (hooks_.notify) {
                hooks_.notify(QStringLiteral("Could not add %1").arg(QFileInfo(path).fileName()));
            }
            continue;
        }
        const QString name = QFileInfo(path).fileName();
        const QByteArray bytes = f.readAll();
        e->pkg.contents.push_back(datapkg::Content{datapkg::fileEntryName(newUid().toStdString(), name.toStdString()), {},
                                                  name.toStdString(), bytes.toStdString(), false});
    }
    e->modifiedBy = hooks_.callsign ? hooks_.callsign() : e->modifiedBy;
    e->expanded = true;
    if (write(*e)) {
        rebuild();
    }
}

void DataPackagePane::addMenu(const QString& uid, QToolButton* anchor) {
    QMenu menu(this);
    QAction* single = menu.addAction(icons::icon(QStringLiteral("ads_click")), QStringLiteral("Add single map item"));
    QAction* lasso = menu.addAction(icons::icon(QStringLiteral("lasso_select")), QStringLiteral("Add map items with Lasso tool"));
    QAction* overlay = menu.addAction(icons::icon(QStringLiteral("layers")), QStringLiteral("Add items from Overlay Manager"));
    QAction* files = menu.addAction(icons::icon(QStringLiteral("attach_file")), QStringLiteral("Add files"));
    QAction* chosen = menu.exec(anchor->mapToGlobal(QPoint(0, anchor->height())));
    if (chosen == single && hooks_.pickItem) {
        if (hooks_.banner) {
            hooks_.banner(QStringLiteral("Click a map item for your Data Package"));
        }
        hooks_.pickItem([this, uid](std::optional<PackageItem> item) {
            if (item) {
                addItems(uid, {*item});
            } else if (hooks_.notify) {
                hooks_.notify(QStringLiteral("No map item there to add"));
            }
        });
    } else if (chosen == lasso && hooks_.lassoItems) {
        if (hooks_.banner) {
            hooks_.banner(QStringLiteral("Draw around the map items for your Data Package"));
        }
        hooks_.lassoItems([this, uid](std::vector<PackageItem> items) {
            if (!items.empty()) {
                addItems(uid, items);
            } else if (hooks_.notify) {
                hooks_.notify(QStringLiteral("No map items inside the lasso"));
            }
        });
    } else if (chosen == overlay && hooks_.chooseItems) {
        hooks_.chooseItems([this, uid](std::vector<PackageItem> items) { addItems(uid, items); });
    } else if (chosen == files) {
        addFiles(uid);
    }
}

void DataPackagePane::sendMenu(const QString& uid, QToolButton* anchor) {
    QMenu menu(this);
    QAction* contact = menu.addAction(icons::icon(QStringLiteral("person")), QStringLiteral("Send to TAK Contact"));
    QAction* server = menu.addAction(icons::icon(QStringLiteral("dns")), QStringLiteral("Send to TAK Server"));
    server->setEnabled(hooks_.api != nullptr && hooks_.api->configured());
    QAction* chosen = menu.exec(anchor->mapToGlobal(QPoint(0, anchor->height())));
    if (chosen == contact) {
        chooseContacts(uid, false);
    } else if (chosen == server) {
        sendToServer(uid);
    }
}

void DataPackagePane::edit(const QString& uid) {
    Entry* e = entry(uid);
    if (e == nullptr) {
        return;
    }
    QVBoxLayout* body = nullptr;
    QDialog* dialog = mapDialog(window(), QStringLiteral("Edit Data Package"), body);
    auto* form = new QFormLayout;
    form->setContentsMargins(12, 10, 12, 0);
    form->setLabelAlignment(Qt::AlignRight | Qt::AlignVCenter);
    auto* name = new QLineEdit(QString::fromStdString(e->pkg.name));
    auto* remarks = new QLineEdit(QString::fromStdString(e->pkg.remarks));
    form->addRow(QStringLiteral("Name"), name);
    form->addRow(QStringLiteral("Remarks"), remarks);
    body->addLayout(form);
    body->addSpacing(30);
    auto* buttons = new QHBoxLayout;
    auto* ok = dialogButton(QStringLiteral("OK"));
    auto* cancel = dialogButton(QStringLiteral("Cancel"));
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    body->addLayout(buttons);
    connect(ok, &QPushButton::clicked, dialog, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    connect(name, &QLineEdit::returnPressed, ok, &QPushButton::click);
    dialog->setFixedWidth(320);
    name->setFocus();
    const bool accepted = runCentred(window(), dialog) == QDialog::Accepted && !name->text().trimmed().isEmpty();
    const QString newName = name->text().trimmed();
    const QString newRemarks = remarks->text().trimmed();
    dialog->deleteLater();
    if (!accepted || (e = entry(uid)) == nullptr) {
        return;
    }
    e->pkg.name = newName.toStdString();
    e->pkg.remarks = newRemarks.toStdString();
    e->modifiedBy = hooks_.callsign ? hooks_.callsign() : e->modifiedBy;
    if (write(*e)) {
        rebuild();
    }
}

void DataPackagePane::remove(const QString& uid) {
    const Entry* e = entry(uid);
    if (e == nullptr ||
        !confirmAction(window(), QStringLiteral("Delete Data Package"),
                       QStringLiteral("Delete Data Package %1?").arg(QString::fromStdString(e->pkg.name)))) {
        return;
    }
    QFile::remove(e->path);
    QDir(folder_ + QStringLiteral("/files/") + QString::fromStdString(datapkg::safeName(uid.toStdString()))).removeRecursively();
    packages_.erase(uid);
    order_.erase(std::remove(order_.begin(), order_.end(), uid), order_.end());
    saveIndex();
    rebuild();
}

void DataPackagePane::removeContent(const QString& uid, const std::string& zipEntry) {
    Entry* e = entry(uid);
    if (e == nullptr) {
        return;
    }
    auto& list = e->pkg.contents;
    list.erase(std::remove_if(list.begin(), list.end(), [&](const datapkg::Content& c) { return c.zipEntry == zipEntry; }), list.end());
    e->modifiedBy = hooks_.callsign ? hooks_.callsign() : e->modifiedBy;
    if (write(*e)) {
        rebuild();
    }
}

void DataPackagePane::openContent(const QString& uid, const datapkg::Content& c) {
    if (c.isCot()) {
        const auto event = tak::parseEvent(c.data, 0);
        if (event && (event->point.lat != 0.0 || event->point.lon != 0.0) && hooks_.goTo) {
            hooks_.goTo(event->point.lat, event->point.lon);
        }
        return;
    }
    const QString dir = folder_ + QStringLiteral("/files/") + QString::fromStdString(datapkg::safeName(uid.toStdString()));
    QDir().mkpath(dir);
    const QString path = dir + QLatin1Char('/') + QString::fromStdString(datapkg::safeName(c.name.empty() ? c.zipEntry : c.name));
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly) || f.write(c.data.data(), static_cast<qint64>(c.data.size())) < 0 || !f.commit()) {
        return;
    }
    if (hooks_.openFile) {
        hooks_.openFile(path);
    }
}

void DataPackagePane::chooseContacts(const QString& uid, bool deleteAfter) {
    const std::vector<PackageContact> contacts = hooks_.contacts ? hooks_.contacts() : std::vector<PackageContact>{};
    QVBoxLayout* body = nullptr;
    QDialog* dialog = mapDialog(window(), QStringLiteral("Select contacts"), body);
    std::vector<std::pair<QCheckBox*, PackageContact>> boxes;
    body->addSpacing(8);
    if (contacts.empty()) {
        auto* none = new QLabel(QStringLiteral("No TAK contacts are connected. Turn on Nearby TAK or connect to a TAK server."));
        none->setObjectName(QStringLiteral("MapDialogText"));
        none->setWordWrap(true);
        body->addWidget(none);
    }
    for (const PackageContact& c : contacts) {
        auto* box = new QCheckBox(QStringLiteral("%1   ·   %2").arg(c.callsign, c.via));
        box->setFont(theme::ui(12));
        body->addWidget(box);
        boxes.emplace_back(box, c);
    }
    if (boxes.size() == 1) {
        boxes.front().first->setChecked(true);
    }
    body->addSpacing(24);
    auto* buttons = new QHBoxLayout;
    auto* ok = dialogButton(QStringLiteral("Send"));
    auto* cancel = dialogButton(QStringLiteral("Cancel"));
    ok->setEnabled(!contacts.empty());
    buttons->addWidget(ok);
    buttons->addWidget(cancel);
    body->addLayout(buttons);
    connect(ok, &QPushButton::clicked, dialog, &QDialog::accept);
    connect(cancel, &QPushButton::clicked, dialog, &QDialog::reject);
    dialog->setFixedWidth(420);
    std::vector<PackageContact> chosen;
    if (runCentred(window(), dialog) == QDialog::Accepted) {
        for (const auto& [box, c] : boxes) {
            if (box->isChecked()) {
                chosen.push_back(c);
            }
        }
    }
    dialog->deleteLater();
    if (!chosen.empty()) {
        sendToContacts(uid, chosen, deleteAfter);
    }
}

void DataPackagePane::sendToContacts(const QString& uid, const std::vector<PackageContact>& to, bool deleteAfter) {
    Entry* e = entry(uid);
    if (e == nullptr) {
        return;
    }
    QFile f(e->path);
    if (!f.open(QIODevice::ReadOnly)) {
        return;
    }
    const QByteArray bytes = f.readAll();
    f.close();
    const QString sha = sha256Of(bytes);
    const QString name = QString::fromStdString(e->pkg.name);
    QString path = e->path;
    const QString fileName = QFileInfo(path).fileName();
    if (deleteAfter) {
        const QString sent = folder_ + QStringLiteral("/sent");
        QDir().mkpath(sent);
        const QString moved = sent + QLatin1Char('/') + sha.left(12) + QLatin1Char('-') + fileName;
        QFile::remove(moved);
        if (QFile::rename(path, moved)) {
            path = moved;
        }
        packages_.erase(uid);
        order_.erase(std::remove(order_.begin(), order_.end(), uid), order_.end());
        saveIndex();
        rebuild();
    }
    const QString self = hooks_.selfUid ? hooks_.selfUid() : QString();
    const QString callsign = hooks_.callsign ? hooks_.callsign() : QString();
    const auto offerTo = [this, name, fileName, bytes, sha, self, callsign](const std::vector<PackageContact>& recipients,
                                                                         const std::function<QString(const PackageContact&)>& urlOf) {
        QStringList reached;
        for (const PackageContact& r : recipients) {
            datapkg::FileShare s;
            s.filename = fileName.toStdString();
            s.name = name.toStdString();
            s.senderUrl = urlOf(r).toStdString();
            s.sizeInBytes = bytes.size();
            s.sha256 = sha.toStdString();
            s.senderUid = self.toStdString();
            s.senderCallsign = callsign.toStdString();
            s.ackUid = newUid().toStdString();
            s.toUids = {r.uid.toStdString()};
            const bool ok = hooks_.sendTo && hooks_.sendTo(r.uid, datapkg::fileShareEvent(s, QDateTime::currentMSecsSinceEpoch()).xml());
            addLog(Transfer{0, true, name, r.callsign, ok ? QStringLiteral("Sent") : QStringLiteral("Not sent: contact unreachable"),
                            QString::fromStdString(s.ackUid)});
            if (ok) {
                reached << r.callsign;
            }
        }
        if (hooks_.notify) {
            hooks_.notify(reached.isEmpty() ? QStringLiteral("Could not send %1").arg(name)
                                            : QStringLiteral("Data Package %1 sent to %2").arg(name, reached.join(QStringLiteral(", "))));
        }
    };
    std::vector<PackageContact> direct;
    std::vector<PackageContact> remote;
    for (const PackageContact& c : to) {
        (c.direct ? direct : remote).push_back(c);
    }
    const bool viaServer = !remote.empty() && hooks_.api != nullptr && hooks_.api->configured();
    if (!viaServer) {
        direct.insert(direct.end(), remote.begin(), remote.end());
        remote.clear();
    }
    if (!direct.empty()) {
        if (!server_->start()) {
            if (hooks_.notify) {
                hooks_.notify(QStringLiteral("Could not share %1: no free port to serve it from").arg(name));
            }
        } else {
            server_->offer(path, sha);
            const QString fallback = hooks_.lanAddress ? hooks_.lanAddress() : QStringLiteral("127.0.0.1");
            offerTo(direct, [this, sha, callsign, fallback](const PackageContact& r) {
                return server_->urlFor(r.address.isEmpty() ? fallback : r.address, sha, callsign);
            });
        }
    }
    if (!remote.empty()) {
        hooks_.api->uploadPackage(bytes, fileName, sha, [this, offerTo, remote, sha, name](bool ok, const QString& result) {
            if (!ok) {
                for (const PackageContact& r : remote) {
                    addLog(Transfer{0, true, name, r.callsign, QStringLiteral("Upload failed: %1").arg(result), {}});
                }
                if (hooks_.notify) {
                    hooks_.notify(QStringLiteral("Could not send %1 through the TAK server: %2").arg(name, result));
                }
                return;
            }
            const QString url = result.startsWith(QLatin1String("http")) ? result : hooks_.api->contentUrl(sha).toString();
            offerTo(remote, [url](const PackageContact&) { return url; });
        });
    }
}

void DataPackagePane::sendToServer(const QString& uid) {
    Entry* e = entry(uid);
    if (e == nullptr || hooks_.api == nullptr || !hooks_.api->configured()) {
        if (hooks_.notify) {
            hooks_.notify(QStringLiteral("Set the TAK server in Data Sync first"));
        }
        return;
    }
    QFile f(e->path);
    if (!f.open(QIODevice::ReadOnly)) {
        return;
    }
    const QByteArray bytes = f.readAll();
    const QString name = QString::fromStdString(e->pkg.name);
    const QString host = hooks_.api->base().host();
    hooks_.api->uploadPackage(bytes, QFileInfo(e->path).fileName(), sha256Of(bytes), [this, name, host](bool ok, const QString& result) {
        addLog(Transfer{0, true, name, host, ok ? QStringLiteral("Uploaded") : QStringLiteral("Upload failed: %1").arg(result), {}});
        if (hooks_.notify) {
            hooks_.notify(ok ? QStringLiteral("Data Package %1 sent to %2").arg(name, host)
                             : QStringLiteral("Could not send %1 to %2: %3").arg(name, host, result));
        }
    });
}

void DataPackagePane::downloadFromServer() {
    if (hooks_.api == nullptr || !hooks_.api->configured()) {
        return;
    }
    hooks_.api->searchPackages([this](bool ok, const QList<ServerFile>& files, const QString& error) {
        if (!ok || files.isEmpty()) {
            if (hooks_.notify) {
                hooks_.notify(ok ? QStringLiteral("No data packages on the TAK server") : QStringLiteral("TAK server: %1").arg(error));
            }
            return;
        }
        std::vector<ChoiceRow> rows;
        for (const ServerFile& file : files) {
            rows.push_back(ChoiceRow{icons::icon(QStringLiteral("package_2")),
                                     file.submitter.isEmpty() ? QStringLiteral("%1   ·   %2").arg(file.name, humanSize(file.size))
                                                              : QStringLiteral("%1   ·   %2   ·   %3").arg(file.name, file.submitter, humanSize(file.size))});
        }
        const int chosen = chooseFrom(window(), QStringLiteral("Select from the items below"), rows);
        if (chosen < 0) {
            return;
        }
        const ServerFile file = files.at(chosen);
        hooks_.api->download(hooks_.api->contentUrl(file.hash.isEmpty() ? file.uid : file.hash),
                             [this, file](bool got, const QByteArray& bytes, const QString& why) {
                                 const QString from = file.submitter.isEmpty() ? hooks_.api->base().host() : file.submitter;
                                 const auto name = got ? importBytes(bytes, from, file.name, true) : std::nullopt;
                                 addLog(Transfer{0, false, name.value_or(file.name), from,
                                                 name ? QStringLiteral("Downloaded") : QStringLiteral("Failed: %1").arg(got ? QStringLiteral("not a data package") : why),
                                                 {}});
                                 if (!name && hooks_.notify) {
                                     hooks_.notify(QStringLiteral("Could not download %1").arg(file.name));
                                 }
                             });
    });
}

void DataPackagePane::quicksend(const QString& name) {
    const QString uid = create(name);
    if (uid.isEmpty() || !hooks_.pickItem) {
        return;
    }
    if (hooks_.banner) {
        hooks_.banner(QStringLiteral("Click a map item for your Data Package"));
    }
    hooks_.pickItem([this, uid](std::optional<PackageItem> item) {
        if (!item) {
            if (hooks_.notify) {
                hooks_.notify(QStringLiteral("No map item there. The package is in the list to add to and send."));
            }
            return;
        }
        addItems(uid, {*item});
        chooseContacts(uid, true);
    });
}

bool DataPackagePane::importFile(const QString& path) {
    QFile f(path);
    if (!f.open(QIODevice::ReadOnly) || f.size() > kMaxBytes) {
        if (hooks_.notify) {
            hooks_.notify(QStringLiteral("Could not open %1").arg(QFileInfo(path).fileName()));
        }
        return false;
    }
    const auto name = importBytes(f.readAll(), hooks_.callsign ? hooks_.callsign() : QString(), QFileInfo(path).fileName(), true);
    if (!name && hooks_.notify) {
        hooks_.notify(QStringLiteral("%1 is not a data package").arg(QFileInfo(path).fileName()));
    }
    return name.has_value();
}

std::optional<QString> DataPackagePane::importBytes(const QByteArray& bytes, const QString& from, const QString& fileName, bool announce) {
    auto pkg = datapkg::read(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
    if (!pkg) {
        return std::nullopt;
    }
    if (pkg->uid.empty()) {
        pkg->uid = newUid().toStdString();
    }
    if (pkg->name.empty()) {
        const QString base = QFileInfo(fileName).completeBaseName();
        pkg->name = (base.isEmpty() ? QStringLiteral("Data Package") : base).toStdString();
    }
    const QString uid = QString::fromStdString(pkg->uid);
    Entry e;
    if (const Entry* old = entry(uid)) {
        e.path = old->path;
        e.expanded = old->expanded;
    }
    const QString target = uniquePath(QString::fromStdString(pkg->name), e.path);
    QSaveFile f(target);
    if (!f.open(QIODevice::WriteOnly) || f.write(bytes) != bytes.size() || !f.commit()) {
        return std::nullopt;
    }
    if (!e.path.isEmpty() && QFileInfo(e.path) != QFileInfo(target)) {
        QFile::remove(e.path);
    }
    e.path = target;
    e.pkg = std::move(*pkg);
    e.modifiedBy = from;
    e.size = bytes.size();
    const QString name = QString::fromStdString(e.pkg.name);
    const bool importNow = e.pkg.onReceiveImport;
    const bool deleteNow = e.pkg.onReceiveDelete;
    if (packages_.count(uid) == 0) {
        order_.insert(order_.begin(), uid);
    }
    packages_[uid] = std::move(e);
    if (importNow) {
        importContents(packages_.at(uid), from);
    }
    if (deleteNow) {
        QFile::remove(packages_.at(uid).path);
        packages_.erase(uid);
        order_.erase(std::remove(order_.begin(), order_.end(), uid), order_.end());
    }
    saveIndex();
    rebuild();
    if (announce && hooks_.notify) {
        hooks_.notify(QStringLiteral("Imported successfully as %1").arg(name));
    }
    return name;
}

void DataPackagePane::importContents(const Entry& e, const QString& from) {
    std::vector<std::string> cots;
    const QString uid = QString::fromStdString(e.pkg.uid);
    for (const datapkg::Content& c : e.pkg.contents) {
        if (c.ignore) {
            continue;
        }
        if (c.isCot()) {
            cots.push_back(c.data);
        } else if (mapFile(QString::fromStdString(c.zipEntry))) {
            openContent(uid, c);
        }
    }
    if (!cots.empty() && hooks_.importCot) {
        hooks_.importCot(cots, from);
    }
}

void DataPackagePane::showLog() {
    QVBoxLayout* body = nullptr;
    QDialog* dialog = mapDialog(window(), QStringLiteral("Transfer Log"), body);
    auto* tree = new QTreeWidget;
    tree->setColumnCount(5);
    tree->setHeaderLabels({QStringLiteral("Time"), QStringLiteral("Package"), QStringLiteral("Direction"), QStringLiteral("Contact"),
                           QStringLiteral("Status")});
    tree->setRootIsDecorated(false);
    tree->setUniformRowHeights(true);
    tree->setMinimumHeight(320);
    tree->header()->setStretchLastSection(true);
    for (auto it = log_.rbegin(); it != log_.rend(); ++it) {
        auto* row = new QTreeWidgetItem(
            {QDateTime::fromMSecsSinceEpoch(it->atMs).toString(QStringLiteral("dd MMM HH:mm:ss")), it->name,
             it->outgoing ? QStringLiteral("Sent") : QStringLiteral("Received"), it->peer, it->status});
        tree->addTopLevelItem(row);
    }
    for (int c = 0; c < 4; ++c) {
        tree->resizeColumnToContents(c);
    }
    body->addSpacing(8);
    body->addWidget(tree);
    body->addSpacing(12);
    auto* buttons = new QHBoxLayout;
    buttons->addStretch(1);
    auto* clear = dialogButton(QStringLiteral("Clear"));
    auto* close = dialogButton(QStringLiteral("Close"));
    clear->setEnabled(!log_.empty());
    buttons->addWidget(clear);
    buttons->addWidget(close);
    body->addLayout(buttons);
    connect(clear, &QPushButton::clicked, dialog, [this, tree, clear] {
        log_.clear();
        saveLog();
        tree->clear();
        clear->setEnabled(false);
    });
    connect(close, &QPushButton::clicked, dialog, &QDialog::accept);
    dialog->setFixedWidth(720);
    runCentred(window(), dialog);
    dialog->deleteLater();
}

void DataPackagePane::received(const QByteArray& bytes) {
    if (!bytes.contains("b-f-t-")) {
        return;
    }
    const auto event = tak::parseEvent(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())),
                                       QDateTime::currentMSecsSinceEpoch());
    if (!event) {
        return;
    }
    if (event->type == "b-f-t-a") {
        onAck(*event);
    } else if (const auto share = datapkg::fileShareFrom(*event)) {
        onShare(*share);
    }
}

void DataPackagePane::onAck(const tak::Event& event) {
    const tak::Node* response = event.detail.child("ackresponse");
    if (response == nullptr) {
        return;
    }
    const QString ack = QString::fromStdString(response->attrOr("uid"));
    const bool ok = response->attrOr("ack", "true") != "false";
    if (ack.isEmpty() || !seenShares_.insert("ack:" + ack.toStdString()).second) {
        return;
    }
    QString who;
    if (const tak::Node* share = event.detail.child("fileshare")) {
        who = QString::fromStdString(share->attrOr("senderCallsign"));
    }
    for (Transfer& t : log_) {
        if (t.ackUid == ack) {
            t.status = ok ? QStringLiteral("Delivered") : QStringLiteral("Refused or failed");
            saveLog();
            if (hooks_.notify) {
                hooks_.notify(ok ? QStringLiteral("%1 received Data Package %2").arg(who.isEmpty() ? t.peer : who, t.name)
                                 : QStringLiteral("%1 could not receive Data Package %2").arg(who.isEmpty() ? t.peer : who, t.name));
            }
            return;
        }
    }
}

void DataPackagePane::onShare(const datapkg::FileShare& share) {
    const QString self = hooks_.selfUid ? hooks_.selfUid() : QString();
    if (QString::fromStdString(share.senderUid) == self) {
        return;
    }
    if (!share.toUids.empty() && std::find(share.toUids.begin(), share.toUids.end(), self.toStdString()) == share.toUids.end()) {
        return;
    }
    if (!seenShares_.insert(share.uid + "|" + share.sha256 + "|" + share.senderUrl).second) {
        return;
    }
    const QString from = QString::fromStdString(share.senderCallsign.empty() ? share.senderUid : share.senderCallsign);
    const QString name = QString::fromStdString(share.name);
    const auto reply = [this, share](bool ok) {
        if (hooks_.sendTo && !share.senderUid.empty() && !share.ackUid.empty()) {
            const QString me = hooks_.selfUid ? hooks_.selfUid() : QString();
            const QString callsign = hooks_.callsign ? hooks_.callsign() : QString();
            hooks_.sendTo(QString::fromStdString(share.senderUid),
                          datapkg::fileShareAck(share, me.toStdString(), callsign.toStdString(), ok, QDateTime::currentMSecsSinceEpoch()).xml());
        }
    };
    if (share.sizeInBytes > kMaxBytes || hooks_.api == nullptr) {
        addLog(Transfer{0, false, name, from, QStringLiteral("Refused: too large"), {}});
        reply(false);
        return;
    }
    hooks_.api->download(QUrl(QString::fromStdString(share.senderUrl)), [this, share, from, name, reply](bool ok, const QByteArray& bytes, const QString& why) {
        QString problem;
        if (!ok) {
            problem = why;
        } else if (!share.sha256.empty() && sha256Of(bytes).compare(QString::fromStdString(share.sha256), Qt::CaseInsensitive) != 0) {
            problem = QStringLiteral("the download did not match the sender's checksum");
        }
        std::optional<QString> imported;
        if (problem.isEmpty()) {
            imported = importBytes(bytes, from, QString::fromStdString(share.filename), false);
            if (!imported) {
                problem = QStringLiteral("not a data package");
            }
        }
        reply(problem.isEmpty());
        addLog(Transfer{0, false, imported.value_or(name), from,
                        problem.isEmpty() ? QStringLiteral("Received") : QStringLiteral("Failed: %1").arg(problem), {}});
        if (!problem.isEmpty()) {
            if (hooks_.notify) {
                hooks_.notify(QStringLiteral("Data Package %1 from %2 failed: %3").arg(name, from, problem));
            }
            return;
        }
        if (hooks_.alert) {
            hooks_.alert(QStringLiteral("Data Package Received"), QStringLiteral("%1 from %2").arg(*imported, from));
        }
    });
}

}  // namespace sa::app
