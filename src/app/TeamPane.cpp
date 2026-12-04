#include "Icons.h"
#include "Product.h"
#include "TeamPane.h"
#include "TacticalMarkers.h"
#include "MapItems.h"

#include <QCheckBox>
#include <QComboBox>
#include <QCoreApplication>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QNetworkInterface>
#include <QPlainTextEdit>
#include <QPushButton>
#include <QRandomGenerator>
#include <QScrollBar>
#include <QSet>
#include <QSettings>
#include <QSpinBox>
#include <QStandardPaths>
#include <QSysInfo>
#include <QTreeWidget>
#include <QVBoxLayout>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <set>

#include "PanelKit.h"
#include "Theme.h"
#include "sa/datapkg/ConnectionPackage.h"
#include "sa/tak/Alerts.h"

namespace sa::app {
namespace {

QWidget* inset(QWidget* w) {
    auto* box = new QWidget;
    auto* line = new QVBoxLayout(box);
    line->setContentsMargins(14, 0, 14, 0);
    line->addWidget(w);
    return box;
}

QString percent(double v) { return QString::number(std::lround(v * 100.0)) + QLatin1Char('%'); }

QString ageText(qint64 ms) {
    const qint64 s = std::max<qint64>(0, ms / 1000);
    if (s < 60) {
        return QStringLiteral("%1 s").arg(s);
    }
    if (s < 3600) {
        return QStringLiteral("%1 min").arg(s / 60);
    }
    return QStringLiteral("%1 h").arg(s / 3600);
}

// Keeps letters, digits, dots and dashes so a server address is a safe file name.
QString safeName(const QString& host, quint16 port) {
    QString name = QStringLiteral("%1-%2").arg(host).arg(port);
    for (QChar& c : name) {
        if (!c.isLetterOrNumber() && c != QLatin1Char('.') && c != QLatin1Char('-')) {
            c = QLatin1Char('_');
        }
    }
    return name;
}

}  // namespace

TeamPane::TeamPane(TeamHooks hooks, QWidget* parent)
    : QWidget(parent), hooks_(std::move(hooks)), link_(new TakLink(this)), mesh_(new TakMesh(this)),
      radio_(new MeshRadio(this)) {
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 14);
    column->setSpacing(0);

    column->addWidget(kit::sectionHeading(QStringLiteral("Nearby ATAK / WinTAK / iTAK")));
    column->addWidget(inset(kit::hint(QStringLiteral(
        "Joins TAK devices on this network automatically, alongside Team Sync and any TAK server. No setup."))));
    column->addSpacing(6);
    meshToggle_ = new QCheckBox(QStringLiteral("Join automatically"));
    meshToggle_->setIcon(icons::icon(QStringLiteral("hub")));
    meshToggle_->setCursor(Qt::PointingHandCursor);
    meshToggle_->setChecked(QSettings().value(QStringLiteral("team/localMesh"), true).toBool());
    column->addWidget(inset(meshToggle_));
    column->addSpacing(4);
    meshStatus_ = kit::hint(QString());
    column->addWidget(inset(meshStatus_));
    connect(meshToggle_, &QCheckBox::toggled, this, [this](bool on) {
        QSettings().setValue(QStringLiteral("team/localMesh"), on);
        applyMesh();
    });

    column->addWidget(kit::sectionHeading(QStringLiteral("TAK Server")));
    column->addWidget(inset(kit::hint(QStringLiteral(
        "Share your position and chat with ATAK, WinTAK and iTAK on a TAK server, and see theirs on the map."))));
    column->addSpacing(8);
    server_ = new QComboBox;
    server_->addItem(QStringLiteral("Custom TAK Server"), QStringLiteral("own"));
    mode_ = new QComboBox;
    mode_->addItem(QStringLiteral("SSL (8089)"), QStringLiteral("ssl"));
    mode_->addItem(QStringLiteral("TCP (8087)"), QStringLiteral("tcp"));
    mode_->addItem(QStringLiteral("WebSocket relay"), QStringLiteral("ws"));
    ownUrl_ = new QLineEdit;
    user_ = new QLineEdit;
    password_ = new QLineEdit;
    password_->setEchoMode(QLineEdit::Password);
    enroll_ = new QCheckBox(QStringLiteral("Enroll for Client Certificates"));
    enroll_->setToolTip(QStringLiteral("Sign in with the user name and password to have the server issue this computer "
                                       "a client certificate, as ATAK and TAKX do."));
    enrollPort_ = new QSpinBox;
    enrollPort_->setRange(1, 65535);
    enrollPort_->setValue(8446);
    certFile_ = new QLineEdit;
    certFile_->setPlaceholderText(QStringLiteral("Client certificate (.p12) from your server"));
    auto* browse = new QPushButton(QStringLiteral("Browse"));
    certPassword_ = new QLineEdit;
    certPassword_->setEchoMode(QLineEdit::Password);
    connect_ = new QPushButton(QStringLiteral("Connect"));
    connect_->setProperty("role", "primary");
    connect_->setCursor(Qt::PointingHandCursor);
    importPackage_ = new QPushButton(QStringLiteral("Import Connection Package"));
    importPackage_->setToolTip(QStringLiteral("Set up the server from the connection package (.zip) your TAK Server, "
                                              "OpenTAKServer or FreeTAKServer administrator gave you."));
    importPackage_->setCursor(Qt::PointingHandCursor);
    status_ = kit::hint(QStringLiteral("Not connected. Connecting shares your position with everyone on the server."));
    auto* serverForm = new QWidget;
    serverRows_ = new QGridLayout(serverForm);
    serverRows_->setContentsMargins(14, 0, 14, 0);
    serverRows_->setHorizontalSpacing(12);
    serverRows_->setVerticalSpacing(8);
    serverRows_->setColumnStretch(1, 1);
    auto* certRow = new QWidget;
    auto* certLayout = new QHBoxLayout(certRow);
    certLayout->setContentsMargins(0, 0, 0, 0);
    certLayout->addWidget(certFile_, 1);
    certLayout->addWidget(browse);
    serverRows_->addWidget(kit::caption(QStringLiteral("Server")), 0, 0);
    serverRows_->addWidget(server_, 0, 1);
    serverRows_->addWidget(kit::caption(QStringLiteral("Connection")), 1, 0);
    serverRows_->addWidget(mode_, 1, 1);
    serverRows_->addWidget(kit::caption(QStringLiteral("Address")), 2, 0);
    serverRows_->addWidget(ownUrl_, 2, 1);
    serverRows_->addWidget(kit::caption(QStringLiteral("User name")), 3, 0);
    serverRows_->addWidget(user_, 3, 1);
    serverRows_->addWidget(kit::caption(QStringLiteral("Password")), 4, 0);
    serverRows_->addWidget(password_, 4, 1);
    serverRows_->addWidget(enroll_, 5, 1);
    serverRows_->addWidget(kit::caption(QStringLiteral("Enrollment port")), 6, 0);
    serverRows_->addWidget(enrollPort_, 6, 1);
    serverRows_->addWidget(kit::caption(QStringLiteral("Certificate")), 7, 0);
    serverRows_->addWidget(certRow, 7, 1);
    serverRows_->addWidget(kit::caption(QStringLiteral("Its password")), 8, 0);
    serverRows_->addWidget(certPassword_, 8, 1);
    serverRows_->addWidget(connect_, 9, 0, 1, 2);
    serverRows_->addWidget(importPackage_, 10, 0, 1, 2);
    serverRows_->addWidget(status_, 11, 0, 1, 2);
    column->addWidget(serverForm);
    QSettings settings;
    server_->setCurrentIndex(0);
    ownUrl_->setText(settings.value(QStringLiteral("team/ownUrl")).toString());
    user_->setText(settings.value(QStringLiteral("team/user")).toString());
    enroll_->setChecked(settings.value(QStringLiteral("team/enroll"), true).toBool());
    enrollPort_->setValue(settings.value(QStringLiteral("team/enrollPort"), 8446).toInt());
    certFile_->setText(settings.value(QStringLiteral("team/certFile")).toString());
    const int savedMode = mode_->findData(settings.value(QStringLiteral("team/mode"),
                                                         ownUrl_->text().startsWith(QStringLiteral("ws")) ? QStringLiteral("ws")
                                                                                                          : QStringLiteral("ssl")));
    mode_->setCurrentIndex(std::max(0, savedMode));
    showConnectionRows();
    connect(mode_, &QComboBox::currentIndexChanged, this, [this] {
        QSettings().setValue(QStringLiteral("team/mode"), mode_->currentData());
        showConnectionRows();
    });
    connect(enroll_, &QCheckBox::toggled, this, [this] { showConnectionRows(); });
    connect(browse, &QPushButton::clicked, this, [this] {
        const QString file = QFileDialog::getOpenFileName(this, QStringLiteral("Client Certificate"), QString(),
                                                          QStringLiteral("PKCS#12 certificates (*.p12 *.pfx)"));
        if (!file.isEmpty()) {
            certFile_->setText(file);
        }
    });
    connect(importPackage_, &QPushButton::clicked, this, &TeamPane::importConnectionPackage);
    connect(server_, &QComboBox::currentIndexChanged, this, [this] {
        showConnectionRows();
        QSettings().setValue(QStringLiteral("team/server"), server_->currentData());
    });
    connect(connect_, &QPushButton::clicked, this, [this] {
        if (link_->status() != TakLink::Status::Closed || enrollment_ != nullptr) {
            if (enrollment_ != nullptr) {
                enrollment_->disconnect(this);
                enrollment_->deleteLater();
                enrollment_ = nullptr;
                connect_->setText(QStringLiteral("Connect"));
            }
            disconnectFromServer();
            return;
        }
        if (mode_->currentData().toString() != QStringLiteral("ws")) {
            connectStream();
            return;
        }
        const QString url = TakLink::normaliseUrl(ownUrl_->text());
        if (url.isEmpty()) {
            status_->setText(QStringLiteral("Enter your TAK server's relay address."));
            return;
        }
        ownUrl_->setText(url);
        QSettings().setValue(QStringLiteral("team/ownUrl"), url);
        connectTo(url);
    });
    connect(link_, &TakLink::untrustedServer, this, [this](const QString& sha256, const QString& subject) {
        // The streaming port showed a certificate the saved authorities do not cover.
        if (pendingFromSave_) {
            staleIdentity_ = safeName(pending_.host, pending_.port);
            return;
        }
        if (trustOnFirstUse(sha256, subject, QStringLiteral("%1:%2").arg(pending_.host).arg(pending_.port))) {
            TakServer again = pending_;
            again.pinnedSha256 = sha256;
            startStream(again);
        }
    });

