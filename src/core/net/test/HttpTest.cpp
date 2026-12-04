#include <catch2/catch_test_macros.hpp>

#include <string>
#include <vector>

#include "sa/net/Http.h"

using namespace sa::net;

namespace {

HttpResponse parseInPieces(const std::string& raw, std::size_t piece, bool closeAtEnd = false) {
    ResponseParser parser;
    for (std::size_t at = 0; at < raw.size(); at += piece) {
        parser.feed(std::string_view(raw).substr(at, piece));
    }
    if (closeAtEnd) {
        parser.finish();
    }
    REQUIRE(parser.done());
    return parser.response();
}

}

TEST_CASE("URLs give scheme, host, port and target") {
    const auto a = parseUrl("https://tak.example.org:8446/Marti/api/tls/config");
    REQUIRE(a);
    CHECK(a->scheme == "https");
    CHECK(a->host == "tak.example.org");
    CHECK(a->port == 8446);
    CHECK(a->target == "/Marti/api/tls/config");
    const auto b = parseUrl("ssl://[fd00::12]:8089");
    REQUIRE(b);
    CHECK(b->host == "fd00::12");
    CHECK(b->port == 8089);
    CHECK(b->target == "/");
    const auto c = parseUrl("http://10.0.0.5");
    REQUIRE(c);
    CHECK(c->port == 80);
    CHECK_FALSE(parseUrl("tak.example.org"));
    CHECK_FALSE(parseUrl("https://host:99999/"));
}

TEST_CASE("a request is written as HTTP/1.1 with Host, length and a closed connection") {
    HttpRequest r;
    r.method = "POST";
    r.host = "tak.example.org";
    r.port = 8446;
    r.target = "/Marti/api/tls/signClient/v2?clientUid=abc&version=1";
    r.headers = {{"Authorization", basicAuth("alice", "pass")}, {"Accept", "application/json"}};
    r.body = "CSR";
    CHECK(serialize(r) ==
          "POST /Marti/api/tls/signClient/v2?clientUid=abc&version=1 HTTP/1.1\r\n"
          "Host: tak.example.org:8446\r\n"
          "Authorization: Basic YWxpY2U6cGFzcw==\r\n"
          "Accept: application/json\r\n"
          "Connection: close\r\n"
          "Content-Length: 3\r\n"
          "\r\nCSR");
}

TEST_CASE("responses with a length, in chunks, or to the close all arrive whole in any pieces") {
    const std::string sized = "HTTP/1.1 200 OK\r\nContent-Type: application/json\r\nContent-Length: 11\r\n\r\n{\"ok\":true}";
    const std::string chunked =
        "HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n5\r\nhello\r\n6;x=y\r\n world\r\n0\r\nX-Trail: 1\r\n\r\n";
    const std::string closed = "HTTP/1.0 200 OK\r\n\r\nuntil the end";
    for (const std::size_t piece : {static_cast<std::size_t>(1), static_cast<std::size_t>(3), static_cast<std::size_t>(4096)}) {
        const auto a = parseInPieces(sized, piece);
        CHECK(a.status == 200);
        CHECK(a.header("content-type") == std::optional<std::string>("application/json"));
        CHECK(a.body == "{\"ok\":true}");
        const auto b = parseInPieces(chunked, piece);
        CHECK(b.body == "hello world");
        const auto c = parseInPieces(closed, piece, true);
        CHECK(c.body == "until the end");
    }
}

TEST_CASE("a response cut short is an error, not a short body") {
    ResponseParser parser;
    parser.feed("HTTP/1.1 200 OK\r\nContent-Length: 10\r\n\r\nshort");
    parser.finish();
    CHECK(parser.failed());
    ResponseParser junk;
    junk.feed("SSH-2.0-OpenSSH\r\n");
    CHECK(junk.failed());
}

TEST_CASE("base64 and percent-encoding") {
    for (const std::string& s : std::vector<std::string>{"", "a", "ab", "abc", "abcd", std::string("\x00\xff\x10", 3)}) {
        CHECK(base64Decode(base64Encode(s)) == std::optional<std::string>(s));
    }
    CHECK(base64Encode("alice:pass") == "YWxpY2U6cGFzcw==");
    CHECK(percentEncode("ANDROID-1 2/3") == "ANDROID-1%202%2F3");
}
