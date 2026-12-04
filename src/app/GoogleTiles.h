#pragma once

#include <QHash>
#include <QObject>
#include <QString>

#include <functional>

class QNetworkAccessManager;
class QWidget;

namespace sa::app {

class GoogleTiles : public QObject {
    Q_OBJECT

public:
    static GoogleTiles& instance();

    QString key() const;
    void setKey(const QString& key);

    QString readyTemplate(const QString& type) const;
    void request(const QString& type);

    void check(const QString& key, std::function<void(const QString& error)> done);

    bool askForKey(QWidget* parent);

signals:
    void ready(const QString& type);
    void failed(const QString& type, const QString& reason);

private:
    explicit GoogleTiles(QObject* parent = nullptr);
    void open(const QString& type, const QString& key,
              std::function<void(const QString& token, qint64 expiresMs, const QString& error)> done);

    struct Session {
        QString token;
        QString key;
        qint64 expiresMs = 0;
    };

    QNetworkAccessManager* net_;
    QHash<QString, Session> sessions_;
    QHash<QString, bool> pending_;
};

}  // namespace sa::app
