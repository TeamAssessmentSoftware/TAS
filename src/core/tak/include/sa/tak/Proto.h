#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "sa/tak/Event.h"

namespace sa::tak {

inline constexpr unsigned char kMagic = 0xbf;
inline constexpr std::uint32_t kProtocolVersion = 1;
inline constexpr std::size_t kDefaultMaxFrame = 8u << 20;

struct Control {
    std::uint32_t minVersion = 0;
    std::uint32_t maxVersion = 0;
    std::string contactUid;
};

struct Message {
    std::optional<Event> event;
    std::optional<Control> control;
    std::uint64_t submissionTime = 0;
    std::uint64_t creationTime = 0;
};

std::string encodeEvent(const Event& event);
std::string encodeControl(const Control& control);
std::optional<Message> decodeMessage(std::string_view bytes, std::int64_t nowMs);
std::optional<Event> decodeEvent(std::string_view bytes, std::int64_t nowMs);

std::string appendVarint(std::string out, std::uint64_t value);
std::optional<std::pair<std::uint64_t, std::size_t>> readVarint(std::string_view bytes);

std::string meshFrame(std::string_view payload);
std::optional<std::string_view> parseMesh(std::string_view datagram);
std::string streamFrame(std::string_view payload);

struct Frame {
    bool proto = false;
    std::string data;
};

class StreamReader {
public:
    enum class Error { None, TooLarge, Malformed };

    explicit StreamReader(std::size_t maxFrame = kDefaultMaxFrame) : max_(maxFrame) {}

    void feed(std::string_view bytes);
    std::optional<Frame> next();
    Error error() const { return error_; }
    std::size_t buffered() const { return buffer_.size() - start_; }

private:
    struct Scan {
        std::size_t pos = 0;
        int depth = 0;
    };

    std::optional<Frame> protoFrame(bool& needMore);
    void compact();

    std::string buffer_;
    std::size_t start_ = 0;
    std::size_t max_;
    Scan scan_;
    Error error_ = Error::None;
};

inline constexpr std::string_view kProtocolSupport = "t-x-takp-v";
inline constexpr std::string_view kProtocolRequest = "t-x-takp-q";
inline constexpr std::string_view kProtocolResponse = "t-x-takp-r";
inline constexpr std::string_view kPing = "t-x-c-t";
inline constexpr std::string_view kPong = "t-x-c-t-r";

bool offersProtocol(const Event& event, std::uint32_t version = kProtocolVersion);
Event protocolRequest(std::uint32_t version, std::int64_t nowMs);
std::optional<bool> protocolAccepted(const Event& event);
Event ping(std::string_view selfUid, std::int64_t nowMs);

}
