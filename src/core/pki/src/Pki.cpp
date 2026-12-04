#include "sa/pki/Pki.h"

#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/pem.h>
#include <openssl/pkcs12.h>
#include <openssl/provider.h>
#include <openssl/rand.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

#include <array>
#include <memory>
#include <mutex>

namespace sa::pki {
namespace {

struct BioFree { void operator()(BIO* b) const { BIO_free_all(b); } };
struct KeyFree { void operator()(EVP_PKEY* k) const { EVP_PKEY_free(k); } };
struct X509Free { void operator()(X509* x) const { X509_free(x); } };
struct ReqFree { void operator()(X509_REQ* r) const { X509_REQ_free(r); } };
struct P12Free { void operator()(PKCS12* p) const { PKCS12_free(p); } };
struct StackFree { void operator()(STACK_OF(X509)* s) const { sk_X509_pop_free(s, X509_free); } };

using Bio = std::unique_ptr<BIO, BioFree>;
using Key = std::unique_ptr<EVP_PKEY, KeyFree>;
using Cert = std::unique_ptr<X509, X509Free>;
using Req = std::unique_ptr<X509_REQ, ReqFree>;
using P12 = std::unique_ptr<PKCS12, P12Free>;
using Stack = std::unique_ptr<STACK_OF(X509), StackFree>;

void loadProviders() {
    static std::once_flag once;
    std::call_once(once, [] {
        OSSL_PROVIDER_load(nullptr, "legacy");
        OSSL_PROVIDER_load(nullptr, "default");
    });
}

Bio memory(std::string_view data) {
    return Bio(BIO_new_mem_buf(data.data(), static_cast<int>(data.size())));
}

std::string drain(BIO* bio) {
    BUF_MEM* mem = nullptr;
    BIO_get_mem_ptr(bio, &mem);
    return mem != nullptr ? std::string(mem->data, mem->length) : std::string();
}

Key readKey(const std::string& pem) {
    Bio bio = memory(pem);
    return Key(bio ? PEM_read_bio_PrivateKey(bio.get(), nullptr, nullptr, nullptr) : nullptr);
}

Cert readCert(const std::string& pem) {
    Bio bio = memory(pem);
    return Cert(bio ? PEM_read_bio_X509(bio.get(), nullptr, nullptr, nullptr) : nullptr);
}

std::string certPem(X509* cert) {
    Bio out(BIO_new(BIO_s_mem()));
    if (!out || PEM_write_bio_X509(out.get(), cert) != 1) {
        return {};
    }
    return drain(out.get());
}

std::string keyPem(EVP_PKEY* key) {
    Bio out(BIO_new(BIO_s_mem()));
    if (!out || PEM_write_bio_PrivateKey(out.get(), key, nullptr, nullptr, 0, nullptr, nullptr) != 1) {
        return {};
    }
    return drain(out.get());
}

std::string nameText(const X509_NAME* name) {
    Bio out(BIO_new(BIO_s_mem()));
    if (!out || X509_NAME_print_ex(out.get(), name, 0, XN_FLAG_RFC2253) < 0) {
        return {};
    }
    return drain(out.get());
}

std::int64_t epochMs(const ASN1_TIME* t) {
    if (t == nullptr) {
        return 0;
    }
    std::tm tm{};
    if (ASN1_TIME_to_tm(t, &tm) != 1) {
        return 0;
    }
    std::int64_t y = tm.tm_year + 1900;
    const unsigned m = static_cast<unsigned>(tm.tm_mon + 1);
    const unsigned d = static_cast<unsigned>(tm.tm_mday);
    y -= m <= 2 ? 1 : 0;
    const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
    const auto yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m > 2 ? m - 3 : m + 9) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    const std::int64_t days = era * 146097 + static_cast<std::int64_t>(doe) - 719468;
    return ((days * 24 + tm.tm_hour) * 60 + tm.tm_min) * 60000 + static_cast<std::int64_t>(tm.tm_sec) * 1000;
}

std::string hexOf(const unsigned char* data, std::size_t n) {
    static constexpr char kDigits[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(n * 3);
    for (std::size_t i = 0; i < n; ++i) {
        if (i > 0) {
            out += ':';
        }
        out += kDigits[data[i] >> 4];
        out += kDigits[data[i] & 15];
    }
    return out;
}

}

std::optional<std::string> generateKey(int bits) {
    loadProviders();
    Key key(EVP_RSA_gen(static_cast<unsigned int>(bits)));
    if (!key) {
        return std::nullopt;
    }
    std::string pem = keyPem(key.get());
    if (pem.empty()) {
        return std::nullopt;
    }
    return pem;
}

std::optional<std::string> makeCsr(const std::string& keyPemText, const Subject& subject) {
    loadProviders();
    Key key = readKey(keyPemText);
    Req req(X509_REQ_new());
    if (!key || !req || X509_REQ_set_version(req.get(), 0) != 1) {
        return std::nullopt;
    }
    X509_NAME* name = X509_REQ_get_subject_name(req.get());
    for (const auto& [field, value] : subject.entries) {
        if (value.empty()) {
            continue;
        }
        if (X509_NAME_add_entry_by_txt(name, field.c_str(), MBSTRING_UTF8,
                                       reinterpret_cast<const unsigned char*>(value.c_str()), -1, -1, 0) != 1) {
            return std::nullopt;
        }
    }
    if (X509_NAME_add_entry_by_txt(name, "CN", MBSTRING_UTF8,
                                   reinterpret_cast<const unsigned char*>(subject.commonName.c_str()), -1, -1, 0) != 1) {
        return std::nullopt;
    }
    if (X509_REQ_set_pubkey(req.get(), key.get()) != 1 || X509_REQ_sign(req.get(), key.get(), EVP_sha256()) <= 0) {
        return std::nullopt;
    }
    Bio out(BIO_new(BIO_s_mem()));
    if (!out || PEM_write_bio_X509_REQ(out.get(), req.get()) != 1) {
        return std::nullopt;
    }
    return drain(out.get());
}

std::string pemFromBody(std::string_view base64Body, std::string_view label) {
    std::string clean;
    clean.reserve(base64Body.size());
    for (char c : base64Body) {
        if (c != '\n' && c != '\r' && c != ' ' && c != '\t') {
            clean += c;
        }
    }
    std::string out = "-----BEGIN " + std::string(label) + "-----\n";
    for (std::size_t i = 0; i < clean.size(); i += 64) {
        out.append(clean, i, 64);
        out += '\n';
    }
    out += "-----END " + std::string(label) + "-----\n";
    return out;
}

std::optional<CertInfo> inspect(const std::string& pem) {
    Cert cert = readCert(pem);
    if (!cert) {
        return std::nullopt;
    }
    CertInfo info;
    info.subject = nameText(X509_get_subject_name(cert.get()));
    info.issuer = nameText(X509_get_issuer_name(cert.get()));
    std::array<char, 256> cn{};
    if (X509_NAME_get_text_by_NID(X509_get_subject_name(cert.get()), NID_commonName, cn.data(), static_cast<int>(cn.size())) > 0) {
        info.commonName = cn.data();
    }
    std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
    unsigned int n = 0;
    if (X509_digest(cert.get(), EVP_sha256(), digest.data(), &n) == 1) {
        info.sha256 = hexOf(digest.data(), n);
    }
    info.notBeforeMs = epochMs(X509_get0_notBefore(cert.get()));
    info.notAfterMs = epochMs(X509_get0_notAfter(cert.get()));
    info.isCa = X509_check_ca(cert.get()) > 0;
    return info;
}

bool keyMatchesCert(const std::string& keyPemText, const std::string& certPemText) {
    Key key = readKey(keyPemText);
    Cert cert = readCert(certPemText);
    return key && cert && X509_check_private_key(cert.get(), key.get()) == 1;
}

std::optional<std::string> makePkcs12(const Identity& identity, const std::string& password, const std::string& friendlyName) {
    loadProviders();
    Key key = readKey(identity.keyPem);
    Cert cert = readCert(identity.certPem);
    if (!key || !cert) {
        return std::nullopt;
    }
    Stack cas(sk_X509_new_null());
    for (const std::string& pem : identity.caPems) {
        Cert ca = readCert(pem);
        if (!ca || sk_X509_push(cas.get(), ca.get()) <= 0) {
            return std::nullopt;
        }
        static_cast<void>(ca.release());
    }
    P12 p12(PKCS12_create(password.c_str(), friendlyName.c_str(), key.get(), cert.get(), cas.get(), 0, 0, 0, 0, 0));
    if (!p12) {
        return std::nullopt;
    }
    Bio out(BIO_new(BIO_s_mem()));
    if (!out || i2d_PKCS12_bio(out.get(), p12.get()) != 1) {
        return std::nullopt;
    }
    return drain(out.get());
}

std::optional<Identity> readPkcs12(std::string_view der, const std::string& password) {
    loadProviders();
    Bio in = memory(der);
    P12 p12(in ? d2i_PKCS12_bio(in.get(), nullptr) : nullptr);
    if (!p12) {
        return std::nullopt;
    }
    EVP_PKEY* rawKey = nullptr;
    X509* rawCert = nullptr;
    STACK_OF(X509)* rawCas = nullptr;
    if (PKCS12_parse(p12.get(), password.c_str(), &rawKey, &rawCert, &rawCas) != 1) {
        ERR_clear_error();
        return std::nullopt;
    }
    Key key(rawKey);
    Cert cert(rawCert);
    Stack cas(rawCas);
    Identity identity;
    if (key) {
        identity.keyPem = keyPem(key.get());
    }
    if (cert) {
        identity.certPem = certPem(cert.get());
    }
    if (cas) {
        for (int i = 0; i < sk_X509_num(cas.get()); ++i) {
            identity.caPems.push_back(certPem(sk_X509_value(cas.get(), i)));
        }
    }
    return identity;
}

std::vector<std::string> readTrustStore(std::string_view der, const std::string& password) {
    const auto identity = readPkcs12(der, password);
    if (!identity) {
        return {};
    }
    std::vector<std::string> out = identity->caPems;
    if (!identity->certPem.empty() && identity->keyPem.empty()) {
        out.insert(out.begin(), identity->certPem);
    }
    return out;
}

std::optional<std::string> sha256Hex(std::string_view bytes) {
    std::array<unsigned char, EVP_MAX_MD_SIZE> digest{};
    unsigned int n = 0;
    if (EVP_Digest(bytes.data(), bytes.size(), digest.data(), &n, EVP_sha256(), nullptr) != 1) {
        return std::nullopt;
    }
    return hexOf(digest.data(), n);
}

std::string randomPassword(std::size_t length) {
    static constexpr char kAlphabet[] = "ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz23456789";
    std::string out;
    out.reserve(length);
    std::array<unsigned char, 64> bytes{};
    while (out.size() < length) {
        if (RAND_bytes(bytes.data(), static_cast<int>(bytes.size())) != 1) {
            break;
        }
        for (unsigned char b : bytes) {
            if (b < 57 * 4 && out.size() < length) {
                out += kAlphabet[b % 57];
            }
        }
    }
    return out;
}

}
