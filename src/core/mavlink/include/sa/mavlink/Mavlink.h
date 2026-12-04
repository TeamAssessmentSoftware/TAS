#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace sa::mavlink {

using Bytes = std::vector<std::uint8_t>;

namespace msg {
inline constexpr std::uint32_t Heartbeat = 0;
inline constexpr std::uint32_t SysStatus = 1;
inline constexpr std::uint32_t GpsRawInt = 24;
inline constexpr std::uint32_t Attitude = 30;
inline constexpr std::uint32_t GlobalPositionInt = 33;
inline constexpr std::uint32_t MissionRequest = 40;
inline constexpr std::uint32_t MissionSetCurrent = 41;
inline constexpr std::uint32_t MissionCurrent = 42;
inline constexpr std::uint32_t MissionCount = 44;
inline constexpr std::uint32_t MissionClearAll = 45;
inline constexpr std::uint32_t MissionItemReached = 46;
inline constexpr std::uint32_t MissionAck = 47;
inline constexpr std::uint32_t MissionRequestInt = 51;
inline constexpr std::uint32_t RequestDataStream = 66;
inline constexpr std::uint32_t MissionItemInt = 73;
inline constexpr std::uint32_t VfrHud = 74;
inline constexpr std::uint32_t CommandInt = 75;
inline constexpr std::uint32_t CommandLong = 76;
inline constexpr std::uint32_t CommandAck = 77;
inline constexpr std::uint32_t SetPositionTargetGlobalInt = 86;
inline constexpr std::uint32_t HomePosition = 242;
inline constexpr std::uint32_t ExtendedSysState = 245;
inline constexpr std::uint32_t StatusText = 253;
inline constexpr std::uint32_t MountOrientation = 265;
inline constexpr std::uint32_t GimbalDeviceAttitudeStatus = 285;
}

namespace cmd {
inline constexpr std::uint16_t NavWaypoint = 16;
inline constexpr std::uint16_t NavLoiterUnlim = 17;
inline constexpr std::uint16_t NavLoiterTurns = 18;
inline constexpr std::uint16_t NavReturnToLaunch = 20;
inline constexpr std::uint16_t NavLand = 21;
inline constexpr std::uint16_t NavTakeoff = 22;
inline constexpr std::uint16_t NavVtolTakeoff = 84;
inline constexpr std::uint16_t NavVtolLand = 85;
inline constexpr std::uint16_t DoLandStart = 189;
inline constexpr std::uint16_t DoOrbit = 34;
inline constexpr std::uint16_t DoSetMode = 176;
inline constexpr std::uint16_t DoChangeSpeed = 178;
inline constexpr std::uint16_t DoReposition = 192;
inline constexpr std::uint16_t DoPauseContinue = 193;
inline constexpr std::uint16_t DoSetRoiLocation = 195;
inline constexpr std::uint16_t DoSetRoiNone = 197;
inline constexpr std::uint16_t DoSetMissionCurrent = 224;
inline constexpr std::uint16_t MissionStart = 300;
inline constexpr std::uint16_t ComponentArmDisarm = 400;
inline constexpr std::uint16_t SetMessageInterval = 511;
inline constexpr std::uint16_t RequestMessage = 512;
inline constexpr std::uint16_t DoGimbalManagerPitchYaw = 1000;
inline constexpr std::uint16_t ImageStartCapture = 2000;
}

namespace frame {
inline constexpr std::uint8_t Global = 0;
inline constexpr std::uint8_t Mission = 2;
inline constexpr std::uint8_t GlobalRelativeAlt = 3;
inline constexpr std::uint8_t GlobalInt = 5;
inline constexpr std::uint8_t GlobalRelativeAltInt = 6;
inline constexpr std::uint8_t GlobalTerrainAltInt = 11;
}

inline constexpr std::uint8_t kGcsSystem = 255;
inline constexpr std::uint8_t kGcsComponent = 190;
inline constexpr std::uint8_t kAutopilotComponent = 1;
inline constexpr std::uint8_t kMavTypeGcs = 6;
inline constexpr std::uint8_t kAutopilotInvalid = 8;
inline constexpr std::uint8_t kModeFlagArmed = 128;
inline constexpr std::uint8_t kModeFlagCustom = 1;

