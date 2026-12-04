#include <catch2/catch_test_macros.hpp>

#include <QByteArray>

#include <vector>

#include "TakMesh.h"

using sa::app::TakMesh;

namespace {

QByteArray streamFrame(const QByteArray& payload) {
    QByteArray out(1, static_cast<char>(0xbf));
    auto n = static_cast<quint32>(payload.size());
    do {
        auto b = static_cast<unsigned char>(n & 0x7fu);
        n >>= 7;
        if (n != 0) {
            b = static_cast<unsigned char>(b | 0x80u);
        }
        out.append(static_cast<char>(b));
    } while (n != 0);
    return out + payload;
}

}  // namespace

TEST_CASE("direct TCP: back-to-back CoT XML events are split and a partial tail is kept") {
    const QByteArray a = "<?xml version=\"1.0\"?><event uid=\"a\"><point/></event>";
    const QByteArray b = "<event uid=\"b\"><point/></event>";
    const auto [frames, rest] = TakMesh::split(a + b + "<event uid=\"c\"");
    REQUIRE(frames.size() == 2);
    CHECK(frames[0] == a);
    CHECK(frames[1] == b);
    CHECK(rest == QByteArray("<event uid=\"c\""));
}

TEST_CASE("direct TCP: TAK stream frames are split by their varint length") {
    const QByteArray first = streamFrame(QByteArray("\x01\x02\x03", 3));
    const QByteArray second = streamFrame(QByteArray(200, '\x07'));
    const QByteArray partial("\xbf\x05\x01", 3);
    const auto [frames, rest] = TakMesh::split(first + second + partial);
    REQUIRE(frames.size() == 2);
    CHECK(frames[0] == first);
    CHECK(frames[1].size() == 2 + 1 + 200);
    CHECK(rest == partial);
}

TEST_CASE("direct TCP: a mesh-framed message is held whole until the connection ends") {
    const QByteArray mesh("\xbf\x01\xbf\x0a\x02\x08\x01", 7);
    const auto [frames, rest] = TakMesh::split(mesh);
    CHECK(frames.empty());
    CHECK(rest == mesh);
}

TEST_CASE("local network: each interface advertises its own address as the direct endpoint") {
    const QByteArray pli("<event uid=\"SA.d1\"><detail><contact callsign=\"Staff\" endpoint=\"10.0.0.14:4242:tcp\"/>"
                         "<uid Droid=\"Staff\"/></detail></event>");
    const QByteArray out = TakMesh::withEndpointHost(pli, QHostAddress(QStringLiteral("192.168.43.20")));
    CHECK(out.contains("endpoint=\"192.168.43.20:4242:tcp\""));
    CHECK(out.contains("callsign=\"Staff\""));
    CHECK(TakMesh::withEndpointHost(pli, QHostAddress(QHostAddress::AnyIPv4)) == pli);
    CHECK(TakMesh::withEndpointHost(pli, QHostAddress()) == pli);
    const QByteArray marker("<event uid=\"SA.d1.obj.7\"><detail><contact callsign=\"Clue\"/></detail></event>");
    CHECK(TakMesh::withEndpointHost(marker, QHostAddress(QStringLiteral("192.168.43.20"))) == marker);
    const QByteArray server("<event><detail><contact callsign=\"A\" endpoint=\"*:-1:stcp\"/></detail></event>");
    CHECK(TakMesh::withEndpointHost(server, QHostAddress(QStringLiteral("192.168.43.20"))) == server);
}

TEST_CASE("direct TCP: nothing in, nothing out") {
    const auto [frames, rest] = TakMesh::split(QByteArray());
    CHECK(frames.empty());
    CHECK(rest.isEmpty());
}

TEST_CASE("local network: loopback and link-local addresses are never offered, virtual adapters come last") {
    const auto interfaces = TakMesh::lanInterfaces();
    bool seenVirtual = false;
    for (const auto& i : interfaces) {
        CHECK_FALSE(i.address.isLoopback());
        CHECK_FALSE(i.address.isLinkLocal());
        CHECK(i.address.protocol() == QAbstractSocket::IPv4Protocol);
        if (seenVirtual) {
            CHECK(i.isVirtual);
        }
        seenVirtual = seenVirtual || i.isVirtual;
    }
}
