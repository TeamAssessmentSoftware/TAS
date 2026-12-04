#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <fstream>
#include <string>

#include "sa/pki/Pki.h"
#include "sa/pki/Tls.h"

using namespace sa::pki;

namespace {

nlohmann::json fixture() {
    std::ifstream in(SA_VECTORS_DIR "/pki-pkcs12.json");
    REQUIRE(in);
    return nlohmann::json::parse(in);
}

std::string base64Decode(const std::string& text) {
    static constexpr std::string_view kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    unsigned value = 0;
    int bits = -8;
    for (char c : text) {
        const auto at = kAlphabet.find(c);
        if (at == std::string_view::npos) {
            continue;
        }
        value = (value << 6) | static_cast<unsigned>(at);
        bits += 6;
        if (bits >= 0) {
            out += static_cast<char>((value >> bits) & 0xff);
            bits -= 8;
        }
    }
    return out;
}

void shuttle(TlsSession& client, TlsSession& server) {
    for (int i = 0; i < 50; ++i) {
        const std::string toServer = client.takeOutgoing();
        const std::string toClient = server.takeOutgoing();
        if (toServer.empty() && toClient.empty()) {
            return;
        }
        server.receive(toServer);
        client.receive(toClient);
    }
}

TlsSession::Config serverConfig(const nlohmann::json& f) {
    TlsSession::Config c;
    c.role = TlsSession::Role::Server;
    c.identity = Identity{f["server_key_pem"].get<std::string>(), f["server_cert_pem"].get<std::string>(), {}};
    c.trustedCaPems = {f["ca_pem"].get<std::string>()};
    c.requirePeerCertificate = true;
    return c;
}

TlsSession::Config clientConfig(const nlohmann::json& f) {
    TlsSession::Config c;
    c.role = TlsSession::Role::Client;
    c.identity = readPkcs12(base64Decode(f["client_p12"].get<std::string>()), "atakatak");
    c.trustedCaPems = {f["ca_pem"].get<std::string>()};
    c.serverName = "tak.example.com";
    return c;
}

}

TEST_CASE("a client with a server-issued certificate and a TAK server open TLS both ways") {
    const auto f = fixture();
    TlsSession server(serverConfig(f));
    TlsSession client(clientConfig(f));
    REQUIRE(server.start());
    REQUIRE(client.start());
    CHECK(client.send("<event uid=\"hello\"/>"));
    shuttle(client, server);
    REQUIRE(client.state() == TlsSession::State::Open);
    REQUIRE(server.state() == TlsSession::State::Open);
    CHECK(server.takeIncoming() == "<event uid=\"hello\"/>");
    CHECK(server.send("<event uid=\"back\"/>"));
    shuttle(client, server);
    CHECK(client.takeIncoming() == "<event uid=\"back\"/>");
    REQUIRE(client.peer());
    CHECK(client.peer()->sha256 == f["server_sha256"].get<std::string>());
    CHECK((client.protocol() == "TLSv1.3" || client.protocol() == "TLSv1.2"));
}

TEST_CASE("a server signed by a CA the client does not trust is refused") {
    const auto f = fixture();
    TlsSession server(serverConfig(f));
    auto config = clientConfig(f);
    config.trustedCaPems = {f["other_ca_pem"].get<std::string>()};
    TlsSession client(config);
    REQUIRE(server.start());
    REQUIRE(client.start());
    shuttle(client, server);
    CHECK(client.state() == TlsSession::State::Failed);
    CHECK(client.error().find("not trusted") != std::string::npos);
    REQUIRE(client.peer());
    CHECK(client.peer()->sha256 == f["server_sha256"].get<std::string>());
}

TEST_CASE("a server that requires client certificates turns away a client without one") {
    const auto f = fixture();
    TlsSession server(serverConfig(f));
    auto config = clientConfig(f);
    config.identity.reset();
    TlsSession client(config);
    REQUIRE(server.start());
    REQUIRE(client.start());
    client.send("x");
    shuttle(client, server);
    CHECK(server.state() == TlsSession::State::Failed);
    CHECK(server.takeIncoming().empty());
}

TEST_CASE("a pinned fingerprint opens only the server it names") {
    const auto f = fixture();
    for (const bool right : {true, false}) {
        TlsSession server(serverConfig(f));
        auto config = clientConfig(f);
        config.trustedCaPems.clear();
        config.pinnedSha256 = right ? f["server_sha256"].get<std::string>() : f["ca_sha256"].get<std::string>();
        TlsSession client(config);
        REQUIRE(server.start());
        REQUIRE(client.start());
        shuttle(client, server);
        CHECK(client.state() == (right ? TlsSession::State::Open : TlsSession::State::Failed));
    }
}

TEST_CASE("a pin replaces the CA check instead of adding to it") {
    const auto f = fixture();
    for (const bool right : {true, false}) {
        TlsSession server(serverConfig(f));
        auto config = clientConfig(f);
        config.trustedCaPems = {right ? f["other_ca_pem"].get<std::string>() : f["ca_pem"].get<std::string>()};
        config.serverName = "192.0.2.7";
        config.verifyHostname = true;
        config.pinnedSha256 = right ? f["server_sha256"].get<std::string>() : f["ca_sha256"].get<std::string>();
        TlsSession client(config);
        REQUIRE(server.start());
        REQUIRE(client.start());
        shuttle(client, server);
        CHECK(client.state() == (right ? TlsSession::State::Open : TlsSession::State::Failed));
    }
}

TEST_CASE("a client with neither a CA nor a pin learns the server's fingerprint and sends nothing") {
    const auto f = fixture();
    TlsSession server(serverConfig(f));
    auto config = clientConfig(f);
    config.trustedCaPems.clear();
    config.pinnedSha256.clear();
    TlsSession client(config);
    REQUIRE(server.start());
    REQUIRE(client.start());
    CHECK(client.send("Authorization: Basic secret"));
    shuttle(client, server);
    CHECK(client.state() == TlsSession::State::Failed);
    CHECK(client.error().find("not trusted") != std::string::npos);
    REQUIRE(client.peer());
    CHECK(client.peer()->sha256 == f["server_sha256"].get<std::string>());
    CHECK(server.takeIncoming().empty());
}

TEST_CASE("with hostname checking on, the server's name must match") {
    const auto f = fixture();
    for (const char* name : {"tak.example.com", "elsewhere.example.org"}) {
        TlsSession server(serverConfig(f));
        auto config = clientConfig(f);
        config.serverName = name;
        config.verifyHostname = true;
        TlsSession client(config);
        REQUIRE(server.start());
        REQUIRE(client.start());
        shuttle(client, server);
        CHECK(client.state() == (std::string(name) == "tak.example.com" ? TlsSession::State::Open : TlsSession::State::Failed));
    }
}

TEST_CASE("TLS 1.1 and older are never offered") {
    const auto f = fixture();
    TlsSession server(serverConfig(f));
    TlsSession client(clientConfig(f));
    REQUIRE(server.start());
    REQUIRE(client.start());
    shuttle(client, server);
    REQUIRE(client.state() == TlsSession::State::Open);
    CHECK(client.protocol() != "TLSv1.1");
    CHECK(client.protocol() != "TLSv1");
}