enum class Result : std::uint8_t {
    Accepted = 0,
    TemporarilyRejected = 1,
    Denied = 2,
    Unsupported = 3,
    Failed = 4,
    InProgress = 5,
    Cancelled = 6,
};

std::string resultText(std::uint8_t result);
std::string missionResultText(std::uint8_t result);

std::uint16_t crcX25(const std::uint8_t* data, std::size_t size, std::uint16_t crc = 0xFFFF);
std::optional<std::uint8_t> crcExtra(std::uint32_t msgid);
std::size_t payloadLength(std::uint32_t msgid);

struct Frame {
    int version = 2;
    std::size_t length = 0;
    std::uint8_t seq = 0;
    std::uint8_t sysid = 0;
    std::uint8_t compid = 0;
    std::uint32_t msgid = 0;
    Bytes payload;
};

class Parser {
public:
    void feed(const std::uint8_t* data, std::size_t size);
    void feed(const Bytes& data) { feed(data.data(), data.size()); }
    std::vector<Frame> take();
    std::size_t goodFrames() const { return good_; }
    std::size_t badFrames() const { return bad_; }
    std::size_t unknownFrames() const { return unknown_; }

private:
    Bytes buffer_;
    std::vector<Frame> frames_;
    std::size_t good_ = 0;
    std::size_t bad_ = 0;
    std::size_t unknown_ = 0;
};

class Encoder {
public:
    Encoder(std::uint8_t sysid = kGcsSystem, std::uint8_t compid = kGcsComponent) : sysid_(sysid), compid_(compid) {}
    Bytes encode(std::uint32_t msgid, const Bytes& payload);
    Bytes encodeV1(std::uint32_t msgid, const Bytes& payload);
    std::uint8_t nextSeq() const { return seq_; }

private:
    std::uint8_t sysid_;
    std::uint8_t compid_;
    std::uint8_t seq_ = 0;
};

struct Heartbeat {
    std::uint32_t customMode = 0;
    std::uint8_t type = 0;
    std::uint8_t autopilot = 0;
    std::uint8_t baseMode = 0;
    std::uint8_t systemStatus = 0;
    std::uint8_t mavlinkVersion = 0;
    bool armed() const { return (baseMode & kModeFlagArmed) != 0; }
};

struct SysStatus {
    std::optional<double> voltageV;
    std::optional<double> currentA;
    std::optional<int> remainingPct;
    std::uint32_t sensorsPresent = 0;
    std::uint32_t sensorsEnabled = 0;
    std::uint32_t sensorsHealth = 0;
    double dropRatePct = 0.0;
};

struct GpsRaw {
    int fixType = 0;
    std::optional<int> satellites;
    double lat = 0.0;
    double lon = 0.0;
    double altMslM = 0.0;
    std::optional<double> hdop;
    std::optional<double> speedMps;
    std::optional<double> courseDeg;
};

struct Attitude {
    double rollDeg = 0.0;
    double pitchDeg = 0.0;
    double yawDeg = 0.0;
};

struct GlobalPosition {
    double lat = 0.0;
    double lon = 0.0;
    double altMslM = 0.0;
    double altRelM = 0.0;
    double vnMps = 0.0;
    double veMps = 0.0;
    double vdMps = 0.0;
    std::optional<double> headingDeg;
};

struct VfrHud {
    double airspeedMps = 0.0;
    double groundspeedMps = 0.0;
    double altMslM = 0.0;
    double climbMps = 0.0;
    double headingDeg = 0.0;
    int throttlePct = 0;
};

struct CommandAck {
    std::uint16_t command = 0;
    std::uint8_t result = 0;
    std::uint8_t progress = 0;
    std::uint8_t targetSystem = 0;
    std::uint8_t targetComponent = 0;
};

struct MissionRequest {
    std::uint16_t seq = 0;
    std::uint8_t targetSystem = 0;
    std::uint8_t targetComponent = 0;
    std::uint8_t missionType = 0;
    bool asInt = false;
};

struct MissionAck {
    std::uint8_t targetSystem = 0;
    std::uint8_t targetComponent = 0;
    std::uint8_t type = 0;
    std::uint8_t missionType = 0;
};

struct MissionCurrent {
    std::uint16_t seq = 0;
    std::optional<std::uint16_t> total;
};

struct MissionItemReached {
    std::uint16_t seq = 0;
};

