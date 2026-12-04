#include "PluginsPane.h"
#include "Product.h"

#include <QDialog>
#include <QDialogButtonBox>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QInputDialog>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QMessageBox>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPlainTextEdit>
#include <QPointer>
#include <QPushButton>
#include <QScrollArea>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QUrl>
#include <QVBoxLayout>

#include <functional>
#include <memory>

#include "Icons.h"
#include "PanelKit.h"
#include "PluginManager.h"
#include "Theme.h"
#include "ExternalLinks.h"

namespace sa::app {

namespace {

QPushButton* smallButton(const QString& text, const char* icon) {
    auto* b = new QPushButton(text);
    b->setIcon(icons::icon(QString::fromLatin1(icon)));
    b->setCursor(Qt::PointingHandCursor);
    return b;
}

const QString kCatalogUrl = QStringLiteral(SA_SITE_URL "/plugins/index.json");

struct CatalogEntry {
    QString id;
    QString name;
    QString version;
    QString description;
    QStringList needs;
    QUrl url;
};

QList<CatalogEntry> parseCatalog(const QByteArray& json, const QUrl& base) {
    QList<CatalogEntry> out;
    const QJsonArray list = QJsonDocument::fromJson(json).object().value(QStringLiteral("plugins")).toArray();
    for (const QJsonValue& v : list) {
        const QJsonObject o = v.toObject();
        const QString id = o.value(QStringLiteral("id")).toString();
        const QString name = o.value(QStringLiteral("name")).toString();
        const QString file = o.value(QStringLiteral("file")).toString();
        if (id.isEmpty() || name.isEmpty() || file.isEmpty()) {
            continue;
        }
        CatalogEntry e{id, name, o.value(QStringLiteral("version")).toString(), o.value(QStringLiteral("description")).toString(), {}, base.resolved(QUrl(file))};
        for (const QJsonValue& p : o.value(QStringLiteral("permissions")).toArray()) {
            e.needs << p.toString();
        }
        QStringList hosts;
        for (const QJsonValue& h : o.value(QStringLiteral("hosts")).toArray()) {
            hosts << h.toString();
        }
        if (!hosts.isEmpty()) {
            e.needs << hosts.join(QStringLiteral(", "));
        }
        out << e;
    }
    return out;
}

}

PluginsPane::PluginsPane(PluginManager* manager, QWidget* parent) : QWidget(parent), manager_(manager) {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 14);
    column->setSpacing(0);
    column->addWidget(kit::sectionHeading(QStringLiteral("Plugins")));
    auto* hintBox = new QWidget;
    auto* hintLine = new QVBoxLayout(hintBox);
    hintLine->setContentsMargins(14, 0, 14, 0);
    hintLine->addWidget(kit::hint(QStringLiteral(
        "Plugins add tools: buttons on the Plugins tab, panes, map layers, TAK messages. Anyone can write one in "
        "JavaScript. Get Plugins lists the ready-made ones to install with a click; you can also install a " SA_PACKAGE_SUFFIX " file, or drop a "
        "plugin's folder into the plugins folder, and it starts.")));
    column->addWidget(hintBox);
    column->addSpacing(8);
    auto* row = new QWidget;
    auto* buttons = new QGridLayout(row);
    buttons->setContentsMargins(14, 0, 14, 0);
    buttons->setHorizontalSpacing(6);
    buttons->setVerticalSpacing(6);
    auto* get = smallButton(QStringLiteral("Get Plugins…"), "extension");
    get->setProperty("role", "primary");
    auto* install = smallButton(QStringLiteral("Install…"), "download");
    auto* create = smallButton(QStringLiteral("New Plugin…"), "add");
    auto* folder = smallButton(QStringLiteral("Open Folder"), "folder_open");
    buttons->addWidget(get, 0, 0);
    buttons->addWidget(install, 0, 1);
    buttons->addWidget(create, 1, 0);
    buttons->addWidget(folder, 1, 1);
    column->addWidget(row);
    column->addSpacing(10);
    auto* listHost = new QWidget;
    list_ = new QVBoxLayout(listHost);
    list_->setContentsMargins(0, 0, 0, 0);
    list_->setSpacing(8);
    column->addWidget(listHost);
    column->addStretch(1);
    connect(get, &QPushButton::clicked, this, &PluginsPane::getPlugins);
    connect(install, &QPushButton::clicked, this, &PluginsPane::installFromDialog);
    connect(create, &QPushButton::clicked, this, &PluginsPane::createFromDialog);
    connect(folder, &QPushButton::clicked, this, &PluginsPane::openFolder);
    connect(manager_, &PluginManager::changed, this, &PluginsPane::refresh);
    refresh();
}

