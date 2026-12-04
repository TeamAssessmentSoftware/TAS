#include <catch2/catch_test_macros.hpp>

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDir>
#include <QElapsedTimer>
#include <QFile>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>

#include "MapData.h"

using sa::app::MapData;

TEST_CASE("map data downloads once, updates and refuses a wrong checksum") {
    int argc = 1;
    char name[] = "test";
    char* argv[] = {name, nullptr};
    QCoreApplication app(argc, argv);

    QByteArray body = "one";
    QByteArray sum = QCryptographicHash::hash(body, QCryptographicHash::Sha256).toHex();
    int downloads = 0;
    QTcpServer server;
    REQUIRE(server.listen(QHostAddress::LocalHost));
    QObject::connect(&server, &QTcpServer::newConnection, &server, [&] {
        QTcpSocket* s = server.nextPendingConnection();
        QObject::connect(s, &QTcpSocket::readyRead, s, [&, s] {
            const bool index = s->readAll().contains("index.json");
            downloads += index ? 0 : 1;
            const QByteArray out = index ? "{\"files\":[{\"file\":\"overlays.pmtiles\",\"sha256\":\"" + sum + "\"}]}" : body;
            s->write("HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Length: " + QByteArray::number(out.size()) + "\r\n\r\n" + out);
            s->disconnectFromHost();
        });
    });

    QTemporaryDir dir;
    MapData data(QUrl(QStringLiteral("http://127.0.0.1:%1/data/").arg(server.serverPort())), dir.path());
    int updates = 0;
    int problems = 0;
    QObject::connect(&data, &MapData::updated, &data, [&] { ++updates; });
    QObject::connect(&data, &MapData::message, &data, [&] { ++problems; });
    const auto run = [&](int ms) {
        data.update();
        QElapsedTimer t;
        t.start();
        const int before = updates + problems;
        while (t.elapsed() < ms && updates + problems == before) {
            QCoreApplication::processEvents(QEventLoop::AllEvents, 20);
        }
    };
    const auto content = [&] {
        QFile f(MapData::path(QStringLiteral("overlays.pmtiles"), QString(), dir.path()));
        return f.open(QIODevice::ReadOnly) ? f.readAll() : QByteArray();
    };

    CHECK(MapData::path(QStringLiteral("overlays.pmtiles"), QStringLiteral("none"), dir.path()) == QStringLiteral("none"));
    run(10000);
    CHECK(updates == 1);
    CHECK(content() == "one");

    run(500);
    CHECK(downloads == 1);

    body = "two";
    sum = QCryptographicHash::hash(body, QCryptographicHash::Sha256).toHex();
    run(10000);
    CHECK(updates == 2);
    CHECK(content() == "two");

    sum = QByteArray(64, '0');
    run(10000);
    CHECK(problems == 1);
    CHECK(content() == "two");
}
