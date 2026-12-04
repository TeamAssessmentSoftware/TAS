#include "MapKeys.h"

#include "GoogleTiles.h"
#include "Product.h"
#include "Theme.h"
#include "sa/basemaps/Basemap.h"

#include <QDialog>
#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLabel>
#include <QLineEdit>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QStringList>
#include <QUrl>
#include <QVBoxLayout>

#include <memory>

namespace sa::app {
namespace {

constexpr int kProbeTimeoutMs = 20000;

QString settingFor(const QString& provider) {
    if (provider == QLatin1String("google")) {
        return QStringLiteral("google/tilesKey");
    }
    return QStringLiteral("mapKeys/") + provider;
}

QString providerName(const QString& provider) {
    const basemaps::KeyProvider* p = basemaps::keyProvider(provider.toStdString());
    return p == nullptr ? provider : QString::fromStdString(p->name);
}

QString mapsOf(const QString& provider) {
    QStringList labels;
    for (const basemaps::Basemap* b : basemaps::byProvider(provider.toStdString())) {
        labels << QString::fromStdString(b->label);
    }
    return labels.join(QStringLiteral(", "));
}

QString scrub(QString text, const QString& key) {
    if (!key.isEmpty()) {
        text.replace(key, QStringLiteral("<key>"));
    }
    return text.simplified().left(300);
}

QString messageIn(const QByteArray& body) {
    const QJsonDocument doc = QJsonDocument::fromJson(body);
    if (doc.isObject()) {
        const QJsonObject o = doc.object();
        const QJsonValue error = o.value(QStringLiteral("error"));
        if (error.isObject()) {
            const QString m = error.toObject().value(QStringLiteral("message")).toString();
            if (!m.isEmpty()) {
                return m;
            }
        }
        if (error.isString()) {
            return error.toString();
        }
        for (const char* field : {"message", "errorMessage", "error_description", "statusDescription"}) {
            const QString m = o.value(QLatin1String(field)).toString();
            if (!m.isEmpty()) {
                return m;
            }
        }
        const QJsonArray details = o.value(QStringLiteral("errorDetails")).toArray();
        if (!details.isEmpty()) {
            return details.first().toString();
        }
    }
    const QString text = QString::fromUtf8(body).trimmed();
    return text.startsWith(QLatin1Char('<')) ? QString() : text;
}

QLabel* textLabel(const QString& text) {
    auto* label = new QLabel(text);
    label->setObjectName(QStringLiteral("MapDialogText"));
    label->setWordWrap(true);
    label->setFont(theme::ui(12));
    return label;
}

QPushButton* dialogButton(const QString& text) {
    auto* b = new QPushButton(text);
    b->setObjectName(QStringLiteral("MapDialogButton"));
    b->setMinimumWidth(110);
    return b;
}

QVBoxLayout* dialogFrame(QDialog* dialog, const QString& heading, int width) {
    dialog->setObjectName(QStringLiteral("MapDialog"));
    dialog->setAttribute(Qt::WA_StyledBackground);
    dialog->setFixedWidth(width);
    auto* column = new QVBoxLayout(dialog);
    column->setContentsMargins(0, 0, 0, 16);
    column->setSpacing(0);
    auto* title = new QLabel(heading);
    title->setObjectName(QStringLiteral("MapDialogTitle"));
    title->setFont(theme::ui(20));
    title->setContentsMargins(24, 14, 12, 6);
    column->addWidget(title);
    auto* rule = new QFrame;
    rule->setObjectName(QStringLiteral("MapDialogRule"));
    rule->setFixedHeight(2);
    column->addWidget(rule);
    auto* body = new QVBoxLayout;
    body->setContentsMargins(28, 14, 28, 0);
    body->setSpacing(10);
    column->addLayout(body);
    return body;
}

}  // namespace

MapKeys& MapKeys::instance() {
    static MapKeys* self = new MapKeys();
    return *self;
}

MapKeys::MapKeys(QObject* parent) : QObject(parent), net_(new QNetworkAccessManager(this)) {}

QString MapKeys::key(const QString& provider) const {
    return QSettings().value(settingFor(provider)).toString().trimmed();
}

void MapKeys::setKey(const QString& provider, const QString& key) {
    QSettings settings;
    if (key.trimmed().isEmpty()) {
        settings.remove(settingFor(provider));
    } else {
        settings.setValue(settingFor(provider), key.trimmed());
    }
    emit changed(provider);
}

QString MapKeys::googleRefusal(int status, const QByteArray& body, const QString& fallback) {
    const QJsonObject error = QJsonDocument::fromJson(body).object().value(QStringLiteral("error")).toObject();
    const QString message = error.value(QStringLiteral("message")).toString();
    QString reason;
    for (const QJsonValue& d : error.value(QStringLiteral("details")).toArray()) {
        const QString r = d.toObject().value(QStringLiteral("reason")).toString();
        if (!r.isEmpty()) {
            reason = r;
            break;
        }
    }
    if (reason == QLatin1String("API_KEY_SERVICE_BLOCKED")) {
        return QStringLiteral("This key is not allowed to use Google's Map Tiles API, the only Google service that "
                              "delivers map tiles to desktop apps. Google's demo keys never include it. For a normal "
                              "key, add the Map Tiles API to the key's API restrictions in Google Cloud Console.");
    }
    if (reason == QLatin1String("SERVICE_DISABLED") || message.contains(QLatin1String("has not been used in project")) ||
        message.contains(QLatin1String("it is disabled"))) {
        return QStringLiteral("The Map Tiles API is not enabled in this key's Google Cloud project. Enable it under "
                              "APIs & Services > Library > Map Tiles API, then try again.");
    }
    if (reason == QLatin1String("BILLING_DISABLED") || message.contains(QLatin1String("billing"), Qt::CaseInsensitive)) {
        return QStringLiteral("Google needs a billing account on this key's project before the Map Tiles API works. "
                              "Google bills only past its free monthly allowance.");
    }
    if (reason == QLatin1String("API_KEY_INVALID") || message.contains(QLatin1String("API key not valid"))) {
        return QStringLiteral("Google says this is not a valid API key. Check that it was copied whole.");
    }
    if (reason.startsWith(QLatin1String("API_KEY_")) && reason.endsWith(QLatin1String("_BLOCKED"))) {
        return QStringLiteral("This key is restricted to particular websites, apps or addresses, so Google refuses "
                              "it here. Set its application restriction to None, or to this computer's IP address.");
    }
    if (!message.isEmpty()) {
        return message;
    }
    return status > 0 ? QStringLiteral("%1 (HTTP %2)").arg(fallback).arg(status) : fallback;
}

void MapKeys::probe(const QString& url, const QString& provider, const QString& key,
                    std::function<void(const QString& error)> done) {
    QNetworkRequest req{QUrl(url)};
    req.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral(SA_USER_AGENT));
    req.setTransferTimeout(kProbeTimeoutMs);
    QNetworkReply* reply = net_->get(req);
    connect(reply, &QNetworkReply::finished, this, [reply, provider, key, done = std::move(done)] {
        reply->deleteLater();
        const QByteArray body = reply->readAll();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString name = providerName(provider);
        if (status == 0) {
            done(QStringLiteral("Could not reach %1: %2").arg(name, scrub(reply->errorString(), key)));
            return;
        }
        if (status >= 200 && status < 300) {
            if (provider == QLatin1String("bing")) {
                const QString auth = QJsonDocument::fromJson(body)
                                         .object()
                                         .value(QStringLiteral("authenticationResultCode"))
                                         .toString();
                if (auth != QLatin1String("ValidCredentials")) {
                    done(QStringLiteral("Bing Maps did not accept this key (%1).")
                             .arg(auth.isEmpty() ? QStringLiteral("no answer") : auth));
                    return;
                }
            }
            done({});
            return;
        }
        const QString why = scrub(messageIn(body), key);
        done(QStringLiteral("%1 refused this key (HTTP %2)%3").arg(name).arg(status).arg(why.isEmpty() ? QStringLiteral(".") : QStringLiteral(": ") + why));
    });
}

