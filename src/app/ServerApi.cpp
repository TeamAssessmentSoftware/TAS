#include "ServerApi.h"

#include <QHttpMultiPart>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>

#include "Product.h"

namespace sa::app {
namespace {

constexpr int kTimeoutMs = 30000;

QStringList strings(const QJsonValue& v) {
    QStringList out;
    for (const QJsonValue& x : v.toArray()) {
        if (x.isString()) {
            out << x.toString();
        } else if (x.isObject() && x.toObject().contains(QStringLiteral("name"))) {
            out << x.toObject().value(QStringLiteral("name")).toString();
        }
    }
    return out;
}

QJsonArray dataArray(const QByteArray& body) {
    const QJsonDocument doc = QJsonDocument::fromJson(body);
    if (doc.isArray()) {
        return doc.array();
    }
    const QJsonObject o = doc.object();
    if (o.value(QStringLiteral("data")).isArray()) {
        return o.value(QStringLiteral("data")).toArray();
    }
    if (o.value(QStringLiteral("results")).isArray()) {
        return o.value(QStringLiteral("results")).toArray();
    }
    return {};
}

}  // namespace

ServerApi::ServerApi(QObject* parent) : QObject(parent), net_(new QNetworkAccessManager(this)) {}

void ServerApi::setBase(const QUrl& base) {
    base_ = base;
    QString path = base_.path();
    while (path.endsWith(QLatin1Char('/'))) {
        path.chop(1);
    }
    base_.setPath(path);
}

void ServerApi::setCredentials(const QString& user, const QString& password) {
    user_ = user;
    password_ = password;
}

QNetworkRequest ServerApi::request(const QString& path, const QUrlQuery& query) const {
    QUrl url = base_;
    url.setPath(base_.path() + path, QUrl::TolerantMode);
    url.setQuery(query);
    QNetworkRequest r(url);
    r.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral(SA_USER_AGENT));
    r.setTransferTimeout(kTimeoutMs);
    if (!user_.isEmpty()) {
        r.setRawHeader("Authorization", "Basic " + (user_ + QLatin1Char(':') + password_).toUtf8().toBase64());
    }
    return r;
}

QString ServerApi::errorText(QNetworkReply* reply) {
    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (status == 401 || status == 403) {
        return QStringLiteral("the server refused the sign-in (HTTP %1)").arg(status);
    }
    if (status >= 400) {
        const QString body = QString::fromUtf8(reply->readAll()).left(200).trimmed();
        return QStringLiteral("HTTP %1%2").arg(status).arg(body.isEmpty() ? QString() : QStringLiteral(": ") + body);
    }
    return reply->errorString();
}

void ServerApi::finish(QNetworkReply* reply, std::function<void(bool, const QByteArray&, const QString&)> done) {
    connect(reply, &QNetworkReply::finished, this, [reply, done = std::move(done)] {
        reply->deleteLater();
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (reply->error() != QNetworkReply::NoError || status >= 400) {
            done(false, {}, errorText(reply));
            return;
        }
        done(true, reply->readAll(), QString());
    });
}

QUrl ServerApi::contentUrl(const QString& hash) const {
    QUrl url = base_;
    url.setPath(base_.path() + QStringLiteral("/Marti/sync/content"), QUrl::TolerantMode);
    url.setQuery(QStringLiteral("hash=") + hash);
    return url;
}

void ServerApi::uploadPackage(const QByteArray& zip, const QString& name, const QString& sha256,
                              std::function<void(bool, const QString&)> done) {
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("hash"), sha256);
    q.addQueryItem(QStringLiteral("filename"), name);
    q.addQueryItem(QStringLiteral("creatorUid"), clientUid_);
    auto* multi = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    QHttpPart part;
    part.setHeader(QNetworkRequest::ContentDispositionHeader,
                   QStringLiteral("form-data; name=\"assetfile\"; filename=\"%1\"").arg(name));
    part.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/x-zip-compressed"));
    part.setBody(zip);
    multi->append(part);
    QNetworkReply* reply = net_->post(request(QStringLiteral("/Marti/sync/missionupload"), q), multi);
    multi->setParent(reply);
    finish(reply, [done](bool ok, const QByteArray& body, const QString& error) {
        done(ok, ok ? QString::fromUtf8(body).trimmed() : error);
    });
}

