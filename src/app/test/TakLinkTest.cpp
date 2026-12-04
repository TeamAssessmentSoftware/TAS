#include <catch2/catch_test_macros.hpp>

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QHostAddress>
#include <QTcpServer>
#include <QWebSocket>
#include <QWebSocketServer>

#include <functional>
#include <vector>

#include "TakLink.h"
#include "sa/cot/Cot.h"

namespace {

QCoreApplication& application() {
    static int argc = 1;
    static char arg0[] = "sa_tak_link_test";
    static char* argv[] = {arg0, nullptr};
    static QCoreApplication* app = new QCoreApplication(argc, argv);
    return *app;
}

bool waitFor(const std::function<bool()>& done, int ms = 5000) {
    QElapsedTimer clock;
    clock.start();
    while (!done() && clock.elapsed() < ms) {
        QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
    }
    return done();
}

struct Relay {
    QWebSocketServer server{QStringLiteral("relay"), QWebSocketServer::NonSecureMode};
    std::vector<QWebSocket*> clients;
    std::vector<QString> heard;

    Relay() {
        REQUIRE(server.listen(QHostAddress::LocalHost, 0));
        QObject::connect(&server, &QWebSocketServer::newConnection, [this] {
            QWebSocket* c = server.nextPendingConnection();
            clients.push_back(c);
            QObject::connect(c, &QWebSocket::textMessageReceived, [this](const QString& t) { heard.push_back(t); });
        });
    }

    QUrl url() const { return QUrl(QStringLiteral("ws://127.0.0.1:%1").arg(server.serverPort())); }
};

const char* kPli =
    "<event version=\"2.0\" uid=\"ANDROID-1\" type=\"a-f-G-U-C\" how=\"m-g\" time=\"2026-09-19T12:00:00Z\" "
    "start=\"2026-09-19T12:00:00Z\" stale=\"2099-01-01T00:00:00Z\"><point lat=\"43.74\" lon=\"-110.80\" hae=\"0\" "
    "ce=\"1\" le=\"1\"/><detail><contact callsign=\"HAWK\"/></detail></event>";

}  // namespace

TEST_CASE("the TAK link opens, hears CoT, drops its own echo, sends, and comes back after a drop") {
    application();
    Relay relay;
    sa::app::TakLink link;
    std::vector<sa::cot::Event> events;
    int opened = 0;
    QObject::connect(&link, &sa::app::TakLink::received, [&](const sa::cot::Event& e) { events.push_back(e); });
    QObject::connect(&link, &sa::app::TakLink::opened, [&] { ++opened; });

    link.start(relay.url());
    REQUIRE(waitFor([&] { return opened == 1 && relay.clients.size() == 1; }));
    CHECK(link.status() == sa::app::TakLink::Status::Open);

    relay.clients.back()->sendTextMessage(QString::fromLatin1(kPli));
    REQUIRE(waitFor([&] { return events.size() == 1; }));
    REQUIRE(std::holds_alternative<sa::cot::Detection>(events[0]));
    CHECK(std::get<sa::cot::Detection>(events[0]).callsign == "HAWK");

    sa::cot::Pli me;
    me.uid = "SA.ptest";
    me.callsign = "Tester";
    me.lat = 43.7;
    me.lon = -110.8;
    const QString mine = QString::fromStdString(sa::cot::buildPliCot(me, 1789000000000));
    relay.clients.back()->sendTextMessage(mine);
    waitFor([] { return false; }, 300);
    CHECK(events.size() == 1);

    REQUIRE(link.send(mine));
    REQUIRE(waitFor([&] { return relay.heard.size() == 1; }));
    CHECK(relay.heard[0] == mine);

    relay.clients.back()->close();
    REQUIRE(waitFor([&] { return link.status() == sa::app::TakLink::Status::Reconnecting; }));
    REQUIRE(waitFor([&] { return opened == 2; }, 8000));
    CHECK(link.status() == sa::app::TakLink::Status::Open);

    link.stop();
    CHECK(link.status() == sa::app::TakLink::Status::Closed);
    CHECK_FALSE(link.send(mine));
}

TEST_CASE("a TAK server that never answers fails the first attempt instead of retrying forever") {
    application();
    QTcpServer probe;
    REQUIRE(probe.listen(QHostAddress::LocalHost, 0));
    const quint16 port = probe.serverPort();
    probe.close();
    sa::app::TakLink link;
    QString reason;
    QObject::connect(&link, &sa::app::TakLink::firstAttemptFailed, [&](const QString& r) { reason = r; });
    link.start(QUrl(QStringLiteral("ws://127.0.0.1:%1").arg(port)));
    REQUIRE(waitFor([&] { return !reason.isEmpty(); }, 12000));
    CHECK(link.status() == sa::app::TakLink::Status::Closed);
}

TEST_CASE("a typed relay address gets the scheme and port the web app gives it") {
    using sa::app::TakLink;
    CHECK(TakLink::normaliseUrl(QStringLiteral("tak.example.org")) == QStringLiteral("ws://tak.example.org:8090"));
    CHECK(TakLink::normaliseUrl(QStringLiteral("tak.example.org/")) == QStringLiteral("ws://tak.example.org:8090"));
    CHECK(TakLink::normaliseUrl(QStringLiteral("wss://tak.example.org:443")) == QStringLiteral("wss://tak.example.org:443"));
    CHECK(TakLink::normaliseUrl(QStringLiteral("WSS://tak.example.org")) == QStringLiteral("WSS://tak.example.org:8090"));
    CHECK(TakLink::normaliseUrl(QStringLiteral("  ")).isEmpty());
}

TEST_CASE("reconnects back off exponentially with jitter in the top half, as the web app backs off") {
    using sa::app::TakLink;
    CHECK(TakLink::backoffDelay(0, 0.0) == 500);
    CHECK(TakLink::backoffDelay(0, 1.0) == 1000);
    CHECK(TakLink::backoffDelay(3, 0.5) == 6000);
    CHECK(TakLink::backoffDelay(10, 1.0) == 30000);
    CHECK(TakLink::backoffDelay(10, 0.0) == 15000);
}