    column->addWidget(kit::sectionHeading(QStringLiteral("Meshtastic radio")));
    column->addWidget(inset(kit::hint(QStringLiteral(
        "Reach teams over LoRa. Plug a Meshtastic radio in by USB, or enter a Wi-Fi radio's address. ATAK users "
        "with the Meshtastic plugin and other radios on the same channel appear here, and this computer passes "
        "them on to your TAK server and nearby TAK devices."))));
    column->addSpacing(8);
    radioPort_ = new QComboBox;
    radioHost_ = new QLineEdit;
    radioHost_->setPlaceholderText(QStringLiteral("meshtastic.local or 192.168.1.50"));
    radioHost_->setText(settings.value(QStringLiteral("team/radioHost")).toString());
    radioConnect_ = new QPushButton(QStringLiteral("Connect"));
    radioConnect_->setProperty("role", "primary");
    radioConnect_->setCursor(Qt::PointingHandCursor);
    radioStatus_ = kit::hint(QString());
    auto* radioForm = new QWidget;
    auto* radioRows = new QGridLayout(radioForm);
    radioRows->setContentsMargins(14, 0, 14, 0);
    radioRows->setHorizontalSpacing(12);
    radioRows->setVerticalSpacing(8);
    radioRows->setColumnStretch(1, 1);
    radioRows->addWidget(kit::caption(QStringLiteral("Radio")), 0, 0);
    radioRows->addWidget(radioPort_, 0, 1);
    radioRows->addWidget(kit::caption(QStringLiteral("Address")), 1, 0);
    radioRows->addWidget(radioHost_, 1, 1);
    radioRows->addWidget(radioConnect_, 2, 0, 1, 2);
    radioRows->addWidget(radioStatus_, 3, 0, 1, 2);
    column->addWidget(radioForm);
    const auto fillPorts = [this] {
        const QString keep = radioPort_->currentText().isEmpty() ? QSettings().value(QStringLiteral("team/radioPort")).toString()
                                                                  : radioPort_->currentText();
        radioPort_->blockSignals(true);
        radioPort_->clear();
        for (const QString& port : MeshRadio::serialPorts()) {
            radioPort_->addItem(port, QStringLiteral("serial"));
        }
        radioPort_->addItem(QStringLiteral("Wi-Fi radio"), QStringLiteral("tcp"));
        const int at = radioPort_->findText(keep);
        radioPort_->setCurrentIndex(at >= 0 ? at : 0);
        radioPort_->blockSignals(false);
    };
    const auto showHost = [this, radioRows] {
        const bool tcp = radioPort_->currentData().toString() == QStringLiteral("tcp");
        radioHost_->setVisible(tcp);
        radioRows->itemAtPosition(1, 0)->widget()->setVisible(tcp);
    };
    fillPorts();
    showHost();
    connect(radioPort_, &QComboBox::currentIndexChanged, this, [this, showHost] {
        showHost();
        QSettings().setValue(QStringLiteral("team/radioPort"), radioPort_->currentText());
    });
    connect(radioConnect_, &QPushButton::clicked, this, [this, fillPorts, showHost] {
        if (radio_->state() != MeshRadio::State::Off) {
            radio_->close();
            return;
        }
        if (hooks_.requirePro && !hooks_.requirePro()) {
            return;
        }
        if (radioPort_->currentData().toString() == QStringLiteral("tcp")) {
            const QString host = radioHost_->text().trimmed();
            if (host.isEmpty()) {
                radioStatus_->setText(QStringLiteral("Enter the radio's address."));
                return;
            }
            QSettings().setValue(QStringLiteral("team/radioHost"), host);
            radio_->openTcp(host);
        } else {
            fillPorts();
            showHost();
            if (radioPort_->currentData().toString() != QStringLiteral("serial")) {
                radioStatus_->setText(QStringLiteral("No radio is plugged in. Connect it by USB, or choose Wi-Fi radio."));
                return;
            }
            radio_->openSerial(radioPort_->currentText());
        }
    });
    radio_->onEvent = [this](const meshtastic::Event& e) { onRadioEvent(e); };
    connect(radio_, &MeshRadio::stateChanged, this, [this] {
        refreshRadio();
        updateTimers();
        pushPresence();
        if (radio_->ready()) {
            radioSentAt_.reset();
            radioSentMs_ = 0;
            broadcast();
        }
    });
    refreshRadio();

    column->addWidget(kit::sectionHeading(QStringLiteral("You")));
    callsign_ = new QLineEdit;
    callsign_->setText(settings.value(QStringLiteral("team/callsign")).toString());
    const QString accountName = hooks_.accountCallsign ? hooks_.accountCallsign() : QString();
    callsign_->setPlaceholderText(accountName.isEmpty() ? defaultCallsign() : accountName);
    team_ = new QComboBox;
    for (const char* t : {"Cyan", "White", "Yellow", "Orange", "Magenta", "Red", "Maroon", "Purple", "Dark Blue", "Blue",
                          "Teal", "Green", "Dark Green", "Brown"}) {
        team_->addItem(QString::fromLatin1(t));
    }
    team_->setCurrentText(settings.value(QStringLiteral("team/team"), QStringLiteral("Cyan")).toString());
    role_ = new QComboBox;
    for (const char* r : {"Team Member", "Team Lead", "HQ", "Medic", "K9", "RTO"}) {
        role_->addItem(QString::fromLatin1(r));
    }
    role_->setCurrentText(settings.value(QStringLiteral("team/role"), QStringLiteral("Team Member")).toString());
    position_ = kit::value();
    auto* place = new QPushButton(QStringLiteral("Set on Map"));
    place->setCursor(Qt::PointingHandCursor);
    auto* clear = new QPushButton(QStringLiteral("Clear"));
    clear->setCursor(Qt::PointingHandCursor);
    auto* youForm = new QWidget;
    auto* youRows = new QGridLayout(youForm);
    youRows->setContentsMargins(14, 0, 14, 0);
    youRows->setHorizontalSpacing(12);
    youRows->setVerticalSpacing(8);
    youRows->setColumnStretch(1, 1);
    youRows->addWidget(kit::caption(QStringLiteral("Callsign")), 0, 0);
    youRows->addWidget(callsign_, 0, 1, 1, 2);
    youRows->addWidget(kit::caption(QStringLiteral("Team")), 1, 0);
    youRows->addWidget(team_, 1, 1, 1, 2);
    youRows->addWidget(kit::caption(QStringLiteral("Role")), 2, 0);
    youRows->addWidget(role_, 2, 1, 1, 2);
    youRows->addWidget(kit::caption(QStringLiteral("Position")), 3, 0);
    youRows->addWidget(position_, 3, 1, 1, 2);
    auto* placeRow = new QHBoxLayout;
    placeRow->addWidget(place, 1);
    placeRow->addWidget(clear);
    youRows->addLayout(placeRow, 4, 1, 1, 2);
    column->addWidget(youForm);
    connect(callsign_, &QLineEdit::editingFinished, this,
            [this] { QSettings().setValue(QStringLiteral("team/callsign"), callsign_->text().trimmed()); });
    connect(team_, &QComboBox::currentTextChanged, this,
            [](const QString& t) { QSettings().setValue(QStringLiteral("team/team"), t); });
    connect(role_, &QComboBox::currentTextChanged, this,
            [](const QString& r) { QSettings().setValue(QStringLiteral("team/role"), r); });
    connect(place, &QPushButton::clicked, this, [this] {
        if (hooks_.pickPoint) {
            hooks_.pickPoint([this](double lat, double lon) { setManualPosition(std::make_pair(lat, lon)); });
        }
    });
    connect(clear, &QPushButton::clicked, this, [this] { setManualPosition(std::nullopt); });

    column->addWidget(kit::sectionHeading(QStringLiteral("Contacts")));
    list_ = new QTreeWidget;
    list_->setHeaderLabels({QStringLiteral("Callsign"), QStringLiteral("What"), QStringLiteral("Seen")});
    list_->setRootIsDecorated(false);
    list_->setMinimumHeight(120);
    list_->setMaximumHeight(220);
    list_->header()->setStretchLastSection(false);
    list_->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    list_->header()->setSectionResizeMode(1, QHeaderView::ResizeToContents);
    list_->header()->setSectionResizeMode(2, QHeaderView::ResizeToContents);
    column->addWidget(inset(list_));
    connect(list_, &QTreeWidget::itemDoubleClicked, this, [this](QTreeWidgetItem* item) {
        const auto it = contacts_.find(item->data(0, Qt::UserRole).toString());
        if (it != contacts_.end() && it->second.hasPosition && hooks_.goTo) {
            hooks_.goTo(it->second.lat, it->second.lon);
        }
    });

    auto* chatBox = new QWidget(this);
    chatBox->hide();
    auto* chatColumn = new QVBoxLayout(chatBox);
    chat_ = new QPlainTextEdit;
    chat_->setReadOnly(true);
    chat_->setMinimumHeight(120);
    chat_->setMaximumHeight(200);
    chat_->setFont(theme::ui(12));
    chatColumn->addWidget(chat_);
    auto* sendRow = new QWidget;
    auto* sendLine = new QHBoxLayout(sendRow);
    sendLine->setContentsMargins(14, 0, 14, 0);
    sendLine->setSpacing(6);
    message_ = new QLineEdit;
    message_->setPlaceholderText(QStringLiteral("Message the team"));
    send_ = new QPushButton(QStringLiteral("Send"));
    send_->setCursor(Qt::PointingHandCursor);
    sendLine->addWidget(message_, 1);
    sendLine->addWidget(send_);
    chatColumn->addWidget(sendRow);
    column->addStretch(1);
    const auto sendNow = [this] {
        const bool sent = hooks_.sendChat ? hooks_.sendChat(message_->text()) : sendChat(message_->text());
        if (sent) {
            message_->clear();
        }
    };
    connect(send_, &QPushButton::clicked, this, sendNow);
    connect(message_, &QLineEdit::returnPressed, this, sendNow);

    positionTimer_.setInterval(kPositionMs);
    connect(&positionTimer_, &QTimer::timeout, this, &TeamPane::broadcast);
    sweepTimer_.setInterval(kPositionMs);
    connect(&sweepTimer_, &QTimer::timeout, this, &TeamPane::sweep);
    connect(link_, &TakLink::statusChanged, this, &TeamPane::onStatus);
    connect(link_, &TakLink::received, this, [this](const cot::Event& event) { onEvent(event, false); });
    connect(link_, &TakLink::raw, this, [this](const QByteArray& bytes) { emit cotReceived(bytes, QStringLiteral("server")); });
    connect(link_, &TakLink::opened, this, [this] {
        serverOpenedMs_ = QDateTime::currentMSecsSinceEpoch();
        broadcast();
        updateTimers();
    });
    connect(mesh_, &TakMesh::received, this, &TeamPane::onMeshBytes);
    paceTimer_.setInterval(kPaceMs);
    connect(&paceTimer_, &QTimer::timeout, this, &TeamPane::pump);
    shareTimer_.setSingleShot(true);
    connect(&shareTimer_, &QTimer::timeout, this, [this] { shareAll(false); });
    refreshTimer_.setInterval(kRefreshMs);
    connect(&refreshTimer_, &QTimer::timeout, this, [this] {
        if (!mesh_->running()) {
            return;
        }
        for (const auto& [uid, c] : contacts_) {
            if (c.viaNearby && (!c.endpoint.isEmpty() || !c.platform.isEmpty())) {
                shareAll(false);
                return;
            }
        }
    });
    connect(mesh_, &TakMesh::stateChanged, this, &TeamPane::refreshMesh);
    connect(link_, &TakLink::firstAttemptFailed, this, [this](const QString& reason) {
        if (pendingFromSave_ && staleIdentity_ == safeName(pending_.host, pending_.port)) {
            const QString where = QStringLiteral("%1:%2").arg(pending_.host).arg(pending_.port);
            status_->setText(enroll_->isChecked()
                                 ? QStringLiteral("The server at %1 is not the one this computer enrolled with. Enter "
                                                  "your password and press Connect to enroll with it.").arg(where)
                                 : QStringLiteral("The server at %1 is not the one this computer's certificate is for. "
                                                  "Import the server's new connection package.").arg(where));
            return;
        }
        status_->setText(QStringLiteral("TAK server connect failed: %1").arg(reason));
        if (hooks_.notify) {
            hooks_.notify(QStringLiteral("TAK server connect failed: %1").arg(reason));
        }
    });
    onStatus(TakLink::Status::Closed);
    refreshPosition();
    refreshMesh();
    QTimer::singleShot(0, this, &TeamPane::applyMesh);
}