void MapKeys::verify(const QString& provider, const QString& key, std::function<void(const QString& error)> done) {
    const QString k = key.trimmed();
    const QString encoded = QString::fromLatin1(QUrl::toPercentEncoding(k));
    if (provider == QLatin1String("google")) {
        GoogleTiles::instance().check(k, std::move(done));
        return;
    }
    if (provider == QLatin1String("bing")) {
        probe(QStringLiteral("https://dev.virtualearth.net/REST/v1/Imagery/Metadata/Aerial?output=json&key=") + encoded,
              provider, k, std::move(done));
        return;
    }
    if (provider == QLatin1String("azure")) {
        probe(QStringLiteral("https://atlas.microsoft.com/map/tileset?api-version=2024-04-01&tilesetId=microsoft.base.road"
                             "&subscription-key=") + encoded,
              provider, k, std::move(done));
        return;
    }
    if (provider == QLatin1String("ion")) {
        probe(QStringLiteral("https://api.cesium.com/v1/assets/2/endpoint?access_token=") + encoded, provider, k,
              std::move(done));
        return;
    }
    for (const basemaps::Basemap* b : basemaps::byProvider(provider.toStdString())) {
        if (basemaps::isUrlTemplate(*b)) {
            probe(QString::fromStdString(basemaps::withKey(basemaps::tileUrl(*b, 2, 1, 1), k.toStdString())), provider,
                  k, std::move(done));
            return;
        }
    }
    done(QStringLiteral("There is nothing to check this key against."));
}

