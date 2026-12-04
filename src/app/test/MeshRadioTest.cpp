#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QTcpServer>
#include <QTcpSocket>

#include <fstream>
#include <functional>
#include <string>
#include <variant>
#include <vector>

#include "MeshRadio.h"

namespace mt = sa::meshtastic;
using sa::app::MeshRadio;

namespace {

QCoreApplication& app() {
    static int argc = 1;
    static char name[] = "mesh_radio_test";
    static char* argv[] = {name, nullptr};
    static QCoreApplication a(argc, argv);
    return a;
}

const nlohmann::json& vectors() {
    static const nlohmann::json v = [] {
        std::ifstream in(std::string(SA_VECTORS_DIR) + "/meshtastic.json");
        return nlohmann::json::parse(in);
    }();
    return v;
}

QByteArray unhex(const std::string& hex) { return QByteArray::fromHex(QByteArray::fromStdString(hex)); }

bool waitFor(const std::function<bool()>& done, int ms = 8000) {
    QElapsedTimer t;
    t.start();
    while (!done() && t.elapsed() < ms) {
        app().processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

struct FakeNode {
    QTcpServer server;
    QTcpSocket* client = nullptr;
    QByteArray received;
    std::optional<std::uint32_t> wantConfig;
    std::vector<QByteArray> toRadioMessages;

    FakeNode() {
        REQUIRE(server.listen(QHostAddress::LocalHost, 0));
        QObject::connect(&server, &QTcpServer::newConnection, [this] {
            client = server.nextPendingConnection();
            QObject::connect(client, &QTcpSocket::readyRead, [this] { onBytes(client->readAll()); });
        });
    }

    void onBytes(const QByteArray& bytes) {
        received += bytes;
        int i = 0;
        while (true) {
            const int start = static_cast<int>(received.indexOf(QByteArray("\x94\xc3", 2), i));
            if (start < 0 || received.size() - start < 4) {
                break;
            }
            const int len = (static_cast<unsigned char>(received[start + 2]) << 8) | static_cast<unsigned char>(received[start + 3]);
            if (static_cast<int>(received.size()) - start - 4 < len) {
                break;
            }
            const QByteArray msg = received.mid(start + 4, len);
            toRadioMessages.push_back(msg);
            if (!msg.isEmpty() && static_cast<unsigned char>(msg[0]) == 0x18) {
                std::uint32_t id = 0;
                int shift = 0;
                for (int k = 1; k < msg.size(); ++k) {
                    const auto b = static_cast<unsigned char>(msg[k]);
                    id |= static_cast<std::uint32_t>(b & 0x7F) << shift;
                    shift += 7;
                    if ((b & 0x80) == 0) {
                        break;
                    }
                }
                wantConfig = id;
                replyToConfig(id);
            }
            i = start + 4 + len;
        }
        received = received.mid(i);
    }

    void replyToConfig(std::uint32_t id) {
        QByteArray stream = unhex(vectors()["stream"]["noise_prefix_hex"]);
        stream += unhex(vectors()["stream"]["from_radio_frames_hex"]);
        QByteArray done;
        done.append(static_cast<char>(0x38));
        std::uint32_t v = id;
        while (v >= 0x80) {
            done.append(static_cast<char>((v & 0x7F) | 0x80));
            v >>= 7;
        }
        done.append(static_cast<char>(v));
        stream.append(static_cast<char>(0x94));
        stream.append(static_cast<char>(0xC3));
        stream.append(static_cast<char>(0));
        stream.append(static_cast<char>(done.size()));
        stream += done;
        for (int k = 0; k < stream.size(); k += 37) {
            client->write(stream.mid(k, 37));
            client->flush();
        }
    }
};

}  // namespace

TEST_CASE("a Meshtastic node on TCP: handshake, every packet kind, and what we transmit") {
    app();
    FakeNode node;
    MeshRadio radio;
    std::vector<mt::Event> events;
    radio.onEvent = [&](const mt::Event& e) { events.push_back(e); };

    radio.openTcp(QStringLiteral("127.0.0.1"), node.server.serverPort());
    REQUIRE(waitFor([&] { return radio.ready(); }));
    REQUIRE(node.wantConfig.has_value());
    CHECK(*node.wantConfig != 123456u);

    CHECK(radio.myNode() == 0x0BADF00Du);
    CHECK(radio.nodeName(0xA1B2C3D4u) == QStringLiteral("Ridge Relay"));
    CHECK(radio.nodeName(0x01020304u) == QStringLiteral("!01020304"));

    int pli = 0, chat = 0, position = 0, text = 0, cot = 0;
    for (const auto& e : events) {
        if (const auto* p = std::get_if<mt::TakPliEvent>(&e)) {
            ++pli;
            CHECK(p->pli.callsign == "ALPHA");
        }
        if (std::holds_alternative<mt::TakChatEvent>(e)) ++chat;
        if (std::holds_alternative<mt::PositionEvent>(e)) ++position;
        if (std::holds_alternative<mt::TextEvent>(e)) ++text;
        if (std::holds_alternative<mt::CotXmlEvent>(e)) ++cot;
    }
    CHECK(pli == 1);
    CHECK(chat == 1);
    CHECK(position == 1);
    CHECK(text == 1);
    CHECK(cot == 1);

    const auto& pi = vectors()["encode"]["our_pli"]["input"];
    mt::OurPli ours;
    ours.callsign = pi["callsign"].get<std::string>();
    ours.uid = pi["uid"].get<std::string>();
    ours.role = pi["role"].get<int>();
    ours.team = pi["team"].get<int>();
    ours.battery = pi["battery"].get<std::uint32_t>();
    ours.lat = pi["lat"].get<double>();
    ours.lon = pi["lon"].get<double>();
    ours.altitude = pi["altitude"].get<double>();
    ours.speedMps = pi["speed"].get<double>();
    ours.courseDeg = pi["course"].get<double>();
    const std::size_t before = node.toRadioMessages.size();
    REQUIRE(radio.send(mt::Port::AtakPlugin, mt::encodeTakPli(ours)));
    REQUIRE(waitFor([&] { return node.toRadioMessages.size() > before; }));
    const QByteArray expected = unhex(vectors()["encode"]["our_pli"]["to_radio_frame_hex"]).mid(4);
    CHECK(node.toRadioMessages.back() == expected);

    CHECK_FALSE(radio.send(mt::Port::AtakPlugin, mt::Bytes(400, 1)));

    radio.close();
    CHECK(radio.state() == MeshRadio::State::Off);
}

TEST_CASE("a node that never answers times out with a reason instead of hanging") {
    app();
    QTcpServer silent;
    REQUIRE(silent.listen(QHostAddress::LocalHost, 0));
    MeshRadio radio;
    radio.openTcp(QStringLiteral("127.0.0.1"), silent.serverPort());
    REQUIRE(waitFor([&] { return radio.state() == MeshRadio::State::Syncing; }));
    REQUIRE(waitFor([&] { return radio.state() == MeshRadio::State::Off; }, MeshRadio::kSyncTimeoutMs + 5000));
    CHECK(radio.lastError().contains(QStringLiteral("No reply")));
}

TEST_CASE("nothing listening is a clean failure") {
    app();
    QTcpServer closed;
    REQUIRE(closed.listen(QHostAddress::LocalHost, 0));
    const quint16 port = closed.serverPort();
    closed.close();
    MeshRadio radio;
    radio.openTcp(QStringLiteral("127.0.0.1"), port);
    REQUIRE(waitFor([&] { return radio.state() == MeshRadio::State::Off; }));
    CHECK_FALSE(radio.lastError().isEmpty());
}
