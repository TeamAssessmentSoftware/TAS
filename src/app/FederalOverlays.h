#pragma once

#include <QHash>
#include <QObject>
#include <QString>

#include <map>
#include <string>

#include "sa/map/MapFacade.h"

namespace sa::app {

class GlobeView;

class FederalOverlays : public QObject {
    Q_OBJECT

public:
    explicit FederalOverlays(GlobeView* globe, QObject* parent = nullptr);

    void setEnabled(const QString& key, bool on);
    bool enabled(const QString& key) const { return live_.count(key.toStdString()) > 0; }
    QStringList attributions() const;

signals:
    void message(const QString& line);
    void attributionsChanged();

private:
    GlobeView* globe_;
    QHash<QString, QString> drawing_;
    std::map<std::string, map::LayerHandle> live_;
};

}  // namespace sa::app
