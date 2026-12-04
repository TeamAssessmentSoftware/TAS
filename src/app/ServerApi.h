#pragma once

#include <QByteArray>
#include <QJsonArray>
#include <QJsonDocument>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QUrl>
#include <QUrlQuery>

#include <functional>
#include <vector>

#include "sa/reports/Report.h"

class QNetworkAccessManager;
class QNetworkReply;
class QNetworkRequest;

namespace sa::app {

struct ServerFile {
    QString uid;
    QString name;
    QString hash;
    QString creatorUid;
    QString submitter;
    QString submitted;
    qint64 size = 0;
    QStringList keywords;
};

struct MissionItem {
    QString uid;
    QString callsign;
    QString type;
    double lat = 0.0;
    double lon = 0.0;
};

struct Mission {
    QString name;
    QString description;
    QString creatorUid;
    QString createTime;
    QString tool;
    QString guid;
    QStringList keywords;
    QStringList groups;
    QStringList uids;
    QList<MissionItem> items;
    QList<ServerFile> files;
    bool passwordProtected = false;
};

class ServerApi : public QObject {
    Q_OBJECT

public:
    using Done = std::function<void(bool ok, const QString& error)>;

    explicit ServerApi(QObject* parent = nullptr);

    void setBase(const QUrl& base);
    QUrl base() const { return base_; }
    bool configured() const { return base_.isValid() && !base_.host().isEmpty(); }
    void setCredentials(const QString& user, const QString& password);
    QString user() const { return user_; }
    void setClientUid(const QString& uid) { clientUid_ = uid; }

    void uploadPackage(const QByteArray& zip, const QString& name, const QString& sha256,
                       std::function<void(bool ok, const QString& urlOrError)> done);
    void uploadFile(const QByteArray& data, const QString& name, std::function<void(bool ok, const QString& hashOrError)> done);
    void searchPackages(std::function<void(bool ok, const QList<ServerFile>&, const QString& error)> done);
    void download(const QUrl& url, std::function<void(bool ok, const QByteArray&, const QString& error)> done);
    QUrl contentUrl(const QString& hash) const;

    void missions(std::function<void(bool ok, const QList<Mission>&, const QString& error)> done);
    void mission(const QString& name, std::function<void(bool ok, const Mission&, const QString& error)> done);
    void groups(std::function<void(bool ok, const QStringList&, const QString& error)> done);
    void createMission(const QString& name, const QString& description, const QString& group, const QStringList& keywords,
                       Done done);
    void deleteMission(const QString& name, Done done);
    void subscribe(const QString& name, bool on, Done done);
    void subscriptions(std::function<void(bool ok, const QStringList& names, const QString& error)> done);
    void addContents(const QString& name, const QStringList& uids, const QStringList& hashes, Done done);
    void removeContent(const QString& name, const QString& uid, const QString& hash, Done done);
    void missionCot(const QString& name, std::function<void(bool ok, const QByteArray& xml, const QString& error)> done);
    void cotHistory(const QString& query, std::function<void(bool ok, const QByteArray& xml, const QString& error)> done);

    void reports(std::function<void(bool ok, const std::vector<reports::Report>&, const QString& error)> done);
    void report(const QString& id, std::function<void(bool ok, const QByteArray& zip, const QString& error)> done);
    void publishReport(const QByteArray& zip, std::function<void(bool ok, const QString& idOrError)> done);
    void deleteReport(const QString& id, Done done);

    static Mission missionFrom(const QJsonObject& o);
    static ServerFile fileFrom(const QJsonObject& o);
    static QString errorText(QNetworkReply* reply);

private:
    QNetworkRequest request(const QString& path, const QUrlQuery& query = {}) const;
    void finish(QNetworkReply* reply, std::function<void(bool ok, const QByteArray& body, const QString& error)> done);

    QNetworkAccessManager* net_ = nullptr;
    QUrl base_;
    QString user_;
    QString password_;
    QString clientUid_;
};

}  // namespace sa::app