TeamPane::~TeamPane() {
    link_->disconnect(this);
    mesh_->disconnect(this);
    radio_->disconnect(this);
    radio_->onEvent = nullptr;
}

QString TeamPane::localUid() const {
    if (hooks_.selfId) {
        const QString id = hooks_.selfId();
        if (!id.isEmpty()) {
            return QStringLiteral("SA.") + id;
        }
    }
    QSettings s;
    QString id = s.value(QStringLiteral("team/localId")).toString();
    if (id.isEmpty()) {
        static constexpr char kAlphabet[] = "0123456789abcdefghijklmnopqrstuvwxyz";
        id = QStringLiteral("p");
        for (int i = 0; i < 8; ++i) {
            id += QLatin1Char(kAlphabet[QRandomGenerator::global()->bounded(36)]);
        }
        s.setValue(QStringLiteral("team/localId"), id);
    }
    return QStringLiteral("SA.") + id;
}

QString TeamPane::callsign() const {
    const QString typed = callsign_->text().trimmed();
    if (!typed.isEmpty()) {
        return typed;
    }
    const QString account = hooks_.accountCallsign ? hooks_.accountCallsign() : QString();
    return account.isEmpty() ? defaultCallsign() : account;
}

QString TeamPane::defaultCallsign() const {
    // The product name and the end of this computer's id, so two new installs never share a callsign.
    QString tail;
    const QString uid = localUid();
    for (qsizetype i = uid.size() - 1; i >= 0 && tail.size() < 4; --i) {
        if (uid.at(i).isLetterOrNumber()) {
            tail.prepend(uid.at(i).toUpper());
        }
    }
    return QStringLiteral(SA_PRODUCT_SHORT "-") + tail;
}

std::optional<std::pair<double, double>> TeamPane::myPosition() const {
    if (hooks_.receiverFix) {
        if (const auto fix = hooks_.receiverFix()) {
            return fix;
        }
    }
    if (manual_) {
        return manual_;
    }
    return hooks_.systemFix ? hooks_.systemFix() : std::nullopt;
}

void TeamPane::setManualPosition(std::optional<std::pair<double, double>> at) {
    if (hooks_.setManualFix) {
        hooks_.setManualFix(at);
    } else {
        manual_ = at;
    }
    refreshPosition();
    if (connected() || mesh_->running()) {
        broadcast();
    }
}

void TeamPane::refreshPosition() {
    const auto fix = hooks_.receiverFix ? hooks_.receiverFix() : std::nullopt;
    if (fix) {
        position_->setText(QStringLiteral("%1, %2 · receiver").arg(fix->first, 0, 'f', 5).arg(fix->second, 0, 'f', 5));
    } else if (manual_) {
        position_->setText(QStringLiteral("%1, %2 · set on the map").arg(manual_->first, 0, 'f', 5).arg(manual_->second, 0, 'f', 5));
    } else if (const auto system = hooks_.systemFix ? hooks_.systemFix() : std::nullopt) {
        const bool set = hooks_.manualFix && hooks_.manualFix() == system;
        position_->setText(QStringLiteral("%1, %2 · %3")
                               .arg(system->first, 0, 'f', 5)
                               .arg(system->second, 0, 'f', 5)
                               .arg(set ? QStringLiteral("set on the map") : QStringLiteral("this computer's location")));
    } else {
        position_->setText(QStringLiteral("None — connect a receiver, use My Location, or set it on the map"));
    }
}

bool TeamPane::connected() const { return link_->status() == TakLink::Status::Open; }

bool TeamPane::connectTo(const QString& url) {
    if (hooks_.requirePro && !hooks_.requirePro()) {
        return false;
    }
    status_->setText(QStringLiteral("Connecting to the TAK server…"));
    link_->start(QUrl(url));
    sweepTimer_.start();
    if (hooks_.log) {
        hooks_.log(QStringLiteral("TAK: connecting to %1").arg(url));
    }
    return true;
}

void TeamPane::disconnectFromServer() {
    link_->stop();
    updateTimers();
    forget(false);
    refreshContacts();
    status_->setText(QStringLiteral("TAK server disconnected."));
}

void TeamPane::showConnectionRows() {
    const QString mode = mode_->currentData().toString();
    const bool ssl = mode == QStringLiteral("ssl");
    const bool enrolling = ssl && enroll_->isChecked();
    ownUrl_->setPlaceholderText(mode == QStringLiteral("ws") ? QStringLiteral("wss://tak.example.org:8090")
                                                            : QStringLiteral("tak.example.org"));
    const auto show = [this](int row, bool on) {
        for (int c = 0; c < 2; ++c) {
            if (QLayoutItem* item = serverRows_->itemAtPosition(row, c); item != nullptr && item->widget() != nullptr) {
                item->widget()->setVisible(on);
            }
        }
    };
    show(3, ssl);
    show(4, ssl);
    show(5, ssl);
    show(6, enrolling);
    show(7, ssl && !enrolling);
    show(8, ssl && !enrolling);
}

void TeamPane::connectStream() {
    QString address = ownUrl_->text().trimmed();
    for (const QString& scheme : {QStringLiteral("ssl://"), QStringLiteral("tls://"), QStringLiteral("tcp://")}) {
        if (address.startsWith(scheme, Qt::CaseInsensitive)) {
            address = address.mid(scheme.size());
        }
    }
    while (address.endsWith(QLatin1Char('/'))) {
        address.chop(1);
    }
    const bool tls = mode_->currentData().toString() == QStringLiteral("ssl");
    quint16 port = tls ? 8089 : 8087;
    QString host = address;
    const qsizetype colon = address.lastIndexOf(QLatin1Char(':'));
    const bool bracketed = address.startsWith(QLatin1Char('[')) && colon > 0 && address.at(colon - 1) == QLatin1Char(']');
    if (colon > 0 && (bracketed || address.count(QLatin1Char(':')) == 1)) {
        bool ok = false;
        const int typed = address.mid(colon + 1).toInt(&ok);
        if (!ok || typed < 1 || typed > 65535) {
            status_->setText(QStringLiteral("The port after the address must be a number from 1 to 65535."));
            return;
        }
        host = address.left(colon);
        port = static_cast<quint16>(typed);
    }
    host = host.trimmed().toLower();
    if (host.startsWith(QLatin1Char('[')) && host.endsWith(QLatin1Char(']'))) {
        host = host.mid(1, host.size() - 2);
    }
    if (host.isEmpty()) {
        status_->setText(QStringLiteral("Enter your TAK server's address."));
        return;
    }
    if (hooks_.requirePro && !hooks_.requirePro()) {
        return;
    }
    QSettings settings;
    settings.setValue(QStringLiteral("team/ownUrl"), ownUrl_->text().trimmed());
    settings.setValue(QStringLiteral("team/user"), user_->text().trimmed());
    settings.setValue(QStringLiteral("team/enroll"), enroll_->isChecked());
    settings.setValue(QStringLiteral("team/enrollPort"), enrollPort_->value());
    settings.setValue(QStringLiteral("team/certFile"), certFile_->text().trimmed());
    if (!tls) {
        TakServer server;
        server.name = host;
        server.host = host;
        server.port = port;
        server.tls = false;
        startStream(server);
        return;
    }
    if (enroll_->isChecked()) {
        if (auto saved = savedIdentity(host, port); saved && staleIdentity_ != safeName(host, port)) {
            startStream(*saved, true);
            return;
        }
        if (user_->text().trimmed().isEmpty() || password_->text().isEmpty()) {
            status_->setText(QStringLiteral("Enter the user name and password your server gave you."));
            return;
        }
        enrollThenConnect(host, port, QString());
        return;
    }
    if (certFile_->text().trimmed().isEmpty()) {
        if (auto saved = savedIdentity(host, port); saved && staleIdentity_ != safeName(host, port)) {
            startStream(*saved, true);
            return;
        }
    }
    if (auto imported = importedIdentity(host, port)) {
        startStream(*imported);
    }
}

void TeamPane::enrollThenConnect(const QString& host, quint16 port, const QString& pinnedSha256) {
    if (enrollment_ != nullptr) {
        enrollment_->disconnect(this);
        enrollment_->deleteLater();
    }
    enrollment_ = new TakEnrollment(this);
    EnrollmentRequest request;
    request.host = host;
    request.enrollPort = static_cast<quint16>(enrollPort_->value());
    request.streamPort = port;
    request.username = user_->text().trimmed();
    request.password = password_->text();
    request.selfUid = localUid();
    request.clientVersion = QStringLiteral("TAS %1").arg(QCoreApplication::applicationVersion());
    request.pinnedSha256 = pinnedSha256;
    request.trustedCaPems = packageCaPems_;
    auto untrusted = std::make_shared<std::pair<QString, QString>>();
    connect(enrollment_, &TakEnrollment::progress, this, [this](const QString& step) { status_->setText(step + QStringLiteral("…")); });
    connect(enrollment_, &TakEnrollment::untrustedServer, this, [untrusted](const QString& sha, const QString& subject) {
        *untrusted = {sha, subject};
    });
    connect(enrollment_, &TakEnrollment::failed, this, [this, host, port, untrusted](const QString& why) {
        enrollment_->deleteLater();
        enrollment_ = nullptr;
        connect_->setText(QStringLiteral("Connect"));
        if (!untrusted->first.isEmpty()) {
            const QString where = QStringLiteral("%1:%2").arg(host).arg(enrollPort_->value());
            if (trustOnFirstUse(untrusted->first, untrusted->second, where)) {
                enrollThenConnect(host, port, untrusted->first);
                return;
            }
            status_->setText(QStringLiteral("Enrollment canceled; the server's certificate was not trusted."));
            return;
        }
        status_->setText(QStringLiteral("Could not enroll: %1").arg(why));
        if (hooks_.notify) {
            hooks_.notify(QStringLiteral("TAK server enrollment failed: %1").arg(why));
        }
    });
    connect(enrollment_, &TakEnrollment::finished, this, [this](const TakServer& server) {
        enrollment_->deleteLater();
        enrollment_ = nullptr;
        password_->clear();
        staleIdentity_.clear();
        if (!saveIdentity(server)) {
            status_->setText(QStringLiteral("Enrolled, but the certificate could not be saved; it lasts until TAS closes."));
        }
        startStream(server);
    });
    connect_->setText(QStringLiteral("Cancel"));
    enrollment_->start(request);
}

