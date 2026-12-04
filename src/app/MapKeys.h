#pragma once

#include <QByteArray>
#include <QObject>
#include <QString>

#include <functional>

class QNetworkAccessManager;
class QWidget;

namespace sa::app {

class MapKeys : public QObject {
    Q_OBJECT

public:
    static MapKeys& instance();

    QString key(const QString& provider) const;
    void setKey(const QString& provider, const QString& key);

    void verify(const QString& provider, const QString& key, std::function<void(const QString& error)> done);

    bool ask(const QString& provider, QWidget* parent);
    void manage(QWidget* parent);

    static QString googleRefusal(int status, const QByteArray& body, const QString& fallback);

signals:
    void changed(const QString& provider);

private:
    explicit MapKeys(QObject* parent = nullptr);
    void probe(const QString& url, const QString& provider, const QString& key,
               std::function<void(const QString& error)> done);

    QNetworkAccessManager* net_;
};

}  // namespace sa::app
