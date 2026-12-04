#include "sa/pki/Tls.h"

#include <openssl/bio.h>
#include <openssl/err.h>
#include <openssl/pem.h>
#include <openssl/ssl.h>
#include <openssl/x509.h>
#include <openssl/x509v3.h>

#include <array>

namespace sa::pki {
namespace {

std::string lastError() {
    std::string out;
    while (const unsigned long code = ERR_get_error()) {
        std::array<char, 256> buffer{};
        ERR_error_string_n(code, buffer.data(), buffer.size());
        if (!out.empty()) {
            out += "; ";
        }
        out += buffer.data();
    }
    return out;
}

X509* readCert(const std::string& pem) {
    BIO* bio = BIO_new_mem_buf(pem.data(), static_cast<int>(pem.size()));
    if (bio == nullptr) {
        return nullptr;
    }
    X509* cert = PEM_read_bio_X509(bio, nullptr, nullptr, nullptr);
    BIO_free(bio);
    return cert;
}

EVP_PKEY* readKey(const std::string& pem) {
    BIO* bio = BIO_new_mem_buf(pem.data(), static_cast<int>(pem.size()));
    if (bio == nullptr) {
        return nullptr;
    }
    EVP_PKEY* key = PEM_read_bio_PrivateKey(bio, nullptr, nullptr, nullptr);
    BIO_free(bio);
    return key;
}

std::string pemOf(X509* cert) {
    BIO* bio = BIO_new(BIO_s_mem());
    if (bio == nullptr) {
        return {};
    }
    std::string out;
    if (PEM_write_bio_X509(bio, cert) == 1) {
        BUF_MEM* mem = nullptr;
        BIO_get_mem_ptr(bio, &mem);
        if (mem != nullptr) {
            out.assign(mem->data, mem->length);
        }
    }
    BIO_free(bio);
    return out;
}

bool isIpAddress(const std::string& host) {
    if (host.find(':') != std::string::npos) {
        return true;
    }
    for (char c : host) {
        if ((c < '0' || c > '9') && c != '.') {
            return false;
        }
    }
    return !host.empty();
}

// Keeps the certificate the other side showed when it fails the check, since OpenSSL drops it.
int keepRefused(int ok, X509_STORE_CTX* store) {
    if (ok == 0) {
        auto* ssl = static_cast<SSL*>(X509_STORE_CTX_get_ex_data(store, SSL_get_ex_data_X509_STORE_CTX_idx()));
        auto* refused = ssl != nullptr ? static_cast<std::string*>(SSL_get_app_data(ssl)) : nullptr;
        X509* leaf = X509_STORE_CTX_get0_cert(store);
        if (refused != nullptr && refused->empty() && leaf != nullptr) {
            *refused = pemOf(leaf);
        }
    }
    return ok;
}

}

struct TlsSession::Impl {
    SSL_CTX* ctx = nullptr;
    SSL* ssl = nullptr;
    BIO* rbio = nullptr;
    BIO* wbio = nullptr;
    std::string refusedPem;