void TeamPane::startStream(TakServer server, bool fromSave) {
    pending_ = server;
    pendingFromSave_ = fromSave;
    status_->setText(QStringLiteral("Connecting to the TAK server…"));
    link_->startStream(server, localUid());
    sweepTimer_.start();
    if (hooks_.log) {
        hooks_.log(QStringLiteral("TAK: connecting to %1:%2 over %3").arg(server.host).arg(server.port)
                       .arg(server.tls ? QStringLiteral("SSL") : QStringLiteral("TCP")));
    }
}

namespace {

QString identityFile(const QString& host, quint16 port) {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/TAK Certificates/")
           + safeName(host, port) + QStringLiteral(".p12");
}

}  // namespace

std::optional<TakServer> TeamPane::savedIdentity(const QString& host, quint16 port) const {
    QFile file(identityFile(host, port));
    const QString password = QSettings().value(QStringLiteral("team/identity/") + safeName(host, port)).toString();
    if (password.isEmpty() || !file.open(QIODevice::ReadOnly)) {
        return std::nullopt;
    }
    const QByteArray der = file.readAll();
    const auto identity = pki::readPkcs12(std::string_view(der.constData(), static_cast<std::size_t>(der.size())),
                                          password.toStdString());
    if (!identity) {
        return std::nullopt;
    }
    // An expired certificate means enrolling again.
    if (const auto info = pki::inspect(identity->certPem); !info || info->notAfterMs <= QDateTime::currentMSecsSinceEpoch()) {
        return std::nullopt;
    }
    TakServer server;
    server.name = host;
    server.host = host;
    server.port = port;
    server.tls = true;
    server.identity = *identity;
    for (const std::string& ca : identity->caPems) {
        server.trustedCaPems << QString::fromStdString(ca);
    }
    return server;
}

bool TeamPane::saveIdentity(const TakServer& server) {
    if (!server.identity) {
        return false;
    }
    const std::string password = pki::randomPassword();
    const auto p12 = pki::makePkcs12(*server.identity, password, "TAS");
    if (!p12) {
        return false;
    }
    const QString path = identityFile(server.host, server.port);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile file(path);
    if (!file.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        return false;
    }
    file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner);
    if (file.write(p12->data(), static_cast<qint64>(p12->size())) != static_cast<qint64>(p12->size())) {
        return false;
    }
    file.close();
    QSettings().setValue(QStringLiteral("team/identity/") + safeName(server.host, server.port),
                         QString::fromStdString(password));
    return true;
}

std::optional<TakServer> TeamPane::importedIdentity(const QString& host, quint16 port) {
    const QString path = certFile_->text().trimmed();
    if (path.isEmpty()) {
        status_->setText(QStringLiteral("Import the connection package your server gave you, choose its client "
                                        "certificate, or turn on enrollment."));
        return std::nullopt;
    }
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        status_->setText(QStringLiteral("Could not open %1.").arg(path));
        return std::nullopt;
    }
    const QByteArray der = file.readAll();
    const auto identity = pki::readPkcs12(std::string_view(der.constData(), static_cast<std::size_t>(der.size())),
                                          certPassword_->text().toStdString());
    if (!identity) {
        status_->setText(QStringLiteral("Could not read that certificate; check its password."));
        return std::nullopt;
    }
    TakServer server;
    server.name = host;
    server.host = host;
    server.port = port;
    server.tls = true;
    server.identity = *identity;
    for (const std::string& ca : identity->caPems) {
        server.trustedCaPems << QString::fromStdString(ca);
    }
    return server;
}

void TeamPane::importConnectionPackage() {
    const QString path = QFileDialog::getOpenFileName(this, QStringLiteral("Connection Package"), QString(),
                                                      QStringLiteral("TAK connection packages (*.zip)"));
    if (path.isEmpty()) {
        return;
    }
    QFile file(path);
    if (file.size() > (16 << 20) || !file.open(QIODevice::ReadOnly)) {
        status_->setText(QStringLiteral("Could not open %1.").arg(QFileInfo(path).fileName()));
        return;
    }
    const QByteArray bytes = file.readAll();
    const auto servers = datapkg::readConnectionPackage(std::string_view(bytes.constData(), static_cast<std::size_t>(bytes.size())));
    const auto usable = std::find_if(servers.begin(), servers.end(), [](const datapkg::ServerConnection& s) {
        return s.protocol == "ssl" || s.protocol == "tcp";
    });
    if (usable == servers.end()) {
        status_->setText(QStringLiteral("%1 has no TAK server connection TAS can use.").arg(QFileInfo(path).fileName()));
        return;
    }
    const datapkg::ServerConnection& s = *usable;
    const bool tls = s.protocol == "ssl";
    const QString host = QString::fromStdString(s.host);
    const QString name = QString::fromStdString(s.description);
    mode_->setCurrentIndex(std::max(0, mode_->findData(tls ? QStringLiteral("ssl") : QStringLiteral("tcp"))));
    ownUrl_->setText(QStringLiteral("%1:%2").arg(host.contains(QLatin1Char(':')) ? QStringLiteral("[%1]").arg(host) : host)
                         .arg(s.port));
    certFile_->clear();
    certPassword_->clear();
    packageCaPems_.clear();
    staleIdentity_.clear();
    QSettings settings;
    settings.setValue(QStringLiteral("team/ownUrl"), ownUrl_->text());
    settings.setValue(QStringLiteral("team/certFile"), QString());
    if (!tls) {
        status_->setText(QStringLiteral("Set up %1. Press Connect.").arg(name));
        return;
    }
    QStringList trust;
    if (!s.trustStore.empty()) {
        for (const std::string& pem : pki::readTrustStore(s.trustStore, s.trustStorePassword)) {
            trust << QString::fromStdString(pem);
        }
        if (trust.isEmpty()) {
            status_->setText(QStringLiteral("Could not read the server's trust store in %1.").arg(QFileInfo(path).fileName()));
            return;
        }
    }
    if (s.clientCert.empty()) {
        // Packages without a certificate have the device enroll for one with its user name and password.
        packageCaPems_ = trust;
        enroll_->setChecked(true);
        status_->setText(QStringLiteral("Set up %1. Enter your user name and password, then press Connect.").arg(name));
        return;
    }
    auto identity = pki::readPkcs12(s.clientCert, s.clientCertPassword);
    if (!identity) {
        status_->setText(QStringLiteral("Could not read the client certificate in %1.").arg(QFileInfo(path).fileName()));
        return;
    }
    for (const QString& pem : std::as_const(trust)) {
        if (std::find(identity->caPems.begin(), identity->caPems.end(), pem.toStdString()) == identity->caPems.end()) {
            identity->caPems.push_back(pem.toStdString());
        }
    }
    TakServer server;
    server.name = name;
    server.host = host;
    server.port = s.port;
    server.tls = true;
    server.identity = std::move(*identity);
    enroll_->setChecked(false);
    settings.setValue(QStringLiteral("team/enroll"), false);
    if (!saveIdentity(server)) {
        status_->setText(QStringLiteral("Set up %1, but its certificate could not be saved.").arg(name));
        return;
    }
    status_->setText(QStringLiteral("Set up %1 with its certificate. Press Connect.").arg(name));
}

bool TeamPane::trustOnFirstUse(const QString& sha256, const QString& subject, const QString& where) {
    QMessageBox box(QMessageBox::Warning, QStringLiteral("Untrusted Server Certificate"),
                    QStringLiteral("The certificate on %1 is not signed by an authority TAS trusts. Compare its "
                                   "fingerprint with the one your server administrator gives you, and only continue "
                                   "if they match.").arg(where),
                    QMessageBox::Cancel, this);
    box.setTextFormat(Qt::PlainText);
    box.setInformativeText(QStringLiteral("Issued to: %1\nSHA-256: %2").arg(subject, sha256));
    QPushButton* trust = box.addButton(QStringLiteral("Trust and Continue"), QMessageBox::AcceptRole);
    box.setDefaultButton(QMessageBox::Cancel);
    box.exec();
    return box.clickedButton() == trust;
}

void TeamPane::onStatus(TakLink::Status status) {
    const bool closed = status == TakLink::Status::Closed;
    connect_->setText(closed ? QStringLiteral("Connect") : QStringLiteral("Disconnect"));
    connect_->setProperty("role", closed ? "primary" : "");
    connect_->style()->unpolish(connect_);
    connect_->style()->polish(connect_);
    server_->setEnabled(closed);
    ownUrl_->setEnabled(closed);
    for (QWidget* w : std::initializer_list<QWidget*>{mode_, user_, password_, enroll_, enrollPort_, certFile_, certPassword_,
                                                      importPackage_}) {
        w->setEnabled(closed);
    }
    send_->setEnabled(status == TakLink::Status::Open || mesh_->running());
    updateTimers();
    if (status == TakLink::Status::Open) {
        const QString where = server_->currentData().toString() == QStringLiteral("own")
                                  ? QStringLiteral("Connected to your TAK server at %1").arg(link_->url().toString())
                                  : QStringLiteral("Connected to the TAK server");
        status_->setText(where + QStringLiteral(" — sharing position and chat."));
        if (hooks_.log) {
            hooks_.log(QStringLiteral("TAK: %1").arg(where));
        }
    } else if (status == TakLink::Status::Reconnecting) {
        status_->setText(QStringLiteral("Connection lost — reconnecting…"));
    }
    pushPresence();
}

void TeamPane::broadcast() {
    refreshPosition();
    const bool server = connected();
    const bool nearby = mesh_->running();
    if (!server && !nearby && !radio_->ready() && !pluginLinked()) {
        return;
    }
    const auto at = myPosition();
    if (!at) {
        return;
    }
    if (pluginLinked()) {
        QJsonObject own = selfInfo();
        own.insert(QStringLiteral("kind"), QStringLiteral("pli"));
        emit ownTraffic(own);
    }
    if (radio_->ready()) {
        sendRadioPli(at->first, at->second);
    }
    cot::Pli pli;
    pli.uid = localUid().toStdString();
    pli.callsign = callsign().toStdString();
    pli.lat = at->first;
    pli.lon = at->second;
    pli.role = role_->currentText().toStdString();
    pli.team = team_->currentText().toStdString();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    pli.takv = cot::Takv{"Desktop", SA_PRODUCT_SHORT, QSysInfo::prettyProductName().toStdString(),
                         QCoreApplication::applicationVersion().toStdString()};
    std::string sent;
    if (server) {
        // TAK Server needs a contact with a streaming endpoint.
        pli.endpoint = "*:-1:stcp";
        sent = cot::buildPliCot(pli, now);
        link_->send(QString::fromStdString(sent));
    }
    if (nearby) {
        pli.staleSeconds = 120.0;
        pli.endpoint = mesh_->endpoint().toStdString();
        sent = cot::buildPliCot(pli, now);
        mesh_->sendSa(QByteArray::fromStdString(sent));
    }
    if (!sent.empty()) {
        emit cotSent(QByteArray::fromStdString(sent));
    }
}

