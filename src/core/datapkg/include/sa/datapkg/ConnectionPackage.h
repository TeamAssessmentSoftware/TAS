#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sa::datapkg {

// One TAK server connection from a connection package's preference file.
struct ServerConnection {
    std::string description;
    std::string host;
    std::uint16_t port = 0;
    std::string protocol;
    std::string trustStoreName;
    std::string trustStore;
    std::string trustStorePassword;
    std::string clientCertName;
    std::string clientCert;
    std::string clientCertPassword;
    bool enroll = false;
    bool useAuth = false;
};

struct ConnectString {
    std::string host;
    std::uint16_t port = 0;
    std::string protocol;
};

// Splits a connection string into host, port and protocol.
std::optional<ConnectString> parseConnectString(std::string_view text);

// Reads the server connections from a TAK Server, OpenTAKServer or FreeTAKServer connection package.
std::vector<ServerConnection> readConnectionPackage(std::string_view zipBytes);

}  // namespace sa::datapkg