    ~Impl() {
        if (ssl != nullptr) {
            SSL_free(ssl);
        }
        if (ctx != nullptr) {
            SSL_CTX_free(ctx);
        }
    }
};

TlsSession::TlsSession(Config config) : impl_(std::make_unique<Impl>()), config_(std::move(config)) {}

TlsSession::~TlsSession() = default;

void TlsSession::fail(std::string why) {
    if (state_ == State::Failed) {
        return;
    }
    state_ = State::Failed;
    error_ = std::move(why);
    pending_.clear();
}

bool TlsSession::start() {
    ERR_clear_error();
    const bool client = config_.role == Role::Client;
    impl_->ctx = SSL_CTX_new(client ? TLS_client_method() : TLS_server_method());
    if (impl_->ctx == nullptr) {
        fail("could not create a TLS context: " + lastError());
        return false;
    }
    SSL_CTX_set_min_proto_version(impl_->ctx, TLS1_2_VERSION);
    SSL_CTX_set_options(impl_->ctx, SSL_OP_NO_COMPRESSION | SSL_OP_NO_RENEGOTIATION);
    if (config_.identity && !config_.identity->certPem.empty()) {
        X509* cert = readCert(config_.identity->certPem);
        EVP_PKEY* key = readKey(config_.identity->keyPem);
        const bool ok = cert != nullptr && key != nullptr && SSL_CTX_use_certificate(impl_->ctx, cert) == 1 &&
                        SSL_CTX_use_PrivateKey(impl_->ctx, key) == 1 && SSL_CTX_check_private_key(impl_->ctx) == 1;
        X509_free(cert);
        EVP_PKEY_free(key);
        if (!ok) {
            fail("the certificate and its key do not load: " + lastError());
            return false;
        }
        for (const std::string& pem : config_.identity->caPems) {
            if (X509* chain = readCert(pem)) {
                SSL_CTX_add1_chain_cert(impl_->ctx, chain);
                X509_free(chain);
            }
        }
    }
    X509_STORE* store = SSL_CTX_get_cert_store(impl_->ctx);
    for (const std::string& pem : config_.trustedCaPems) {
        X509* ca = readCert(pem);
        if (ca == nullptr) {
            fail("a trusted CA certificate does not parse: " + lastError());
            return false;
        }
        X509_STORE_add_cert(store, ca);
        X509_free(ca);
    }
    // A pinned client trusts only the certificate with that fingerprint.
    const bool pinned = client && !config_.pinnedSha256.empty();
    int mode = SSL_VERIFY_NONE;
    if (!config_.trustedCaPems.empty() && !pinned) {
        mode = SSL_VERIFY_PEER;
        if (!client && config_.requirePeerCertificate) {
            mode |= SSL_VERIFY_FAIL_IF_NO_PEER_CERT;
        }
    } else if (!client && config_.requirePeerCertificate) {
        fail("a server that requires client certificates needs a CA to check them against");
        return false;
    }
    SSL_CTX_set_verify(impl_->ctx, mode, keepRefused);
    impl_->ssl = SSL_new(impl_->ctx);
    if (impl_->ssl != nullptr) {
        SSL_set_app_data(impl_->ssl, &impl_->refusedPem);
    }
    impl_->rbio = BIO_new(BIO_s_mem());
    impl_->wbio = BIO_new(BIO_s_mem());
    if (impl_->ssl == nullptr || impl_->rbio == nullptr || impl_->wbio == nullptr) {
        fail("could not create a TLS session: " + lastError());
        return false;
    }
    SSL_set_bio(impl_->ssl, impl_->rbio, impl_->wbio);
    if (client) {
        if (!config_.serverName.empty() && !isIpAddress(config_.serverName)) {
            SSL_ctrl(impl_->ssl, SSL_CTRL_SET_TLSEXT_HOSTNAME, TLSEXT_NAMETYPE_host_name,
                     const_cast<char*>(config_.serverName.c_str()));
        }
        if (config_.verifyHostname && !pinned && !config_.serverName.empty()) {
            if (isIpAddress(config_.serverName)) {
                X509_VERIFY_PARAM_set1_ip_asc(SSL_get0_param(impl_->ssl), config_.serverName.c_str());
            } else {
                SSL_set1_host(impl_->ssl, config_.serverName.c_str());
            }
        }
        SSL_set_connect_state(impl_->ssl);
    } else {
        SSL_set_accept_state(impl_->ssl);
    }
    pump();
    return state_ != State::Failed;
}

void TlsSession::pump() {
    if (impl_->ssl == nullptr || state_ == State::Failed || state_ == State::Closed) {
        return;
    }
    if (state_ == State::Handshaking) {
        ERR_clear_error();
        const int r = SSL_do_handshake(impl_->ssl);
        if (r != 1) {
            const int e = SSL_get_error(impl_->ssl, r);
            if (e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE) {
                return;
            }
            const long verify = SSL_get_verify_result(impl_->ssl);
            if (verify != X509_V_OK) {
                // The refused certificate is kept so the caller can show it and ask whether to trust it.
                if (!impl_->refusedPem.empty()) {
                    peer_ = inspect(impl_->refusedPem);
                }
                fail(std::string("the peer's certificate is not trusted: ") + X509_verify_cert_error_string(verify));
            } else {
                const std::string why = lastError();
                fail(why.empty() ? std::string("the TLS handshake failed") : "the TLS handshake failed: " + why);
            }
            return;
        }
        if (X509* cert = SSL_get1_peer_certificate(impl_->ssl)) {
            peer_ = inspect(pemOf(cert));
            X509_free(cert);
        }
        if (config_.role == Role::Client && config_.trustedCaPems.empty() && config_.pinnedSha256.empty()) {
            fail("the server's certificate is not trusted yet: there is no CA or pinned fingerprint to check it against");
            return;
        }
        if (!config_.pinnedSha256.empty() && (!peer_ || peer_->sha256 != config_.pinnedSha256)) {
            fail("the server's certificate is not the one pinned for it");
            return;
        }
        state_ = State::Open;
        if (!pending_.empty()) {
            const std::string queued = std::move(pending_);
            pending_.clear();
            send(queued);
        }
    }
    std::array<char, 16384> buffer{};
    for (;;) {
        ERR_clear_error();
        const int n = SSL_read(impl_->ssl, buffer.data(), static_cast<int>(buffer.size()));
        if (n > 0) {
            incoming_.append(buffer.data(), static_cast<std::size_t>(n));
            continue;
        }
        const int e = SSL_get_error(impl_->ssl, n);
        if (e == SSL_ERROR_ZERO_RETURN) {
            state_ = State::Closed;
        } else if (e != SSL_ERROR_WANT_READ && e != SSL_ERROR_WANT_WRITE) {
            fail("the TLS connection broke: " + lastError());
        }
        break;
    }
}

void TlsSession::receive(std::string_view ciphertext) {
    if (impl_->rbio == nullptr || ciphertext.empty()) {
        return;
    }
    BIO_write(impl_->rbio, ciphertext.data(), static_cast<int>(ciphertext.size()));
    pump();
}

bool TlsSession::send(std::string_view plaintext) {
    if (state_ == State::Handshaking) {
        pending_.append(plaintext);
        return true;
    }
    if (state_ != State::Open) {
        return false;
    }
    std::size_t done = 0;
    while (done < plaintext.size()) {
        ERR_clear_error();
        const int n = SSL_write(impl_->ssl, plaintext.data() + done, static_cast<int>(plaintext.size() - done));
        if (n <= 0) {
            fail("could not write to the TLS connection: " + lastError());
            return false;
        }
        done += static_cast<std::size_t>(n);
    }
    return true;
}

void TlsSession::close() {
    if (impl_->ssl != nullptr && state_ == State::Open) {
        SSL_shutdown(impl_->ssl);
    }
    if (state_ != State::Failed) {
        state_ = State::Closed;
    }
}

std::string TlsSession::takeOutgoing() {
    std::string out;
    if (impl_->wbio == nullptr) {
        return out;
    }
    std::array<char, 16384> buffer{};
    for (;;) {
        const int n = BIO_read(impl_->wbio, buffer.data(), static_cast<int>(buffer.size()));
        if (n <= 0) {
            break;
        }
        out.append(buffer.data(), static_cast<std::size_t>(n));
    }
    return out;
}

std::string TlsSession::takeIncoming() {
    std::string out;
    out.swap(incoming_);
    return out;
}

std::string TlsSession::protocol() const {
    return impl_->ssl != nullptr ? std::string(SSL_get_version(impl_->ssl)) : std::string();
}

}