bool TeamPane::sendChat(const QString& text) {
    if (!sendTak(text)) {
        return false;
    }
    appendChat(callsign().isEmpty() ? QStringLiteral("You") : callsign(), text.trimmed(), true);
    return true;
}

void TeamPane::appendLine(const QString& who, const QString& text) { appendChat(who, text, false); }

bool TeamPane::chatAvailable() const { return connected() || mesh_->running() || radio_->ready() || pluginLinked(); }

bool TeamPane::injectCot(const std::string& xml, const QString& via, bool relay) {
    if (xml.empty()) {
        return false;
    }
    emit cotReceived(QByteArray::fromStdString(xml), via);
    const auto event = cot::decodeFrame(xml, QDateTime::currentMSecsSinceEpoch());
    if (!event) {
        return false;
    }
    if (const auto* d = std::get_if<cot::Detection>(&*event)) {
        viaLabels_[QString::fromStdString(d->uid)] = via;
    }
    inRadio_ = true;
    onEvent(*event, true);
    inRadio_ = false;
    if (relay) {
        sendTakCot(xml);
    }
    return true;
}

void TeamPane::setPluginLink(const QString& key, const QString& name, bool connected) {
    const bool was = pluginLinked();
    if (connected) {
        pluginLinks_[key] = name;
    } else {
        pluginLinks_.erase(key);
    }
    if (was != pluginLinked()) {
        send_->setEnabled(chatAvailable());
        updateTimers();
        if (connected) {
            broadcast();
        }
    }
    pushPresence();
}

QJsonObject TeamPane::selfInfo() const {
    QJsonObject o;
    o.insert(QStringLiteral("uid"), localUid());
    o.insert(QStringLiteral("callsign"), callsign());
    o.insert(QStringLiteral("team"), team_->currentText());
    o.insert(QStringLiteral("role"), role_->currentText());
    if (const auto at = myPosition()) {
        o.insert(QStringLiteral("lat"), at->first);
        o.insert(QStringLiteral("lon"), at->second);
    }
    return o;
}

bool TeamPane::isPerson(const Contact& c) const {
    return !c.endpoint.isEmpty() || !c.platform.isEmpty() || c.what == QStringLiteral("Team member");
}

QString TeamPane::viaText(const QString& uid, const Contact& c) const {
    QString via = viaLabels_.count(uid) ? viaLabels_.at(uid)
                  : radioUids_.count(uid) ? QStringLiteral("LoRa radio")
                  : c.viaNearby         ? QStringLiteral("Nearby TAK")
                                        : QStringLiteral("TAK server");
    if (!c.platform.isEmpty()) {
        via += QStringLiteral(" \u00B7 ") + c.platform;
    }
    return via;
}

int TeamPane::peopleCount() const {
    int count = 0;
    for (const auto& [uid, c] : contacts_) {
        if (isPerson(c)) {
            ++count;
        }
    }
    return count;
}

std::vector<TeamPerson> TeamPane::people() const {
    std::vector<TeamPerson> out;
    for (const auto& [uid, c] : contacts_) {
        if (isPerson(c)) {
            out.push_back(TeamPerson{uid, c.callsign, viaText(uid, c), c.seenMs, c.lat, c.lon, c.hasPosition});
        }
    }
    return out;
}

bool TeamPane::sendTak(const QString& text) {
    const QString t = text.trimmed();
    const bool server = connected();
    const bool nearby = mesh_->running();
    if (t.isEmpty() || (!server && !nearby && !radio_->ready() && !pluginLinked())) {
        return false;
    }
    cot::GeoChat chat;
    chat.senderUid = localUid().toStdString();
    chat.callsign = callsign().toStdString();
    chat.text = t.toStdString();
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const std::string messageId = cot::randomMessageId();
    const std::string xml = cot::buildGeoChatCot(chat, now, messageId);
    emit cotSent(QByteArray::fromStdString(xml));
    firstSight("GeoChat." + chat.senderUid + "." + chat.room + "." + messageId);
    bool sent = sendRadioChat(chat.senderUid, chat.callsign, chat.text, messageId);
    if (pluginLinked()) {
        QJsonObject own = selfInfo();
        own.insert(QStringLiteral("kind"), QStringLiteral("chat"));
        own.insert(QStringLiteral("text"), QString::fromStdString(chat.text));
        own.insert(QStringLiteral("room"), QString::fromStdString(chat.room));
        own.insert(QStringLiteral("messageId"), QString::fromStdString(messageId));
        emit ownTraffic(own);
        sent = true;
    }
    if (server) {
        sent = link_->send(QString::fromStdString(xml)) || sent;
    }
    if (nearby) {
        std::set<QString> reached;
        for (const auto& [uid, peer] : directPeers_) {
            const auto it = contacts_.find(uid);
            if (now - peer.atMs > kDirectTtlMs || it == contacts_.end() || it->second.endpoint.isEmpty()) {
                continue;
            }
            cot::GeoChat direct = chat;
            direct.toUid = uid.toStdString();
            direct.toCallsign = it->second.callsign.toStdString();
            if (mesh_->sendDirect(it->second.endpoint,
                                  QByteArray::fromStdString(cot::buildGeoChatCot(direct, now, cot::randomMessageId())))) {
                reached.insert(uid);
                sent = true;
            }
        }
        bool others = reached.empty();
        for (const auto& [uid, c] : contacts_) {
            if (c.viaNearby && !reached.count(uid) && (!c.endpoint.isEmpty() || !c.platform.isEmpty())) {
                others = true;
            }
        }
        if (others) {
            sent = mesh_->sendChat(QByteArray::fromStdString(xml)) || sent;
        }
    }
    return sent;
}

bool TeamPane::nearbyOn() const { return mesh_->running(); }

void TeamPane::showEvent(QShowEvent* event) {
    QWidget::showEvent(event);
    refreshPosition();
}

void TeamPane::licenseChanged() { applyMesh(); }

std::optional<cot::TakObject> TeamPane::objectFromJson(const nlohmann::json& object) const {
    if (!object.is_object() || !object.contains("id")) {
        return std::nullopt;
    }
    const std::string id = object.value("id", std::string());
    if (id.rfind("tak:", 0) == 0) {
        return std::nullopt;
    }
    cot::TakObject o;
    std::string safe;
    for (const char c : id) {
        safe += std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '-' || c == '_' ? c : '-';
    }
    o.uid = localUid().toStdString() + ".obj." + safe;
    o.name = object.value("name", std::string());
    o.remarks = object.value("desc", std::string());
    o.colorHex = object.value("color", std::string());
    const std::string type = object.value("type", std::string());
    const auto point = [](const nlohmann::json& p) {
        return std::make_pair(p.value("lat", 0.0), p.value("lng", 0.0));
    };
    if (object.contains("latlngs") && object["latlngs"].is_array()) {
        for (const auto& p : object["latlngs"]) {
            o.points.push_back(point(p));
        }
        o.shape = type == "polygon" ? cot::TakShape::Polygon : cot::TakShape::Line;
        if (o.points.size() < 2) {
            return std::nullopt;
        }
    } else if (object.contains("latlng") && object["latlng"].is_object()) {
        o.points.push_back(point(object["latlng"]));
        o.shape = cot::TakShape::Point;
        if (const auto tacticalType = tactical::cotTypeOf(QString::fromStdString(object.value("pinIcon", std::string())))) {
            o.cotType = tacticalType->toStdString();
        }
    } else {
        return std::nullopt;
    }
    return o;
}

bool TeamPane::shareCot(const std::string& xml) {
    if (xml.empty() || (!mesh_->running() && !connected())) {
        return false;
    }
    sendTakCot(xml);
    emit cotSent(QByteArray::fromStdString(xml));
    return true;
}

bool TeamPane::reachableDirect(const QString& uid) const {
    const auto it = contacts_.find(uid);
    return mesh_->running() && it != contacts_.end() && it->second.viaNearby && !it->second.endpoint.isEmpty();
}

bool TeamPane::sendTo(const QString& uid, const std::string& xml) {
    if (xml.empty()) {
        return false;
    }
    if (reachableDirect(uid) && mesh_->sendDirect(contacts_.at(uid).endpoint, QByteArray::fromStdString(xml))) {
        return true;
    }
    if (connected()) {
        return link_->send(QString::fromStdString(xml));
    }
    return false;
}

QString TeamPane::lanAddress() const {
    if (const QString at = mesh_->address(); !at.isEmpty()) {
        return at;
    }
    for (const QNetworkInterface& face : QNetworkInterface::allInterfaces()) {
        const auto flags = face.flags();
        if (!flags.testFlag(QNetworkInterface::IsUp) || !flags.testFlag(QNetworkInterface::IsRunning) ||
            flags.testFlag(QNetworkInterface::IsLoopBack)) {
            continue;
        }
        for (const QNetworkAddressEntry& entry : face.addressEntries()) {
            if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol && !entry.ip().isLinkLocal()) {
                return entry.ip().toString();
            }
        }
    }
    return QStringLiteral("127.0.0.1");
}

QString TeamPane::addressFacing(const QString& uid) const {
    const auto it = contacts_.find(uid);
    if (it == contacts_.end() || it->second.endpoint.isEmpty()) {
        return lanAddress();
    }
    const QHostAddress peer(it->second.endpoint.section(QLatin1Char(':'), 0, 0));
    if (peer.isNull()) {
        return lanAddress();
    }
    for (const QNetworkInterface& face : QNetworkInterface::allInterfaces()) {
        if (!face.flags().testFlag(QNetworkInterface::IsUp)) {
            continue;
        }
        for (const QNetworkAddressEntry& entry : face.addressEntries()) {
            if (entry.ip().protocol() == QAbstractSocket::IPv4Protocol && peer.isInSubnet(entry.ip(), entry.prefixLength())) {
                return entry.ip().toString();
            }
        }
    }
    return lanAddress();
}

std::optional<std::pair<std::string, std::string>> TeamPane::packageCot(const nlohmann::json& object) const {
    const std::string id = object.value("id", std::string());
    if (id.rfind("tak:", 0) != 0) {
        const auto o = objectFromJson(object);
        if (!o) {
            return std::nullopt;
        }
        return std::make_pair(o->uid, cotFor(object, true, QDateTime::currentMSecsSinceEpoch()));
    }
    nlohmann::json copy = object;
    copy["id"] = "imported";
    auto o = objectFromJson(copy);
    if (!o) {
        return std::nullopt;
    }
    o->uid = object.value("takUid", id.substr(4));
    if (object.contains("cotType") && object["cotType"].is_string()) {
        o->cotType = object["cotType"].get<std::string>();
    }
    const std::string author = object.value("takAuthor", std::string());
    return std::make_pair(o->uid, cot::buildTakObjectCot(*o, author.empty() ? localUid().toStdString() : author,
                                                        object.value("takCallsign", callsign().toStdString()),
                                                        QDateTime::currentMSecsSinceEpoch()));
}