struct HomePosition {
    double lat = 0.0;
    double lon = 0.0;
    double altMslM = 0.0;
};

struct ExtendedSysState {
    std::uint8_t vtolState = 0;
    std::uint8_t landedState = 0;
};

struct StatusText {
    std::uint8_t severity = 6;
    std::string text;
};

struct MountOrientation {
    double rollDeg = 0.0;
    double pitchDeg = 0.0;
    double yawDeg = 0.0;
    std::optional<double> yawAbsoluteDeg;
};

struct GimbalAttitude {
    double rollDeg = 0.0;
    double pitchDeg = 0.0;
    double yawDeg = 0.0;
    bool yawInEarthFrame = false;
    std::uint8_t deviceId = 0;
};

using Message = std::variant<Heartbeat, SysStatus, GpsRaw, Attitude, GlobalPosition, VfrHud, CommandAck, MissionRequest,
                             MissionAck, MissionCurrent, MissionItemReached, HomePosition, ExtendedSysState, StatusText,
                             MountOrientation, GimbalAttitude>;

std::optional<Message> decode(const Frame& frame);

struct Outgoing {
    std::uint32_t msgid = 0;
    Bytes payload;
    std::optional<std::uint16_t> ackCommand;
};

Bytes heartbeatPayload(std::uint8_t type = kMavTypeGcs, std::uint8_t autopilot = kAutopilotInvalid,
                       std::uint8_t baseMode = 0, std::uint32_t customMode = 0, std::uint8_t systemStatus = 4);
Outgoing commandLong(std::uint8_t sys, std::uint8_t comp, std::uint16_t command, const std::array<float, 7>& params,
                     std::uint8_t confirmation = 0);
Outgoing commandInt(std::uint8_t sys, std::uint8_t comp, std::uint8_t frameId, std::uint16_t command, float p1, float p2,
                    float p3, float p4, double lat, double lon, float z);
Outgoing setPositionTargetGlobalInt(std::uint8_t sys, std::uint8_t comp, double lat, double lon, float altRelM);
Outgoing requestDataStream(std::uint8_t sys, std::uint8_t comp, std::uint8_t stream, std::uint16_t rateHz, bool start);

struct MissionItem {
    std::uint16_t command = cmd::NavWaypoint;
    std::uint8_t frameId = frame::GlobalRelativeAltInt;
    float p1 = 0.0F;
    float p2 = 0.0F;
    float p3 = 0.0F;
    float p4 = 0.0F;
    double lat = 0.0;
    double lon = 0.0;
    float alt = 0.0F;
    bool autocontinue = true;
};

Outgoing missionCount(std::uint8_t sys, std::uint8_t comp, std::uint16_t count, std::uint8_t missionType = 0);
Outgoing missionItemInt(std::uint8_t sys, std::uint8_t comp, std::uint16_t seq, const MissionItem& item,
                        std::uint8_t missionType = 0);
Outgoing missionClearAll(std::uint8_t sys, std::uint8_t comp, std::uint8_t missionType = 0);
Outgoing missionSetCurrent(std::uint8_t sys, std::uint8_t comp, std::uint16_t seq);

enum class Autopilot { Unknown, ArduPilot, Px4, Other };
enum class Airframe { Unknown, Multirotor, Helicopter, FixedWing, Vtol, Rover, Boat, Submarine, Other };

Autopilot autopilotOf(std::uint8_t autopilot);
Airframe airframeOf(std::uint8_t mavType);
bool isVehicle(std::uint8_t mavType, std::uint8_t autopilot);
bool flies(Airframe a);
bool hovers(Airframe a);
std::string airframeName(Airframe a);
std::string autopilotName(Autopilot a);

std::string modeName(Autopilot ap, Airframe af, std::uint8_t baseMode, std::uint32_t customMode);
std::vector<std::string> modeNames(Autopilot ap, Airframe af);

struct ModeRequest {
    float p1 = 0.0F;
    float p2 = 0.0F;
    float p3 = 0.0F;
};
std::optional<ModeRequest> modeRequest(Autopilot ap, Airframe af, std::string_view name);

enum class Role { Hold, Guided, Return, Land, Mission, Takeoff, Orbit };
std::string modeFor(Autopilot ap, Airframe af, Role role);