void PluginsPane::getPlugins() {
    if (net_ == nullptr) {
        net_ = new QNetworkAccessManager(this);
    }
    auto* dialog = new QDialog(window());
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QStringLiteral("Get plugins"));
    dialog->resize(640, 600);
    auto* column = new QVBoxLayout(dialog);
    auto* status = kit::hint(QStringLiteral("Loading the plugin list…"));
    column->addWidget(status);
    auto* scroll = new QScrollArea;
    scroll->setWidgetResizable(true);
    scroll->setFrameShape(QFrame::NoFrame);
    auto* host = new QWidget;
    auto* rows = new QVBoxLayout(host);
    rows->setContentsMargins(0, 0, 0, 0);
    rows->setSpacing(8);
    scroll->setWidget(host);
    column->addWidget(scroll, 1);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    column->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);

    QPointer<QDialog> guard(dialog);
    auto entries = std::make_shared<QList<CatalogEntry>>();
    auto fill = std::make_shared<std::function<void()>>();
    *fill = [this, guard, rows, entries, fill] {
        if (!guard) {
            return;
        }
        while (QLayoutItem* item = rows->takeAt(0)) {
            if (item->widget() != nullptr) {
                item->widget()->deleteLater();
            }
            delete item;
        }
        for (const CatalogEntry& p : *entries) {
            auto* card = new QFrame;
            card->setObjectName(QStringLiteral("pluginCard"));
            card->setFrameShape(QFrame::StyledPanel);
            auto* line = new QHBoxLayout(card);
            line->setContentsMargins(12, 10, 12, 10);
            auto* col = new QVBoxLayout;
            col->setSpacing(2);
            auto* title = new QLabel(QStringLiteral("<b>%1</b> %2").arg(p.name.toHtmlEscaped(), p.version.toHtmlEscaped()));
            col->addWidget(title);
            if (!p.description.isEmpty()) {
                auto* desc = kit::hint(p.description);
                desc->setWordWrap(true);
                col->addWidget(desc);
            }
            if (!p.needs.isEmpty()) {
                col->addWidget(kit::hint(QStringLiteral("Needs %1").arg(p.needs.join(QStringLiteral(" · ")))));
            }
            line->addLayout(col, 1);
            const PluginManager::Entry* installed = manager_->find(p.id);
            const std::string have = installed != nullptr && installed->manifest ? installed->manifest->version : std::string();
            const bool update = !have.empty() && plugin::compareVersions(have, p.version.toStdString()) < 0;
            const bool current = !have.empty() && !update;
            auto* b = smallButton(current ? QStringLiteral("Installed") : update ? QStringLiteral("Update") : QStringLiteral("Install"),
                                  current ? "check" : "download");
            b->setEnabled(!current);
            if (!current) {
                b->setProperty("role", "primary");
            }
            line->addWidget(b, 0, Qt::AlignTop);
            const CatalogEntry entry = p;
            connect(b, &QPushButton::clicked, this, [this, guard, b, entry, fill] {
                b->setEnabled(false);
                b->setText(QStringLiteral("Installing…"));
                QNetworkRequest req(entry.url);
                req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
                QNetworkReply* reply = net_->get(req);
                connect(reply, &QNetworkReply::finished, this, [this, guard, reply, entry, fill] {
                    reply->deleteLater();
                    QString error;
                    if (reply->error() != QNetworkReply::NoError) {
                        error = QStringLiteral("The download failed: %1").arg(reply->errorString());
                    } else {
                        QTemporaryDir tmp;
                        const QString path = tmp.filePath(entry.url.fileName().isEmpty() ? QStringLiteral("plugin" SA_PACKAGE_SUFFIX) : entry.url.fileName());
                        QFile f(path);
                        if (!tmp.isValid() || !f.open(QIODevice::WriteOnly) || f.write(reply->readAll()) < 0) {
                            error = QStringLiteral("The download could not be saved.");
                        } else {
                            f.close();
                            manager_->install(path, &error);
                        }
                    }
                    if (!error.isEmpty() && guard) {
                        QMessageBox::warning(guard, QStringLiteral("Get plugins"), error);
                    }
                    (*fill)();
                });
            });
            rows->addWidget(card);
        }
        rows->addStretch(1);
    };

    QNetworkRequest req{QUrl(kCatalogUrl)};
    req.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::AlwaysNetwork);
    QNetworkReply* reply = net_->get(req);
    connect(reply, &QNetworkReply::finished, this, [guard, reply, status, entries, fill] {
        reply->deleteLater();
        if (!guard) {
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            status->setText(QStringLiteral("The plugin list could not be loaded (%1). Check the connection and try again.").arg(reply->errorString()));
            return;
        }
        *entries = parseCatalog(reply->readAll(), QUrl(kCatalogUrl));
        status->setText(entries->isEmpty() ? QStringLiteral("No plugins are published yet.")
                                           : QStringLiteral("Each plugin asks before it uses anything beyond its own tools."));
        (*fill)();
    });
    dialog->show();
}