void TeamPane::sendTakCot(const std::string& xml) {
    if (xml.empty()) {
        return;
    }
    if (mesh_->running()) {
        mesh_->sendSa(QByteArray::fromStdString(xml));
    }
    if (connected()) {
        link_->send(QString::fromStdString(xml));
    }
}

std::string TeamPane::cotFor(const nlohmann::json& object, bool full, std::int64_t nowMs) const {
    auto o = objectFromJson(object);
    if (!o) {
        return {};
    }
    const std::string self = localUid().toStdString();
    const std::string name = callsign().toStdString();
    const std::string id = object.value("id", std::string());
    const std::string fence = hooks_.extraDetail ? hooks_.extraDetail(id) : std::string();
    if (id.rfind("zt:", 0) == 0 || id.rfind("tak:", 0) == 0) {
        o->extra = fence;
        return cot::buildTakObjectCot(*o, self, name, nowMs);
    }
    o->extra = fence + mapitems::detail(object);
    std::string xml = cot::buildTakObjectCot(*o, self, name, nowMs);
    if (full || xml.size() <= mapitems::kMulticastMax) {
        return xml;
    }
    o->extra = fence + mapitems::refDetail(id);
    return cot::buildTakObjectCot(*o, self, name, nowMs);
}

void TeamPane::sendDirectToPeers(const std::string& xml) {
    if (xml.empty() || !mesh_->running()) {
        return;
    }
    for (const auto& [uid, c] : contacts_) {
        const bool peer = uid.startsWith(QStringLiteral("SA.")) || c.platform.startsWith(QStringLiteral(SA_PRODUCT_SHORT), Qt::CaseInsensitive);
        if (!peer || c.endpoint.isEmpty() || fromTeamSync(uid.toStdString())) {
            continue;
        }
        mesh_->sendDirect(c.endpoint, QByteArray::fromStdString(xml));
    }
}

void TeamPane::sendDirectToAll(const std::string& xml) {
    if (xml.empty() || !mesh_->running()) {
        return;
    }
    QSet<QString> reached;
    for (const auto& [uid, c] : contacts_) {
        if (!c.viaNearby || c.endpoint.isEmpty() || fromTeamSync(uid.toStdString()) || reached.contains(c.endpoint)) {
            continue;
        }
        reached.insert(c.endpoint);
        mesh_->sendDirect(c.endpoint, QByteArray::fromStdString(xml));
    }
}

void TeamPane::sendTakDelete(const std::string& uid, const std::string& itemId) {
    const std::string xml = cot::buildTakDeleteCot(uid, QDateTime::currentMSecsSinceEpoch(), itemId);
    sendTakCot(xml);
    sendDirectToAll(xml);
    for (const int ms : kDeleteResendMs) {
        QTimer::singleShot(ms, this, [this, uid, itemId] {
            if (!mesh_->running() || sentObjects_.count(uid) != 0) {
                return;
            }
            mesh_->sendSa(QByteArray::fromStdString(cot::buildTakDeleteCot(uid, QDateTime::currentMSecsSinceEpoch(), itemId)));
        });
    }
}

