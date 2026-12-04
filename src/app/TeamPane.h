#pragma once

#include <QDateTime>
#include <QJsonObject>
#include <QString>
#include <QTimer>
#include <QWidget>

#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include <nlohmann/json.hpp>

#include "GisWorkbench.h"
#include "MeshRadio.h"
#include "TakEnrollment.h"
#include "TakLink.h"
#include "TakMesh.h"

class QCheckBox;
class QComboBox;
class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QSpinBox;
class QGridLayout;
class QTreeWidget;

namespace sa::app {

struct TeamPerson {
    QString uid;
    QString callsign;
    QString via;
    qint64 seenMs = 0;
    double lat = 0.0;
    double lon = 0.0;
    bool hasPosition = true;
};

struct TeamHooks {
    std::function<std::optional<std::pair<double, double>>()> receiverFix;
    std::function<std::optional<std::pair<double, double>>()> systemFix;
    std::function<std::optional<std::pair<double, double>>()> manualFix;
    std::function<void(std::optional<std::pair<double, double>>)> setManualFix;
    std::function<void(std::function<void(double lat, double lon)>)> pickPoint;
    std::function<void(double lat, double lon)> goTo;
    std::function<void(const std::vector<LivePoint>&)> showContacts;
    std::function<bool()> requirePro;
    std::function<QString()> accountCallsign;
    std::function<QString()> selfId;
    std::function<std::vector<QString>()> teamPeerIds;
    std::function<void(const QString&)> log;
    std::function<void(const QString&)> notify;
    std::function<std::vector<nlohmann::json>()> localObjects;
    std::function<bool(const nlohmann::json&)> applyItem;
    std::function<bool(const std::string&)> removeItem;
    std::function<std::string(const std::string& id)> extraDetail;
    std::function<void(const std::vector<LivePoint>&)> showTakPoints;
    std::function<void(const std::vector<LiveLine>&)> showTakLines;
    std::function<void(const QString& title, const QString& text)> alert;
    std::function<void(const QString& title, const QString& text, double lat, double lon)> alertAt;
    std::function<void(const QString& detail)> presence;
    std::function<void(const QString& from, const QString& text)> chatReceived;
    std::function<bool(const QString&)> sendChat;
    std::function<void()> peopleChanged;
};

class TeamPane : public QWidget {
    Q_OBJECT

public:
    static constexpr int kPositionMs = 4000;
    static constexpr std::size_t kRecentChats = 256;
    static constexpr const char* kLayerName = "TAK Contacts";
    static constexpr const char* kObjectLayerName = "TAK Objects";
    static constexpr qint64 kDirectTtlMs = 60LL * 60 * 1000;
    static constexpr qint64 kShareAllMs = 20000;
    static constexpr int kRefreshMs = 60000;
    static constexpr qint64 kQuietMs = 120000;
    static constexpr int kPaceMs = 5;
    static constexpr qsizetype kDirectBatch = 256 * 1024;
    static constexpr qint64 kRadioMinMs = 15000;
    static constexpr qint64 kRadioIdleMs = 120000;
    static constexpr double kRadioMoveM = 25.0;
    static constexpr qint64 kServerSettleMs = 10000;
    static constexpr int kDeleteResendMs[] = {2000, 8000};

    TeamPane(TeamHooks hooks, QWidget* parent = nullptr);
    ~TeamPane() override;

    bool connectTo(const QString& url);
    void disconnectFromServer();
    bool connected() const;
    QString callsign() const;
    QString localUid() const;
    void sendEvent(const std::string& xml) {
        sendTakCot(xml);
        emit cotSent(QByteArray::fromStdString(xml));
    }
    bool sendChat(const QString& text);
    bool sendTak(const QString& text);
    bool shareCot(const std::string& xml);
    bool sendTo(const QString& uid, const std::string& xml);
    bool reachableDirect(const QString& uid) const;
    std::optional<std::pair<std::string, std::string>> packageCot(const nlohmann::json& object) const;
    QString lanAddress() const;
    QString addressFacing(const QString& uid) const;
    void appendLine(const QString& who, const QString& text);
    bool chatAvailable() const;
    bool injectCot(const std::string& xml, const QString& via, bool relay);
    void setPluginLink(const QString& key, const QString& name, bool connected);
    QJsonObject selfInfo() const;
    int peopleCount() const;
    std::vector<TeamPerson> people() const;
    std::optional<std::pair<double, double>> currentPosition() const { return myPosition(); }
    int contactCount() const { return static_cast<int>(contacts_.size()); }
    void setManualPosition(std::optional<std::pair<double, double>> at);
    TakLink* link() const { return link_; }
    TakMesh* mesh() const { return mesh_; }
    MeshRadio* radio() const { return radio_; }
    bool nearbyOn() const;
    void licenseChanged();
    void localChanged();

signals:
    void cotReceived(const QByteArray& xml, const QString& via);
    void cotSent(const QByteArray& xml);
    void ownTraffic(const QJsonObject& traffic);

protected:
    void showEvent(QShowEvent* event) override;

private:
    struct Contact {
        QString uid;
        QString callsign;
        QString what;
        double lat = 0.0;
        double lon = 0.0;
        bool hasPosition = true;
        QString colour;
        qint64 seenMs = 0;
        qint64 staleMs = 0;
        bool viaServer = false;
        bool viaNearby = false;
        QString endpoint;
        QString platform;
        std::optional<double> course;
    };

    struct DirectPeer {
        QString callsign;
        qint64 atMs = 0;
    };