void ServerApi::uploadFile(const QByteArray& data, const QString& name, std::function<void(bool, const QString&)> done) {
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("name"), name);
    q.addQueryItem(QStringLiteral("creatorUid"), clientUid_);
    auto* multi = new QHttpMultiPart(QHttpMultiPart::FormDataType);
    QHttpPart part;
    part.setHeader(QNetworkRequest::ContentDispositionHeader, QStringLiteral("form-data; name=\"assetfile\"; filename=\"%1\"").arg(name));
    part.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/octet-stream"));
    part.setBody(data);
    multi->append(part);
    QNetworkReply* reply = net_->post(request(QStringLiteral("/Marti/sync/upload"), q), multi);
    multi->setParent(reply);
    finish(reply, [done](bool ok, const QByteArray& body, const QString& error) {
        if (!ok) {
            done(false, error);
            return;
        }
        const ServerFile f = fileFrom(QJsonDocument::fromJson(body).object());
        done(!f.hash.isEmpty(), f.hash.isEmpty() ? QStringLiteral("the server did not say where it stored the file") : f.hash);
    });
}

void ServerApi::searchPackages(std::function<void(bool, const QList<ServerFile>&, const QString&)> done) {
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("keywords"), QStringLiteral("missionpackage"));
    finish(net_->get(request(QStringLiteral("/Marti/sync/search"), q)), [done](bool ok, const QByteArray& body, const QString& error) {
        QList<ServerFile> files;
        for (const QJsonValue& v : dataArray(body)) {
            files << fileFrom(v.toObject());
        }
        done(ok, files, error);
    });
}

void ServerApi::download(const QUrl& url, std::function<void(bool, const QByteArray&, const QString&)> done) {
    QNetworkRequest r(url);
    r.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral(SA_USER_AGENT));
    r.setTransferTimeout(kTimeoutMs * 4);
    if (!user_.isEmpty() && url.host() == base_.host()) {
        r.setRawHeader("Authorization", "Basic " + (user_ + QLatin1Char(':') + password_).toUtf8().toBase64());
    }
    finish(net_->get(r), std::move(done));
}

ServerFile ServerApi::fileFrom(const QJsonObject& o) {
    const auto pick = [&o](std::initializer_list<const char*> keys) {
        for (const char* k : keys) {
            const QJsonValue v = o.value(QLatin1String(k));
            if (!v.isUndefined() && !v.isNull()) {
                return v.isString() ? v.toString() : QString::number(v.toDouble(), 'f', 0);
            }
        }
        return QString();
    };
    ServerFile f;
    f.uid = pick({"UID", "uid"});
    f.name = pick({"Name", "name", "filename"});
    f.hash = pick({"Hash", "hash"});
    f.creatorUid = pick({"CreatorUid", "creatorUid"});
    f.submitter = pick({"SubmissionUser", "submitter"});
    f.submitted = pick({"SubmissionDateTime", "submissionTime"});
    f.size = pick({"Size", "size"}).toLongLong();
    f.keywords = strings(o.contains(QStringLiteral("Keywords")) ? o.value(QStringLiteral("Keywords")) : o.value(QStringLiteral("keywords")));
    return f;
}

Mission ServerApi::missionFrom(const QJsonObject& o) {
    Mission m;
    m.name = o.value(QStringLiteral("name")).toString();
    m.description = o.value(QStringLiteral("description")).toString();
    m.creatorUid = o.value(QStringLiteral("creatorUid")).toString();
    m.createTime = o.value(QStringLiteral("createTime")).toString();
    m.tool = o.value(QStringLiteral("tool")).toString();
    m.guid = o.value(QStringLiteral("guid")).toString();
    m.keywords = strings(o.value(QStringLiteral("keywords")));
    m.groups = strings(o.value(QStringLiteral("groups")));
    m.passwordProtected = o.value(QStringLiteral("passwordProtected")).toBool();
    for (const QJsonValue& v : o.value(QStringLiteral("uids")).toArray()) {
        const QJsonObject item = v.toObject();
        const QString uid = item.value(QStringLiteral("data")).toString();
        if (!uid.isEmpty()) {
            m.uids << uid;
            const QJsonObject details = item.value(QStringLiteral("details")).toObject();
            const QJsonObject location = details.value(QStringLiteral("location")).toObject();
            m.items << MissionItem{uid, details.value(QStringLiteral("callsign")).toString(), details.value(QStringLiteral("type")).toString(),
                                   location.value(QStringLiteral("lat")).toDouble(), location.value(QStringLiteral("lon")).toDouble()};
        }
    }
    for (const QJsonValue& v : o.value(QStringLiteral("contents")).toArray()) {
        m.files << fileFrom(v.toObject().value(QStringLiteral("data")).toObject());
    }
    return m;
}

