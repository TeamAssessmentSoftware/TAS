#include "sa/net/Certificates.h"

#include <cstdlib>
#include <filesystem>
#include <system_error>

namespace sa::net {

const std::vector<std::string>& knownCertificateBundles() {
    static const std::vector<std::string> bundles{
        "/etc/ssl/certs/ca-certificates.crt",
        "/etc/pki/tls/certs/ca-bundle.crt",
        "/etc/pki/ca-trust/extracted/pem/tls-ca-bundle.pem",
        "/etc/ssl/ca-bundle.pem",
        "/etc/ssl/cert.pem",
    };
    return bundles;
}

std::optional<std::string> pickCertificateBundle(const char* environment,
                                                 const std::vector<std::string>& candidates,
                                                 const std::function<bool(const std::string&)>& exists) {
    if (environment != nullptr && *environment != '\0') {
        const std::string configured(environment);
        if (exists(configured)) {
            return configured;
        }
    }
    for (const auto& candidate : candidates) {
        if (exists(candidate)) {
            return candidate;
        }
    }
    return std::nullopt;
}

std::optional<std::string> systemCertificateBundle() {
#if defined(__linux__) || defined(__APPLE__)
    return pickCertificateBundle(std::getenv("SSL_CERT_FILE"), knownCertificateBundles(),
                                 [](const std::string& path) {
                                     std::error_code ec;
                                     return std::filesystem::is_regular_file(path, ec);
                                 });
#else
    return std::nullopt;
#endif
}

} // namespace sa::net