    void sendTakCot(const std::string& xml);
    void shareAll(bool force);
    std::string cotFor(const nlohmann::json& object, bool full, std::int64_t nowMs) const;
    void sendDirectToPeers(const std::string& xml);
    void sendDirectToAll(const std::string& xml);
    void sendTakDelete(const std::string& uid, const std::string& itemId);
    void shareDirect(const QString& endpoint);
    bool onItemBytes(const QByteArray& bytes);
    void echoDelete(const std::string& id);
    void pump();
    void refreshTakObjects();
    void pushPresence();
    std::optional<cot::TakObject> objectFromJson(const nlohmann::json& object) const;

    void onEvent(const cot::Event& event, bool nearby);
    void forget(bool nearby);
    void onMeshBytes(const QByteArray& bytes);
    void onRadioEvent(const meshtastic::Event& event);
    void fromRadio(const std::string& xml, const QString& uid);
    void sendRadioPli(double lat, double lon);
    bool sendRadioChat(const std::string& uid, const std::string& callsign, const std::string& text,
                       const std::string& messageId);
    void refreshRadio();
    bool fromTeamSync(const std::string& uid) const;
    bool firstSight(const std::string& chatUid);
    void applyMesh();
    void refreshMesh();
    bool meshQuiet() const;
    void updateTimers();
    void onStatus(TakLink::Status status);
    QString defaultCallsign() const;
    void connectStream();
    void enrollThenConnect(const QString& host, quint16 port, const QString& pinnedSha256);
    void startStream(TakServer server, bool fromSave = false);
    std::optional<TakServer> savedIdentity(const QString& host, quint16 port) const;
    bool saveIdentity(const TakServer& server);
    std::optional<TakServer> importedIdentity(const QString& host, quint16 port);
    void importConnectionPackage();
    bool trustOnFirstUse(const QString& sha256, const QString& subject, const QString& where);
    void showConnectionRows();
    void broadcast();
    void sweep();
    void refreshContacts();
    void appendChat(const QString& who, const QString& text, bool mine);
    bool isPerson(const Contact& c) const;
    QString viaText(const QString& uid, const Contact& c) const;
    void refreshPosition();
    std::optional<std::pair<double, double>> myPosition() const;

    TeamHooks hooks_;
    TakLink* link_ = nullptr;
    TakMesh* mesh_ = nullptr;
    MeshRadio* radio_ = nullptr;
    bool inRadio_ = false;
    std::set<QString> radioUids_;
    std::map<QString, QString> viaLabels_;
    std::map<QString, QString> pluginLinks_;
    bool pluginLinked() const { return !pluginLinks_.empty(); }
    std::optional<std::pair<double, double>> radioSentAt_;
    qint64 radioSentMs_ = 0;
    QComboBox* radioPort_ = nullptr;
    QLineEdit* radioHost_ = nullptr;
    QPushButton* radioConnect_ = nullptr;
    QLabel* radioStatus_ = nullptr;
    TakMesh::State meshState_ = TakMesh::State::Off;
    qint64 meshOpenedMs_ = 0;
    qint64 meshHeardMs_ = 0;
    bool meshQuietShown_ = false;
    std::deque<std::string> recentChats_;
    QTimer positionTimer_;
    QTimer sweepTimer_;
    std::map<QString, Contact> contacts_;
    std::map<QString, DirectPeer> directPeers_;
    std::map<std::string, cot::TakObject> takObjects_;
    std::map<std::string, std::string> sentObjects_;
    std::map<std::string, std::string> sentIds_;
    std::map<std::string, qint64> echoedAt_;
    std::deque<QByteArray> paced_;
    QTimer paceTimer_;
    QTimer shareTimer_;
    QTimer refreshTimer_;
    std::set<QString> knownContacts_;
    std::set<QString> announced_;
    qint64 serverOpenedMs_ = 0;
    qint64 sharedAtMs_ = 0;
    std::optional<std::pair<double, double>> manual_;
    QCheckBox* meshToggle_ = nullptr;
    QLabel* meshStatus_ = nullptr;
    QComboBox* server_ = nullptr;
    QLineEdit* ownUrl_ = nullptr;
    QComboBox* mode_ = nullptr;
    QLineEdit* user_ = nullptr;
    QLineEdit* password_ = nullptr;
    QCheckBox* enroll_ = nullptr;
    QSpinBox* enrollPort_ = nullptr;
    QLineEdit* certFile_ = nullptr;
    QLineEdit* certPassword_ = nullptr;
    QGridLayout* serverRows_ = nullptr;
    TakEnrollment* enrollment_ = nullptr;
    TakServer pending_;
    // True while the stream uses a certificate saved from an earlier enrollment.
    bool pendingFromSave_ = false;
    // The server whose saved certificate it refused, so the next Connect enrolls again.
    QString staleIdentity_;
    QPushButton* connect_ = nullptr;
    QPushButton* importPackage_ = nullptr;
    // The authorities from an imported package that asks this computer to enroll.
    QStringList packageCaPems_;
    QLabel* status_ = nullptr;
    QLineEdit* callsign_ = nullptr;
    QComboBox* team_ = nullptr;
    QComboBox* role_ = nullptr;
    QLabel* position_ = nullptr;
    QTreeWidget* list_ = nullptr;
    QPlainTextEdit* chat_ = nullptr;
    QLineEdit* message_ = nullptr;
    QPushButton* send_ = nullptr;
};

}  // namespace sa::app
