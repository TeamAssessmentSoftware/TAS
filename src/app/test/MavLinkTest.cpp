#include <catch2/catch_test_macros.hpp>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QNetworkDatagram>
#include <QUdpSocket>

#include <cstring>
#include <functional>
#include <optional>
#include <variant>
#include <vector>

#include "MavLink.h"

namespace mv = sa::mavlink;
using sa::app::MavLink;

namespace {

QCoreApplication& app() {
    static int argc = 1;
    static char name[] = "mavlink_test";
    static char* argv[] = {name, nullptr};
    static QCoreApplication a(argc, argv);
    return a;
}

bool waitUntil(const std::function<bool()>& done, int ms = 5000) {
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

struct FakeVehicle {
    QUdpSocket socket;
    mv::Encoder enc{1, 1};
    mv::Parser parser;
    QHostAddress gcs;
    quint16 gcsPort = 0;
    std::vector<mv::Frame> heard;
    std::uint8_t ackResult = 0;
    bool answerMissions = true;
    std::vector<std::uint16_t> itemsReceived;
    std::uint16_t expected = 0;

    FakeVehicle() {
        REQUIRE(socket.bind(QHostAddress::LocalHost, 0));
        QObject::connect(&socket, &QUdpSocket::readyRead, [this] { read(); });
    }

    quint16 port() const { return socket.localPort(); }

    void send(std::uint32_t msgid, const mv::Bytes& payload) {
        if (gcsPort == 0) {
            return;
        }
        const auto b = enc.encode(msgid, payload);
        socket.writeDatagram(QByteArray(reinterpret_cast<const char*>(b.data()), static_cast<qsizetype>(b.size())), gcs,
                             gcsPort);
    }

    void heartbeat(std::uint32_t mode = 4) { send(mv::msg::Heartbeat, mv::heartbeatPayload(2, 3, 209, mode, 4)); }

    void requestItem(std::uint16_t seq) {
        mv::Bytes p(5, 0);
        p[0] = static_cast<std::uint8_t>(seq & 0xFF);
        p[1] = static_cast<std::uint8_t>(seq >> 8);
        p[2] = 255;
        p[3] = 190;
        send(mv::msg::MissionRequestInt, p);
    }

    void read() {
        while (socket.hasPendingDatagrams()) {
            const QNetworkDatagram d = socket.receiveDatagram();
            gcs = d.senderAddress();
            gcsPort = static_cast<quint16>(d.senderPort());
            const QByteArray data = d.data();
            parser.feed(reinterpret_cast<const std::uint8_t*>(data.constData()), static_cast<std::size_t>(data.size()));
            for (mv::Frame& f : parser.take()) {
                if (f.msgid == mv::msg::CommandLong) {
                    mv::Bytes ack(10, 0);
                    ack[0] = f.payload[28];
                    ack[1] = f.payload[29];
                    ack[2] = ackResult;
                    send(mv::msg::CommandAck, ack);
                } else if (f.msgid == mv::msg::MissionCount && answerMissions) {
                    expected = static_cast<std::uint16_t>(f.payload[0] | (f.payload[1] << 8));
                    requestItem(0);
                } else if (f.msgid == mv::msg::MissionItemInt && answerMissions) {
                    const auto seq = static_cast<std::uint16_t>(f.payload[28] | (f.payload[29] << 8));
                    itemsReceived.push_back(seq);
                    if (seq + 1 < expected) {
                        requestItem(static_cast<std::uint16_t>(seq + 1));
                    } else {
                        send(mv::msg::MissionAck, mv::Bytes{255, 190, 0, 0});
                    }
                }
                heard.push_back(std::move(f));
            }
        }
    }

    bool heardMsg(std::uint32_t id) const {
        for (const auto& f : heard) {
            if (f.msgid == id) {
                return true;
            }
        }
        return false;
    }
};

}

TEST_CASE("A MAVLink vehicle over UDP: heartbeat, telemetry, commands and a route") {
    app();
    FakeVehicle vehicle;
    MavLink link;
    link.openUdpPeer(QStringLiteral("127.0.0.1"), vehicle.port());
    CHECK(link.state() == MavLink::State::Waiting);
    REQUIRE(waitUntil([&] { return vehicle.heardMsg(mv::msg::Heartbeat); }));

    vehicle.heartbeat();
    REQUIRE(waitUntil([&] { return link.ready(); }));
    CHECK(link.vehicle().autopilot == mv::Autopilot::ArduPilot);
    CHECK(link.vehicle().airframe == mv::Airframe::Multirotor);
    CHECK(link.vehicle().mode == "Guided");
    CHECK(link.vehicle().armed);
    REQUIRE(waitUntil([&] { return vehicle.heardMsg(mv::msg::RequestDataStream); }));

    mv::Bytes pos(28, 0);
    const std::int32_t lat = 437410000;
    const std::int32_t lon = -1108024000;
    std::memcpy(pos.data() + 4, &lat, 4);
    std::memcpy(pos.data() + 8, &lon, 4);
    const std::int32_t rel = 42000;
    std::memcpy(pos.data() + 16, &rel, 4);
    vehicle.send(mv::msg::GlobalPositionInt, pos);
    REQUIRE(waitUntil([&] { return link.vehicle().hasPosition(); }));
    CHECK(link.vehicle().altRelM.value_or(0) == 42.0);

    std::optional<std::pair<bool, QString>> done;
    QObject::connect(&link, &MavLink::commandFinished, [&](const QString&, bool ok, const QString& detail) {
        done = std::make_pair(ok, detail);
    });
    REQUIRE(link.run(mv::takeoffCommands(link.vehicle().target(), 30.0), QStringLiteral("Takeoff")));
    REQUIRE(waitUntil([&] { return done.has_value(); }));
    CHECK(done->first);

    done.reset();
    vehicle.ackResult = 2;
    REQUIRE(link.run(mv::returnCommands(link.vehicle().target()), QStringLiteral("Return")));
    REQUIRE(waitUntil([&] { return done.has_value(); }));
    CHECK_FALSE(done->first);
    CHECK(done->second.contains(QStringLiteral("denied")));

    std::optional<bool> uploaded;
    QObject::connect(&link, &MavLink::routeFinished, [&](bool ok, const QString&) { uploaded = ok; });
    mv::RoutePlan plan;
    plan.points = {{43.74, -110.80, 50.0}, {43.75, -110.80, 50.0}};
    const auto items = mv::buildMission(link.vehicle().target(), plan);
    REQUIRE(link.uploadRoute(items));
    REQUIRE(waitUntil([&] { return uploaded.has_value(); }));
    CHECK(*uploaded);
    CHECK(vehicle.itemsReceived.size() == items.size());

    vehicle.socket.close();
    REQUIRE(waitUntil([&] { return link.state() == MavLink::State::Lost; }, 8000));
    link.close();
    CHECK(link.state() == MavLink::State::Off);
}

TEST_CASE("Commands are refused until a vehicle is heard") {
    app();
    MavLink link;
    CHECK_FALSE(link.run(mv::armCommands(mv::Target{}, true), QStringLiteral("Arm")));
    link.openUdpListen(0);
    CHECK_FALSE(link.ready());
    CHECK_FALSE(link.run(mv::armCommands(mv::Target{}, true), QStringLiteral("Arm")));
    link.close();
}