struct Target {
    std::uint8_t sys = 1;
    std::uint8_t comp = kAutopilotComponent;
    Autopilot autopilot = Autopilot::Unknown;
    Airframe airframe = Airframe::Unknown;
    std::optional<double> homeAltMslM;
    bool armed = false;
};

std::vector<Outgoing> setModeCommands(const Target& t, std::string_view name);
std::vector<Outgoing> armCommands(const Target& t, bool arm);
std::vector<Outgoing> takeoffCommands(const Target& t, double altRelM);
std::vector<Outgoing> landCommands(const Target& t);
std::vector<Outgoing> returnCommands(const Target& t);
std::vector<Outgoing> holdCommands(const Target& t);
std::vector<Outgoing> goToCommands(const Target& t, double lat, double lon, double altRelM);
std::vector<Outgoing> orbitCommands(const Target& t, double lat, double lon, double radiusM, double altRelM);
std::vector<Outgoing> startMissionCommands(const Target& t);
std::vector<Outgoing> speedCommands(const Target& t, double mps);
std::vector<Outgoing> lookAtCommands(const Target& t, double lat, double lon, double altMslM);
std::vector<Outgoing> lookAheadCommands(const Target& t);
std::vector<Outgoing> gimbalCommands(const Target& t, double pitchDeg, double yawDeg);
std::vector<Outgoing> photoCommands(const Target& t);
std::vector<Outgoing> streamRequests(const Target& t);

enum class EndAction { Return, Land, Hold };

struct RoutePoint {
    double lat = 0.0;
    double lon = 0.0;
    double altRelM = 0.0;
    double holdS = 0.0;
    double orbitRadiusM = 0.0;
    double orbitTurns = 0.0;
};

struct RoutePlan {
    std::vector<RoutePoint> points;
    double takeoffAltRelM = 30.0;
    std::optional<double> speedMps;
    EndAction end = EndAction::Return;
    bool includeTakeoff = true;
    std::optional<std::pair<double, double>> home;
};

std::vector<MissionItem> buildMission(const Target& t, const RoutePlan& plan);

class MissionUpload {
public:
    enum class State { Idle, Sending, Done, Failed };

    std::optional<Outgoing> start(const Target& t, std::vector<MissionItem> items);
    std::optional<Outgoing> onRequest(const MissionRequest& r);
    void onAck(const MissionAck& a);
    std::optional<Outgoing> resend();
    void cancel();

    State state() const { return state_; }
    std::size_t total() const { return items_.size(); }
    std::size_t sent() const { return highest_; }
    std::string error() const { return error_; }
    int retries() const { return retries_; }

private:
    Target target_;
    std::vector<MissionItem> items_;
    State state_ = State::Idle;
    std::optional<Outgoing> last_;
    std::size_t highest_ = 0;
    std::string error_;
    int retries_ = 0;
};

struct VehicleState {
    std::uint8_t sys = 0;
    std::uint8_t comp = 0;
    Autopilot autopilot = Autopilot::Unknown;
    Airframe airframe = Airframe::Unknown;
    std::uint8_t mavType = 0;
    std::string mode;
    bool armed = false;
    std::uint8_t systemStatus = 0;
    std::optional<double> lat;
    std::optional<double> lon;
    std::optional<double> altMslM;
    std::optional<double> altRelM;
    std::optional<double> headingDeg;
    std::optional<double> groundspeedMps;
    std::optional<double> airspeedMps;
    std::optional<double> climbMps;
    std::optional<double> rollDeg;
    std::optional<double> pitchDeg;
    std::optional<double> voltageV;
    std::optional<double> currentA;
    std::optional<int> batteryPct;
    int gpsFix = 0;
    std::optional<int> satellites;
    std::optional<double> hdop;
    std::optional<HomePosition> home;
    std::uint8_t landedState = 0;
    std::optional<double> gimbalPitchDeg;
    std::optional<double> gimbalYawDeg;
    bool gimbalYawEarth = false;
    std::optional<std::uint16_t> missionSeq;
    std::optional<std::uint16_t> missionTotal;
    std::optional<std::int64_t> armedAtMs;

    bool apply(const Frame& f, const Message& m, std::int64_t nowMs);
    bool hasPosition() const { return lat.has_value() && lon.has_value(); }
    Target target() const;
    bool inAir() const;
};

std::string gpsFixText(int fixType);
std::string landedText(std::uint8_t landedState);

}