void ServerApi::missions(std::function<void(bool, const QList<Mission>&, const QString&)> done) {
    finish(net_->get(request(QStringLiteral("/Marti/api/missions"))), [done](bool ok, const QByteArray& body, const QString& error) {
        QList<Mission> list;
        for (const QJsonValue& v : dataArray(body)) {
            list << missionFrom(v.toObject());
        }
        done(ok, list, error);
    });
}

void ServerApi::mission(const QString& name, std::function<void(bool, const Mission&, const QString&)> done) {
    finish(net_->get(request(QStringLiteral("/Marti/api/missions/") + QString::fromUtf8(QUrl::toPercentEncoding(name)))),
           [done](bool ok, const QByteArray& body, const QString& error) {
               const QJsonArray data = dataArray(body);
               done(ok && !data.isEmpty(), data.isEmpty() ? Mission{} : missionFrom(data.first().toObject()),
                    ok && data.isEmpty() ? QStringLiteral("no such feed") : error);
           });
}

void ServerApi::groups(std::function<void(bool, const QStringList&, const QString&)> done) {
    finish(net_->get(request(QStringLiteral("/Marti/api/groups/all"))), [done](bool ok, const QByteArray& body, const QString& error) {
        QStringList names;
        for (const QJsonValue& v : dataArray(body)) {
            const QString n = v.toObject().value(QStringLiteral("name")).toString();
            if (!n.isEmpty() && !names.contains(n)) {
                names << n;
            }
        }
        done(ok, names, error);
    });
}

void ServerApi::createMission(const QString& name, const QString& description, const QString& group, const QStringList& keywords,
                              Done done) {
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("creatorUid"), clientUid_);
    q.addQueryItem(QStringLiteral("tool"), QStringLiteral("public"));
    if (!description.isEmpty()) {
        q.addQueryItem(QStringLiteral("description"), description);
    }
    if (!group.isEmpty()) {
        q.addQueryItem(QStringLiteral("group"), group);
    }
    for (const QString& k : keywords) {
        q.addQueryItem(QStringLiteral("keywords"), k);
    }
    finish(net_->put(request(QStringLiteral("/Marti/api/missions/") + QString::fromUtf8(QUrl::toPercentEncoding(name)), q), QByteArray()),
           [done](bool ok, const QByteArray&, const QString& error) { done(ok, error); });
}

void ServerApi::deleteMission(const QString& name, Done done) {
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("creatorUid"), clientUid_);
    finish(net_->deleteResource(request(QStringLiteral("/Marti/api/missions/") + QString::fromUtf8(QUrl::toPercentEncoding(name)), q)),
           [done](bool ok, const QByteArray&, const QString& error) { done(ok, error); });
}

void ServerApi::subscribe(const QString& name, bool on, Done done) {
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("uid"), clientUid_);
    const QNetworkRequest r =
        request(QStringLiteral("/Marti/api/missions/") + QString::fromUtf8(QUrl::toPercentEncoding(name)) + QStringLiteral("/subscription"), q);
    finish(on ? net_->put(r, QByteArray()) : net_->deleteResource(r),
           [done](bool ok, const QByteArray&, const QString& error) { done(ok, error); });
}

void ServerApi::subscriptions(std::function<void(bool, const QStringList&, const QString&)> done) {
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("clientUid"), clientUid_);
    finish(net_->get(request(QStringLiteral("/Marti/api/missions/all/subscriptions"), q)),
           [this, done](bool ok, const QByteArray& body, const QString& error) {
               QStringList names;
               for (const QJsonValue& v : dataArray(body)) {
                   const QJsonObject o = v.toObject();
                   const QString client = o.value(QStringLiteral("clientUid")).toString();
                   QString name = o.value(QStringLiteral("mission")).toObject().value(QStringLiteral("name")).toString();
                   if (name.isEmpty()) {
                       name = o.value(QStringLiteral("missionName")).toString();
                   }
                   if (!name.isEmpty() && (client.isEmpty() || client == clientUid_)) {
                       names << name;
                   }
               }
               done(ok, names, error);
           });
}

