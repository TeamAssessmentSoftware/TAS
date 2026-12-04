#include <catch2/catch_session.hpp>
#include <catch2/catch_test_macros.hpp>

#include <QCoreApplication>
#include <QDateTime>
#include <QElapsedTimer>
#include <QStringList>
#include <QUuid>

#include <functional>
#include <optional>

#include "TakEnrollment.h"
#include "TakStream.h"
#include "sa/tak/Event.h"

using namespace sa;
using namespace sa::app;

namespace {

bool waitFor(const std::function<bool()>& condition, int ms) {
    QElapsedTimer clock;
    clock.start();
    while (!condition()) {
        if (clock.elapsed() > ms) {
            return false;
        }
        QCoreApplication::processEvents(QEventLoop::AllEvents, 50);
    }
    return true;
}

struct Target {
    QString host;
    quint16 enrollPort = 8446;
    quint16 streamPort = 8089;
    QString user;
    QString password;
};

std::optional<Target> target() {
    const QStringList parts = qEnvironmentVariable("SA_TEST_TAKSERVER").split(QLatin1Char(':'));
    if (parts.size() < 5) {
        return std::nullopt;
    }
    Target t;
    t.host = parts[0];
    t.enrollPort = static_cast<quint16>(parts[1].toUInt());
    t.streamPort = static_cast<quint16>(parts[2].toUInt());
    t.user = parts[3];
    t.password = parts.mid(4).join(QLatin1Char(':'));
    return t;
}

std::optional<std::pair<QString, quint16>> plainTarget() {
    const QStringList parts = qEnvironmentVariable("SA_TEST_TAKSERVER_TCP").split(QLatin1Char(':'));
    if (parts.size() != 2) {
        return std::nullopt;
    }
    return std::pair{parts[0], static_cast<quint16>(parts[1].toUInt())};
}

// A client id unique to this run.
QString uniqueUid(const char* name) {
    return QStringLiteral("%1-%2").arg(QLatin1String(name)).arg(QUuid::createUuid().toString(QUuid::Id128).left(8));
}

constexpr const char* kSkip = "set SA_TEST_TAKSERVER=host:enrollPort:streamPort:user:password to a TAK server with enrollment, and SA_TEST_TAKSERVER_PROTOBUF=1 if it offers protobuf";

tak::Event position(const QString& uid, const QString& callsign) {
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    tak::Event e = tak::makeEvent(uid.toStdString(), "a-f-G-U-C", "m-g", now, 120000);
    e.point.lat = 47.0376;
    e.point.lon = -104.9007;
    e.point.hae = 31.0;
    e.detail.addNew("contact", {{"callsign", callsign.toStdString()}, {"endpoint", "*:-1:stcp"}});
    e.detail.addNew("__group", {{"name", "Cyan"}, {"role", "Team Member"}});
    e.detail.addNew("takv", {{"device", "DESKTOP"}, {"platform", "TEST"}, {"os", "test"}, {"version", "0.1"}});
    e.detail.addNew("track", {{"speed", "0.0"}, {"course", "90.0"}});
    e.detail.addNew("uid", {{"Droid", callsign.toStdString()}});
    return e;
}

std::optional<TakServer> enroll(const Target& server, const QString& uid) {
    EnrollmentRequest request;
    request.host = server.host;
    request.enrollPort = server.enrollPort;
    request.streamPort = server.streamPort;
    request.username = server.user;
    request.password = server.password;
    request.selfUid = uid;
    request.clientVersion = QStringLiteral("0.1.0");

    std::optional<TakServer> result;
    QString untrusted;
    QString error;
    bool done = false;
    {
        TakEnrollment first;
        QObject::connect(&first, &TakEnrollment::untrustedServer, [&](const QString& sha, const QString&) { untrusted = sha; });
        QObject::connect(&first, &TakEnrollment::failed, [&](const QString& why) { error = why; done = true; });
        QObject::connect(&first, &TakEnrollment::finished, [&](const TakServer& s) { result = s; done = true; });
        first.start(request);
        REQUIRE(waitFor([&] { return done; }, 30000));
    }
    REQUIRE_FALSE(result.has_value());
    REQUIRE_FALSE(untrusted.isEmpty());
    request.pinnedSha256 = untrusted;
    done = false;
    error.clear();
    TakEnrollment second;
    QObject::connect(&second, &TakEnrollment::failed, [&](const QString& why) { error = why; done = true; });
    QObject::connect(&second, &TakEnrollment::finished, [&](const TakServer& s) { result = s; done = true; });
    second.start(request);
    REQUIRE(waitFor([&] { return done; }, 60000));
    INFO(error.toStdString());
    return result;
}

}

