#pragma once

#include <QObject>
#include <QString>
#include <QStringList>
#include <QTimer>

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "LiveLayers.h"
#include "sa/reports/Report.h"

class QWidget;

namespace sa::app {

class ReportDashboard;
class ReportDetailsPane;
class ReportsPane;
class ServerApi;

using LatLon = std::pair<double, double>;
using ViewBox = std::pair<LatLon, LatLon>;

struct ReportsHooks {
    std::function<QString()> selfUid;
    std::function<QString()> callsign;
    std::function<std::optional<LatLon>()> selfPosition;
    std::function<std::optional<ViewBox>()> viewBounds;
    std::function<void(const QString& prompt, std::function<void(double lat, double lon)>)> pickPoint;
    std::function<void(bool closed, std::function<void(std::vector<LatLon>)>)> sketch;
    std::function<std::optional<LatLon>(const QString& text)> parseCoordinate;
    std::function<QString(double lat, double lon)> formatLocation;
    std::function<void(double lat, double lon)> goTo;
    std::function<void(const std::vector<LivePoint>&, const std::vector<LiveLine>&)> show;
    std::function<void(QWidget* pane)> openPane;
    std::function<void(const QString& title, const QString& text, std::function<void()> action)> alert;
    std::function<void(const QString& line)> notify;
    std::function<void(const QString& line)> log;
    ServerApi* api = nullptr;
};

class Reports : public QObject {
    Q_OBJECT

public:
    static constexpr const char* kLayerName = "Reports";
    static constexpr int kRefreshMs = 60000;

    struct Entry {
        reports::Report report;
        std::vector<reports::Attachment> attachments;
        bool full = false;
        bool draft = false;
        bool published = false;
        bool local = false;
    };

    explicit Reports(ReportsHooks hooks, QObject* parent = nullptr);

    const ReportsHooks& hooks() const { return hooks_; }
    ReportsPane* listPane() const { return list_; }
    ReportDetailsPane* detailsPane() const { return details_; }
    ReportDashboard* dashboard() const { return dashboard_; }

    const std::vector<reports::Template>& templates() const { return templates_; }
    QStringList types() const;
    QStringList callsigns() const;
    std::vector<reports::Report> all() const;
    const Entry* entry(const QString& id) const;
    bool online() const;
    QString callsign() const;
    QString folder() const { return folder_; }

    void refresh();
    void create(const QString& type);
    void open(const QString& id);
    void update(const reports::Report& report, const std::vector<reports::Attachment>& attachments);
    void publish(const QString& id);
    void remove(const QString& id);
    void received(const QByteArray& bytes);
    QString idAt(std::size_t index) const;

signals:
    void changed();
    void fetched(const QString& id);

private:
    void loadTemplates();
    void load();
    void saveIndex() const;
    void saveEntry(const Entry& e) const;
    void dropFile(const std::string& id) const;
    void refreshMap();

    ReportsHooks hooks_;
    QString folder_;
    std::vector<reports::Template> templates_;
    std::map<std::string, Entry> entries_;
    std::vector<std::string> mapIds_;
    QTimer refreshTimer_;
    QTimer soonTimer_;
    bool listed_ = false;
    bool fetching_ = false;
    ReportsPane* list_ = nullptr;
    ReportDetailsPane* details_ = nullptr;
    ReportDashboard* dashboard_ = nullptr;
};

}  // namespace sa::app
