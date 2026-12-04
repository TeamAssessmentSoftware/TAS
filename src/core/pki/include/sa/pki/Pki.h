#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sa::pki {

struct Subject {
    std::string commonName;
    std::vector<std::pair<std::string, std::string>> entries;
};

struct CertInfo {
    std::string subject;
    std::string issuer;
    std::string commonName;
    std::string sha256;
    std::int64_t notBeforeMs = 0;
    std::int64_t notAfterMs = 0;
    bool isCa = false;
};

struct Identity {
    std::string keyPem;
    std::string certPem;
    std::vector<std::string> caPems;
};

std::optional<std::string> generateKey(int bits = 2048);
std::optional<std::string> makeCsr(const std::string& keyPem, const Subject& subject);
std::string pemFromBody(std::string_view base64Body, std::string_view label = "CERTIFICATE");
std::optional<CertInfo> inspect(const std::string& certPem);
bool keyMatchesCert(const std::string& keyPem, const std::string& certPem);
std::optional<std::string> makePkcs12(const Identity& identity, const std::string& password, const std::string& friendlyName);
std::optional<Identity> readPkcs12(std::string_view der, const std::string& password);
std::vector<std::string> readTrustStore(std::string_view der, const std::string& password);
std::optional<std::string> sha256Hex(std::string_view bytes);
std::string randomPassword(std::size_t length = 24);

}