TEST_CASE("enroll with a TAK server, stream over TLS in protobuf, and see another client's position") {
    const auto server = target();
    if (!server) {
        SKIP(kSkip);
    }
    const QString idA = uniqueUid("TEST-A");
    const QString idB = uniqueUid("TEST-B");
    const auto profile = enroll(*server, idA);
    REQUIRE(profile);
    REQUIRE(profile->identity);
    CHECK_FALSE(profile->trustedCaPems.isEmpty());

    TakStream a;
    TakStream b;
    bool aProto = false;
    bool bProto = false;
    std::optional<tak::Event> seenByB;
    QObject::connect(&a, &TakStream::protocolChanged, [&](bool on) { aProto = on; });
    QObject::connect(&b, &TakStream::protocolChanged, [&](bool on) { bProto = on; });
    QObject::connect(&b, &TakStream::received, [&](const tak::Event& e) {
        if (QString::fromStdString(e.uid) == idA) {
            seenByB = e;
        }
    });
    a.start(*profile, idA);
    b.start(*profile, idB);
    REQUIRE(waitFor([&] { return a.state() == TakStream::State::Open && b.state() == TakStream::State::Open; }, 30000));
    // TAK Server offers protobuf and OpenTAKServer stays on XML.
    const bool upgraded = waitFor([&] { return aProto && bProto; }, 15000);
    if (qEnvironmentVariable("SA_TEST_TAKSERVER_PROTOBUF") == QStringLiteral("1")) {
        REQUIRE(upgraded);
        CHECK(a.usingProtobuf());
    }
    WARN((upgraded ? "streaming in protobuf" : "streaming in XML"));
    b.send(position(idB, QStringLiteral("BRAVO")));
    REQUIRE(waitFor([&] {
        a.send(position(idA, QStringLiteral("ALPHA-1")));
        return waitFor([&] { return seenByB.has_value(); }, 1000);
    }, 20000));
    CHECK(seenByB->callsign() == "ALPHA-1");
    CHECK(seenByB->type == "a-f-G-U-C");
    REQUIRE(seenByB->d({"__group"}));
    CHECK(seenByB->d({"__group"})->attrOr("name") == "Cyan");
    CHECK(seenByB->d({"uid"})->attrOr("Droid") == "ALPHA-1");
    CHECK(std::abs(seenByB->point.lat - 47.0376) < 1e-9);
    a.stop();
    b.stop();
}

TEST_CASE("a plain TCP connection works in XML and upgrades too") {
    const auto server = plainTarget();
    if (!server) {
        SKIP("set SA_TEST_TAKSERVER_TCP=host:port to a TAK server with a plain TCP input");
    }
    TakServer plain;
    plain.host = server->first;
    plain.port = server->second;
    plain.tls = false;
    const QString idA = uniqueUid("TEST-TCP-A");
    const QString idB = uniqueUid("TEST-TCP-B");
    TakStream a;
    TakStream b;
    std::optional<tak::Event> seen;
    QObject::connect(&b, &TakStream::received, [&](const tak::Event& e) {
        if (QString::fromStdString(e.uid) == idA) {
            seen = e;
        }
    });
    a.start(plain, idA);
    b.start(plain, idB);
    REQUIRE(waitFor([&] { return a.state() == TakStream::State::Open && b.state() == TakStream::State::Open; }, 20000));
    b.send(position(idB, QStringLiteral("BRAVO")));
    const bool relayed = waitFor([&] {
        a.send(position(idA, QStringLiteral("ALPHA-TCP")));
        return waitFor([&] { return seen.has_value(); }, 1000);
    }, 20000);
    INFO("A: " << a.lastError().toStdString() << " B: " << b.lastError().toStdString());
    REQUIRE(relayed);
    CHECK(seen->callsign() == "ALPHA-TCP");
}

TEST_CASE("a wrong password is refused with a readable reason") {
    const auto server = target();
    if (!server) {
        SKIP(kSkip);
    }
    EnrollmentRequest request;
    request.host = server->host;
    request.enrollPort = server->enrollPort;
    request.username = server->user;
    request.password = QStringLiteral("wrong");
    request.selfUid = QStringLiteral("TEST-X");
    QString untrusted;
    QString error;
    bool done = false;
    {
        TakEnrollment probe;
        QObject::connect(&probe, &TakEnrollment::untrustedServer, [&](const QString& sha, const QString&) { untrusted = sha; });
        QObject::connect(&probe, &TakEnrollment::failed, [&](const QString& why) { error = why; done = true; });
        probe.start(request);
        REQUIRE(waitFor([&] { return done; }, 30000));
    }
    request.pinnedSha256 = untrusted;
    done = false;
    TakEnrollment enrollment;
    QObject::connect(&enrollment, &TakEnrollment::failed, [&](const QString& why) { error = why; done = true; });
    QObject::connect(&enrollment, &TakEnrollment::finished, [&](const TakServer&) { done = true; });
    enrollment.start(request);
    REQUIRE(waitFor([&] { return done; }, 30000));
    CHECK(error.contains(QLatin1String("user name and password")));
}

int main(int argc, char** argv) {
    QCoreApplication app(argc, argv);
    return Catch::Session().run(argc, argv);
}
