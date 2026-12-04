#include "UasPane.h"

#include <QAction>
#include <QComboBox>
#include <QDateTime>
#include <QDoubleSpinBox>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QLineEdit>
#include <QMessageBox>
#include <QPointer>
#include <QPushButton>
#include <QSettings>
#include <QSpinBox>
#include <QUrl>
#include <QUuid>
#include <QVBoxLayout>

#include <algorithm>
#include <cmath>

#include "PanelKit.h"
#include "WorkbenchKit.h"
#include "sa/cot/Cot.h"
#include "sa/geo/Measure.h"
#include "sa/geo/Utm.h"
#include "ExternalLinks.h"

namespace sa::app {

namespace mv = sa::mavlink;

namespace {

std::vector<std::pair<double, double>> lonLat(const LatLonPath& path) {
    std::vector<std::pair<double, double>> out;
    out.reserve(path.size());
    for (const auto& [lat, lon] : path) {
        out.emplace_back(lon, lat);
    }
    return out;
}

QWidget* inset(QWidget* w) {
    auto* box = new QWidget;
    auto* line = new QVBoxLayout(box);
    line->setContentsMargins(14, 0, 14, 0);
    line->addWidget(w);
    return box;
}

QGridLayout* form(QWidget* host) {
    auto* rows = new QGridLayout(host);
    rows->setContentsMargins(14, 0, 14, 0);
    rows->setHorizontalSpacing(12);
    rows->setVerticalSpacing(8);
    rows->setColumnStretch(1, 1);
    return rows;
}

QPushButton* button(const QString& text, const char* icon, bool primary = false) {
    auto* b = new QPushButton(text);
    b->setIcon(icons::icon(QString::fromLatin1(icon)));
    b->setCursor(Qt::PointingHandCursor);
    if (primary) {
        b->setProperty("role", "primary");
    }
    return b;
}

QPushButton* actionButton(QAction* a, bool primary = false) {
    auto* b = new QPushButton(a->iconText());
    b->setIcon(a->icon());
    b->setToolTip(a->toolTip());
    b->setCursor(Qt::PointingHandCursor);
    if (primary) {
        b->setProperty("role", "primary");
    }
    QObject::connect(b, &QPushButton::clicked, a, &QAction::trigger);
    QObject::connect(a, &QAction::changed, b, [b, a] { b->setEnabled(a->isEnabled()); });
    b->setEnabled(a->isEnabled());
    return b;
}

QWidget* buttonRow(std::initializer_list<QWidget*> widgets) {
    auto* row = new QWidget;
    auto* line = new QHBoxLayout(row);
    line->setContentsMargins(14, 0, 14, 0);
    line->setSpacing(6);
    for (QWidget* w : widgets) {
        line->addWidget(w, 1);
    }
    return row;
}

QDoubleSpinBox* spin(double lo, double hi, double value, const QString& suffix, int decimals = 0) {
    auto* s = new QDoubleSpinBox;
    s->setRange(lo, hi);
    s->setDecimals(decimals);
    s->setValue(value);
    s->setSuffix(suffix);
    s->setKeyboardTracking(false);
    return s;
}

QString degrees(double d) { return QStringLiteral("%1°").arg(std::fmod(std::lround(d) + 360L, 360L)); }

}

UasPane::UasPane(UasHooks hooks, QWidget* parent) : QWidget(parent), hooks_(std::move(hooks)), link_(new MavLink(this)) {
    buildActions();
    auto* column = new QVBoxLayout(this);
    column->setContentsMargins(0, 0, 0, 14);
    column->setSpacing(0);
    column->addWidget(buildLinkSection());
    column->addWidget(buildFlightSection());
    column->addWidget(buildRouteSection());
    column->addWidget(buildSensorSection());
    column->addWidget(buildShareSection());
    column->addStretch(1);

    refreshTimer_.setSingleShot(true);
    refreshTimer_.setInterval(kRefreshMs);
    connect(&refreshTimer_, &QTimer::timeout, this, &UasPane::refresh);
    sensorTimer_.setInterval(kSensorMs);
    connect(&sensorTimer_, &QTimer::timeout, this, &UasPane::updateSensor);
    shareTimer_.setInterval(kShareMs);
    connect(&shareTimer_, &QTimer::timeout, this, &UasPane::share);

    connect(link_, &MavLink::stateChanged, this, &UasPane::onState);
    connect(link_, &MavLink::telemetry, this, &UasPane::onTelemetry);
    connect(link_, &MavLink::statusText, this, [this](int severity, const QString& text) {
        lastStatus_ = text;
        message_->setText(text);
        if (hooks_.log) {
            hooks_.log(QStringLiteral("UAS: %1").arg(text));
        }
        if (severity <= 3 && hooks_.alert) {
            hooks_.alert(callsign(), text);
        }
    });
    connect(link_, &MavLink::commandFinished, this, [this](const QString& what, bool ok, const QString& detail) {
        const QString line = ok ? QStringLiteral("%1: done.").arg(what) : QStringLiteral("%1: %2").arg(what, detail);
        message_->setText(line);
        if (hooks_.notify) {
            hooks_.notify(QStringLiteral("UAS %1").arg(line));
        }
        if (!ok && hooks_.log) {
            hooks_.log(QStringLiteral("UAS %1").arg(line));
        }
    });
    connect(link_, &MavLink::routeProgress, this, [this](int sent, int total) {
        routeStatus_->setText(QStringLiteral("Sending the route to the aircraft: %1 of %2 points…").arg(sent).arg(total));
    });
    connect(link_, &MavLink::routeFinished, this, [this](bool ok, const QString& detail) {
        routeStatus_->setText(ok ? QStringLiteral("The aircraft has the route. Start Route flies it.")
                                 : QStringLiteral("The route was not sent. %1").arg(detail));
        if (hooks_.notify) {
            hooks_.notify(ok ? QStringLiteral("UAS route sent") : QStringLiteral("UAS route not sent"));
        }
        refreshActions();
    });
    connect(link_, &MavLink::missionReached, this, [this](int seq) {
        reachedSeq_ = seq;
        routeStatus_->setText(QStringLiteral("Reached route step %1.").arg(seq));
    });
    onState();
}

UasPane::~UasPane() { withdraw(); }

void UasPane::buildActions() {
    actPane = makeAction(this, QStringLiteral("&UAS Tool…"), "drone", QStringLiteral("UAS Tool"),
                         QStringLiteral("Fly a MAVLink aircraft (ArduPilot or PX4): telemetry, flight, routes, what its camera sees, and sharing with TAK"));
    connect(actPane, &QAction::triggered, this, &UasPane::openRequested);
    actConnect = makeAction(this, QStringLiteral("&Connect Aircraft"), "link", QStringLiteral("Connect"),
                            QStringLiteral("Connect to the aircraft over UDP, TCP or a telemetry radio"));
    connect(actConnect, &QAction::triggered, this, [this] {
        emit openRequested();
        toggleConnection();
    });
    actTakeoff = makeAction(this, QStringLiteral("&Takeoff"), "flight_takeoff", QStringLiteral("Takeoff"),
                            QStringLiteral("Arm and climb to the takeoff altitude"));
    connect(actTakeoff, &QAction::triggered, this, &UasPane::takeoff);
    actHold = makeAction(this, QStringLiteral("&Hold"), "pause_circle", QStringLiteral("Hold"),
                         QStringLiteral("Stop and hold position"));
    connect(actHold, &QAction::triggered, this,
            [this] { command(mv::holdCommands(link_->vehicle().target()), QStringLiteral("Hold")); });
    actGoHere = makeAction(this, QStringLiteral("&Go Here"), "near_me", QStringLiteral("Go Here"),
                           QStringLiteral("Click the map and the aircraft flies there and holds"));
    connect(actGoHere, &QAction::triggered, this, &UasPane::goHere);
    actOrbit = makeAction(this, QStringLiteral("&Orbit"), "motion_photos_on", QStringLiteral("Orbit"),
                          QStringLiteral("Click the map and the aircraft circles that point"));
    connect(actOrbit, &QAction::triggered, this, &UasPane::orbit);
    actReturn = makeAction(this, QStringLiteral("&Return Home"), "home_pin", QStringLiteral("Return Home"),
                           QStringLiteral("Fly back to the launch point"));
    connect(actReturn, &QAction::triggered, this,
            [this] { command(mv::returnCommands(link_->vehicle().target()), QStringLiteral("Return Home")); });
    actLand = makeAction(this, QStringLiteral("&Land"), "flight_land", QStringLiteral("Land"),
                         QStringLiteral("Land where the aircraft is"));
    connect(actLand, &QAction::triggered, this, &UasPane::land);
    actDrawRoute = makeAction(this, QStringLiteral("Draw &Route"), "route", QStringLiteral("Draw Route"),
                              QStringLiteral("Click the waypoints on the map, then finish"));
    connect(actDrawRoute, &QAction::triggered, this, &UasPane::drawRoute);
    actSurvey = makeAction(this, QStringLiteral("&Survey Area"), "grid_on", QStringLiteral("Survey Area"),
                           QStringLiteral("Draw an area and fill it with search lines spaced by the camera's view"));
    connect(actSurvey, &QAction::triggered, this, &UasPane::surveyArea);
    actSendRoute = makeAction(this, QStringLiteral("Send Ro&ute"), "upload", QStringLiteral("Send Route"),
                              QStringLiteral("Load the route into the aircraft"));
    connect(actSendRoute, &QAction::triggered, this, &UasPane::sendRoute);
    actStartRoute = makeAction(this, QStringLiteral("S&tart Route"), "play_arrow", QStringLiteral("Start Route"),
                               QStringLiteral("Fly the route that is loaded in the aircraft"));
    connect(actStartRoute, &QAction::triggered, this, &UasPane::startRoute);
    actLookHere = makeAction(this, QStringLiteral("&Look Here"), "center_focus_strong", QStringLiteral("Look Here"),
                             QStringLiteral("Click the map to point the camera at it; Look Ahead releases it"));
    connect(actLookHere, &QAction::triggered, this, &UasPane::lookHere);
    actPhoto = makeAction(this, QStringLiteral("Take &Photo"), "photo_camera", QStringLiteral("Take Photo"),
                          QStringLiteral("Ask the aircraft's camera for a photo"));
    connect(actPhoto, &QAction::triggered, this,
            [this] { command(mv::photoCommands(link_->vehicle().target()), QStringLiteral("Take Photo")); });
    actMarkSpi = makeAction(this, QStringLiteral("&Mark Sensor Point"), "add_location_alt", QStringLiteral("Mark Point"),
                            QStringLiteral("Drop a map point where the camera is looking"));
    connect(actMarkSpi, &QAction::triggered, this, &UasPane::markSpi);
    actVideo = makeAction(this, QStringLiteral("Watch &Video"), "videocam", QStringLiteral("Watch Video"),
                          QStringLiteral("Play the aircraft's video stream: RTSP, UDP, SRT, RTP or HTTP"));
    connect(actVideo, &QAction::triggered, this, &UasPane::watchVideo);
}

QWidget* UasPane::buildLinkSection() {
    auto* box = new QWidget;
    auto* column = new QVBoxLayout(box);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    column->addWidget(kit::sectionHeading(QStringLiteral("Aircraft link")));
    column->addWidget(inset(kit::hint(QStringLiteral(
        "Any ArduPilot or PX4 aircraft over MAVLink: a telemetry radio by USB, Wi-Fi, a companion computer or a "
        "simulator. Mission Planner and QGroundControl use UDP 14550 by default."))));
    column->addSpacing(8);
    QSettings settings;
    linkKind_ = new QComboBox;
    host_ = new QLineEdit;
    host_->setPlaceholderText(QStringLiteral("192.168.4.1"));
    host_->setText(settings.value(QStringLiteral("uas/host")).toString());
    port_ = new QSpinBox;
    port_->setRange(1, 65535);
    port_->setValue(settings.value(QStringLiteral("uas/port"), MavLink::kUdpPort).toInt());
    baud_ = new QComboBox;
    for (const int b : {57600, 115200, 230400, 460800, 921600}) {
        baud_->addItem(QString::number(b), b);
    }
    baud_->setCurrentText(settings.value(QStringLiteral("uas/baud"), MavLink::kSerialBaud).toString());
    connectButton_ = button(QStringLiteral("Connect"), "link", true);
    linkStatus_ = kit::hint(QString());
    auto* host = new QWidget;
    linkRows_ = form(host);
    linkRows_->addWidget(kit::caption(QStringLiteral("Link")), 0, 0);
    linkRows_->addWidget(linkKind_, 0, 1);
    linkRows_->addWidget(kit::caption(QStringLiteral("Address")), 1, 0);
    linkRows_->addWidget(host_, 1, 1);
    linkRows_->addWidget(kit::caption(QStringLiteral("Port")), 2, 0);
    linkRows_->addWidget(port_, 2, 1);
    linkRows_->addWidget(kit::caption(QStringLiteral("Baud")), 3, 0);
    linkRows_->addWidget(baud_, 3, 1);
    linkRows_->addWidget(connectButton_, 4, 0, 1, 2);
    linkRows_->addWidget(linkStatus_, 5, 0, 1, 2);
    column->addWidget(host);

    const auto fill = [this] {
        const QString keep = linkKind_->currentText().isEmpty() ? QSettings().value(QStringLiteral("uas/link")).toString()
                                                                 : linkKind_->currentText();
        linkKind_->blockSignals(true);
        linkKind_->clear();
        linkKind_->addItem(QStringLiteral("UDP — listen"), QStringLiteral("udp"));
        linkKind_->addItem(QStringLiteral("UDP — send to address"), QStringLiteral("udpout"));
        linkKind_->addItem(QStringLiteral("TCP"), QStringLiteral("tcp"));
        for (const QString& p : MavLink::serialPorts()) {
            linkKind_->addItem(p, QStringLiteral("serial"));
        }
        const int at = linkKind_->findText(keep);
        linkKind_->setCurrentIndex(at >= 0 ? at : 0);
        linkKind_->blockSignals(false);
    };
    const auto shape = [this] {
        const QString kind = linkKind_->currentData().toString();
        const bool needsHost = kind == QStringLiteral("udpout") || kind == QStringLiteral("tcp");
        const bool serial = kind == QStringLiteral("serial");
        host_->setVisible(needsHost);
        linkRows_->itemAtPosition(1, 0)->widget()->setVisible(needsHost);
        port_->setVisible(!serial);
        linkRows_->itemAtPosition(2, 0)->widget()->setVisible(!serial);
        baud_->setVisible(serial);
        linkRows_->itemAtPosition(3, 0)->widget()->setVisible(serial);
    };
    fill();
    shape();
    connect(linkKind_, &QComboBox::currentIndexChanged, this, [this, shape] {
        shape();
        const QString kind = linkKind_->currentData().toString();
        if (kind == QStringLiteral("tcp") && port_->value() == MavLink::kUdpPort) {
            port_->setValue(MavLink::kTcpPort);
        } else if (kind != QStringLiteral("tcp") && port_->value() == MavLink::kTcpPort) {
            port_->setValue(MavLink::kUdpPort);
        }
        QSettings().setValue(QStringLiteral("uas/link"), linkKind_->currentText());
    });
    connect(connectButton_, &QPushButton::clicked, this, [this, fill, shape] {
        if (!link_->open()) {
            fill();
            shape();
        }
        toggleConnection();
    });
    return box;
}

QWidget* UasPane::buildFlightSection() {
    auto* box = new QWidget;
    auto* column = new QVBoxLayout(box);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    column->addWidget(kit::sectionHeading(QStringLiteral("Flight")));
    auto* hud = new QWidget;
    auto* rows = form(hud);
    rows->setVerticalSpacing(4);
    int r = 0;
    const auto add = [&](const QString& name, QLabel*& value) {
        value = kit::value(QStringLiteral("—"));
        rows->addWidget(kit::caption(name), r, 0, Qt::AlignTop);
        rows->addWidget(value, r, 1);
        ++r;
    };
    add(QStringLiteral("Aircraft"), aircraft_);
    add(QStringLiteral("Mode"), mode_);
    add(QStringLiteral("State"), armed_);
    add(QStringLiteral("Altitude"), alt_);
    add(QStringLiteral("Speed"), speed_);
    add(QStringLiteral("Heading"), heading_);
    add(QStringLiteral("Battery"), battery_);
    add(QStringLiteral("GPS"), gps_);
    add(QStringLiteral("Home"), home_);
    add(QStringLiteral("Flight time"), flightTime_);
    add(QStringLiteral("Position"), position_);
    column->addWidget(hud);
    column->addSpacing(6);
    message_ = kit::hint(QString());
    column->addWidget(inset(message_));
    column->addSpacing(8);

    auto* controls = new QWidget;
    auto* c = form(controls);
    modes_ = new QComboBox;
    setMode_ = button(QStringLiteral("Set"), "tune");
    auto* modeRow = new QWidget;
    auto* modeLine = new QHBoxLayout(modeRow);
    modeLine->setContentsMargins(0, 0, 0, 0);
    modeLine->setSpacing(6);
    modeLine->addWidget(modes_, 1);
    modeLine->addWidget(setMode_);
    c->addWidget(kit::caption(QStringLiteral("Flight mode")), 0, 0);
    c->addWidget(modeRow, 0, 1);
    QSettings settings;
    takeoffAlt_ = spin(2, 1000, settings.value(QStringLiteral("uas/takeoffAlt"), 30.0).toDouble(), QStringLiteral(" m"));
    goAlt_ = spin(2, 5000, settings.value(QStringLiteral("uas/goAlt"), 50.0).toDouble(), QStringLiteral(" m"));
    orbitRadius_ = spin(5, 5000, settings.value(QStringLiteral("uas/orbitRadius"), 60.0).toDouble(), QStringLiteral(" m"));
    speedSet_ = spin(1, 60, settings.value(QStringLiteral("uas/speed"), 8.0).toDouble(), QStringLiteral(" m/s"), 1);
    applySpeed_ = button(QStringLiteral("Set"), "tune");
    auto* speedRow = new QWidget;
    auto* speedLine = new QHBoxLayout(speedRow);
    speedLine->setContentsMargins(0, 0, 0, 0);
    speedLine->setSpacing(6);
    speedLine->addWidget(speedSet_, 1);
    speedLine->addWidget(applySpeed_);
    c->addWidget(kit::caption(QStringLiteral("Takeoff to")), 1, 0);
    c->addWidget(takeoffAlt_, 1, 1);
    c->addWidget(kit::caption(QStringLiteral("Go Here at")), 2, 0);
    c->addWidget(goAlt_, 2, 1);
    c->addWidget(kit::caption(QStringLiteral("Orbit radius")), 3, 0);
    c->addWidget(orbitRadius_, 3, 1);
    c->addWidget(kit::caption(QStringLiteral("Speed")), 4, 0);
    c->addWidget(speedRow, 4, 1);
    column->addWidget(controls);
    column->addWidget(inset(kit::hint(QStringLiteral("Altitudes are above the launch point."))));
    column->addSpacing(8);
    arm_ = button(QStringLiteral("Arm"), "bolt");
    column->addWidget(buttonRow({actionButton(actTakeoff, true), actionButton(actHold), actionButton(actGoHere)}));
    column->addSpacing(6);
    column->addWidget(buttonRow({actionButton(actOrbit), actionButton(actReturn), actionButton(actLand)}));
    column->addSpacing(6);
    column->addWidget(buttonRow({arm_}));

    connect(takeoffAlt_, &QDoubleSpinBox::valueChanged, this,
            [](double v) { QSettings().setValue(QStringLiteral("uas/takeoffAlt"), v); });
    connect(goAlt_, &QDoubleSpinBox::valueChanged, this, [](double v) { QSettings().setValue(QStringLiteral("uas/goAlt"), v); });
    connect(orbitRadius_, &QDoubleSpinBox::valueChanged, this,
            [](double v) { QSettings().setValue(QStringLiteral("uas/orbitRadius"), v); });
    connect(speedSet_, &QDoubleSpinBox::valueChanged, this, [](double v) { QSettings().setValue(QStringLiteral("uas/speed"), v); });
    connect(setMode_, &QPushButton::clicked, this, [this] {
        const QString name = modes_->currentText();
        command(mv::setModeCommands(link_->vehicle().target(), name.toStdString()), QStringLiteral("Mode %1").arg(name));
    });
    connect(applySpeed_, &QPushButton::clicked, this, [this] {
        command(mv::speedCommands(link_->vehicle().target(), speedSet_->value()), QStringLiteral("Speed"));
    });
    connect(arm_, &QPushButton::clicked, this, [this] {
        const mv::VehicleState& v = link_->vehicle();
        if (v.armed) {
            if (v.inAir()) {
                if (!confirm(QStringLiteral("Disarm in the air?"),
                             QStringLiteral("The aircraft reports it is flying. Disarming stops the motors and it will fall. "
                                            "Disarm anyway?"))) {
                    return;
                }
            } else if (!confirm(QStringLiteral("Disarm"), QStringLiteral("Stop the motors?"))) {
                return;
            }
            command(mv::armCommands(v.target(), false), QStringLiteral("Disarm"));
            return;
        }
        if (!confirm(QStringLiteral("Arm"), QStringLiteral("Arm the motors? Keep clear of the propellers."))) {
            return;
        }
        command(mv::armCommands(v.target(), true), QStringLiteral("Arm"));
    });
    return box;
}

QWidget* UasPane::buildRouteSection() {
    auto* box = new QWidget;
    auto* column = new QVBoxLayout(box);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    column->addWidget(kit::sectionHeading(QStringLiteral("Route")));
    column->addWidget(inset(kit::hint(QStringLiteral(
        "Draw waypoints, or draw an area to search and the lines are laid out from the camera's view at that "
        "height. Send the route, then start it."))));
    column->addSpacing(8);
    column->addWidget(buttonRow({actionButton(actDrawRoute), actionButton(actSurvey)}));
    column->addSpacing(8);
    QSettings settings;
    auto* host = new QWidget;
    auto* rows = form(host);
    routeAlt_ = spin(2, 5000, settings.value(QStringLiteral("uas/routeAlt"), 60.0).toDouble(), QStringLiteral(" m"));
    routeRef_ = new QComboBox;
    routeRef_->addItem(QStringLiteral("Above launch"), QStringLiteral("launch"));
    routeRef_->addItem(QStringLiteral("Above ground"), QStringLiteral("ground"));
    routeRef_->setCurrentIndex(settings.value(QStringLiteral("uas/routeRef")).toString() == QStringLiteral("ground") ? 1 : 0);
    routeSpeed_ = spin(1, 60, settings.value(QStringLiteral("uas/routeSpeed"), 8.0).toDouble(), QStringLiteral(" m/s"), 1);
    routeEnd_ = new QComboBox;
    routeEnd_->addItem(QStringLiteral("Return home"), 0);
    routeEnd_->addItem(QStringLiteral("Land at the last point"), 1);
    routeEnd_->addItem(QStringLiteral("Hold at the last point"), 2);
    routeEnd_->setCurrentIndex(settings.value(QStringLiteral("uas/routeEnd"), 0).toInt());
    overlap_ = new QSpinBox;
    overlap_->setRange(0, 90);
    overlap_->setSuffix(QStringLiteral(" %"));
    overlap_->setValue(settings.value(QStringLiteral("uas/overlap"), 30).toInt());
    lineAngle_ = new QSpinBox;
    lineAngle_->setRange(-1, 179);
    lineAngle_->setSuffix(QStringLiteral("°"));
    lineAngle_->setSpecialValueText(QStringLiteral("Along the longest side"));
    lineAngle_->setValue(settings.value(QStringLiteral("uas/lineAngle"), -1).toInt());
    rows->addWidget(kit::caption(QStringLiteral("Altitude")), 0, 0);
    rows->addWidget(routeAlt_, 0, 1);
    rows->addWidget(kit::caption(QStringLiteral("Measured")), 1, 0);
    rows->addWidget(routeRef_, 1, 1);
    rows->addWidget(kit::caption(QStringLiteral("Speed")), 2, 0);
    rows->addWidget(routeSpeed_, 2, 1);
    rows->addWidget(kit::caption(QStringLiteral("At the end")), 3, 0);
    rows->addWidget(routeEnd_, 3, 1);
    rows->addWidget(kit::caption(QStringLiteral("Search overlap")), 4, 0);
    rows->addWidget(overlap_, 4, 1);
    rows->addWidget(kit::caption(QStringLiteral("Search lines")), 5, 0);
    rows->addWidget(lineAngle_, 5, 1);
    column->addWidget(host);
    column->addSpacing(6);
    routeSummary_ = kit::value(QStringLiteral("No route."));
    column->addWidget(inset(routeSummary_));
    column->addSpacing(8);
    auto* clear = button(QStringLiteral("Clear"), "delete");
    column->addWidget(buttonRow({actionButton(actSendRoute, true), actionButton(actStartRoute), clear}));
    column->addSpacing(6);
    routeStatus_ = kit::hint(QString());
    column->addWidget(inset(routeStatus_));

    const auto remember = [this] {
        QSettings s;
        s.setValue(QStringLiteral("uas/routeAlt"), routeAlt_->value());
        s.setValue(QStringLiteral("uas/routeRef"), routeRef_->currentData());
        s.setValue(QStringLiteral("uas/routeSpeed"), routeSpeed_->value());
        s.setValue(QStringLiteral("uas/routeEnd"), routeEnd_->currentIndex());
        s.setValue(QStringLiteral("uas/overlap"), overlap_->value());
        s.setValue(QStringLiteral("uas/lineAngle"), lineAngle_->value());
    };
    const auto changed = [this, remember] {
        remember();
        if (routeIsSurvey_) {
            buildSurvey();
        }
        refreshRoute();
    };
    connect(routeAlt_, &QDoubleSpinBox::valueChanged, this, changed);
    connect(routeRef_, &QComboBox::currentIndexChanged, this, changed);
    connect(routeSpeed_, &QDoubleSpinBox::valueChanged, this, changed);
    connect(routeEnd_, &QComboBox::currentIndexChanged, this, changed);
    connect(overlap_, &QSpinBox::valueChanged, this, changed);
    connect(lineAngle_, &QSpinBox::valueChanged, this, changed);
    connect(clear, &QPushButton::clicked, this, [this] {
        route_.clear();
        surveyArea_.clear();
        routeIsSurvey_ = false;
        routeStatus_->clear();
        refreshRoute();
    });
    return box;
}

QWidget* UasPane::buildSensorSection() {
    auto* box = new QWidget;
    auto* column = new QVBoxLayout(box);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    column->addWidget(kit::sectionHeading(QStringLiteral("Sensor")));
    column->addWidget(inset(kit::hint(QStringLiteral(
        "Where the camera looks is worked out on the terrain from the aircraft's position and its gimbal, and "
        "drawn on the map with the ground it covers."))));
    column->addSpacing(8);
    QSettings settings;
    auto* host = new QWidget;
    auto* rows = form(host);
    hfov_ = spin(1, 170, settings.value(QStringLiteral("uas/hfov"), 66.0).toDouble(), QStringLiteral("°"), 1);
    vfov_ = spin(1, 170, settings.value(QStringLiteral("uas/vfov"), 41.0).toDouble(), QStringLiteral("°"), 1);
    fixedTilt_ = spin(-90, 30, settings.value(QStringLiteral("uas/tilt"), -45.0).toDouble(), QStringLiteral("°"));
    rows->addWidget(kit::caption(QStringLiteral("Field of view")), 0, 0);
    auto* fov = new QWidget;
    auto* fovLine = new QHBoxLayout(fov);
    fovLine->setContentsMargins(0, 0, 0, 0);
    fovLine->setSpacing(6);
    fovLine->addWidget(hfov_, 1);
    fovLine->addWidget(kit::caption(QStringLiteral("×")));
    fovLine->addWidget(vfov_, 1);
    rows->addWidget(fov, 0, 1);
    rows->addWidget(kit::caption(QStringLiteral("Camera tilt")), 1, 0);
    rows->addWidget(fixedTilt_, 1, 1);
    column->addWidget(host);
    column->addWidget(inset(kit::hint(QStringLiteral("The tilt is used when the aircraft does not report its gimbal."))));
    column->addSpacing(6);
    spiText_ = kit::value(QStringLiteral("—"));
    auto* spiHost = new QWidget;
    auto* spiRows = form(spiHost);
    spiRows->addWidget(kit::caption(QStringLiteral("Looking at")), 0, 0, Qt::AlignTop);
    spiRows->addWidget(spiText_, 0, 1);
    column->addWidget(spiHost);
    column->addSpacing(8);
    auto* ahead = button(QStringLiteral("Look Ahead"), "explore");
    column->addWidget(buttonRow({actionButton(actLookHere), ahead}));
    column->addSpacing(6);
    column->addWidget(buttonRow({actionButton(actPhoto), actionButton(actMarkSpi)}));
    connect(ahead, &QPushButton::clicked, this,
            [this] { command(mv::lookAheadCommands(link_->vehicle().target()), QStringLiteral("Look Ahead")); });
    const auto remember = [this] {
        QSettings s;
        s.setValue(QStringLiteral("uas/hfov"), hfov_->value());
        s.setValue(QStringLiteral("uas/vfov"), vfov_->value());
        s.setValue(QStringLiteral("uas/tilt"), fixedTilt_->value());
        if (routeIsSurvey_) {
            buildSurvey();
            refreshRoute();
        }
    };
    connect(hfov_, &QDoubleSpinBox::valueChanged, this, remember);
    connect(vfov_, &QDoubleSpinBox::valueChanged, this, remember);
    connect(fixedTilt_, &QDoubleSpinBox::valueChanged, this, remember);
    return box;
}

QWidget* UasPane::buildShareSection() {
    auto* box = new QWidget;
    auto* column = new QVBoxLayout(box);
    column->setContentsMargins(0, 0, 0, 0);
    column->setSpacing(0);
    column->addWidget(kit::sectionHeading(QStringLiteral("Share and record")));
    column->addWidget(inset(kit::hint(QStringLiteral(
        "While a TAK server or nearby TAK is connected, ATAK, WinTAK and iTAK see the aircraft, where its camera "
        "looks and its video link."))));
    column->addSpacing(8);
    QSettings settings;
    auto* host = new QWidget;
    auto* rows = form(host);
    callsign_ = new QLineEdit;
    callsign_->setPlaceholderText(QStringLiteral("UAS-1"));
    callsign_->setText(settings.value(QStringLiteral("uas/callsign")).toString());
    videoUrl_ = new QLineEdit;
    videoUrl_->setPlaceholderText(QStringLiteral("rtsp://192.168.4.1:8554/live"));
    videoUrl_->setText(settings.value(QStringLiteral("uas/video")).toString());
    rows->addWidget(kit::caption(QStringLiteral("Callsign")), 0, 0);
    rows->addWidget(callsign_, 0, 1);
    rows->addWidget(kit::caption(QStringLiteral("Video")), 1, 0);
    rows->addWidget(videoUrl_, 1, 1);
    column->addWidget(host);
    column->addSpacing(6);
    shareStatus_ = kit::hint(QString());
    column->addWidget(inset(shareStatus_));
    column->addSpacing(8);
    auto* save = button(QStringLiteral("Save Track"), "save");
    auto* clearTrack = button(QStringLiteral("Clear Track"), "delete");
    column->addWidget(buttonRow({actionButton(actVideo), save, clearTrack}));
    column->addSpacing(6);
    trackStatus_ = kit::hint(QStringLiteral("The flight is drawn on the map as it is flown."));
    column->addWidget(inset(trackStatus_));
    connect(callsign_, &QLineEdit::editingFinished, this,
            [this] { QSettings().setValue(QStringLiteral("uas/callsign"), callsign_->text().trimmed()); });
    connect(videoUrl_, &QLineEdit::editingFinished, this, [this] {
        QSettings().setValue(QStringLiteral("uas/video"), videoUrl_->text().trimmed());
        refreshActions();
    });
    connect(save, &QPushButton::clicked, this, &UasPane::saveTrack);
    connect(clearTrack, &QPushButton::clicked, this, [this] {
        track_.clear();
        refreshMap();
        trackStatus_->setText(QStringLiteral("Track cleared."));
    });
    return box;
}

bool UasPane::connectTo(const QString& spec) {
    const QStringList p = spec.split(QLatin1Char(':'));
    const QString kind = p.value(0).toLower();
    if (kind == QStringLiteral("udp")) {
        link_->openUdpListen(static_cast<quint16>(p.value(1, QString::number(MavLink::kUdpPort)).toUInt()));
    } else if ((kind == QStringLiteral("udpout") || kind == QStringLiteral("tcp")) && p.size() >= 2) {
        const quint16 fallback = kind == QStringLiteral("tcp") ? MavLink::kTcpPort : MavLink::kUdpPort;
        const auto port = static_cast<quint16>(p.value(2, QString::number(fallback)).toUInt());
        if (kind == QStringLiteral("tcp")) {
            link_->openTcp(p[1], port);
        } else {
            link_->openUdpPeer(p[1], port);
        }
    } else if (kind == QStringLiteral("serial") && p.size() >= 2) {
        link_->openSerial(p[1], p.value(2, QString::number(MavLink::kSerialBaud)).toInt());
    } else {
        return false;
    }
    return link_->open();
}

void UasPane::toggleConnection() {
    if (link_->open()) {
        withdraw();
        link_->close();
        return;
    }
    const QString kind = linkKind_->currentData().toString();
    QSettings s;
    s.setValue(QStringLiteral("uas/port"), port_->value());
    s.setValue(QStringLiteral("uas/baud"), baud_->currentData());
    const auto port = static_cast<quint16>(port_->value());
    if (kind == QStringLiteral("udp")) {
        link_->openUdpListen(port);
    } else if (kind == QStringLiteral("serial")) {
        link_->openSerial(linkKind_->currentText(), baud_->currentData().toInt());
    } else {
        const QString host = host_->text().trimmed();
        if (host.isEmpty()) {
            linkStatus_->setText(QStringLiteral("Enter the aircraft's address."));
            return;
        }
        s.setValue(QStringLiteral("uas/host"), host);
        if (kind == QStringLiteral("tcp")) {
            link_->openTcp(host, port);
        } else {
            link_->openUdpPeer(host, port);
        }
    }
}

void UasPane::onState() {
    const MavLink::State st = link_->state();
    connectButton_->setText(st == MavLink::State::Off ? QStringLiteral("Connect") : QStringLiteral("Disconnect"));
    actConnect->setText(st == MavLink::State::Off ? QStringLiteral("&Connect Aircraft") : QStringLiteral("Dis&connect Aircraft"));
    actConnect->setIconText(st == MavLink::State::Off ? QStringLiteral("Connect") : QStringLiteral("Disconnect"));
    linkKind_->setEnabled(st == MavLink::State::Off);
    host_->setEnabled(st == MavLink::State::Off);
    port_->setEnabled(st == MavLink::State::Off);
    baud_->setEnabled(st == MavLink::State::Off);
    switch (st) {
        case MavLink::State::Off:
            linkStatus_->setText(link_->lastError().isEmpty() ? QStringLiteral("Not connected.") : link_->lastError());
            break;
        case MavLink::State::Waiting:
            linkStatus_->setText(QStringLiteral("Listening on %1 for an aircraft…").arg(link_->where()));
            break;
        case MavLink::State::Connected:
            linkStatus_->setText(QStringLiteral("Connected on %1.").arg(link_->where()));
            if (!videoUrl_->text().trimmed().isEmpty()) {
                watchVideo();
            }
            if (hooks_.notify) {
                hooks_.notify(QStringLiteral("UAS connected on %1").arg(link_->where()));
            }
            break;
        case MavLink::State::Lost:
            linkStatus_->setText(QStringLiteral("No word from the aircraft for %1 s. Still listening on %2.")
                                     .arg(MavLink::kLostMs / 1000)
                                     .arg(link_->where()));
            if (hooks_.alert) {
                hooks_.alert(callsign(), QStringLiteral("Link to the aircraft lost."));
            }
            break;
    }
    if (st == MavLink::State::Connected) {
        sensorTimer_.start();
        shareTimer_.start();
    } else if (st == MavLink::State::Off) {
        sensorTimer_.stop();
        shareTimer_.stop();
        spi_.reset();
        footprint_.clear();
        if (hooks_.clearLayer) {
            hooks_.clearLayer(QString::fromLatin1(kLayer));
            hooks_.clearLayer(QString::fromLatin1(kFootprintLayer));
        }
    }
    refresh();
}

void UasPane::onTelemetry() {
    const mv::VehicleState& v = link_->vehicle();
    if (v.hasPosition()) {
        const std::pair<double, double> at{*v.lat, *v.lon};
        if (track_.empty() || mv::distanceM(track_.back().first, track_.back().second, at.first, at.second) >= kTrackStepM) {
            if (track_.size() >= kTrackMax) {
                track_.erase(track_.begin(), track_.begin() + static_cast<std::ptrdiff_t>(kTrackMax / 10));
            }
            track_.push_back(at);
        }
    }
    if (!refreshTimer_.isActive()) {
        refreshTimer_.start();
    }
}

void UasPane::refresh() {
    const mv::VehicleState& v = link_->vehicle();
    const bool live = link_->ready() || link_->state() == MavLink::State::Lost;
    if (!live) {
        for (QLabel* l : {aircraft_, mode_, armed_, alt_, speed_, heading_, battery_, gps_, home_, flightTime_, position_}) {
            l->setText(QStringLiteral("—"));
        }
        modes_->clear();
        refreshActions();
        refreshMap();
        return;
    }
    aircraft_->setText(QStringLiteral("%1 %2 · system %3")
                           .arg(QString::fromStdString(mv::autopilotName(v.autopilot)),
                                QString::fromStdString(mv::airframeName(v.airframe)))
                           .arg(v.sys));
    mode_->setText(QString::fromStdString(v.mode));
    QString state = v.armed ? QStringLiteral("Armed") : QStringLiteral("Disarmed");
    const QString landed = QString::fromStdString(mv::landedText(v.landedState));
    if (!landed.isEmpty()) {
        state += QStringLiteral(" · ") + landed;
    }
    if (link_->state() == MavLink::State::Lost) {
        state += QStringLiteral(" · LINK LOST");
    }
    armed_->setText(state);
    QStringList altParts;
    if (v.altRelM) {
        altParts << QStringLiteral("%1 above launch").arg(altitude(*v.altRelM));
    }
    if (v.altMslM && groundUnder_) {
        altParts << QStringLiteral("%1 above ground").arg(altitude(*v.altMslM - *groundUnder_));
    }
    if (v.altMslM) {
        altParts << QStringLiteral("%1 MSL").arg(altitude(*v.altMslM));
    }
    alt_->setText(altParts.isEmpty() ? QStringLiteral("—") : altParts.join(QLatin1Char('\n')));
    QStringList sp;
    if (v.groundspeedMps) {
        sp << QStringLiteral("%1 ground").arg(speed(*v.groundspeedMps));
    }
    if (v.airspeedMps && hovers(v.airframe) == false) {
        sp << QStringLiteral("%1 air").arg(speed(*v.airspeedMps));
    }
    if (v.climbMps) {
        sp << QStringLiteral("%1%2 climb").arg(*v.climbMps >= 0 ? QStringLiteral("+") : QString(), speed(*v.climbMps));
    }
    speed_->setText(sp.isEmpty() ? QStringLiteral("—") : sp.join(QLatin1Char('\n')));
    heading_->setText(v.headingDeg ? degrees(*v.headingDeg) : QStringLiteral("—"));
    QStringList bat;
    if (v.batteryPct) {
        bat << QStringLiteral("%1%").arg(*v.batteryPct);
    }
    if (v.voltageV) {
        bat << QStringLiteral("%1 V").arg(*v.voltageV, 0, 'f', 1);
    }
    if (v.currentA) {
        bat << QStringLiteral("%1 A").arg(*v.currentA, 0, 'f', 1);
    }
    battery_->setText(bat.isEmpty() ? QStringLiteral("—") : bat.join(QStringLiteral(" · ")));
    QString g = QString::fromStdString(mv::gpsFixText(v.gpsFix));
    if (v.satellites) {
        g += QStringLiteral(" · %1 satellites").arg(*v.satellites);
    }
    if (v.hdop) {
        g += QStringLiteral(" · HDOP %1").arg(*v.hdop, 0, 'f', 1);
    }
    gps_->setText(g);
    if (v.home && v.hasPosition()) {
        const double d = mv::distanceM(*v.lat, *v.lon, v.home->lat, v.home->lon);
        const double b = mv::bearingDeg(*v.lat, *v.lon, v.home->lat, v.home->lon);
        home_->setText(QStringLiteral("%1 at %2").arg(distance(d), degrees(b)));
    } else {
        home_->setText(v.home ? QStringLiteral("Set") : QStringLiteral("Not set"));
    }
    if (v.armedAtMs) {
        const qint64 s = (QDateTime::currentMSecsSinceEpoch() - *v.armedAtMs) / 1000;
        flightTime_->setText(QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0')));
    } else {
        flightTime_->setText(QStringLiteral("—"));
    }
    position_->setText(v.hasPosition() ? coordText(*v.lat, *v.lon) : QStringLiteral("No position yet"));
    const auto names = mv::modeNames(v.autopilot, v.airframe);
    QStringList want;
    for (const std::string& n : names) {
        want << QString::fromStdString(n);
    }
    QStringList have;
    for (int i = 0; i < modes_->count(); ++i) {
        have << modes_->itemText(i);
    }
    if (want != have) {
        const QString keep = modes_->currentText();
        modes_->clear();
        modes_->addItems(want);
        const int at = modes_->findText(keep.isEmpty() ? QString::fromStdString(v.mode) : keep);
        if (at >= 0) {
            modes_->setCurrentIndex(at);
        }
    }
    arm_->setText(v.armed ? QStringLiteral("Disarm") : QStringLiteral("Arm"));
    refreshActions();
    refreshMap();
    pushOverlay();
}

void UasPane::pushOverlay() {
    const mv::VehicleState& v = link_->vehicle();
    QStringList top;
    QStringList bottom;
    if (link_->open()) {
        QString head = QStringLiteral("%1  %2  %3").arg(callsign(), QString::fromStdString(v.mode),
                                                         v.armed ? QStringLiteral("ARMED") : QStringLiteral("DISARMED"));
        if (link_->state() == MavLink::State::Lost) {
            head += QStringLiteral("  LINK LOST");
        }
        top << head;
        QStringList fly;
        if (v.altMslM && groundUnder_) {
            fly << QStringLiteral("ALT %1 AGL").arg(altitude(*v.altMslM - *groundUnder_));
        } else if (v.altRelM) {
            fly << QStringLiteral("ALT %1 REL").arg(altitude(*v.altRelM));
        }
        if (v.groundspeedMps) {
            fly << QStringLiteral("GS %1").arg(speed(*v.groundspeedMps));
        }
        if (v.headingDeg) {
            fly << QStringLiteral("HDG %1").arg(degrees(*v.headingDeg));
        }
        if (v.batteryPct) {
            fly << QStringLiteral("BAT %1%").arg(*v.batteryPct);
        }
        if (!fly.isEmpty()) {
            top << fly.join(QStringLiteral("  "));
        }
        if (spi_ && v.hasPosition()) {
            bottom << QStringLiteral("SPI %1  %2, %3")
                          .arg(QString::fromStdString(geo::toMgrs(spi_->lat, spi_->lon)))
                          .arg(spi_->lat, 0, 'f', 5)
                          .arg(spi_->lon, 0, 'f', 5);
            bottom << QStringLiteral("SLANT %1  BRG %2  ELEV %3 MSL")
                          .arg(distance(spi_->slantRangeM), degrees(mv::bearingDeg(*v.lat, *v.lon, spi_->lat, spi_->lon)),
                               altitude(spi_->groundMslM));
        }
    }
    emit overlayChanged(top, bottom);
}

void UasPane::refreshActions() {
    const bool ready = link_->ready();
    const mv::VehicleState& v = link_->vehicle();
    const mv::Target t = v.target();
    const bool fly = mv::flies(v.airframe);
    actTakeoff->setEnabled(ready && fly && !mv::takeoffCommands(t, 10.0).empty());
    actHold->setEnabled(ready && !mv::holdCommands(t).empty());
    actGoHere->setEnabled(ready && v.hasPosition() && !mv::goToCommands(t, 0, 0, 10).empty());
    actOrbit->setEnabled(ready && v.hasPosition() && !mv::orbitCommands(t, 0, 0, 50, 10).empty());
    actReturn->setEnabled(ready && !mv::returnCommands(t).empty());
    actLand->setEnabled(ready && fly && !mv::landCommands(t).empty());
    actSendRoute->setEnabled(ready && !route_.empty() && !link_->uploading());
    actStartRoute->setEnabled(ready && !link_->uploading());
    actLookHere->setEnabled(ready);
    actPhoto->setEnabled(ready);
    actMarkSpi->setEnabled(spi_.has_value());
    actVideo->setEnabled(!videoUrl_->text().trimmed().isEmpty());
    setMode_->setEnabled(ready && modes_->count() > 0);
    applySpeed_->setEnabled(ready);
    arm_->setEnabled(ready);
    takeoffAlt_->setEnabled(fly || !ready);
    if (ready && !mv::flies(v.airframe)) {
        actOrbit->setToolTip(QStringLiteral("Not for a ground vehicle"));
    } else if (ready && mv::orbitCommands(t, 0, 0, 50, 10).empty()) {
        actOrbit->setToolTip(QStringLiteral("This autopilot has no orbit command; add an orbit point to a route instead"));
    }
}

void UasPane::refreshMap() {
    if (!hooks_.showPoints || !hooks_.showLines) {
        return;
    }
    const mv::VehicleState& v = link_->vehicle();
    std::vector<LivePoint> points;
    if (link_->open() && v.hasPosition()) {
        LivePoint p;
        p.lat = *v.lat;
        p.lon = *v.lon;
        p.name = callsign();
        p.colour = link_->state() == MavLink::State::Lost ? QStringLiteral("#9ca3af") : QStringLiteral("#f97316");
        p.icon = QStringLiteral("uas:%1").arg(p.colour);
        p.course = v.headingDeg;
        p.description = QStringLiteral("%1 · %2").arg(QString::fromStdString(v.mode),
                                                     v.altRelM ? altitude(*v.altRelM) : QStringLiteral("—"));
        points.push_back(p);
        if (v.home) {
            LivePoint h;
            h.lat = v.home->lat;
            h.lon = v.home->lon;
            h.name = QStringLiteral("Launch");
            h.colour = QStringLiteral("#f97316");
            h.icon = QStringLiteral("uas-home:#f97316");
            points.push_back(h);
        }
        if (spi_) {
            LivePoint s;
            s.lat = spi_->lat;
            s.lon = spi_->lon;
            s.name = QStringLiteral("%1 SPI").arg(callsign());
            s.colour = QStringLiteral("#22d3ee");
            s.icon = QStringLiteral("uas-spi:#22d3ee");
            points.push_back(s);
        }
    }
    hooks_.showPoints(QString::fromLatin1(kLayer), points);
    std::vector<LiveLine> track;
    if (track_.size() >= 2) {
        LiveLine l;
        l.name = QStringLiteral("%1 track").arg(callsign());
        l.parts.push_back(lonLat(track_));
        track.push_back(std::move(l));
    }
    hooks_.showLines(QString::fromLatin1(kTrackLayer), track, QColor(QStringLiteral("#f97316")), 2.0);
    std::vector<LiveLine> fp;
    if (link_->open() && footprint_.size() == 4 && v.hasPosition()) {
        LiveLine l;
        l.name = QStringLiteral("%1 sensor footprint").arg(callsign());
        LatLonPath ring(footprint_.begin(), footprint_.end());
        ring.push_back(footprint_.front());
        l.parts.push_back(lonLat(ring));
        if (spi_) {
            l.parts.push_back({{*v.lon, *v.lat}, {spi_->lon, spi_->lat}});
        }
        fp.push_back(std::move(l));
    }
    hooks_.showLines(QString::fromLatin1(kFootprintLayer), fp, QColor(QStringLiteral("#22d3ee")), 1.5);
}

void UasPane::refreshRoute() {
    std::vector<LiveLine> lines;
    std::vector<LivePoint> points;
    if (!route_.empty()) {
        LiveLine l;
        l.name = routeIsSurvey_ ? QStringLiteral("UAS search lines") : QStringLiteral("UAS route");
        l.parts.push_back(lonLat(route_));
        lines.push_back(std::move(l));
        if (!routeIsSurvey_ || route_.size() <= 40) {
            for (std::size_t i = 0; i < route_.size(); ++i) {
                LivePoint p;
                p.lat = route_[i].first;
                p.lon = route_[i].second;
                p.name = QString::number(i + 1);
                p.colour = QStringLiteral("#facc15");
                points.push_back(p);
            }
        }
    }
    if (surveyArea_.size() >= 3) {
        LiveLine a;
        a.name = QStringLiteral("UAS search area");
        auto ring = surveyArea_;
        ring.push_back(surveyArea_.front());
        a.parts.push_back(lonLat(ring));
        lines.push_back(std::move(a));
    }
    if (hooks_.showLines) {
        hooks_.showLines(QString::fromLatin1(kRouteLayer), lines, QColor(QStringLiteral("#facc15")), 2.0);
    }
    if (hooks_.showPoints) {
        hooks_.showPoints(QString::fromLatin1(kRoutePointsLayer), points);
    }
    if (route_.empty()) {
        routeSummary_->setText(QStringLiteral("No route."));
    } else {
        const double length = mv::pathLengthM(route_);
        const double minutes = length / std::max(routeSpeed_->value(), 0.5) / 60.0;
        routeSummary_->setText(QStringLiteral("%1 points · %2 · about %3 min at %4")
                                   .arg(route_.size())
                                   .arg(distance(length))
                                   .arg(std::max(1L, std::lround(minutes)))
                                   .arg(speed(routeSpeed_->value())));
    }
    refreshActions();
}

void UasPane::updateSensor() {
    const mv::VehicleState& v = link_->vehicle();
    if (sensorBusy_ || !hooks_.elevations || !v.hasPosition() || !v.altMslM) {
        return;
    }
    mv::SensorPose pose;
    pose.lat = *v.lat;
    pose.lon = *v.lon;
    pose.altMslM = *v.altMslM;
    pose.headingDeg = v.headingDeg.value_or(0.0);
    pose.pitchDeg = v.gimbalPitchDeg.value_or(fixedTilt_->value());
    pose.yawDeg = v.gimbalYawDeg.value_or(0.0);
    pose.yawInEarthFrame = v.gimbalYawDeg.has_value() && v.gimbalYawEarth;
    pose.hfovDeg = hfov_->value();
    pose.vfovDeg = vfov_->value();
    const auto rays = mv::sensorRays(pose);
    sensorAzimuth_ = rays[0].azimuthDeg;
    sensorElevation_ = rays[0].elevationDeg;
    const double agl = std::max(*v.altMslM - groundUnder_.value_or(v.home ? v.home->altMslM : *v.altMslM - 50.0), 10.0);
    std::vector<std::vector<mv::RaySample>> samples;
    LatLonPath query{{pose.lat, pose.lon}};
    double finest = 1e9;
    for (const mv::Ray& ray : rays) {
        double range = 8000.0;
        if (ray.elevationDeg < -1.0) {
            range = std::clamp(3.0 * agl / std::sin(-ray.elevationDeg * 3.14159265358979 / 180.0), 300.0, 8000.0);
        }
        finest = std::min(finest, range / static_cast<double>(kRaySamples));
        samples.push_back(mv::raySamples(pose, ray, range, kRaySamples));
        for (const mv::RaySample& s : samples.back()) {
            query.emplace_back(s.lat, s.lon);
        }
    }
    sensorBusy_ = true;
    QPointer<UasPane> self(this);
    hooks_.elevations(std::move(query), std::max(finest, 5.0), [self, pose, samples](std::vector<double> ground) {
        if (!self) {
            return;
        }
        self->sensorBusy_ = false;
        std::size_t need = 1;
        for (const auto& s : samples) {
            need += s.size();
        }
        if (ground.size() != need) {
            return;
        }
        if (!std::isnan(ground.front())) {
            self->groundUnder_ = ground.front();
        }
        std::size_t at = 1;
        std::vector<mv::LatLon> corners;
        std::optional<mv::GroundHit> centre;
        for (std::size_t r = 0; r < samples.size(); ++r) {
            const std::vector<double> part(ground.begin() + static_cast<std::ptrdiff_t>(at),
                                           ground.begin() + static_cast<std::ptrdiff_t>(at + samples[r].size()));
            at += samples[r].size();
            const auto hit = mv::firstHit(pose, samples[r], part);
            if (r == 0) {
                centre = hit;
            } else if (hit) {
                corners.emplace_back(hit->lat, hit->lon);
            } else if (!samples[r].empty()) {
                corners.emplace_back(samples[r].back().lat, samples[r].back().lon);
            }
        }
        self->spi_ = centre;
        self->footprint_ = corners;
        if (centre) {
            self->spiText_->setText(QStringLiteral("%1\n%2 away, %3 slant, bearing %4\nground %5 MSL")
                                        .arg(self->coordText(centre->lat, centre->lon), self->distance(centre->groundRangeM),
                                             self->distance(centre->slantRangeM),
                                             degrees(mv::bearingDeg(pose.lat, pose.lon, centre->lat, centre->lon)),
                                             self->altitude(centre->groundMslM)));
        } else {
            self->spiText_->setText(QStringLiteral("Above the horizon, or beyond the terrain that is loaded."));
        }
        self->refreshActions();
        self->refreshMap();
        self->pushOverlay();
    });
}

void UasPane::share() {
    const mv::VehicleState& v = link_->vehicle();
    if (!hooks_.shareCot || !v.hasPosition()) {
        return;
    }
    const std::int64_t now = QDateTime::currentMSecsSinceEpoch();
    cot::Uas u;
    u.uid = uid().toStdString();
    u.callsign = callsign().toStdString();
    u.cotType = cotType();
    u.lat = *v.lat;
    u.lon = *v.lon;
    u.hae = v.altMslM.value_or(0.0);
    u.courseDeg = v.headingDeg;
    u.speedMps = v.groundspeedMps;
    u.battery = v.batteryPct;
    u.videoUrl = videoUrl_->text().trimmed().toStdString();
    u.remarks = QStringLiteral("%1 %2, %3 · UAS Tool")
                    .arg(QString::fromStdString(mv::autopilotName(v.autopilot)),
                         QString::fromStdString(mv::airframeName(v.airframe)), QString::fromStdString(v.mode))
                    .toStdString();
    cot::UasSensor sensor;
    sensor.azimuthDeg = sensorAzimuth_;
    sensor.elevationDeg = sensorElevation_;
    sensor.fovDeg = hfov_->value();
    sensor.vfovDeg = vfov_->value();
    sensor.rangeM = spi_ ? spi_->slantRangeM : 0.0;
    u.sensor = sensor;
    bool sent = hooks_.shareCot(cot::buildUasCot(u, now));
    if (spi_) {
        cot::Spi s;
        s.uid = u.uid + ".SPI1";
        s.callsign = u.callsign + " SPI";
        s.parentUid = u.uid;
        s.parentType = u.cotType;
        s.lat = spi_->lat;
        s.lon = spi_->lon;
        s.hae = spi_->groundMslM;
        sent = hooks_.shareCot(cot::buildSpiCot(s, now)) || sent;
    }
    shared_ = shared_ || sent;
    shareStatus_->setText(sent ? QStringLiteral("Shared with TAK as %1.").arg(callsign())
                               : QStringLiteral("Not shared: no TAK server or nearby TAK is connected."));
}

void UasPane::withdraw() {
    if (!shared_ || !hooks_.shareCot) {
        return;
    }
    const std::int64_t now = QDateTime::currentMSecsSinceEpoch();
    const std::string id = uid().toStdString();
    hooks_.shareCot(cot::buildTakDeleteCot(id, now));
    hooks_.shareCot(cot::buildTakDeleteCot(id + ".SPI1", now));
    shared_ = false;
}

void UasPane::command(std::vector<mv::Outgoing> sequence, const QString& what) {
    if (!link_->ready()) {
        message_->setText(QStringLiteral("%1: the aircraft is not connected.").arg(what));
        return;
    }
    if (sequence.empty()) {
        message_->setText(QStringLiteral("%1: this aircraft has no command for that.").arg(what));
        return;
    }
    message_->setText(QStringLiteral("%1…").arg(what));
    if (hooks_.log) {
        hooks_.log(QStringLiteral("UAS %1").arg(what));
    }
    link_->run(std::move(sequence), what);
}

bool UasPane::confirm(const QString& title, const QString& text) {
    return QMessageBox::question(window(), title, text, QMessageBox::Yes | QMessageBox::No, QMessageBox::No) ==
           QMessageBox::Yes;
}

void UasPane::takeoff() {
    const mv::VehicleState& v = link_->vehicle();
    if (!confirm(QStringLiteral("Takeoff"),
                 QStringLiteral("%1 and climb to %2 above the launch point?")
                     .arg(v.armed ? QStringLiteral("Take off") : QStringLiteral("Arm, take off"), altitude(takeoffAlt_->value())))) {
        return;
    }
    command(mv::takeoffCommands(v.target(), takeoffAlt_->value()), QStringLiteral("Takeoff"));
}

double UasPane::targetAltitude() const {
    const mv::VehicleState& v = link_->vehicle();
    if (v.inAir() && v.altRelM && *v.altRelM > 2.0) {
        return *v.altRelM;
    }
    return goAlt_->value();
}

void UasPane::goHere() {
    if (!hooks_.pickPoint) {
        return;
    }
    QPointer<UasPane> self(this);
    hooks_.pickPoint(QStringLiteral("Click where the aircraft should go"), [self](double lat, double lon) {
        if (!self) {
            return;
        }
        const double alt = self->goAlt_->value();
        self->command(mv::goToCommands(self->link_->vehicle().target(), lat, lon, alt),
                      QStringLiteral("Go Here at %1").arg(self->altitude(alt)));
    });
}

void UasPane::orbit() {
    if (!hooks_.pickPoint) {
        return;
    }
    QPointer<UasPane> self(this);
    hooks_.pickPoint(QStringLiteral("Click the point to orbit"), [self](double lat, double lon) {
        if (!self) {
            return;
        }
        const double radius = self->orbitRadius_->value();
        self->command(mv::orbitCommands(self->link_->vehicle().target(), lat, lon, radius, self->targetAltitude()),
                      QStringLiteral("Orbit %1").arg(self->distance(radius)));
    });
}

void UasPane::land() {
    if (!confirm(QStringLiteral("Land"), QStringLiteral("Land the aircraft now?"))) {
        return;
    }
    command(mv::landCommands(link_->vehicle().target()), QStringLiteral("Land"));
}

void UasPane::startRoute() {
    const mv::VehicleState& v = link_->vehicle();
    if (!confirm(QStringLiteral("Start Route"),
                 v.armed ? QStringLiteral("Fly the route loaded in the aircraft?")
                         : QStringLiteral("Arm and fly the route loaded in the aircraft? It takes off by itself."))) {
        return;
    }
    command(mv::startMissionCommands(v.target()), QStringLiteral("Start Route"));
}

void UasPane::sendRoute() {
    if (route_.empty() || !link_->ready()) {
        return;
    }
    const mv::VehicleState& v = link_->vehicle();
    const mv::Target t = v.target();
    const double alt = routeAlt_->value();
    const auto finish = [this, t](std::vector<double> rel) {
        mv::RoutePlan plan;
        for (std::size_t i = 0; i < route_.size(); ++i) {
            mv::RoutePoint p;
            p.lat = route_[i].first;
            p.lon = route_[i].second;
            p.altRelM = rel[i];
            plan.points.push_back(p);
        }
        plan.takeoffAltRelM = std::min(takeoffAlt_->value(), rel.front());
        plan.speedMps = routeSpeed_->value();
        plan.end = static_cast<mv::EndAction>(routeEnd_->currentData().toInt());
        plan.includeTakeoff = mv::flies(t.airframe);
        const mv::VehicleState& now = link_->vehicle();
        if (now.home) {
            plan.home = std::make_pair(now.home->lat, now.home->lon);
        } else if (now.hasPosition()) {
            plan.home = std::make_pair(*now.lat, *now.lon);
        }
        link_->uploadRoute(mv::buildMission(link_->vehicle().target(), plan));
        refreshActions();
    };
    if (routeRef_->currentData().toString() != QStringLiteral("ground")) {
        finish(std::vector<double>(route_.size(), alt));
        return;
    }
    if (!v.home || !hooks_.elevations) {
        routeStatus_->setText(QStringLiteral("The aircraft has no launch point yet, so heights above ground cannot be worked out."));
        return;
    }
    routeStatus_->setText(QStringLiteral("Reading the ground under the route…"));
    LatLonPath query = route_;
    query.emplace_back(v.home->lat, v.home->lon);
    const double launchMsl = v.home->altMslM;
    QPointer<UasPane> self(this);
    hooks_.elevations(std::move(query), 10.0, [self, alt, launchMsl, finish](std::vector<double> ground) {
        if (!self) {
            return;
        }
        if (ground.size() != self->route_.size() + 1) {
            self->routeStatus_->setText(QStringLiteral("The route changed while the ground was read. Send it again."));
            return;
        }
        const double launchGround = std::isnan(ground.back()) ? launchMsl : ground.back();
        std::vector<double> rel;
        for (std::size_t i = 0; i < self->route_.size(); ++i) {
            if (std::isnan(ground[i])) {
                self->routeStatus_->setText(
                    QStringLiteral("No elevation under point %1. Load terrain there, or measure above launch.").arg(i + 1));
                return;
            }
            rel.push_back(ground[i] + alt - launchGround);
        }
        finish(rel);
    });
}

void UasPane::drawRoute() {
    if (!hooks_.pickPath) {
        return;
    }
    emit openRequested();
    QPointer<UasPane> self(this);
    hooks_.pickPath(false, [self](LatLonPath path) {
        if (!self || path.empty()) {
            return;
        }
        self->route_ = std::move(path);
        self->surveyArea_.clear();
        self->routeIsSurvey_ = false;
        self->routeStatus_->setText(QStringLiteral("Route drawn. Send Route loads it into the aircraft."));
        self->refreshRoute();
    });
}

void UasPane::surveyArea() {
    if (!hooks_.pickPath) {
        return;
    }
    emit openRequested();
    QPointer<UasPane> self(this);
    hooks_.pickPath(true, [self](LatLonPath area) {
        if (!self || area.size() < 3) {
            return;
        }
        self->surveyArea_ = std::move(area);
        self->routeIsSurvey_ = true;
        self->buildSurvey();
        self->refreshRoute();
    });
}

void UasPane::buildSurvey() {
    if (surveyArea_.size() < 3) {
        return;
    }
    double angle = lineAngle_->value();
    if (angle < 0) {
        double longest = -1.0;
        for (std::size_t i = 0; i < surveyArea_.size(); ++i) {
            const auto& a = surveyArea_[i];
            const auto& b = surveyArea_[(i + 1) % surveyArea_.size()];
            const double d = mv::distanceM(a.first, a.second, b.first, b.second);
            if (d > longest) {
                longest = d;
                angle = mv::bearingDeg(a.first, a.second, b.first, b.second);
            }
        }
    }
    const double spacing = mv::surveySpacingM(routeAlt_->value(), hfov_->value(), overlap_->value() / 100.0);
    route_ = mv::surveyLines(surveyArea_, spacing, angle);
    routeStatus_->setText(route_.empty() ? QStringLiteral("That area is too small or too large for search lines.")
                                         : QStringLiteral("Search lines %1 apart. Send Route loads them into the aircraft.")
                                               .arg(distance(spacing)));
}

void UasPane::lookHere() {
    if (!hooks_.pickPoint) {
        return;
    }
    QPointer<UasPane> self(this);
    hooks_.pickPoint(QStringLiteral("Click what the camera should look at"), [self](double lat, double lon) {
        if (!self || !self->hooks_.elevations) {
            return;
        }
        self->hooks_.elevations({{lat, lon}}, 10.0, [self, lat, lon](std::vector<double> h) {
            if (!self) {
                return;
            }
            const double alt = h.size() == 1 && !std::isnan(h[0]) ? h[0] : self->link_->vehicle().home.value_or(mv::HomePosition{}).altMslM;
            self->command(mv::lookAtCommands(self->link_->vehicle().target(), lat, lon, alt), QStringLiteral("Look Here"));
        });
    });
}

void UasPane::markSpi() {
    if (!spi_ || !hooks_.addPoint) {
        return;
    }
    const QString name = QStringLiteral("%1 sighting %2").arg(callsign(), QDateTime::currentDateTimeUtc().toString(QStringLiteral("HHmm'Z'")));
    hooks_.addPoint(spi_->lat, spi_->lon, name);
}

void UasPane::watchVideo() {
    const QString url = videoUrl_->text().trimmed();
    if (url.isEmpty()) {
        return;
    }
    QSettings().setValue(QStringLiteral("uas/video"), url);
    if (hooks_.playVideo) {
        hooks_.playVideo(url);
        return;
    }
    if (!openExternal(QUrl(url)) && hooks_.alert) {
        hooks_.alert(QStringLiteral("Video"),
                     QStringLiteral("No video player on this computer opens %1. VLC plays RTSP, UDP and SRT streams.").arg(url));
    }
}

void UasPane::saveTrack() {
    if (track_.size() < 2 || !hooks_.saveTrack) {
        trackStatus_->setText(QStringLiteral("Nothing flown yet."));
        return;
    }
    const QString name = QStringLiteral("%1 flight %2").arg(callsign(), QDateTime::currentDateTime().toString(QStringLiteral("yyyy-MM-dd HHmm")));
    hooks_.saveTrack(name, track_);
    trackStatus_->setText(QStringLiteral("Saved as the layer “%1”, %2 long.").arg(name, distance(mv::pathLengthM(track_))));
}

QString UasPane::distance(double metres) const {
    return QString::fromStdString(geo::formatDistance(metres, !hooks_.metric || hooks_.metric()));
}

QString UasPane::altitude(double metres) const {
    if (!hooks_.metric || hooks_.metric()) {
        return QStringLiteral("%1 m").arg(std::lround(metres));
    }
    return QStringLiteral("%1 ft").arg(std::lround(metres / 0.3048));
}

QString UasPane::speed(double mps) const {
    if (!hooks_.metric || hooks_.metric()) {
        return QStringLiteral("%1 m/s").arg(mps, 0, 'f', 1);
    }
    return QStringLiteral("%1 mph").arg(mps * 2.2369362921, 0, 'f', 1);
}

QString UasPane::coordText(double lat, double lon) const {
    return QStringLiteral("%1, %2\n%3")
        .arg(lat, 0, 'f', 6)
        .arg(lon, 0, 'f', 6)
        .arg(QString::fromStdString(geo::toMgrs(lat, lon)));
}

QString UasPane::callsign() const {
    const QString c = callsign_ != nullptr ? callsign_->text().trimmed() : QString();
    if (!c.isEmpty()) {
        return c;
    }
    return QStringLiteral("UAS-%1").arg(std::max<int>(link_->vehicle().sys, 1));
}

QString UasPane::uid() const {
    QSettings s;
    QString base = s.value(QStringLiteral("uas/uid")).toString();
    if (base.isEmpty()) {
        base = QUuid::createUuid().toString(QUuid::WithoutBraces).left(8);
        s.setValue(QStringLiteral("uas/uid"), base);
    }
    return QStringLiteral("UAS-%1-%2").arg(base).arg(link_->vehicle().sys);
}

std::string UasPane::cotType() const {
    switch (link_->vehicle().airframe) {
        case mv::Airframe::FixedWing:
        case mv::Airframe::Vtol: return "a-f-A-M-F-Q";
        case mv::Airframe::Rover: return "a-f-G-E-V";
        case mv::Airframe::Boat: return "a-f-S";
        case mv::Airframe::Submarine: return "a-f-U";
        default: return "a-f-A-M-H-Q";
    }
}

}
