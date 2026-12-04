#include "sa/net/Certificates.h"

#include <catch2/catch_test_macros.hpp>

#include <set>
#include <string>

namespace {

auto existsIn(std::set<std::string> present) {
    return [present = std::move(present)](const std::string& path) { return present.count(path) > 0; };
}

} // namespace

TEST_CASE("the configured bundle wins when it exists") {
    const auto picked = sa::net::pickCertificateBundle(
        "/custom/ca.pem", sa::net::knownCertificateBundles(),
        existsIn({"/custom/ca.pem", "/etc/ssl/certs/ca-certificates.crt"}));
    REQUIRE(picked == std::optional<std::string>("/custom/ca.pem"));
}

TEST_CASE("a configured bundle that is missing falls back to the system ones") {
    const auto picked = sa::net::pickCertificateBundle(
        "/gone/ca.pem", sa::net::knownCertificateBundles(), existsIn({"/etc/pki/tls/certs/ca-bundle.crt"}));
    REQUIRE(picked == std::optional<std::string>("/etc/pki/tls/certs/ca-bundle.crt"));
}

TEST_CASE("each distribution family's bundle is found") {
    for (const auto& bundle : sa::net::knownCertificateBundles()) {
        const auto picked = sa::net::pickCertificateBundle(nullptr, sa::net::knownCertificateBundles(),
                                                             existsIn({bundle}));
        REQUIRE(picked == std::optional<std::string>(bundle));
    }
}

TEST_CASE("Debian's bundle is preferred when several exist") {
    const auto picked = sa::net::pickCertificateBundle(
        "", sa::net::knownCertificateBundles(),
        existsIn({"/etc/ssl/cert.pem", "/etc/ssl/certs/ca-certificates.crt"}));
    REQUIRE(picked == std::optional<std::string>("/etc/ssl/certs/ca-certificates.crt"));
}

TEST_CASE("nothing is picked when no bundle exists") {
    REQUIRE_FALSE(
        sa::net::pickCertificateBundle(nullptr, sa::net::knownCertificateBundles(), existsIn({})).has_value());
}