void PluginsPane::installFromDialog() {
    const QString file = QFileDialog::getOpenFileName(this, QStringLiteral("Install plugin"), QString(),
                                                      QStringLiteral("Plugins (*" SA_PACKAGE_SUFFIX " plugin.json);;All files (*)"));
    if (file.isEmpty()) {
        return;
    }
    QString error;
    if (!manager_->install(file, &error)) {
        QMessageBox::warning(this, QStringLiteral("Install plugin"), error);
    }
}

void PluginsPane::createFromDialog() {
    bool ok = false;
    const QString name = QInputDialog::getText(this, QStringLiteral("New plugin"), QStringLiteral("Name"), QLineEdit::Normal,
                                               QStringLiteral("My Plugin"), &ok);
    if (!ok) {
        return;
    }
    QString error;
    const QString dir = manager_->createPlugin(name, &error);
    if (dir.isEmpty()) {
        QMessageBox::warning(this, QStringLiteral("New plugin"), error);
        return;
    }
    openExternal(QUrl::fromLocalFile(dir));
}

void PluginsPane::openFolder() {
    QDir().mkpath(manager_->pluginsDir());
    openExternal(QUrl::fromLocalFile(manager_->pluginsDir()));
}

void PluginsPane::showLog(const QString& id) {
    const PluginManager::Entry* e = manager_->find(id);
    if (e == nullptr) {
        return;
    }
    auto* dialog = new QDialog(window());
    dialog->setAttribute(Qt::WA_DeleteOnClose);
    dialog->setWindowTitle(QStringLiteral("%1 log").arg(QString::fromStdString(e->manifest->name)));
    dialog->resize(720, 420);
    auto* column = new QVBoxLayout(dialog);
    auto* text = new QPlainTextEdit;
    text->setReadOnly(true);
    text->setFont(theme::mono(11));
    if (e->runtime != nullptr) {
        for (const QString& l : e->runtime->logLines()) {
            text->appendPlainText(l);
        }
    }
    column->addWidget(text);
    auto* buttons = new QDialogButtonBox(QDialogButtonBox::Close);
    column->addWidget(buttons);
    connect(buttons, &QDialogButtonBox::rejected, dialog, &QDialog::close);
    connect(manager_, &PluginManager::logged, text, [text, id](const QString& who, const QString& l) {
        if (who == id) {
            text->appendPlainText(l);
        }
    });
    dialog->show();
}

