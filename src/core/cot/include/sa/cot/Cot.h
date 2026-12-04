#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace sa::cot {

enum class FrameKind { Unknown, Xml, Protobuf };

struct Frame {
    FrameKind kind = FrameKind::Unknown;
    int version = -1;
    std::string_view payload;
};

Frame classifyFrame(std::string_view bytes);

struct Thresholds {
    std::optional<double> autoalert;
    std::optional<double> review;
};

struct SordSource {
    std::string sensor;
    std::string mode;
    std::optional<double> altitudeAglM;
};

struct SordMission {
    std::string id;
    std::string op;
};

struct SordMedia {
    std::string type;
    std::string url;
    std::optional<double> bytes;
};

struct Detection {
    std::string uid;
    double lat = 0.0;
    double lon = 0.0;
    // False for a TAK user at 0,0, which is how ATAK reports itself before it has a location fix.
    bool hasPosition = true;
    double hae = 0.0;
    std::string callsign;
    std::string remarks;
    double score = 1.0;
    std::optional<double> thermalScore;
    std::optional<double> rgbScore;
    std::optional<Thresholds> thresholds;
    std::optional<std::string> tier;
    std::optional<SordSource> source;
    std::optional<SordMission> mission;
    std::optional<SordMedia> media;
    std::string via;
    std::optional<std::string> color;
    std::string affiliation;
    std::int64_t ts = 0;
    std::string cotType;
    std::string cotTime;
    std::string stale;
    std::string how;
    std::string endpoint{};
    std::string takvPlatform{};
    std::optional<double> courseDeg{};
    std::vector<std::pair<double, double>> points{};
    std::optional<std::string> strokeArgb{};
    std::optional<std::string> fillArgb{};
    std::optional<double> strokeWeight{};
    std::optional<double> radius{};
    bool sord = false;
};

struct Chat {
    std::string uid;
    std::string from;
    std::string room;
    std::string text;
    std::int64_t ts = 0;
    std::string chatId{};
    std::string senderUid{};
};

struct Delete {
    std::string uid;
    std::int64_t ts = 0;
};

struct Control {
    double minProtoVersion = 0.0;
    double maxProtoVersion = 0.0;
    std::string contactUid;
    std::int64_t ts = 0;
};

using Event = std::variant<Detection, Chat, Control, Delete>;

std::optional<Event> decodeFrame(std::string_view bytes, std::int64_t nowMs);

std::string affiliationOf(std::string_view cotType);

std::string canonicalDetectionUid(std::string_view uid);

struct Scores {
    double score = 1.0;
    std::optional<double> thermalScore;
    std::optional<double> rgbScore;
};

Scores extractScores(std::string_view remarks);

std::optional<std::int64_t> msFromIso(std::string_view iso);

std::string isoFromMs(double ms);

struct Takv {
    std::string device;
    std::string platform;
    std::string os;
    std::string version;
};

struct Pli {
    std::string uid;
    std::string callsign;
    double lat = 0.0;
    double lon = 0.0;
    double hae = 0.0;
    std::string role = "Team Member";
    std::string team = "Cyan";
    double staleSeconds = 60.0;
    std::string endpoint{};
    std::optional<Takv> takv;
    std::optional<int> battery;
    std::optional<double> courseDeg;
    std::optional<double> speedMps;
};

struct Marker {
    std::string uid;
    std::string callsign;
    double lat = 0.0;
    double lon = 0.0;
    std::string cotType = "a-f-G";
    std::string remarks;
    double staleSeconds = 3600.0;
};

struct UasSensor {
    double azimuthDeg = 0.0;
    double elevationDeg = -45.0;
    double rollDeg = 0.0;
    double fovDeg = 66.0;
    double vfovDeg = 41.0;
    double rangeM = 0.0;
    std::string model;
};

struct Uas {
    std::string uid;
    std::string callsign;
    std::string cotType = "a-f-A-M-H-Q";
    double lat = 0.0;
    double lon = 0.0;
    double hae = 0.0;
    std::optional<double> courseDeg;
    std::optional<double> speedMps;
    std::optional<UasSensor> sensor;
    std::string videoUrl;
    std::optional<int> battery;
    std::string remarks;
    double staleSeconds = 10.0;
};

struct Spi {
    std::string uid;
    std::string callsign;
    std::string parentUid;
    std::string parentType = "a-f-A-M-H-Q";
    double lat = 0.0;
    double lon = 0.0;
    double hae = 0.0;
    double staleSeconds = 10.0;
};

struct GeoChat {
    std::string senderUid{};
    std::string callsign;
    std::string text;
    std::string room = "All Chat Rooms";
    double staleSeconds = 120.0;
    std::string toUid{};
    std::string toCallsign{};
};

enum class TakShape { Point, Line, Polygon, Circle };

struct TakObject {
    std::string uid;
    TakShape shape = TakShape::Point;
    std::string name;
    std::string remarks;
    std::string colorHex;
    std::vector<std::pair<double, double>> points{};
    double radius = 0.0;
    std::optional<double> fillOpacity;
    std::optional<double> width;
    std::string extra{};
    std::string cotType{};
};

constexpr std::size_t kTakMaxShapePoints = 400;

std::optional<std::string> argbToHex(std::string_view argb);
std::optional<double> argbAlpha(std::string_view argb);
std::optional<std::string> hexToArgb(std::string_view hex, double alpha = 1.0);

bool isTakContact(const Detection& d);
bool isTakMapObject(const Detection& d);
std::optional<TakObject> takObjectFrom(const Detection& d);

std::string buildTakObjectCot(const TakObject& object, std::string_view selfUid, std::string_view callsign,
                              std::int64_t nowMs);
std::string buildTakDeleteCot(std::string_view uid, std::int64_t nowMs, std::string_view itemId = {});

std::string buildPliCot(const Pli& pli, std::int64_t nowMs);

std::string buildMarkerCot(const Marker& marker, std::int64_t nowMs);

std::string buildUasCot(const Uas& uas, std::int64_t nowMs);

std::string buildSpiCot(const Spi& spi, std::int64_t nowMs);

std::string buildGeoChatCot(const GeoChat& chat, std::int64_t nowMs, std::string_view messageId);

std::string randomMessageId();

bool isOwnEcho(std::string_view bytes);

bool isOwnEcho(std::string_view bytes, std::string_view selfUid);

struct DetectionStyle {
    std::string fill;
    std::string stroke;
    std::string tier;
};

DetectionStyle detectionStyle(double score, std::string_view cotType, const std::optional<Thresholds>& thresholds);

}  // namespace sa::cot
