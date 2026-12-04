#include <catch2/catch_approx.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QAction>
#include <QApplication>
#include <QElapsedTimer>
#include <QNetworkDatagram>
#include <QSettings>
#include <QTimer>
#include <QUdpSocket>

#include <algorithm>
#include <cstring>
#include <functional>
#include <map>
#include <string>
#include <vector>

#include "UasPane.h"

namespace mv = sa::mavlink;
using sa::app::LatLonPath;
using sa::app::LiveLine;
using sa::app::LivePoint;
using sa::app::UasHooks;
using sa::app::UasPane;

namespace {

QApplication& app() {
    static int argc = 1;
    static char name[] = "uas_pane_test";
    static char* argv[] = {name, nullptr};
    static QApplication a(argc, argv);
    return a;
}

bool waitUntil(const std::function<bool()>& done, int ms = 8000) {
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

template <typename T>
void put(mv::Bytes& b, std::size_t at, T v) {
    std::memcpy(b.data() + at, &v, sizeof(T));
}

struct Copter {
    QUdpSocket socket;
    mv::Encoder enc{1, 1};
    mv::Parser parser;
    QHostAddress gcs;
    quint16 gcsPort = 0;
    std::vector<std::uint16_t> commands;
    std::size_t items = 0;
    std::uint16_t expected = 0;
    bool routeAcked = false;
    QTimer tick;

    Copter() {
        REQUIRE(socket.bind(QHostAddress::LocalHost, 0));
        QObject::connect(&socket, &QUdpSocket::readyRead, [this] { read(); });
        tick.setInterval(200);
        QObject::connect(&tick, &QTimer::timeout, [this] { telemetry(); });
        tick.start();
    }

    void send(std::uint32_t id, const mv::Bytes& p) {
        if (gcsPort == 0) {
            return;
        }
        const auto b = enc.encode(id, p);
        socket.writeDatagram(QByteArray(reinterpret_cast<const char*>(b.data()), static_cast<qsizetype>(b.size())), gcs,
                             gcsPort);
    }

    void telemetry() {
        send(mv::msg::Heartbeat, mv::heartbeatPayload(2, 3, 209, 4, 4));
        mv::Bytes pos(28, 0);
        put<std::int32_t>(pos, 4, 437410000);
        put<std::int32_t>(pos, 8, -1108024000);
        put<std::int32_t>(pos, 12, 2120000);
        put<std::int32_t>(pos, 16, 120000);
        put<std::uint16_t>(pos, 26, 0);
        send(mv::msg::GlobalPositionInt, pos);
        mv::Bytes mount(20, 0);
        put<float>(mount, 8, -45.0F);
        send(mv::msg::MountOrientation, mount);
        mv::Bytes home(60, 0);
        put<std::int32_t>(home, 0, 437400000);
        put<std::int32_t>(home, 4, -1108000000);
        put<std::int32_t>(home, 8, 2000000);
        send(mv::msg::HomePosition, home);
    }

    void read() {
        while (socket.hasPendingDatagrams()) {
            const QNetworkDatagram d = socket.receiveDatagram();
            gcs = d.senderAddress();
            gcsPort = static_cast<quint16>(d.senderPort());
            const QByteArray data = d.data();
            parser.feed(reinterpret_cast<const std::uint8_t*>(data.constData()), static_cast<std::size_t>(data.size()));
            for (const mv::Frame& f : parser.take()) {
                if (f.msgid == mv::msg::CommandLong) {
                    const auto c = static_cast<std::uint16_t>(f.payload[28] | (f.payload[29] << 8));
                    commands.push_back(c);
                    mv::Bytes ack(10, 0);
                    ack[0] = f.payload[28];
                    ack[1] = f.payload[29];
                    send(mv::msg::CommandAck, ack);
                } else if (f.msgid == mv::msg::MissionCount) {
                    expected = static_cast<std::uint16_t>(f.payload[0] | (f.payload[1] << 8));
                    send(mv::msg::MissionRequestInt, mv::Bytes{0, 0, 255, 190, 0});
                } else if (f.msgid == mv::msg::MissionItemInt) {
                    const auto seq = static_cast<std::uint16_t>(f.payload[28] | (f.payload[29] << 8));
                    ++items;
                    if (seq + 1 < expected) {
                        const auto next = static_cast<std::uint16_t>(seq + 1);
                        send(mv::msg::MissionRequestInt,
                             mv::Bytes{static_cast<std::uint8_t>(next & 0xFF), static_cast<std::uint8_t>(next >> 8), 255, 190, 0});
                    } else {
                        send(mv::msg::MissionAck, mv::Bytes{255, 190, 0, 0});
                        routeAcked = true;
                    }
                }
            }
        }
    }
};

}

TEST_CASE("The UAS Tool flies a MAVLink copter: map, sensor point, TAK, survey route and commands") {
    app();
    QCoreApplication::setOrganizationName(QStringLiteral("sa-test"));
    QCoreApplication::setApplicationName(QStringLiteral("uas-pane-test"));
    QSettings().clear();

    std::map<QString, std::vector<LivePoint>> points;
    std::map<QString, std::vector<LiveLine>> lines;
    std::vector<std::string> cot;
    UasHooks hooks;
    hooks.showPoints = [&](const QString& layer, const std::vector<LivePoint>& p) { points[layer] = p; };
    hooks.showLines = [&](const QString& layer, const std::vector<LiveLine>& l, const QColor&, double) { lines[layer] = l; };
    hooks.clearLayer = [&](const QString& layer) {
        points.erase(layer);
        lines.erase(layer);
    };
    hooks.elevations = [](LatLonPath query, double, std::function<void(std::vector<double>)> done) {
        const std::size_t n = query.size();
        QTimer::singleShot(0, [n, done] { done(std::vector<double>(n, 2000.0)); });
    };
    hooks.shareCot = [&](const std::string& xml) {
        cot.push_back(xml);
        return true;
    };
    hooks.metric = [] { return true; };
    hooks.pickPath = [](bool area, std::function<void(LatLonPath)> done) {
        if (area) {
            done({{43.740, -110.805}, {43.740, -110.795}, {43.744, -110.795}, {43.744, -110.805}});
        } else {
            done({{43.741, -110.80}, {43.742, -110.80}});
        }
    };

    Copter copter;
    UasPane pane(std::move(hooks));
    CHECK_FALSE(pane.actHold->isEnabled());
    REQUIRE(pane.connectTo(QStringLiteral("udpout:127.0.0.1:%1").arg(copter.socket.localPort())));
    REQUIRE(waitUntil([&] { return pane.connected() && pane.link()->vehicle().hasPosition(); }));
    REQUIRE(waitUntil([&] { return pane.actGoHere->isEnabled(); }));
    CHECK(pane.actHold->isEnabled());
    CHECK_FALSE(pane.actOrbit->isEnabled());

    REQUIRE(waitUntil([&] { return pane.spi().has_value(); }));
    CHECK(pane.spi()->groundRangeM == Catch::Approx(120.0).margin(3.0));
    CHECK(pane.spi()->lat > 43.741);

    REQUIRE(waitUntil([&] {
        const auto it = points.find(QString::fromLatin1(UasPane::kLayer));
        return it != points.end() && it->second.size() == 3;
    }));
    const auto& shown = points[QString::fromLatin1(UasPane::kLayer)];
    CHECK(shown[0].icon.startsWith(QStringLiteral("uas:")));
    CHECK(shown[1].icon.startsWith(QStringLiteral("uas-home:")));
    CHECK(shown[2].icon.startsWith(QStringLiteral("uas-spi:")));
    REQUIRE(lines[QString::fromLatin1(UasPane::kFootprintLayer)].size() == 1);
    CHECK(lines[QString::fromLatin1(UasPane::kFootprintLayer)][0].parts.size() == 2);
    CHECK(lines[QString::fromLatin1(UasPane::kFootprintLayer)][0].parts[0].size() == 5);
    for (const auto& [lon, lat] : lines[QString::fromLatin1(UasPane::kFootprintLayer)][0].parts[0]) {
        CHECK(lon == Catch::Approx(-110.8).margin(0.05));
        CHECK(lat == Catch::Approx(43.74).margin(0.05));
    }
    const auto& sightLine = lines[QString::fromLatin1(UasPane::kFootprintLayer)][0].parts[1];
    REQUIRE(sightLine.size() == 2);
    CHECK(sightLine[1].first == Catch::Approx(pane.spi()->lon));
    CHECK(sightLine[1].second == Catch::Approx(pane.spi()->lat));

    REQUIRE(waitUntil([&] { return cot.size() >= 2; }));
    bool uas = false;
    bool spi = false;
    for (const std::string& x : cot) {
        uas = uas || (x.find("type=\"a-f-A-M-H-Q\"") != std::string::npos && x.find("<sensor ") != std::string::npos);
        spi = spi || x.find("type=\"b-m-p-s-p-i\"") != std::string::npos;
    }
    CHECK(uas);
    CHECK(spi);

    pane.actSurvey->trigger();
    REQUIRE(pane.actSendRoute->isEnabled());
    const auto& route = lines[QString::fromLatin1(UasPane::kRouteLayer)];
    REQUIRE(route.size() == 2);
    for (const LiveLine& line : route) {
        for (const auto& [lon, lat] : line.parts.at(0)) {
            CHECK(lon == Catch::Approx(-110.8).margin(0.01));
            CHECK(lat == Catch::Approx(43.742).margin(0.01));
        }
    }
    pane.actSendRoute->trigger();
    REQUIRE(waitUntil([&] { return copter.routeAcked; }));
    CHECK(copter.items > 6);

    pane.actHold->trigger();
    CHECK(std::find(copter.commands.begin(), copter.commands.end(), mv::cmd::DoSetMode) == copter.commands.end());
    REQUIRE(waitUntil([&] {
        return std::find(copter.commands.begin(), copter.commands.end(), mv::cmd::DoSetMode) != copter.commands.end();
    }));

    pane.actConnect->trigger();
    CHECK_FALSE(pane.connected());
    bool deleted = false;
    for (const std::string& x : cot) {
        deleted = deleted || x.find("t-x-d-d") != std::string::npos;
    }
    CHECK(deleted);
    QSettings().clear();
}
