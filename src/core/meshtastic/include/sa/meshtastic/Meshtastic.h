#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace sa::meshtastic {

inline constexpr std::uint32_t kBroadcast = 0xFFFFFFFFu;
inline constexpr std::size_t kMaxFrame = 512;
inline constexpr std::string_view kAllChatRooms = "All Chat Rooms";

enum class Port : std::uint32_t {
    Text = 1,
    Position = 3,
    NodeInfo = 4,
    AtakPlugin = 72,
    AtakPluginV2 = 78,
    AtakForwarder = 257,
};

using Bytes = std::vector<std::uint8_t>;

struct TakPli {
    std::string callsign;
    std::string uid;
    int role = 0;
    int team = 0;
    std::optional<std::uint32_t> battery;
    std::int32_t latitudeI = 0;
    std::int32_t longitudeI = 0;
    std::int32_t altitude = 0;
    std::uint32_t speed = 0;
    std::uint32_t course = 0;
};

struct TakChat {
    std::string callsign;
    std::string uid;
    std::string messageId;
    std::string message;
    std::string to;
};

struct Position {
    std::int32_t latitudeI = 0;
    std::int32_t longitudeI = 0;
    bool hasLatLon = false;
    std::optional<std::int32_t> altitude;
    std::optional<std::uint32_t> time;
    std::optional<std::uint32_t> groundSpeed;
    std::optional<std::uint32_t> groundTrack;
};

struct User {
    std::string id;
    std::string longName;
    std::string shortName;
};

struct MyInfo {
    std::uint32_t nodeNum = 0;
};

struct NodeInfo {
    std::uint32_t nodeNum = 0;
    std::optional<User> user;
    std::optional<Position> position;
};

struct ConfigComplete {
    std::uint32_t id = 0;
};

struct PacketMeta {
    std::uint32_t from = 0;
    std::uint32_t to = kBroadcast;
    std::uint32_t channel = 0;
    std::uint32_t id = 0;
};

struct TakPliEvent {
    PacketMeta meta;
    TakPli pli;
};

struct TakChatEvent {
    PacketMeta meta;
    TakChat chat;
};

struct PositionEvent {
    PacketMeta meta;
    Position position;
};

struct UserEvent {
    PacketMeta meta;
    User user;
};

struct TextEvent {
    PacketMeta meta;
    std::string text;
};

struct CotXmlEvent {
    PacketMeta meta;
    std::string xml;
};

struct IgnoredEvent {
    PacketMeta meta;
    std::uint32_t port = 0;
    std::string reason;
};

using Event = std::variant<MyInfo, NodeInfo, ConfigComplete, TakPliEvent, TakChatEvent, PositionEvent, UserEvent,
                           TextEvent, CotXmlEvent, IgnoredEvent>;

std::optional<TakPli> decodeTakPli(const Bytes& payload);
std::optional<TakChat> decodeTakChat(const Bytes& payload);
bool takPacketCompressed(const Bytes& payload);
std::optional<Position> decodePosition(const Bytes& payload);
std::optional<User> decodeUser(const Bytes& payload);
std::optional<std::string> inflateCot(const Bytes& payload);

std::optional<Event> decodeFromRadio(const Bytes& message);

class StreamDecoder {
public:
    void feed(const std::uint8_t* data, std::size_t size);
    void feed(const Bytes& data) { feed(data.data(), data.size()); }
    std::vector<Event> take();
    std::size_t skippedBytes() const { return skipped_; }

private:
    Bytes buffer_;
    std::vector<Event> events_;
    std::size_t skipped_ = 0;
};

struct OurPli {
    std::string callsign;
    std::string uid;
    int role = 1;
    int team = 10;
    std::optional<std::uint32_t> battery;
    double lat = 0.0;
    double lon = 0.0;
    double altitude = 0.0;
    double speedMps = 0.0;
    std::optional<double> courseDeg;
};

struct OurChat {
    std::string callsign;
    std::string uid;
    std::string messageId;
    std::string message;
};

Bytes encodeTakPli(const OurPli& pli);
Bytes encodeTakChat(const OurChat& chat);
Bytes frame(const Bytes& message);
Bytes wantConfigFrame(std::uint32_t id);
Bytes heartbeatFrame();
Bytes toRadioFrame(Port port, const Bytes& payload, std::uint32_t channel = 0, std::uint32_t to = kBroadcast);

std::string teamName(int team);
int teamFromName(std::string_view name);
std::string roleName(int role);
int roleFromName(std::string_view name);
std::string nodeId(std::uint32_t nodeNum);

}  // namespace sa::meshtastic
