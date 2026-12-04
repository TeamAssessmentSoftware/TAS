#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sa::net {

using Headers = std::vector<std::pair<std::string, std::string>>;

struct Url {
    std::string scheme;
    std::string host;
    std::uint16_t port = 0;
    std::string target = "/";
};

std::optional<Url> parseUrl(std::string_view url);

struct HttpRequest {
    std::string method = "GET";
    std::string host;
    std::uint16_t port = 443;
    bool tls = true;
    std::string target = "/";
    Headers headers;
    std::string body;
};

std::string serialize(const HttpRequest& request);

struct HttpResponse {
    int status = 0;
    std::string reason;
    Headers headers;
    std::string body;

    std::optional<std::string> header(std::string_view name) const;
};

class ResponseParser {
public:
    explicit ResponseParser(std::size_t maxBody = 64u << 20) : maxBody_(maxBody) {}

    void feed(std::string_view bytes);
    void finish();

    bool done() const { return state_ == State::Done; }
    bool failed() const { return state_ == State::Failed; }
    const std::string& error() const { return error_; }
    const HttpResponse& response() const { return response_; }

private:
    enum class State { StatusLine, HeaderLines, Body, Chunked, Done, Failed };

    bool takeLine(std::string& line);
    void fail(std::string why);
    void parse();

    State state_ = State::StatusLine;
    std::string buffer_;
    std::size_t maxBody_;
    std::optional<std::size_t> contentLength_;
    std::size_t chunkRemaining_ = 0;
    bool inChunk_ = false;
    bool inTrailers_ = false;
    bool closeDelimited_ = false;
    HttpResponse response_;
    std::string error_;
};

std::string base64Encode(std::string_view bytes);
std::optional<std::string> base64Decode(std::string_view text);
std::string basicAuth(std::string_view user, std::string_view password);
std::string percentEncode(std::string_view text);

}
