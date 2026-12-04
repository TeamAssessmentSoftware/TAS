#pragma once

#include <QObject>
#include <QString>
#include <QUrl>

class QNetworkAccessManager;

namespace sa::app {

// Border and place name files, downloaded from the server and kept current.
class MapData : public QObject {
    Q_OBJECT

public:
    explicit MapData(QObject* parent = nullptr);
    MapData(const QUrl& base, const QString& folder, QObject* parent = nullptr);

    static QString defaultFolder();
    static QString path(const QString& name, const QString& fallback, const QString& folder = defaultFolder());

    void update();

signals:
    void updated(const QString& name);
    void message(const QString& line);

private:
    void fetch(const QString& name, const QString& sha256);

    QNetworkAccessManager* net_;
    QUrl base_;
    QString folder_;
};

}  // namespace sa::app