bool MapKeys::ask(const QString& provider, QWidget* parent) {
    const basemaps::KeyProvider* p = basemaps::keyProvider(provider.toStdString());
    if (p == nullptr) {
        return false;
    }
    const QString name = QString::fromStdString(p->name);
    const QString keyName = QString::fromStdString(p->keyName);
    const QString existing = key(provider);

    QDialog dialog(parent, Qt::Dialog | Qt::FramelessWindowHint);
    QVBoxLayout* body = dialogFrame(&dialog, QStringLiteral("%1 %2").arg(name, keyName), 560);
    body->addWidget(textLabel(QStringLiteral("%1 load with your own %2. It is kept only on this computer and sent only "
                                             "to %3.")
                                  .arg(mapsOf(provider), keyName, name)));
    body->addWidget(textLabel(QString::fromStdString(p->note)));
    auto* link = new QLabel(QStringLiteral("<a style=\"color:#2DB7F5\" href=\"%1\">Get a %2 from %3</a>")
                                .arg(QString::fromStdString(p->signupUrl), keyName, name));
    link->setObjectName(QStringLiteral("MapDialogText"));
    link->setFont(theme::ui(12));
    link->setOpenExternalLinks(true);
    body->addWidget(link);
    auto* edit = new QLineEdit(existing);
    edit->setPlaceholderText(QStringLiteral("Paste your %1").arg(keyName));
    edit->setMinimumHeight(30);
    body->addWidget(edit);
    auto* status = textLabel(QString());
    status->setTextInteractionFlags(Qt::TextSelectableByMouse);
    status->hide();
    body->addWidget(status);

    auto* buttons = new QHBoxLayout;
    buttons->setContentsMargins(28, 16, 28, 0);
    buttons->setSpacing(6);
    auto* save = dialogButton(QStringLiteral("Save"));
    auto* remove = dialogButton(QStringLiteral("Remove Key"));
    auto* cancel = dialogButton(QStringLiteral("Cancel"));
    remove->setVisible(!existing.isEmpty());
    buttons->addWidget(save);
    buttons->addWidget(remove);
    buttons->addStretch(1);
    buttons->addWidget(cancel);
    static_cast<QVBoxLayout*>(dialog.layout())->addLayout(buttons);

    auto forced = std::make_shared<bool>(false);
    QPointer<QDialog> guard(&dialog);
    connect(edit, &QLineEdit::textChanged, &dialog, [save, status, forced] {
        *forced = false;
        save->setText(QStringLiteral("Save"));
        status->hide();
    });
    connect(cancel, &QPushButton::clicked, &dialog, &QDialog::reject);
    connect(remove, &QPushButton::clicked, &dialog, [this, provider, &dialog] {
        setKey(provider, {});
        dialog.reject();
    });
    connect(save, &QPushButton::clicked, &dialog, [this, provider, name, edit, status, save, remove, cancel, forced, guard] {
        const QString entered = edit->text().trimmed();
        if (entered.isEmpty()) {
            status->setText(QStringLiteral("Paste a key first, or choose Remove Key."));
            status->show();
            return;
        }
        if (*forced) {
            setKey(provider, entered);
            guard->accept();
            return;
        }
        status->setText(QStringLiteral("Checking with %1…").arg(name));
        status->show();
        for (QPushButton* b : {save, remove, cancel}) {
            b->setEnabled(false);
        }
        edit->setEnabled(false);
        verify(provider, entered, [this, provider, entered, edit, status, save, remove, cancel, forced, guard](const QString& error) {
            if (guard.isNull()) {
                return;
            }
            for (QPushButton* b : {save, remove, cancel}) {
                b->setEnabled(true);
            }
            edit->setEnabled(true);
            if (error.isEmpty()) {
                setKey(provider, entered);
                guard->accept();
                return;
            }
            status->setText(error + QStringLiteral("\n\nSave Anyway keeps the key regardless."));
            save->setText(QStringLiteral("Save Anyway"));
            *forced = true;
        });
    });
    return dialog.exec() == QDialog::Accepted;
}