void PluginsPane::refresh() {
    while (QLayoutItem* item = list_->takeAt(0)) {
        if (item->widget() != nullptr) {
            item->widget()->deleteLater();
        }
        delete item;
    }
    if (manager_->entries().empty()) {
        auto* empty = new QWidget;
        auto* l = new QVBoxLayout(empty);
        l->setContentsMargins(14, 0, 14, 0);
        l->addWidget(kit::hint(QStringLiteral("No plugins yet. New Plugin… makes a working one to start from.")));
        list_->addWidget(empty);
        return;
    }
    for (const PluginManager::Entry& e : manager_->entries()) {
        auto* card = new QFrame;
        card->setObjectName(QStringLiteral("PluginCard"));
        auto* col = new QVBoxLayout(card);
        col->setContentsMargins(14, 6, 14, 6);
        col->setSpacing(3);
        const QString name = e.manifest ? QString::fromStdString(e.manifest->name) : QDir(e.dir).dirName();
        auto* title = new QLabel(e.manifest ? QStringLiteral("%1  %2").arg(name, QString::fromStdString(e.manifest->version)) : name);
        title->setFont(theme::ui(13, QFont::DemiBold));
        col->addWidget(title);
        const PluginManager::State st = manager_->state(e);
        QLabel* state = kit::hint(manager_->stateText(e));
        if (st == PluginManager::State::Error || st == PluginManager::State::Invalid) {
            state->setStyleSheet(QStringLiteral("color: %1").arg(theme::kDanger.name()));
        } else if (st == PluginManager::State::Running) {
            state->setStyleSheet(QStringLiteral("color: %1").arg(theme::kOk.name()));
        }
        col->addWidget(state);
        if (e.manifest) {
            QStringList facts;
            if (!e.manifest->author.empty()) {
                facts << QStringLiteral("by %1").arg(QString::fromStdString(e.manifest->author));
            }
            QStringList perms;
            for (const plugin::Permission p : e.manifest->permissions) {
                perms << QString::fromStdString(plugin::permissionName(p));
            }
            facts << (perms.isEmpty() ? QStringLiteral("no special permissions") : QStringLiteral("uses %1").arg(perms.join(QStringLiteral(", "))));
            col->addWidget(kit::hint(facts.join(QStringLiteral(" · "))));
            if (!e.manifest->description.empty()) {
                col->addWidget(kit::hint(QString::fromStdString(e.manifest->description)));
            }
        }
        auto* buttons = new QGridLayout;
        buttons->setHorizontalSpacing(6);
        buttons->setVerticalSpacing(6);
        int slot = 0;
        const auto place = [buttons, &slot](QWidget* w) {
            buttons->addWidget(w, slot / 3, slot % 3);
            ++slot;
        };
        const QString id = e.manifest ? QString::fromStdString(e.manifest->id) : QString();
        if (e.manifest) {
            const bool on = st == PluginManager::State::Running;
            auto* toggle = smallButton(on ? QStringLiteral("Turn Off") : QStringLiteral("Turn On"), on ? "pause_circle" : "play_arrow");
            auto* reload = smallButton(QStringLiteral("Reload"), "refresh");
            auto* log = smallButton(QStringLiteral("Log"), "terminal");
            auto* remove = smallButton(QStringLiteral("Remove"), "delete");
            place(toggle);
            place(reload);
            place(log);
            place(remove);
            connect(toggle, &QPushButton::clicked, this, [this, id, on] { manager_->setEnabled(id, !on); });
            connect(reload, &QPushButton::clicked, this, [this, id] { manager_->reload(id); });
            connect(log, &QPushButton::clicked, this, [this, id] { showLog(id); });
            connect(remove, &QPushButton::clicked, this, [this, id, name] {
                if (QMessageBox::question(this, QStringLiteral("Remove plugin"),
                                          QStringLiteral("Remove %1 and delete its folder?").arg(name),
                                          QMessageBox::Yes | QMessageBox::No, QMessageBox::No) == QMessageBox::Yes) {
                    manager_->remove(id);
                }
            });
        }
        auto* show = smallButton(QStringLiteral("Folder"), "folder_open");
        const QString dir = e.dir;
        connect(show, &QPushButton::clicked, this, [dir] { openExternal(QUrl::fromLocalFile(dir)); });
        place(show);
        buttons->setColumnStretch(3, 1);
        col->addLayout(buttons);
        list_->addWidget(card);
    }
}

}
