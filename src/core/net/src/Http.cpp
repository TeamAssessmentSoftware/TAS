#include "sa/net/Http.h"

#include <algorithm>
#include <cctype>
#include <charconv>

namespace sa::net {
namespace {

bool equalsIgnoreCase(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

std::string_view trim(std::string_view s) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.remove_prefix(1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.remove_suffix(1);
    return s;
}

constexpr std::string_view kAlphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

}

std::optional<Url> parseUrl(std::string_view url) {
    Url u;
    const std::size_t scheme = url.find("://");
    if (scheme == std::string_view::npos) {
        return std::nullopt;
    }
    u.scheme = std::string(url.substr(0, scheme));
    std::transform(u.scheme.begin(), u.scheme.end(), u.scheme.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    std::string_view rest = url.substr(scheme + 3);
    const std::size_t slash = rest.find('/');
    std::string_view authority = rest.substr(0, slash);
    u.target = slash == std::string_view::npos ? std::string("/") : std::string(rest.substr(slash));
    const std::size_t at = authority.rfind('@');
    if (at != std::string_view::npos) {
        authority.remove_prefix(at + 1);
    }
    std::string_view portText;
    if (!authority.empty() && authority.front() == '[') {
        const std::size_t close = authority.find(']');
        if (close == std::string_view::npos) {
            return std::nullopt;
        }
        u.host = std::string(authority.substr(1, close - 1));
        if (close + 1 < authority.size() && authority[close + 1] == ':') {
            portText = authority.substr(close + 2);
        }
    } else {
        const std::size_t colon = authority.rfind(':');
        u.host = std::string(authority.substr(0, colon));
        if (colon != std::string_view::npos) {
            portText = authority.substr(colon + 1);
        }
    }
    if (u.host.empty()) {
        return std::nullopt;
    }
    if (!portText.empty()) {
        unsigned value = 0;
        const auto [ptr, ec] = std::from_chars(portText.data(), portText.data() + portText.size(), value);
        if (ec != std::errc() || ptr != portText.data() + portText.size() || value == 0 || value > 65535) {
            return std::nullopt;
        }
        u.port = static_cast<std::uint16_t>(value);
    } else if (u.scheme == "https" || u.scheme == "wss" || u.scheme == "ssl" || u.scheme == "tls") {
        u.port = 443;
    } else if (u.scheme == "http" || u.scheme == "ws") {
        u.port = 80;
    }
    return u;
}

std::string serialize(const HttpRequest& request) {
    std::string out;
    out.reserve(256 + request.body.size());
    out += request.method;
    out += ' ';
    out += request.target.empty() ? std::string("/") : request.target;
    out += " HTTP/1.1\r\nHost: ";
    const bool v6 = request.host.find(':') != std::string::npos;
    if (v6) out += '[';
    out += request.host;
    if (v6) out += ']';
    const std::uint16_t defaultPort = request.tls ? 443 : 80;
    if (request.port != defaultPort) {
        out += ':';
        out += std::to_string(request.port);
    }
    out += "\r\n";
    bool hasConnection = false;
    bool hasLength = false;
    for (const auto& [name, value] : request.headers) {
        hasConnection = hasConnection || equalsIgnoreCase(name, "Connection");
        hasLength = hasLength || equalsIgnoreCase(name, "Content-Length");
        out += name;
        out += ": ";
        out += value;
        out += "\r\n";
    }
    if (!hasConnection) {
        out += "Connection: close\r\n";
    }
    if (!hasLength && (!request.body.empty() || request.method == "POST" || request.method == "PUT")) {
        out += "Content-Length: ";
        out += std::to_string(request.body.size());
        out += "\r\n";
    }
    out += "\r\n";
    out += request.body;
    return out;
}

std::optional<std::string> HttpResponse::header(std::string_view name) const {
    for (const auto& [k, v] : headers) {
        if (equalsIgnoreCase(k, name)) {
            return v;
        }
    }
    return std::nullopt;
}

void ResponseParser::fail(std::string why) {
    state_ = State::Failed;
    error_ = std::move(why);
}

bool ResponseParser::takeLine(std::string& line) {
    const std::size_t end = buffer_.find("\r\n");
    if (end == std::string::npos) {
        if (buffer_.size() > 64 * 1024) {
            fail("a response header line is too long");
        }
        return false;
    }
    line = buffer_.substr(0, end);
    buffer_.erase(0, end + 2);
    return true;
}

void ResponseParser::feed(std::string_view bytes) {
    if (state_ == State::Done || state_ == State::Failed) {
        return;
    }
    buffer_.append(bytes);
    parse();
}

void ResponseParser::parse() {
    std::string line;
    for (;;) {
        switch (state_) {
            case State::StatusLine: {
                if (!takeLine(line)) return;
                if (line.rfind("HTTP/", 0) != 0) {
                    fail("not an HTTP response");
                    return;
                }
                const std::size_t sp = line.find(' ');
                if (sp == std::string::npos || line.size() < sp + 4) {
                    fail("a malformed status line");
                    return;
                }
                int status = 0;
                const auto [ptr, ec] = std::from_chars(line.data() + sp + 1, line.data() + sp + 4, status);
                if (ec != std::errc() || ptr != line.data() + sp + 4) {
                    fail("a malformed status code");
                    return;
                }
                response_.status = status;
                response_.reason = line.size() > sp + 5 ? line.substr(sp + 5) : std::string();
                state_ = State::HeaderLines;
                break;
            }
            case State::HeaderLines: {
                if (!takeLine(line)) return;
                if (line.empty()) {
                    const auto encoding = response_.header("Transfer-Encoding");
                    if (encoding && encoding->find("chunked") != std::string::npos) {
                        state_ = State::Chunked;
                    } else if (const auto length = response_.header("Content-Length")) {
                        std::size_t n = 0;
                        const std::string_view t = trim(*length);
                        const auto [ptr, ec] = std::from_chars(t.data(), t.data() + t.size(), n);
                        if (ec != std::errc() || ptr != t.data() + t.size()) {
                            fail("a malformed Content-Length");
                            return;
                        }
                        if (n > maxBody_) {
                            fail("the response is too large");
                            return;
                        }
                        contentLength_ = n;
                        state_ = State::Body;
                    } else if (response_.status == 204 || response_.status == 304 || response_.status / 100 == 1) {
                        state_ = State::Done;
                        return;
                    } else {
                        closeDelimited_ = true;
                        state_ = State::Body;
                    }
                    break;
                }
                const std::size_t colon = line.find(':');
                if (colon == std::string::npos) {
                    fail("a malformed header");
                    return;
                }
                response_.headers.emplace_back(std::string(trim(std::string_view(line).substr(0, colon))),
                                               std::string(trim(std::string_view(line).substr(colon + 1))));
                break;
            }
            case State::Body: {
                if (closeDelimited_) {
                    response_.body += buffer_;
                    buffer_.clear();
                    if (response_.body.size() > maxBody_) {
                        fail("the response is too large");
                    }
                    return;
                }
                const std::size_t want = *contentLength_ - response_.body.size();
                const std::size_t take = std::min(want, buffer_.size());
                response_.body.append(buffer_, 0, take);
                buffer_.erase(0, take);
                if (response_.body.size() == *contentLength_) {
                    state_ = State::Done;
                }
                return;
            }
            case State::Chunked: {
                if (inTrailers_) {
                    while (takeLine(line)) {
                        if (line.empty()) {
                            state_ = State::Done;
                            return;
                        }
                    }
                    return;
                }
                if (!inChunk_) {
                    if (!takeLine(line)) return;
                    const std::size_t semi = line.find(';');
                    const std::string_view sizeText = trim(std::string_view(line).substr(0, semi));
                    std::size_t size = 0;
                    const auto [ptr, ec] = std::from_chars(sizeText.data(), sizeText.data() + sizeText.size(), size, 16);
                    if (ec != std::errc() || ptr != sizeText.data() + sizeText.size()) {
                        fail("a malformed chunk size");
                        return;
                    }
                    if (size == 0) {
                        inTrailers_ = true;
                        break;
                    }
                    if (response_.body.size() + size > maxBody_) {
                        fail("the response is too large");
                        return;
                    }
                    chunkRemaining_ = size;
                    inChunk_ = true;
                }
                if (buffer_.size() < chunkRemaining_ + 2) {
                    const std::size_t take = std::min(chunkRemaining_, buffer_.size());
                    response_.body.append(buffer_, 0, take);
                    buffer_.erase(0, take);
                    chunkRemaining_ -= take;
                    if (chunkRemaining_ > 0 || buffer_.size() < 2) {
                        return;
                    }
                }
                response_.body.append(buffer_, 0, chunkRemaining_);
                buffer_.erase(0, chunkRemaining_);
                chunkRemaining_ = 0;
                if (buffer_.rfind("\r\n", 0) != 0) {
                    fail("a chunk does not end with CRLF");
                    return;
                }
                buffer_.erase(0, 2);
                inChunk_ = false;
                break;
            }
            case State::Done:
            case State::Failed:
                return;
        }
    }
}

void ResponseParser::finish() {
    if (state_ == State::Body && closeDelimited_) {
        state_ = State::Done;
    } else if (state_ != State::Done && state_ != State::Failed) {
        fail("the connection closed before the response was complete");
    }
}

std::string base64Encode(std::string_view bytes) {
    std::string out;
    out.reserve((bytes.size() + 2) / 3 * 4);
    std::size_t i = 0;
    while (i + 2 < bytes.size()) {
        const unsigned v = (static_cast<unsigned>(static_cast<unsigned char>(bytes[i])) << 16) |
                           (static_cast<unsigned>(static_cast<unsigned char>(bytes[i + 1])) << 8) |
                           static_cast<unsigned>(static_cast<unsigned char>(bytes[i + 2]));
        out += kAlphabet[(v >> 18) & 63];
        out += kAlphabet[(v >> 12) & 63];
        out += kAlphabet[(v >> 6) & 63];
        out += kAlphabet[v & 63];
        i += 3;
    }
    if (i + 1 == bytes.size()) {
        const unsigned v = static_cast<unsigned>(static_cast<unsigned char>(bytes[i])) << 16;
        out += kAlphabet[(v >> 18) & 63];
        out += kAlphabet[(v >> 12) & 63];
        out += "==";
    } else if (i + 2 == bytes.size()) {
        const unsigned v = (static_cast<unsigned>(static_cast<unsigned char>(bytes[i])) << 16) |
                           (static_cast<unsigned>(static_cast<unsigned char>(bytes[i + 1])) << 8);
        out += kAlphabet[(v >> 18) & 63];
        out += kAlphabet[(v >> 12) & 63];
        out += kAlphabet[(v >> 6) & 63];
        out += '=';
    }
    return out;
}

std::optional<std::string> base64Decode(std::string_view text) {
    std::string out;
    unsigned value = 0;
    int bits = -8;
    for (char c : text) {
        if (c == '=' || c == '\r' || c == '\n' || c == ' ' || c == '\t') {
            continue;
        }
        char normal = c == '-' ? '+' : (c == '_' ? '/' : c);
        const std::size_t at = kAlphabet.find(normal);
        if (at == std::string_view::npos) {
            return std::nullopt;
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

std::string basicAuth(std::string_view user, std::string_view password) {
    std::string pair(user);
    pair += ':';
    pair += password;
    return "Basic " + base64Encode(pair);
}

std::string percentEncode(std::string_view text) {
    static constexpr char kHex[] = "0123456789ABCDEF";
    std::string out;
    for (char c : text) {
        const auto u = static_cast<unsigned char>(c);
        if (std::isalnum(u) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += c;
        } else {
            out += '%';
            out += kHex[u >> 4];
            out += kHex[u & 15];
        }
    }
    return out;
}

}