void MapKeys::manage(QWidget* parent) {
    QDialog dialog(parent, Qt::Dialog | Qt::FramelessWindowHint);
    QVBoxLayout* body = dialogFrame(&dialog, QStringLiteral("Map Provider Keys"), 640);
    body->addWidget(textLabel(QStringLiteral("These map providers need your own key. Each key is kept only on this "
                                             "computer and sent only to its provider. Their maps appear under "
                                             "Basemap ▸ With Your Own Key once a key is saved.")));
    auto* grid = new QGridLayout;
    grid->setHorizontalSpacing(12);
    grid->setVerticalSpacing(6);
    body->addLayout(grid);
    int row = 0;
    for (const basemaps::KeyProvider& p : basemaps::keyProviders()) {
        const QString provider = QString::fromStdString(p.id);
        auto* name = new QLabel(QString::fromStdString(p.name));
        name->setObjectName(QStringLiteral("MapDialogText"));
        name->setFont(theme::ui(13, QFont::DemiBold));
        auto* state = textLabel(QString());
        auto* set = dialogButton(QString());
        const auto refresh = [this, provider, state, set] {
            const bool saved = !key(provider).isEmpty();
            const int maps = static_cast<int>(basemaps::byProvider(provider.toStdString()).size());
            state->setText(QStringLiteral("%1 map%2  ·  %3")
                               .arg(maps)
                               .arg(maps == 1 ? QString() : QStringLiteral("s"))
                               .arg(saved ? QStringLiteral("key saved") : QStringLiteral("no key")));
            set->setText(saved ? QStringLiteral("Change…") : QStringLiteral("Add Key…"));
        };
        refresh();
        connect(set, &QPushButton::clicked, &dialog, [this, provider, refresh, &dialog] {
            ask(provider, &dialog);
            refresh();
        });
        grid->addWidget(name, row, 0);
        grid->addWidget(state, row, 1);
        grid->addWidget(set, row, 2);
        ++row;
    }
    grid->setColumnStretch(1, 1);
    auto* buttons = new QHBoxLayout;
    buttons->setContentsMargins(28, 16, 28, 0);
    buttons->addStretch(1);
    auto* close = dialogButton(QStringLiteral("Close"));
    buttons->addWidget(close);
    static_cast<QVBoxLayout*>(dialog.layout())->addLayout(buttons);
    connect(close, &QPushButton::clicked, &dialog, &QDialog::accept);
    dialog.exec();
}

}  // namespace sa::app