void ServerApi::addContents(const QString& name, const QStringList& uids, const QStringList& hashes, Done done) {
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("creatorUid"), clientUid_);
    QNetworkRequest r =
        request(QStringLiteral("/Marti/api/missions/") + QString::fromUtf8(QUrl::toPercentEncoding(name)) + QStringLiteral("/contents"), q);
    r.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    const QJsonObject body{{QStringLiteral("uids"), QJsonArray::fromStringList(uids)},
                           {QStringLiteral("hashes"), QJsonArray::fromStringList(hashes)}};
    finish(net_->put(r, QJsonDocument(body).toJson(QJsonDocument::Compact)),
           [done](bool ok, const QByteArray&, const QString& error) { done(ok, error); });
}

void ServerApi::removeContent(const QString& name, const QString& uid, const QString& hash, Done done) {
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("creatorUid"), clientUid_);
    if (!uid.isEmpty()) {
        q.addQueryItem(QStringLiteral("uid"), uid);
    }
    if (!hash.isEmpty()) {
        q.addQueryItem(QStringLiteral("hash"), hash);
    }
    finish(net_->deleteResource(request(
               QStringLiteral("/Marti/api/missions/") + QString::fromUtf8(QUrl::toPercentEncoding(name)) + QStringLiteral("/contents"), q)),
           [done](bool ok, const QByteArray&, const QString& error) { done(ok, error); });
}

void ServerApi::missionCot(const QString& name, std::function<void(bool, const QByteArray&, const QString&)> done) {
    finish(net_->get(request(QStringLiteral("/Marti/api/missions/") + QString::fromUtf8(QUrl::toPercentEncoding(name)) + QStringLiteral("/cot"))),
           std::move(done));
}

void ServerApi::cotHistory(const QString& query, std::function<void(bool, const QByteArray&, const QString&)> done) {
    finish(net_->get(request(QStringLiteral("/Marti/api/cot/sa"), QUrlQuery(query))), std::move(done));
}

void ServerApi::reports(std::function<void(bool, const std::vector<reports::Report>&, const QString&)> done) {
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("clientUid"), clientUid_);
    finish(net_->get(request(QStringLiteral("/Marti/api/citrap"), q)), [done](bool ok, const QByteArray& body, const QString& error) {
        std::vector<reports::Report> out;
        if (!ok) {
            done(false, out, error);
            return;
        }
        const auto text = [](const QJsonObject& o, const char* key) { return o.value(QLatin1String(key)).toString().toStdString(); };
        for (const QJsonValue& v : dataArray(body)) {
            const QJsonObject o = v.toObject();
            reports::Report r;
            r.id = text(o, "id");
            if (r.id.empty()) {
                continue;
            }
            r.title = text(o, "title");
            r.type = text(o, "type");
            r.userCallsign = text(o, "userCallsign");
            r.location = text(o, "location");
            r.eventScale = text(o, "eventScale");
            r.status = o.contains(QStringLiteral("status")) ? text(o, "status") : std::string("None");
            r.importance = o.contains(QStringLiteral("importance")) ? text(o, "importance") : std::string("Routine");
            r.dateTime = text(o, "dateTime");
            r.dateTimeDescription = text(o, "dateTimeDescription");
            r.userDescription = text(o, "userDescription");
            r.locationDescription = text(o, "locationDescription");
            r.scaleDescription = text(o, "scaleDescription");
            out.push_back(std::move(r));
        }
        done(true, out, QString());
    });
}

void ServerApi::report(const QString& id, std::function<void(bool, const QByteArray&, const QString&)> done) {
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("clientUid"), clientUid_);
    finish(net_->get(request(QStringLiteral("/Marti/api/citrap/") + QString::fromUtf8(QUrl::toPercentEncoding(id)), q)), std::move(done));
}

void ServerApi::publishReport(const QByteArray& zip, std::function<void(bool, const QString&)> done) {
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("clientUid"), clientUid_);
    QNetworkRequest r = request(QStringLiteral("/Marti/api/citrap"), q);
    r.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/octet-stream"));
    finish(net_->post(r, zip), [done](bool ok, const QByteArray& body, const QString& error) {
        if (!ok) {
            done(false, error);
            return;
        }
        const QJsonObject o = QJsonDocument::fromJson(body).object();
        done(true, o.value(QStringLiteral("id")).toString());
    });
}

void ServerApi::deleteReport(const QString& id, Done done) {
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("clientUid"), clientUid_);
    finish(net_->deleteResource(request(QStringLiteral("/Marti/api/citrap/") + QString::fromUtf8(QUrl::toPercentEncoding(id)), q)),
           [done](bool ok, const QByteArray&, const QString& error) { done(ok, error); });
}

}  // namespace sa::app
