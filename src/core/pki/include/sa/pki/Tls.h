#pragma once

#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "sa/pki/Pki.h"

namespace sa::pki {

class TlsSession {
public:
    enum class Role { Client, Server };
    enum class State { Handshaking, Open, Failed, Closed };

    struct Config {
        Role role = Role::Client;
        std::optional<Identity> identity;
        std::vector<std::string> trustedCaPems;
        std::string serverName;
        bool verifyHostname = false;
        bool requirePeerCertificate = true;
        std::string pinnedSha256;
    };

    explicit TlsSession(Config config);
    ~TlsSession();
    TlsSession(const TlsSession&) = delete;
    TlsSession& operator=(const TlsSession&) = delete;

    bool start();
    void receive(std::string_view ciphertext);
    bool send(std::string_view plaintext);
    void close();

    std::string takeOutgoing();
    std::string takeIncoming();

    State state() const { return state_; }
    const std::string& error() const { return error_; }
    std::optional<CertInfo> peer() const { return peer_; }
    std::string protocol() const;

private:
    void pump();
    void fail(std::string why);

    struct Impl;
    std::unique_ptr<Impl> impl_;
    Config config_;
    State state_ = State::Handshaking;
    std::string error_;
    std::string pending_;
    std::string incoming_;
    std::optional<CertInfo> peer_;
};

}