void TeamPane::shareDirect(const QString& endpoint) {
    if (!hooks_.localObjects || !mesh_->running() || endpoint.isEmpty()) {
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    QByteArray batch;
    for (const nlohmann::json& object : hooks_.localObjects()) {
        const std::string xml = cotFor(object, true, now);
        if (xml.empty()) {
            continue;
        }
        if (!batch.isEmpty() && batch.size() + static_cast<qsizetype>(xml.size()) > kDirectBatch) {
            mesh_->sendDirect(endpoint, batch);
            batch.clear();
        }
        batch.append(QByteArray::fromStdString(xml));
    }
    if (!batch.isEmpty()) {
        mesh_->sendDirect(endpoint, batch);
    }
}

void TeamPane::pump() {
    for (int i = 0; i < 8 && !paced_.empty(); ++i) {
        if (mesh_->running()) {
            mesh_->sendSa(paced_.front());
        }
        paced_.pop_front();
    }
    if (paced_.empty()) {
        paceTimer_.stop();
    }
}

bool TeamPane::onItemBytes(const QByteArray& bytes) {
    const auto payload = mapitems::parse(bytes);
    if (!payload) {
        return false;
    }
    const std::string sender = mapitems::senderPeer(bytes);
    if (!sender.empty() && ("SA." + sender == localUid().toStdString() || fromTeamSync("SA." + sender))) {
        return true;
    }
    if (payload->kind == mapitems::Payload::Kind::Delete) {
        if (hooks_.removeItem && hooks_.removeItem(payload->id)) {
            echoDelete(payload->id);
        }
    } else if (payload->kind == mapitems::Payload::Kind::Data &&
               mapitems::blocks(payload->id, payload->data.contains("updatedAt") && payload->data["updatedAt"].is_number()
                                                 ? static_cast<std::int64_t>(payload->data["updatedAt"].get<double>())
                                                 : 0)) {
        echoDelete(payload->id);
    } else if (payload->kind == mapitems::Payload::Kind::Data && hooks_.applyItem) {
        if (hooks_.applyItem(payload->data) && hooks_.alert && announced_.insert(QStringLiteral("item:") + QString::fromStdString(payload->id)).second) {
            hooks_.alert(QStringLiteral("New item on the map"), QString::fromStdString(payload->data.value("name", std::string("Untitled"))));
        }
    }
    return true;
}

void TeamPane::echoDelete(const std::string& id) {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    auto& last = echoedAt_[id];
    if (now - last < 30000) {
        return;
    }
    last = now;
    const std::string uid = localUid().toStdString() + ".obj." + mapitems::cotSafe(id);
    QTimer::singleShot(0, this, [this, uid, id] { sendTakDelete(uid, id); });
}

void TeamPane::localChanged() {
    if (!hooks_.localObjects || (!mesh_->running() && !connected())) {
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    std::map<std::string, std::string> current;
    std::map<std::string, std::string> ids;
    for (const nlohmann::json& object : hooks_.localObjects()) {
        const auto o = objectFromJson(object);
        if (!o) {
            continue;
        }
        const std::string signature = object.dump();
        current[o->uid] = signature;
        ids[o->uid] = object.value("id", std::string());
        const auto known = sentObjects_.find(o->uid);
        if (known == sentObjects_.end() || known->second != signature) {
            sendTakCot(cotFor(object, false, now));
            sendDirectToPeers(cotFor(object, true, now));
        }
    }
    std::vector<std::pair<std::string, std::string>> gone;
    for (const auto& [uid, signature] : sentObjects_) {
        if (!current.count(uid)) {
            const auto id = sentIds_.find(uid);
            gone.emplace_back(uid, id != sentIds_.end() && id->second.rfind("zt:", 0) != 0 ? id->second : std::string());
        }
    }
    sentObjects_ = std::move(current);
    sentIds_ = std::move(ids);
    for (const auto& [uid, itemId] : gone) {
        sendTakDelete(uid, itemId);
    }
}

void TeamPane::shareAll(bool force) {
    if (!hooks_.localObjects || !mesh_->running()) {
        return;
    }
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (!force && now - sharedAtMs_ < kShareAllMs) {
        if (!shareTimer_.isActive()) {
            shareTimer_.start(static_cast<int>(kShareAllMs - (now - sharedAtMs_)) + 50);
        }
        return;
    }
    sharedAtMs_ = now;
    sentObjects_.clear();
    sentIds_.clear();
    for (const nlohmann::json& object : hooks_.localObjects()) {
        if (const auto o = objectFromJson(object)) {
            sentObjects_[o->uid] = object.dump();
            sentIds_[o->uid] = object.value("id", std::string());
            const std::string xml = cotFor(object, false, now);
            if (!xml.empty()) {
                paced_.push_back(QByteArray::fromStdString(xml));
            }
        }
    }
    if (!paced_.empty() && !paceTimer_.isActive()) {
        paceTimer_.start();
    }
}

void TeamPane::pushPresence() {
    if (!hooks_.presence) {
        return;
    }
    QStringList parts;
    if (mesh_->running()) {
        parts << QStringLiteral("Nearby TAK on");
    }
    if (connected()) {
        parts << QStringLiteral("TAK server");
    }
    if (radio_->ready()) {
        parts << QStringLiteral("Meshtastic radio");
    }
    for (const auto& [key, name] : pluginLinks_) {
        if (!parts.contains(name)) {
            parts << name;
        }
    }
    int tak = 0;
    for (const auto& [uid, c] : contacts_) {
        if (!c.endpoint.isEmpty() || !c.platform.isEmpty() || c.what == QStringLiteral("Team member")) {
            ++tak;
        }
    }
    if (tak > 0) {
        parts << QStringLiteral("%1 TAK %2").arg(tak).arg(tak == 1 ? QStringLiteral("contact") : QStringLiteral("contacts"));
    }
    hooks_.presence(parts.join(QStringLiteral(" · ")));
    if (hooks_.peopleChanged) {
        hooks_.peopleChanged();
    }
}

void TeamPane::refreshTakObjects() {
    std::vector<LivePoint> points;
    std::vector<LiveLine> lines;
    constexpr double kPi = 3.14159265358979323846;
    std::set<std::string> mine;
    if (hooks_.localObjects) {
        for (const nlohmann::json& object : hooks_.localObjects()) {
            if (object.contains("id") && object["id"].is_string()) {
                mine.insert(mapitems::cotSafe(object["id"].get<std::string>()));
            }
        }
    }
    for (const auto& [uid, o] : takObjects_) {
        if (const std::string key = mapitems::copyKey(uid); !key.empty() && mine.count(key)) {
            continue;
        }
        if (mine.count("tak-" + mapitems::cotSafe(uid)) != 0) {
            continue;
        }
        const QString name = QString::fromStdString(o.name.empty() ? uid : o.name);
        if (o.shape == cot::TakShape::Point && !o.points.empty()) {
            const QString type = QString::fromStdString(o.cotType);
            points.push_back(LivePoint{o.points.front().first, o.points.front().second, name,
                                       QString::fromStdString(o.remarks), QString::fromStdString(o.colorHex),
                                       tactical::affiliationOf(type) ? QStringLiteral("cot_") + type : QString()});
            continue;
        }
        LiveLine line;
        line.name = name;
        std::vector<std::pair<double, double>> part;
        if (o.shape == cot::TakShape::Circle && !o.points.empty()) {
            const auto [lat, lon] = o.points.front();
            for (int i = 0; i <= 48; ++i) {
                const double a = 2.0 * kPi * i / 48.0;
                const double dLat = o.radius / 111320.0 * std::cos(a);
                const double dLon = o.radius / (111320.0 * std::max(0.01, std::cos(lat * kPi / 180.0))) * std::sin(a);
                part.emplace_back(lon + dLon, lat + dLat);
            }
        } else {
            for (const auto& [lat, lon] : o.points) {
                part.emplace_back(lon, lat);
            }
            if (o.shape == cot::TakShape::Polygon && !part.empty()) {
                part.push_back(part.front());
            }
        }
        line.parts.push_back(std::move(part));
        lines.push_back(std::move(line));
    }
    if (hooks_.showTakPoints) {
        hooks_.showTakPoints(points);
    }
    if (hooks_.showTakLines) {
        hooks_.showTakLines(lines);
    }
}

void TeamPane::applyMesh() {
    const bool wanted = meshToggle_->isChecked();
    if (wanted && !mesh_->running()) {
        mesh_->start();
        broadcast();
        QTimer::singleShot(3000, this, [this] { shareAll(true); });
        refreshTimer_.start();
    } else if (!wanted && mesh_->running()) {
        mesh_->stop();
        refreshTimer_.stop();
        shareTimer_.stop();
        paceTimer_.stop();
        paced_.clear();
        forget(true);
        directPeers_.clear();
        knownContacts_.clear();
        refreshContacts();
    }
    refreshMesh();
    updateTimers();
}

void TeamPane::refreshMesh() {
    const TakMesh::State state = mesh_->state();
    if (state == TakMesh::State::Open && meshState_ != TakMesh::State::Open) {
        meshOpenedMs_ = QDateTime::currentMSecsSinceEpoch();
    }
    QString text;
    if (!meshToggle_->isChecked()) {
        text = QStringLiteral("Off.");
    } else if (state == TakMesh::State::Open) {
        text = mesh_->directPort() != 0
                   ? QStringLiteral("On — joined at %1. Direct messages on TCP %2.").arg(mesh_->address()).arg(mesh_->directPort())
                   : QStringLiteral("On — joined at %1.").arg(mesh_->address());
        if (meshQuiet()) {
            text += QStringLiteral(" No nearby TAK devices heard yet. If there are some on this network, a firewall on this "
                                   "computer may be blocking UDP 6969.");
        }
    } else if (state == TakMesh::State::SendOnly) {
        text = QStringLiteral("On — sending only while another TAK app on this computer is listening.");
    } else if (state == TakMesh::State::Yielding) {
        text = QStringLiteral("Making room for WinTAK on this computer…");
    } else if (state == TakMesh::State::NoNetwork) {
        text = QStringLiteral("On — waiting for a network.");
    } else {
        text = QStringLiteral("Starting…");
    }
    meshStatus_->setText(text);
    meshQuietShown_ = meshQuiet();
    pushPresence();
    send_->setEnabled(connected() || mesh_->running());
    if (state != meshState_) {
        meshState_ = state;
        if (hooks_.log) {
            hooks_.log(QStringLiteral("TAK nearby: %1").arg(text));
        }
    }
}

bool TeamPane::meshQuiet() const {
    return mesh_->state() == TakMesh::State::Open && meshHeardMs_ == 0 && meshOpenedMs_ > 0 &&
           QDateTime::currentMSecsSinceEpoch() - meshOpenedMs_ > kQuietMs;
}

void TeamPane::updateTimers() {
    if (link_->status() != TakLink::Status::Closed || mesh_->running() || radio_->ready() || pluginLinked()) {
        if (!positionTimer_.isActive()) {
            positionTimer_.start();
        }
        if (!sweepTimer_.isActive()) {
            sweepTimer_.start();
        }
        return;
    }
    positionTimer_.stop();
    sweepTimer_.stop();
}

bool TeamPane::fromTeamSync(const std::string& uid) const {
    if (!hooks_.teamPeerIds) {
        return false;
    }
    for (const QString& peer : hooks_.teamPeerIds()) {
        const std::string known = "SA." + peer.toStdString();
        if (uid == known || uid.rfind("GeoChat." + known + ".", 0) == 0) {
            return true;
        }
    }
    return false;
}

bool TeamPane::firstSight(const std::string& chatUid) {
    if (chatUid.empty()) {
        return true;
    }
    if (std::find(recentChats_.begin(), recentChats_.end(), chatUid) != recentChats_.end()) {
        return false;
    }
    recentChats_.push_back(chatUid);
    if (recentChats_.size() > kRecentChats) {
        recentChats_.pop_front();
    }
    return true;
}

void TeamPane::onMeshBytes(const QByteArray& bytes) {
    const std::string_view view(bytes.constData(), static_cast<std::size_t>(bytes.size()));
    const std::string self = localUid().toStdString();
    if (cot::isOwnEcho(view, self)) {
        return;
    }
    meshHeardMs_ = QDateTime::currentMSecsSinceEpoch();
    if (meshQuietShown_) {
        refreshMesh();
    }
    if (bytes.contains("<__item") && onItemBytes(bytes)) {
        return;
    }
    emit cotReceived(bytes, QStringLiteral("nearby"));
    const auto event = cot::decodeFrame(view, QDateTime::currentMSecsSinceEpoch());
    if (!event) {
        return;
    }
    if (const auto* d = std::get_if<cot::Detection>(&*event)) {
        if (d->uid == self || fromTeamSync(d->uid)) {
            return;
        }
    }
    if (const auto* c = std::get_if<cot::Chat>(&*event)) {
        if (c->uid.rfind("GeoChat." + self + ".", 0) == 0 || fromTeamSync(c->uid)) {
            return;
        }
        if (c->chatId == self && !c->senderUid.empty() && c->senderUid != self) {
            directPeers_[QString::fromStdString(c->senderUid)] =
                DirectPeer{QString::fromStdString(c->from), QDateTime::currentMSecsSinceEpoch()};
        }
    }
    if (const auto* del = std::get_if<cot::Delete>(&*event)) {
        if (del->uid.rfind(self + ".obj.", 0) == 0 || fromTeamSync(del->uid.substr(0, del->uid.find(".obj.")))) {
            return;
        }
    }
    onEvent(*event, true);
}

void TeamPane::forget(bool nearby) {
    for (auto it = contacts_.begin(); it != contacts_.end();) {
        Contact& c = it->second;
        if (nearby) {
            c.viaNearby = false;
        } else {
            c.viaServer = false;
        }
        if (!c.viaServer && !c.viaNearby) {
            it = contacts_.erase(it);
        } else {
            ++it;
        }
    }
}

void TeamPane::appendChat(const QString& who, const QString& text, bool mine) {
    const QString time = QDateTime::currentDateTime().toString(QStringLiteral("HH:mm"));
    chat_->appendPlainText(QStringLiteral("%1  %2: %3").arg(time, mine ? who + QStringLiteral(" (you)") : who, text));
    chat_->verticalScrollBar()->setValue(chat_->verticalScrollBar()->maximum());
}

void TeamPane::onEvent(const cot::Event& event, bool nearby) {
    if (const auto* del = std::get_if<cot::Delete>(&event)) {
        if (takObjects_.erase(del->uid) > 0) {
            refreshTakObjects();
        }
        if (contacts_.erase(QString::fromStdString(del->uid)) > 0) {
            refreshContacts();
        }
        return;
    }
    if (const auto* chat = std::get_if<cot::Chat>(&event)) {
        if (!firstSight(chat->uid)) {
            return;
        }
        if (!inRadio_ && radio_->ready() && chat->room == meshtastic::kAllChatRooms && chat->chatId.empty()) {
            const auto dot = chat->uid.rfind('.');
            sendRadioChat(chat->senderUid.empty() ? chat->uid : chat->senderUid, chat->from, chat->text,
                          dot == std::string::npos ? cot::randomMessageId() : chat->uid.substr(dot + 1));
        }
        const QString from = chat->from.empty() ? QStringLiteral("TAK") : QString::fromStdString(chat->from);
        const QString text = QString::fromStdString(chat->text);
        if (hooks_.chatReceived) {
            hooks_.chatReceived(from, text);
        } else {
            appendChat(from, text, false);
            if (hooks_.alert) {
                hooks_.alert(from, text);
            }
        }
        if (hooks_.log) {
            hooks_.log(QStringLiteral("TAK chat from %1: %2").arg(QString::fromStdString(chat->from), QString::fromStdString(chat->text)));
        }
        return;
    }
    const auto* d = std::get_if<cot::Detection>(&event);
    if (d == nullptr || d->uid.empty() || d->cotType == tak::kPointerType || d->cotType == "u-r-b-bullseye") {
        return;
    }
    if (const auto object = d->hasPosition ? cot::takObjectFrom(*d) : std::nullopt) {
        if (d->uid.rfind(localUid().toStdString() + ".obj.", 0) == 0 ||
            fromTeamSync(d->uid.substr(0, d->uid.find(".obj.")))) {
            return;
        }
        const bool freshObject = takObjects_.find(d->uid) == takObjects_.end();
        takObjects_[d->uid] = *object;
        refreshTakObjects();
        const bool settling = !nearby && QDateTime::currentMSecsSinceEpoch() - serverOpenedMs_ < kServerSettleMs;
        if (freshObject && !settling) {
            const QString title = object->shape == cot::TakShape::Point ? QStringLiteral("New marker on the map")
                                                                        : QStringLiteral("New shape on the map");
            const QString name = QString::fromStdString(object->name.empty() ? d->uid : object->name);
            if (hooks_.alertAt && !object->points.empty()) {
                hooks_.alertAt(title, name, object->points.front().first, object->points.front().second);
            } else if (hooks_.alert) {
                hooks_.alert(title, name);
            }
        }
        return;
    }
    Contact c;
    c.uid = QString::fromStdString(d->uid);
    c.callsign = QString::fromStdString(d->callsign.empty() ? d->uid : d->callsign);
    c.lat = d->lat;
    c.lon = d->lon;
    c.hasPosition = d->hasPosition;
    c.seenMs = d->ts;
    const auto stale = cot::msFromIso(d->stale);
    c.staleMs = stale ? *stale : d->ts + 120000;
    const cot::DetectionStyle style = cot::detectionStyle(d->score, d->cotType, d->thresholds);
    c.colour = QString::fromStdString(style.fill);
    c.endpoint = QString::fromStdString(d->endpoint);
    c.platform = QString::fromStdString(d->takvPlatform);
    c.course = d->courseDeg;
    if (style.tier == "track") {
        c.colour = QStringLiteral("#00ffff");
        c.what = d->affiliation == "friend" ? QStringLiteral("Team member") : QString::fromStdString(d->affiliation);
    } else {
        QStringList parts{QStringLiteral("Detection"), percent(d->score)};
        if (d->thermalScore) {
            parts << QStringLiteral("T:") + percent(*d->thermalScore);
        }
        if (d->rgbScore) {
            parts << QStringLiteral("AF:") + percent(*d->rgbScore);
        }
        c.what = parts.join(QStringLiteral(" · "));
        if (d->affiliation == "neutral" || d->affiliation == "unknown" || d->affiliation == "hostile") {
            if (d->via == "remarks" && !d->thermalScore && !d->rgbScore && d->score >= 1.0 && d->remarks.empty()) {
                c.what = QStringLiteral("Marker");
            }
        }
    }
    const auto known = contacts_.find(c.uid);
    const bool fresh = known == contacts_.end();
    c.viaServer = !nearby || (!fresh && known->second.viaServer);
    c.viaNearby = nearby || (!fresh && known->second.viaNearby);
    contacts_[c.uid] = c;
    if (nearby && (!c.endpoint.isEmpty() || !c.platform.isEmpty()) && knownContacts_.insert(c.uid).second) {
        if (!c.endpoint.isEmpty()) {
            shareDirect(c.endpoint);
        } else {
            shareAll(false);
        }
    }
    if (nearby && isPerson(c) && announced_.insert(c.uid).second) {
        if (c.hasPosition && hooks_.alertAt) {
            hooks_.alertAt(QStringLiteral("%1 connected").arg(c.callsign), viaText(c.uid, c), c.lat, c.lon);
        } else if (hooks_.alert) {
            hooks_.alert(QStringLiteral("%1 connected").arg(c.callsign), viaText(c.uid, c));
        }
    }
    if (fresh && hooks_.log) {
        hooks_.log(c.hasPosition ? QStringLiteral("TAK: %1 (%2) at %3, %4").arg(c.callsign, c.what).arg(c.lat, 0, 'f', 5).arg(c.lon, 0, 'f', 5)
                                 : QStringLiteral("TAK: %1 (%2) with no location yet").arg(c.callsign, c.what));
    }
    refreshContacts();
}

void TeamPane::sweep() {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    bool removed = false;
    for (auto it = contacts_.begin(); it != contacts_.end();) {
        if (it->second.staleMs > 0 && now > it->second.staleMs) {
            it = contacts_.erase(it);
            removed = true;
        } else {
            ++it;
        }
    }
    if (removed) {
        refreshContacts();
    } else {
        for (int i = 0; i < list_->topLevelItemCount(); ++i) {
            QTreeWidgetItem* item = list_->topLevelItem(i);
            const auto it = contacts_.find(item->data(0, Qt::UserRole).toString());
            if (it != contacts_.end()) {
                item->setText(2, ageText(now - it->second.seenMs));
            }
        }
    }
    refreshPosition();
    if (meshQuiet() != meshQuietShown_) {
        refreshMesh();
    }
}

void TeamPane::refreshContacts() {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    list_->clear();
    std::vector<LivePoint> points;
    for (const auto& [uid, c] : contacts_) {
        auto* item = new QTreeWidgetItem({c.callsign,
                                          viaLabels_.count(uid)  ? c.what + QStringLiteral(" · ") + viaLabels_.at(uid)
                                          : radioUids_.count(uid) ? c.what + QStringLiteral(" · LoRa")
                                                                  : c.what,
                                          ageText(now - c.seenMs)});
        item->setData(0, Qt::UserRole, uid);
        item->setForeground(0, QColor(c.colour));
        item->setToolTip(0, c.hasPosition ? QStringLiteral("%1, %2 — double-click to go there").arg(c.lat, 0, 'f', 5).arg(c.lon, 0, 'f', 5)
                                          : QStringLiteral("No location yet"));
        list_->addTopLevelItem(item);
        if (!c.hasPosition) {
            continue;
        }
        const bool track = c.what == QLatin1String("Team member") || c.colour == QLatin1String("#00ffff");
        const bool withBar = c.course.has_value() && !c.platform.startsWith(QLatin1String("WinTAK"), Qt::CaseInsensitive);
        points.push_back(LivePoint{c.lat, c.lon, c.callsign, c.what, c.colour,
                                   track ? QStringLiteral("%1:%2").arg(withBar ? QStringLiteral("tak-ball-bar") : QStringLiteral("tak-ball"), c.colour) : QString(),
                                   withBar ? c.course : std::nullopt});
    }
    if (hooks_.showContacts) {
        hooks_.showContacts(points);
    }
    pushPresence();
}

namespace {

double metresBetween(double lat1, double lon1, double lat2, double lon2) {
    constexpr double kR = 6371008.8;
    constexpr double kRad = 3.14159265358979323846 / 180.0;
    const double dLat = (lat2 - lat1) * kRad;
    const double dLon = (lon2 - lon1) * kRad;
    const double a = std::sin(dLat / 2) * std::sin(dLat / 2) +
                     std::cos(lat1 * kRad) * std::cos(lat2 * kRad) * std::sin(dLon / 2) * std::sin(dLon / 2);
    return 2 * kR * std::asin(std::min(1.0, std::sqrt(a)));
}

QString radioUid(std::uint32_t nodeNum) {
    return QStringLiteral("MESHTASTIC-") + QString::fromStdString(meshtastic::nodeId(nodeNum));
}

std::string radioMessageId(const meshtastic::PacketMeta& meta) {
    return "mt-" + meshtastic::nodeId(meta.from).substr(1) + "-" + std::to_string(meta.id);
}

}  // namespace

void TeamPane::sendRadioPli(double lat, double lon) {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const qint64 since = now - radioSentMs_;
    if (radioSentMs_ != 0 && since < kRadioMinMs) {
        return;
    }
    const bool moved = !radioSentAt_ || metresBetween(radioSentAt_->first, radioSentAt_->second, lat, lon) >= kRadioMoveM;
    if (radioSentMs_ != 0 && !moved && since < kRadioIdleMs) {
        return;
    }
    meshtastic::OurPli pli;
    pli.uid = localUid().toStdString();
    pli.callsign = callsign().toStdString();
    pli.team = meshtastic::teamFromName(team_->currentText().toStdString());
    pli.role = meshtastic::roleFromName(role_->currentText().toStdString());
    pli.lat = lat;
    pli.lon = lon;
    if (radio_->send(meshtastic::Port::AtakPlugin, meshtastic::encodeTakPli(pli))) {
        radioSentAt_ = std::make_pair(lat, lon);
        radioSentMs_ = now;
    }
}

bool TeamPane::sendRadioChat(const std::string& uid, const std::string& callsign, const std::string& text,
                             const std::string& messageId) {
    if (!radio_->ready()) {
        return false;
    }
    meshtastic::OurChat chat{callsign, uid, messageId, text.substr(0, 180)};
    return radio_->send(meshtastic::Port::AtakPlugin, meshtastic::encodeTakChat(chat));
}

void TeamPane::fromRadio(const std::string& xml, const QString& uid) {
    emit cotReceived(QByteArray::fromStdString(xml), QStringLiteral("radio"));
    const auto event = cot::decodeFrame(xml, QDateTime::currentMSecsSinceEpoch());
    if (!event) {
        return;
    }
    if (!uid.isEmpty()) {
        radioUids_.insert(uid);
    }
    inRadio_ = true;
    onEvent(*event, true);
    inRadio_ = false;
    sendTakCot(xml);
}

void TeamPane::onRadioEvent(const meshtastic::Event& e) {
    namespace mt = meshtastic;
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    const auto mine = [this](const mt::PacketMeta& m) { return radio_->myNode() != 0 && m.from == radio_->myNode(); };
    if (const auto* p = std::get_if<mt::TakPliEvent>(&e)) {
        if (mine(p->meta) || p->pli.uid == localUid().toStdString()) {
            return;
        }
        cot::Pli pli;
        pli.uid = p->pli.uid;
        pli.callsign = p->pli.callsign.empty() ? radio_->nodeName(p->meta.from).toStdString() : p->pli.callsign;
        pli.lat = p->pli.latitudeI * 1e-7;
        pli.lon = p->pli.longitudeI * 1e-7;
        pli.hae = p->pli.altitude;
        pli.team = mt::teamName(p->pli.team);
        pli.role = mt::roleName(p->pli.role);
        if (p->pli.battery) {
            pli.battery = static_cast<int>(*p->pli.battery);
        }
        pli.courseDeg = static_cast<double>(p->pli.course);
        pli.speedMps = static_cast<double>(p->pli.speed);
        pli.staleSeconds = 600.0;
        fromRadio(cot::buildPliCot(pli, now), QString::fromStdString(pli.uid));
    } else if (const auto* pos = std::get_if<mt::PositionEvent>(&e)) {
        if (mine(pos->meta)) {
            return;
        }
        cot::Pli pli;
        pli.uid = radioUid(pos->meta.from).toStdString();
        pli.callsign = radio_->nodeName(pos->meta.from).toStdString();
        pli.lat = pos->position.latitudeI * 1e-7;
        pli.lon = pos->position.longitudeI * 1e-7;
        pli.hae = pos->position.altitude.value_or(0);
        if (pos->position.groundTrack) {
            pli.courseDeg = *pos->position.groundTrack * 1e-5;
        }
        if (pos->position.groundSpeed) {
            pli.speedMps = static_cast<double>(*pos->position.groundSpeed);
        }
        pli.staleSeconds = 1800.0;
        fromRadio(cot::buildPliCot(pli, now), QString::fromStdString(pli.uid));
    } else if (const auto* c = std::get_if<mt::TakChatEvent>(&e)) {
        if (mine(c->meta) || c->chat.to != mt::kAllChatRooms) {
            return;
        }
        cot::GeoChat chat;
        chat.senderUid = c->chat.uid;
        chat.callsign = c->chat.callsign.empty() ? radio_->nodeName(c->meta.from).toStdString() : c->chat.callsign;
        chat.text = c->chat.message;
        fromRadio(cot::buildGeoChatCot(chat, now, c->chat.messageId.empty() ? radioMessageId(c->meta) : c->chat.messageId),
                  QString());
    } else if (const auto* t = std::get_if<mt::TextEvent>(&e)) {
        if (mine(t->meta) || t->meta.to != mt::kBroadcast || t->text.empty()) {
            return;
        }
        cot::GeoChat chat;
        chat.senderUid = radioUid(t->meta.from).toStdString();
        chat.callsign = radio_->nodeName(t->meta.from).toStdString();
        chat.text = t->text;
        fromRadio(cot::buildGeoChatCot(chat, now, radioMessageId(t->meta)), QString());
    } else if (const auto* x = std::get_if<mt::CotXmlEvent>(&e)) {
        if (!mine(x->meta)) {
            fromRadio(x->xml, QString());
        }
    } else if (std::holds_alternative<mt::ConfigComplete>(e) || std::holds_alternative<mt::UserEvent>(e)) {
        refreshRadio();
    }
}

void TeamPane::refreshRadio() {
    switch (radio_->state()) {
        case MeshRadio::State::Off:
            radioConnect_->setText(QStringLiteral("Connect"));
            radioStatus_->setText(radio_->lastError().isEmpty()
                                      ? QStringLiteral("Not connected.")
                                      : radio_->lastError());
            break;
        case MeshRadio::State::Connecting:
            radioConnect_->setText(QStringLiteral("Cancel"));
            radioStatus_->setText(QStringLiteral("Opening %1…").arg(radio_->where()));
            break;
        case MeshRadio::State::Syncing:
            radioConnect_->setText(QStringLiteral("Cancel"));
            radioStatus_->setText(QStringLiteral("Talking to the radio on %1…").arg(radio_->where()));
            break;
        case MeshRadio::State::Ready:
            radioConnect_->setText(QStringLiteral("Disconnect"));
            radioStatus_->setText(QStringLiteral("Connected to %1 (%2) · %3 other nodes known")
                                      .arg(radio_->nodeName(radio_->myNode()), radio_->where())
                                      .arg(std::max(0, radio_->nodeCount() - 1)));
            break;
    }
}

}  // namespace sa::app
