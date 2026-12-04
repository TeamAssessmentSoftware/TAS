#include <catch2/catch_test_macros.hpp>
#include <nlohmann/json.hpp>

#include <openssl/bio.h>
#include <openssl/pem.h>
#include <openssl/x509.h>

#include <cstring>
#include <fstream>
#include <memory>
#include <string>

#include "sa/pki/Pki.h"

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

}

TEST_CASE("a client certificate issued by the TAK server opens with its password") {
    const auto f = fixture();
    const auto identity = readPkcs12(base64Decode(f["client_p12"].get<std::string>()), "atakatak");
    REQUIRE(identity);
    CHECK_FALSE(identity->keyPem.empty());
    REQUIRE_FALSE(identity->certPem.empty());
    CHECK(keyMatchesCert(identity->keyPem, identity->certPem));
    const auto cert = inspect(identity->certPem);
    REQUIRE(cert);
    CHECK(cert->commonName == f["client_cn"].get<std::string>());
    CHECK_FALSE(cert->isCa);
    REQUIRE(identity->caPems.size() == 1);
    const auto ca = inspect(identity->caPems.front());
    REQUIRE(ca);
    CHECK(ca->commonName == f["ca_cn"].get<std::string>());
    CHECK(ca->sha256 == f["ca_sha256"].get<std::string>());
    CHECK(ca->isCa);
}

TEST_CASE("a TAK trust store gives its CA certificate") {
    const auto f = fixture();
    const auto certs = readTrustStore(base64Decode(f["truststore_p12"].get<std::string>()), "atakatak");
    REQUIRE(certs.size() == 1);
    const auto ca = inspect(certs.front());
    REQUIRE(ca);
    CHECK(ca->sha256 == f["ca_sha256"].get<std::string>());
}

TEST_CASE("the wrong password opens nothing") {
    const auto f = fixture();
    CHECK_FALSE(readPkcs12(base64Decode(f["client_p12"].get<std::string>()), "wrong"));
    CHECK(readTrustStore(base64Decode(f["truststore_p12"].get<std::string>()), "wrong").empty());
}

TEST_CASE("an enrollment request carries the user name and the server's organisation") {
    const auto key = generateKey(2048);
    REQUIRE(key);
    const auto csr = makeCsr(*key, Subject{"alpha", {{"O", "TAK"}, {"OU", "Field Team"}}});
    REQUIRE(csr);
    CHECK(csr->rfind("-----BEGIN CERTIFICATE REQUEST-----", 0) == 0);
    std::unique_ptr<BIO, decltype(&BIO_free_all)> bio(BIO_new_mem_buf(csr->data(), static_cast<int>(csr->size())), BIO_free_all);
    std::unique_ptr<X509_REQ, decltype(&X509_REQ_free)> req(PEM_read_bio_X509_REQ(bio.get(), nullptr, nullptr, nullptr), X509_REQ_free);
    REQUIRE(req);
    std::unique_ptr<EVP_PKEY, decltype(&EVP_PKEY_free)> pub(X509_REQ_get_pubkey(req.get()), EVP_PKEY_free);
    CHECK(X509_REQ_verify(req.get(), pub.get()) == 1);
    char cn[64] = {};
    char org[64] = {};
    char unit[64] = {};
    X509_NAME* name = X509_REQ_get_subject_name(req.get());
    X509_NAME_get_text_by_NID(name, NID_commonName, cn, sizeof cn);
    X509_NAME_get_text_by_NID(name, NID_organizationName, org, sizeof org);
    X509_NAME_get_text_by_NID(name, NID_organizationalUnitName, unit, sizeof unit);
    CHECK(std::string(cn) == "alpha");
    CHECK(std::string(org) == "TAK");
    CHECK(std::string(unit) == "Field Team");
}

TEST_CASE("an identity saved as PKCS#12 reads back whole") {
    const auto f = fixture();
    const auto issued = readPkcs12(base64Decode(f["client_p12"].get<std::string>()), "atakatak");
    REQUIRE(issued);
    const std::string password = randomPassword();
    CHECK(password.size() == 24);
    const auto p12 = makePkcs12(*issued, password, "alpha");
    REQUIRE(p12);
    const auto back = readPkcs12(*p12, password);
    REQUIRE(back);
    CHECK(back->certPem == issued->certPem);
    CHECK(keyMatchesCert(back->keyPem, back->certPem));
    REQUIRE(back->caPems.size() == 1);
    CHECK(inspect(back->caPems.front())->sha256 == f["ca_sha256"].get<std::string>());
}

TEST_CASE("a certificate body from an enrollment reply becomes PEM") {
    const auto f = fixture();
    const auto issued = readPkcs12(base64Decode(f["client_p12"].get<std::string>()), "atakatak");
    REQUIRE(issued);
    std::string body;
    for (const char* p = issued->certPem.c_str(); *p != 0;) {
        const char* end = std::strchr(p, '\n');
        const std::string line(p, end != nullptr ? static_cast<std::size_t>(end - p) : std::strlen(p));
        if (line.rfind("-----", 0) != 0) {
            body += line;
        }
        if (end == nullptr) break;
        p = end + 1;
    }
    CHECK(pemFromBody(body) == issued->certPem);
}
