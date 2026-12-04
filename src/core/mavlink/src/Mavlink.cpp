#include "sa/mavlink/Mavlink.h"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>
#include <limits>
#include <map>

namespace sa::mavlink {

namespace {

constexpr std::uint8_t kStxV1 = 0xFE;
constexpr std::uint8_t kStxV2 = 0xFD;
constexpr std::uint8_t kIncompatSigned = 0x01;
constexpr std::size_t kSignatureLength = 13;
constexpr std::size_t kMaxBuffer = 1 << 16;
constexpr double kRadToDeg = 57.29577951308232;
constexpr float kNaN = std::numeric_limits<float>::quiet_NaN();

struct MessageInfo {
    std::uint8_t crcExtra;
    std::uint8_t length;
};

const std::map<std::uint32_t, MessageInfo>& table() {
    static const std::map<std::uint32_t, MessageInfo> t = {
        {msg::Heartbeat, {50, 9}},
        {msg::SysStatus, {124, 43}},
        {msg::GpsRawInt, {24, 52}},
        {msg::Attitude, {39, 28}},
        {msg::GlobalPositionInt, {104, 28}},
        {msg::MissionRequest, {230, 5}},
        {msg::MissionSetCurrent, {28, 4}},
        {msg::MissionCurrent, {28, 6}},
        {msg::MissionCount, {221, 5}},
        {msg::MissionClearAll, {232, 3}},
        {msg::MissionItemReached, {11, 2}},
        {msg::MissionAck, {153, 4}},
        {msg::MissionRequestInt, {196, 5}},
        {msg::RequestDataStream, {148, 6}},
        {msg::MissionItemInt, {38, 38}},
        {msg::VfrHud, {20, 20}},
        {msg::CommandInt, {158, 35}},
        {msg::CommandLong, {152, 33}},
        {msg::CommandAck, {143, 10}},
        {msg::SetPositionTargetGlobalInt, {5, 53}},
        {msg::HomePosition, {104, 60}},
        {msg::ExtendedSysState, {130, 2}},
        {msg::StatusText, {83, 54}},
        {msg::MountOrientation, {26, 20}},
        {msg::GimbalDeviceAttitudeStatus, {137, 49}},
    };
    return t;
}

class Reader {
public:
    explicit Reader(const Bytes& b) : b_(b) {}
    std::uint8_t u8(std::size_t at) const { return at < b_.size() ? b_[at] : 0; }
    std::int8_t i8(std::size_t at) const { return static_cast<std::int8_t>(u8(at)); }
    std::uint16_t u16(std::size_t at) const {
        return static_cast<std::uint16_t>(u8(at) | (static_cast<unsigned>(u8(at + 1)) << 8));
    }
    std::int16_t i16(std::size_t at) const { return static_cast<std::int16_t>(u16(at)); }
    std::uint32_t u32(std::size_t at) const {
        return static_cast<std::uint32_t>(u8(at)) | (static_cast<std::uint32_t>(u8(at + 1)) << 8) |
               (static_cast<std::uint32_t>(u8(at + 2)) << 16) | (static_cast<std::uint32_t>(u8(at + 3)) << 24);
    }
    std::int32_t i32(std::size_t at) const { return static_cast<std::int32_t>(u32(at)); }
    float f32(std::size_t at) const { return std::bit_cast<float>(u32(at)); }

private:
    const Bytes& b_;
};

class Writer {
public:
    explicit Writer(std::size_t length) : b_(length, 0) {}
    void u8(std::size_t at, std::uint8_t v) { b_[at] = v; }
    void u16(std::size_t at, std::uint16_t v) {
        b_[at] = static_cast<std::uint8_t>(v & 0xFF);
        b_[at + 1] = static_cast<std::uint8_t>(v >> 8);
    }
    void u32(std::size_t at, std::uint32_t v) {
        for (int i = 0; i < 4; ++i) {
            b_[at + static_cast<std::size_t>(i)] = static_cast<std::uint8_t>((v >> (8 * i)) & 0xFF);
        }
    }
    void i32(std::size_t at, std::int32_t v) { u32(at, static_cast<std::uint32_t>(v)); }
    void f32(std::size_t at, float v) { u32(at, std::bit_cast<std::uint32_t>(v)); }
    Bytes take() { return std::move(b_); }

private:
    Bytes b_;
};

std::int32_t e7(double degrees) { return static_cast<std::int32_t>(std::llround(degrees * 1e7)); }

double wrap360(double deg) {
    double d = std::fmod(deg, 360.0);
    if (d < 0.0) {
        d += 360.0;
    }
    return d;
}

std::uint16_t accumulate(std::uint8_t byte, std::uint16_t crc) {
    std::uint8_t tmp = static_cast<std::uint8_t>(byte ^ static_cast<std::uint8_t>(crc & 0xFF));
    tmp = static_cast<std::uint8_t>(tmp ^ static_cast<std::uint8_t>(tmp << 4));
    return static_cast<std::uint16_t>((crc >> 8) ^ (static_cast<std::uint16_t>(tmp) << 8) ^
                                      (static_cast<std::uint16_t>(tmp) << 3) ^ (tmp >> 4));
}

}

std::uint16_t crcX25(const std::uint8_t* data, std::size_t size, std::uint16_t crc) {
    for (std::size_t i = 0; i < size; ++i) {
        crc = accumulate(data[i], crc);
    }
    return crc;
}

std::optional<std::uint8_t> crcExtra(std::uint32_t msgid) {
    const auto it = table().find(msgid);
    if (it == table().end()) {
        return std::nullopt;
    }
    return it->second.crcExtra;
}

std::size_t payloadLength(std::uint32_t msgid) {
    const auto it = table().find(msgid);
    return it == table().end() ? 0 : it->second.length;
}

std::string resultText(std::uint8_t result) {
    switch (result) {
        case 0: return "accepted";
        case 1: return "temporarily rejected";
        case 2: return "denied";
        case 3: return "not supported by this autopilot";
        case 4: return "failed";
        case 5: return "in progress";
        case 6: return "cancelled";
        default: return "result " + std::to_string(result);
    }
}

std::string missionResultText(std::uint8_t result) {
    switch (result) {
        case 0: return "accepted";
        case 1: return "error";
        case 2: return "a coordinate frame the autopilot does not support";
        case 3: return "a command the autopilot does not support";
        case 4: return "no space left for that many points";
        case 5: return "an invalid point";
        case 13: return "points out of sequence";
        case 14: return "denied";
        case 15: return "cancelled";
        default:
            if (result >= 6 && result <= 12) {
                return "an invalid value in a point";
            }
            return "result " + std::to_string(result);
    }
}

void Parser::feed(const std::uint8_t* data, std::size_t size) {
    buffer_.insert(buffer_.end(), data, data + size);
    std::size_t at = 0;
    while (at < buffer_.size()) {
        const std::uint8_t stx = buffer_[at];
        if (stx != kStxV1 && stx != kStxV2) {
            ++at;
            continue;
        }
        const bool v2 = stx == kStxV2;
        const std::size_t header = v2 ? 10 : 6;
        if (buffer_.size() - at < header) {
            break;
        }
        const std::size_t len = buffer_[at + 1];
        std::uint8_t incompat = 0;
        if (v2) {
            incompat = buffer_[at + 2];
            if ((incompat & ~kIncompatSigned) != 0) {
                ++bad_;
                ++at;
                continue;
            }
        }
        const std::size_t total = header + len + 2 + ((incompat & kIncompatSigned) != 0 ? kSignatureLength : 0);
        if (buffer_.size() - at < total) {
            break;
        }
        Frame f;
        f.version = v2 ? 2 : 1;
        f.length = len;
        if (v2) {
            f.seq = buffer_[at + 4];
            f.sysid = buffer_[at + 5];
            f.compid = buffer_[at + 6];
            f.msgid = static_cast<std::uint32_t>(buffer_[at + 7]) | (static_cast<std::uint32_t>(buffer_[at + 8]) << 8) |
                      (static_cast<std::uint32_t>(buffer_[at + 9]) << 16);
        } else {
            f.seq = buffer_[at + 2];
            f.sysid = buffer_[at + 3];
            f.compid = buffer_[at + 4];
            f.msgid = buffer_[at + 5];
        }
        const auto extra = crcExtra(f.msgid);
        if (!extra) {
            ++unknown_;
            at += total;
            continue;
        }
        std::uint16_t crc = crcX25(buffer_.data() + at + 1, header - 1 + len);
        crc = accumulate(*extra, crc);
        const std::size_t crcAt = at + header + len;
        const std::uint16_t wire =
            static_cast<std::uint16_t>(buffer_[crcAt] | (static_cast<unsigned>(buffer_[crcAt + 1]) << 8));
        if (crc != wire) {
            ++bad_;
            ++at;
            continue;
        }
        f.payload.assign(buffer_.begin() + static_cast<std::ptrdiff_t>(at + header),
                         buffer_.begin() + static_cast<std::ptrdiff_t>(at + header + len));
        if (f.payload.size() < payloadLength(f.msgid)) {
            f.payload.resize(payloadLength(f.msgid), 0);
        }
        frames_.push_back(std::move(f));
        ++good_;
        at += total;
    }
    buffer_.erase(buffer_.begin(), buffer_.begin() + static_cast<std::ptrdiff_t>(at));
    if (buffer_.size() > kMaxBuffer) {
        buffer_.clear();
    }
}

std::vector<Frame> Parser::take() {
    std::vector<Frame> out;
    out.swap(frames_);
    return out;
}

Bytes Encoder::encode(std::uint32_t msgid, const Bytes& payload) {
    std::size_t len = payload.size();
    while (len > 1 && payload[len - 1] == 0) {
        --len;
    }
    Bytes out;
    out.reserve(12 + len);
    out.push_back(kStxV2);
    out.push_back(static_cast<std::uint8_t>(len));
    out.push_back(0);
    out.push_back(0);
    out.push_back(seq_++);
    out.push_back(sysid_);
    out.push_back(compid_);
    out.push_back(static_cast<std::uint8_t>(msgid & 0xFF));
    out.push_back(static_cast<std::uint8_t>((msgid >> 8) & 0xFF));
    out.push_back(static_cast<std::uint8_t>((msgid >> 16) & 0xFF));
    out.insert(out.end(), payload.begin(), payload.begin() + static_cast<std::ptrdiff_t>(len));
    std::uint16_t crc = crcX25(out.data() + 1, out.size() - 1);
    crc = accumulate(crcExtra(msgid).value_or(0), crc);
    out.push_back(static_cast<std::uint8_t>(crc & 0xFF));
    out.push_back(static_cast<std::uint8_t>(crc >> 8));
    return out;
}

Bytes Encoder::encodeV1(std::uint32_t msgid, const Bytes& payload) {
    Bytes out;
    out.reserve(8 + payload.size());
    out.push_back(kStxV1);
    out.push_back(static_cast<std::uint8_t>(payload.size()));
    out.push_back(seq_++);
    out.push_back(sysid_);
    out.push_back(compid_);
    out.push_back(static_cast<std::uint8_t>(msgid & 0xFF));
    out.insert(out.end(), payload.begin(), payload.end());
    std::uint16_t crc = crcX25(out.data() + 1, out.size() - 1);
    crc = accumulate(crcExtra(msgid).value_or(0), crc);
    out.push_back(static_cast<std::uint8_t>(crc & 0xFF));
    out.push_back(static_cast<std::uint8_t>(crc >> 8));
    return out;
}

std::optional<Message> decode(const Frame& f) {
    const Reader r(f.payload);
    switch (f.msgid) {
        case msg::Heartbeat: {
            Heartbeat h;
            h.customMode = r.u32(0);
            h.type = r.u8(4);
            h.autopilot = r.u8(5);
            h.baseMode = r.u8(6);
            h.systemStatus = r.u8(7);
            h.mavlinkVersion = r.u8(8);
            return h;
        }
        case msg::SysStatus: {
            SysStatus s;
            s.sensorsPresent = r.u32(0);
            s.sensorsEnabled = r.u32(4);
            s.sensorsHealth = r.u32(8);
            if (const auto mv = r.u16(14); mv != 0xFFFF && mv != 0) {
                s.voltageV = mv / 1000.0;
            }
            if (const auto ca = r.i16(16); ca >= 0) {
                s.currentA = ca / 100.0;
            }
            if (const auto pct = r.i8(30); pct >= 0) {
                s.remainingPct = pct;
            }
            s.dropRatePct = r.u16(18) / 100.0;
            return s;
        }
        case msg::GpsRawInt: {
            GpsRaw g;
            g.lat = r.i32(8) / 1e7;
            g.lon = r.i32(12) / 1e7;
            g.altMslM = r.i32(16) / 1000.0;
            if (const auto eph = r.u16(20); eph != 0xFFFF) {
                g.hdop = eph / 100.0;
            }
            if (const auto vel = r.u16(24); vel != 0xFFFF) {
                g.speedMps = vel / 100.0;
            }
            if (const auto cog = r.u16(26); cog != 0xFFFF) {
                g.courseDeg = cog / 100.0;
            }
            g.fixType = r.u8(28);
            if (const auto sats = r.u8(29); sats != 0xFF) {
                g.satellites = sats;
            }
            return g;
        }
        case msg::Attitude: {
            Attitude a;
            a.rollDeg = r.f32(4) * kRadToDeg;
            a.pitchDeg = r.f32(8) * kRadToDeg;
            a.yawDeg = wrap360(r.f32(12) * kRadToDeg);
            return a;
        }
        case msg::GlobalPositionInt: {
            GlobalPosition g;
            g.lat = r.i32(4) / 1e7;
            g.lon = r.i32(8) / 1e7;
            g.altMslM = r.i32(12) / 1000.0;
            g.altRelM = r.i32(16) / 1000.0;
            g.vnMps = r.i16(20) / 100.0;
            g.veMps = r.i16(22) / 100.0;
            g.vdMps = r.i16(24) / 100.0;
            if (const auto hdg = r.u16(26); hdg != 0xFFFF) {
                g.headingDeg = hdg / 100.0;
            }
            return g;
        }
        case msg::VfrHud: {
            VfrHud v;
            v.airspeedMps = r.f32(0);
            v.groundspeedMps = r.f32(4);
            v.altMslM = r.f32(8);
            v.climbMps = r.f32(12);
            v.headingDeg = wrap360(r.i16(16));
            v.throttlePct = r.u16(18);
            return v;
        }
        case msg::CommandAck: {
            CommandAck a;
            a.command = r.u16(0);
            a.result = r.u8(2);
            a.progress = r.u8(3);
            a.targetSystem = r.u8(8);
            a.targetComponent = r.u8(9);
            return a;
        }
        case msg::MissionRequest:
        case msg::MissionRequestInt: {
            MissionRequest m;
            m.seq = r.u16(0);
            m.targetSystem = r.u8(2);
            m.targetComponent = r.u8(3);
            m.missionType = r.u8(4);
            m.asInt = f.msgid == msg::MissionRequestInt;
            return m;
        }
        case msg::MissionAck: {
            MissionAck a;
            a.targetSystem = r.u8(0);
            a.targetComponent = r.u8(1);
            a.type = r.u8(2);
            a.missionType = r.u8(3);
            return a;
        }
        case msg::MissionCurrent: {
            MissionCurrent m;
            m.seq = r.u16(0);
            if (f.length > 2) {
                m.total = r.u16(2);
            }
            return m;
        }
        case msg::MissionItemReached: return MissionItemReached{r.u16(0)};
        case msg::HomePosition: {
            HomePosition h;
            h.lat = r.i32(0) / 1e7;
            h.lon = r.i32(4) / 1e7;
            h.altMslM = r.i32(8) / 1000.0;
            return h;
        }
        case msg::ExtendedSysState: return ExtendedSysState{r.u8(0), r.u8(1)};
        case msg::StatusText: {
            StatusText s;
            s.severity = r.u8(0);
            for (std::size_t i = 1; i < 51; ++i) {
                const char c = static_cast<char>(r.u8(i));
                if (c == '\0') {
                    break;
                }
                s.text.push_back(c);
            }
            return s;
        }
        case msg::MountOrientation: {
            MountOrientation m;
            m.rollDeg = r.f32(4);
            m.pitchDeg = r.f32(8);
            m.yawDeg = r.f32(12);
            if (f.length > 16) {
                m.yawAbsoluteDeg = wrap360(r.f32(16));
            }
            return m;
        }
        case msg::GimbalDeviceAttitudeStatus: {
            const double w = r.f32(4);
            const double x = r.f32(8);
            const double y = r.f32(12);
            const double z = r.f32(16);
            const std::uint16_t flags = r.u16(36);
            GimbalAttitude g;
            g.rollDeg = std::atan2(2.0 * (w * x + y * z), 1.0 - 2.0 * (x * x + y * y)) * kRadToDeg;
            g.pitchDeg = std::asin(std::clamp(2.0 * (w * y - z * x), -1.0, 1.0)) * kRadToDeg;
            g.yawDeg = std::atan2(2.0 * (w * z + x * y), 1.0 - 2.0 * (y * y + z * z)) * kRadToDeg;
            g.yawInEarthFrame = (flags & 64U) != 0 || ((flags & 16U) != 0 && (flags & 32U) == 0);
            g.deviceId = r.u8(48);
            return g;
        }
        default: return std::nullopt;
    }
}

Bytes heartbeatPayload(std::uint8_t type, std::uint8_t autopilot, std::uint8_t baseMode, std::uint32_t customMode,
                       std::uint8_t systemStatus) {
    Writer w(9);
    w.u32(0, customMode);
    w.u8(4, type);
    w.u8(5, autopilot);
    w.u8(6, baseMode);
    w.u8(7, systemStatus);
    w.u8(8, 3);
    return w.take();
}

Outgoing commandLong(std::uint8_t sys, std::uint8_t comp, std::uint16_t command, const std::array<float, 7>& params,
                     std::uint8_t confirmation) {
    Writer w(33);
    for (std::size_t i = 0; i < 7; ++i) {
        w.f32(i * 4, params[i]);
    }
    w.u16(28, command);
    w.u8(30, sys);
    w.u8(31, comp);
    w.u8(32, confirmation);
    return Outgoing{msg::CommandLong, w.take(), command};
}

Outgoing commandInt(std::uint8_t sys, std::uint8_t comp, std::uint8_t frameId, std::uint16_t command, float p1, float p2,
                    float p3, float p4, double lat, double lon, float z) {
    Writer w(35);
    w.f32(0, p1);
    w.f32(4, p2);
    w.f32(8, p3);
    w.f32(12, p4);
    w.i32(16, e7(lat));
    w.i32(20, e7(lon));
    w.f32(24, z);
    w.u16(28, command);
    w.u8(30, sys);
    w.u8(31, comp);
    w.u8(32, frameId);
    return Outgoing{msg::CommandInt, w.take(), command};
}

Outgoing setPositionTargetGlobalInt(std::uint8_t sys, std::uint8_t comp, double lat, double lon, float altRelM) {
    constexpr std::uint16_t kPositionOnly = 0x0DF8;
    Writer w(53);
    w.i32(4, e7(lat));
    w.i32(8, e7(lon));
    w.f32(12, altRelM);
    w.u16(48, kPositionOnly);
    w.u8(50, sys);
    w.u8(51, comp);
    w.u8(52, frame::GlobalRelativeAltInt);
    return Outgoing{msg::SetPositionTargetGlobalInt, w.take(), std::nullopt};
}

Outgoing requestDataStream(std::uint8_t sys, std::uint8_t comp, std::uint8_t stream, std::uint16_t rateHz, bool start) {
    Writer w(6);
    w.u16(0, rateHz);
    w.u8(2, sys);
    w.u8(3, comp);
    w.u8(4, stream);
    w.u8(5, start ? 1 : 0);
    return Outgoing{msg::RequestDataStream, w.take(), std::nullopt};
}

Outgoing missionCount(std::uint8_t sys, std::uint8_t comp, std::uint16_t count, std::uint8_t missionType) {
    Writer w(5);
    w.u16(0, count);
    w.u8(2, sys);
    w.u8(3, comp);
    w.u8(4, missionType);
    return Outgoing{msg::MissionCount, w.take(), std::nullopt};
}

Outgoing missionItemInt(std::uint8_t sys, std::uint8_t comp, std::uint16_t seq, const MissionItem& item,
                        std::uint8_t missionType) {
    Writer w(38);
    w.f32(0, item.p1);
    w.f32(4, item.p2);
    w.f32(8, item.p3);
    w.f32(12, item.p4);
    w.i32(16, e7(item.lat));
    w.i32(20, e7(item.lon));
    w.f32(24, item.alt);
    w.u16(28, seq);
    w.u16(30, item.command);
    w.u8(32, sys);
    w.u8(33, comp);
    w.u8(34, item.frameId);
    w.u8(35, 0);
    w.u8(36, item.autocontinue ? 1 : 0);
    w.u8(37, missionType);
    return Outgoing{msg::MissionItemInt, w.take(), std::nullopt};
}

Outgoing missionClearAll(std::uint8_t sys, std::uint8_t comp, std::uint8_t missionType) {
    Writer w(3);
    w.u8(0, sys);
    w.u8(1, comp);
    w.u8(2, missionType);
    return Outgoing{msg::MissionClearAll, w.take(), std::nullopt};
}

Outgoing missionSetCurrent(std::uint8_t sys, std::uint8_t comp, std::uint16_t seq) {
    Writer w(4);
    w.u16(0, seq);
    w.u8(2, sys);
    w.u8(3, comp);
    return Outgoing{msg::MissionSetCurrent, w.take(), std::nullopt};
}

Autopilot autopilotOf(std::uint8_t autopilot) {
    switch (autopilot) {
        case 3: return Autopilot::ArduPilot;
        case 12: return Autopilot::Px4;
        case 0:
        case kAutopilotInvalid: return Autopilot::Unknown;
        default: return Autopilot::Other;
    }
}

Airframe airframeOf(std::uint8_t t) {
    switch (t) {
        case 2:
        case 3:
        case 13:
        case 14:
        case 15:
        case 29:
        case 35: return Airframe::Multirotor;
        case 4: return Airframe::Helicopter;
        case 1:
        case 16:
        case 28: return Airframe::FixedWing;
        case 19:
        case 20:
        case 21:
        case 22:
        case 23:
        case 24:
        case 25: return Airframe::Vtol;
        case 10: return Airframe::Rover;
        case 11: return Airframe::Boat;
        case 12: return Airframe::Submarine;
        case 0: return Airframe::Unknown;
        default: return Airframe::Other;
    }
}

bool isVehicle(std::uint8_t mavType, std::uint8_t autopilot) {
    if (autopilot == kAutopilotInvalid) {
        return false;
    }
    switch (mavType) {
        case 6:
        case 18:
        case 26:
        case 27:
        case 30:
        case 31:
        case 36: return false;
        default: return true;
    }
}

bool flies(Airframe a) {
    return a == Airframe::Multirotor || a == Airframe::Helicopter || a == Airframe::FixedWing || a == Airframe::Vtol ||
           a == Airframe::Unknown || a == Airframe::Other;
}

bool hovers(Airframe a) {
    return a == Airframe::Multirotor || a == Airframe::Helicopter || a == Airframe::Vtol;
}

std::string airframeName(Airframe a) {
    switch (a) {
        case Airframe::Multirotor: return "Multirotor";
        case Airframe::Helicopter: return "Helicopter";
        case Airframe::FixedWing: return "Fixed wing";
        case Airframe::Vtol: return "VTOL";
        case Airframe::Rover: return "Rover";
        case Airframe::Boat: return "Boat";
        case Airframe::Submarine: return "Submarine";
        case Airframe::Other: return "Vehicle";
        case Airframe::Unknown: break;
    }
    return "Vehicle";
}

std::string autopilotName(Autopilot a) {
    switch (a) {
        case Autopilot::ArduPilot: return "ArduPilot";
        case Autopilot::Px4: return "PX4";
        case Autopilot::Other: return "MAVLink";
        case Autopilot::Unknown: break;
    }
    return "MAVLink";
}

namespace {

using ModeTable = std::vector<std::pair<std::uint32_t, const char*>>;

const ModeTable& copterModes() {
    static const ModeTable t = {
        {0, "Stabilize"}, {1, "Acro"},        {2, "Alt Hold"},   {3, "Auto"},        {4, "Guided"},
        {5, "Loiter"},    {6, "RTL"},         {7, "Circle"},     {9, "Land"},        {11, "Drift"},
        {13, "Sport"},    {14, "Flip"},       {15, "AutoTune"},  {16, "PosHold"},    {17, "Brake"},
        {18, "Throw"},    {19, "Avoid ADSB"}, {20, "Guided NoGPS"}, {21, "Smart RTL"}, {22, "Flow Hold"},
        {23, "Follow"},   {24, "ZigZag"},     {25, "SystemID"},  {26, "Autorotate"}, {27, "Auto RTL"},
        {28, "Turtle"},
    };
    return t;
}

const ModeTable& planeModes() {
    static const ModeTable t = {
        {0, "Manual"},   {1, "Circle"},     {2, "Stabilize"}, {3, "Training"}, {4, "Acro"},      {5, "FBWA"},
        {6, "FBWB"},     {7, "Cruise"},     {8, "AutoTune"},  {10, "Auto"},    {11, "RTL"},      {12, "Loiter"},
        {13, "Takeoff"}, {14, "Avoid ADSB"}, {15, "Guided"},  {16, "Initialising"}, {17, "QStabilize"},
        {18, "QHover"},  {19, "QLoiter"},   {20, "QLand"},    {21, "QRTL"},    {22, "QAutoTune"}, {23, "QAcro"},
        {24, "Thermal"}, {25, "Loiter to QLand"}, {26, "Autoland"},
    };
    return t;
}

const ModeTable& roverModes() {
    static const ModeTable t = {
        {0, "Manual"}, {1, "Acro"},  {3, "Steering"}, {4, "Hold"},       {5, "Loiter"},  {6, "Follow"},
        {7, "Simple"}, {8, "Dock"},  {9, "Circle"},   {10, "Auto"},      {11, "RTL"},    {12, "Smart RTL"},
        {15, "Guided"}, {16, "Initialising"},
    };
    return t;
}

const ModeTable& subModes() {
    static const ModeTable t = {
        {0, "Stabilize"}, {1, "Acro"}, {2, "Alt Hold"}, {3, "Auto"}, {4, "Guided"},
        {7, "Circle"},    {9, "Surface"}, {16, "PosHold"}, {19, "Manual"},
    };
    return t;
}

const ModeTable& arduTable(Airframe af) {
    switch (af) {
        case Airframe::FixedWing:
        case Airframe::Vtol: return planeModes();
        case Airframe::Rover:
        case Airframe::Boat: return roverModes();
        case Airframe::Submarine: return subModes();
        default: return copterModes();
    }
}

struct Px4Mode {
    const char* name;
    std::uint8_t main;
    std::uint8_t sub;
};

const std::vector<Px4Mode>& px4Modes() {
    static const std::vector<Px4Mode> t = {
        {"Manual", 1, 0},  {"Stabilized", 7, 0}, {"Acro", 5, 0},    {"Altitude", 2, 0},   {"Position", 3, 0},
        {"Orbit", 3, 1},   {"Offboard", 6, 0},   {"Ready", 4, 1},   {"Takeoff", 4, 2},    {"Hold", 4, 3},
        {"Mission", 4, 4}, {"Return", 4, 5},     {"Land", 4, 6},    {"Return to GCS", 4, 7}, {"Follow Me", 4, 8},
        {"Precision Land", 4, 9},
    };
    return t;
}

std::vector<std::string> pick(const ModeTable& t, std::initializer_list<const char*> names) {
    std::vector<std::string> out;
    for (const char* n : names) {
        for (const auto& [num, name] : t) {
            if (std::strcmp(name, n) == 0) {
                out.emplace_back(name);
                break;
            }
        }
    }
    return out;
}

}

std::string modeName(Autopilot ap, Airframe af, std::uint8_t baseMode, std::uint32_t customMode) {
    if ((baseMode & kModeFlagCustom) == 0 && ap != Autopilot::ArduPilot) {
        return "Mode " + std::to_string(baseMode);
    }
    if (ap == Autopilot::ArduPilot) {
        for (const auto& [num, name] : arduTable(af)) {
            if (num == customMode) {
                return name;
            }
        }
        return "Mode " + std::to_string(customMode);
    }
    if (ap == Autopilot::Px4) {
        const std::uint8_t main = static_cast<std::uint8_t>((customMode >> 16) & 0xFF);
        const std::uint8_t sub = static_cast<std::uint8_t>((customMode >> 24) & 0xFF);
        for (const Px4Mode& m : px4Modes()) {
            if (m.main == main && (m.sub == sub || (main != 4 && main != 3 && m.sub == 0))) {
                return m.name;
            }
        }
        for (const Px4Mode& m : px4Modes()) {
            if (m.main == main && m.sub == 0) {
                return m.name;
            }
        }
        return "Mode " + std::to_string(main) + "." + std::to_string(sub);
    }
    return "Mode " + std::to_string(customMode);
}

std::vector<std::string> modeNames(Autopilot ap, Airframe af) {
    if (ap == Autopilot::ArduPilot) {
        switch (af) {
            case Airframe::FixedWing:
                return pick(planeModes(), {"Manual", "FBWA", "Cruise", "Loiter", "Circle", "Guided", "Auto", "RTL", "Takeoff"});
            case Airframe::Vtol:
                return pick(planeModes(), {"QHover", "QLoiter", "QLand", "QRTL", "FBWA", "Cruise", "Loiter", "Guided", "Auto",
                                           "RTL", "Takeoff"});
            case Airframe::Rover:
            case Airframe::Boat:
                return pick(roverModes(), {"Manual", "Hold", "Loiter", "Guided", "Auto", "RTL", "Smart RTL"});
            case Airframe::Submarine:
                return pick(subModes(), {"Manual", "Stabilize", "Alt Hold", "PosHold", "Guided", "Auto", "Surface"});
            default:
                return pick(copterModes(), {"Stabilize", "Alt Hold", "Loiter", "PosHold", "Brake", "Guided", "Auto", "Circle",
                                            "RTL", "Smart RTL", "Land"});
        }
    }
    if (ap == Autopilot::Px4) {
        if (af == Airframe::FixedWing) {
            return {"Manual", "Stabilized", "Altitude", "Position", "Hold", "Mission", "Return", "Land", "Takeoff"};
        }
        if (af == Airframe::Rover || af == Airframe::Boat) {
            return {"Manual", "Hold", "Mission", "Return"};
        }
        return {"Manual", "Stabilized", "Altitude", "Position", "Hold", "Orbit", "Mission", "Return", "Land", "Takeoff"};
    }
    return {};
}

std::optional<ModeRequest> modeRequest(Autopilot ap, Airframe af, std::string_view name) {
    if (ap == Autopilot::ArduPilot) {
        for (const auto& [num, n] : arduTable(af)) {
            if (name == n) {
                return ModeRequest{static_cast<float>(kModeFlagCustom), static_cast<float>(num), 0.0F};
            }
        }
        return std::nullopt;
    }
    if (ap == Autopilot::Px4) {
        for (const Px4Mode& m : px4Modes()) {
            if (name == m.name) {
                return ModeRequest{static_cast<float>(kModeFlagCustom), static_cast<float>(m.main), static_cast<float>(m.sub)};
            }
        }
    }
    return std::nullopt;
}

std::string modeFor(Autopilot ap, Airframe af, Role role) {
    const bool plane = af == Airframe::FixedWing || af == Airframe::Vtol;
    const bool ground = af == Airframe::Rover || af == Airframe::Boat;
    const bool sub = af == Airframe::Submarine;
    if (ap == Autopilot::Px4) {
        switch (role) {
            case Role::Hold: return "Hold";
            case Role::Guided: return "Hold";
            case Role::Return: return "Return";
            case Role::Land: return "Land";
            case Role::Mission: return "Mission";
            case Role::Takeoff: return "Takeoff";
            case Role::Orbit: return "Orbit";
        }
        return {};
    }
    if (ap != Autopilot::ArduPilot) {
        return {};
    }
    switch (role) {
        case Role::Hold: return ground ? "Hold" : sub ? "PosHold" : plane ? (af == Airframe::Vtol ? "QLoiter" : "Loiter") : "Loiter";
        case Role::Guided: return "Guided";
        case Role::Return: return sub ? "Surface" : "RTL";
        case Role::Land: return plane ? (af == Airframe::Vtol ? "QLand" : "") : ground ? "Hold" : sub ? "Surface" : "Land";
        case Role::Mission: return "Auto";
        case Role::Takeoff: return plane ? "Takeoff" : "Guided";
        case Role::Orbit: return plane ? "Guided" : "";
    }
    return {};
}

namespace {

std::array<float, 7> params(float p1 = 0, float p2 = 0, float p3 = 0, float p4 = 0, float p5 = 0, float p6 = 0,
                            float p7 = 0) {
    return {p1, p2, p3, p4, p5, p6, p7};
}

void append(std::vector<Outgoing>& out, std::vector<Outgoing> more) {
    for (Outgoing& o : more) {
        out.push_back(std::move(o));
    }
}

}

std::vector<Outgoing> setModeCommands(const Target& t, std::string_view name) {
    const auto m = modeRequest(t.autopilot, t.airframe, name);
    if (!m) {
        return {};
    }
    return {commandLong(t.sys, t.comp, cmd::DoSetMode, params(m->p1, m->p2, m->p3))};
}

std::vector<Outgoing> armCommands(const Target& t, bool arm) {
    return {commandLong(t.sys, t.comp, cmd::ComponentArmDisarm, params(arm ? 1.0F : 0.0F))};
}

std::vector<Outgoing> takeoffCommands(const Target& t, double altRelM) {
    std::vector<Outgoing> out;
    const float alt = static_cast<float>(altRelM);
    if (!flies(t.airframe)) {
        return out;
    }
    if (t.autopilot == Autopilot::Px4) {
        if (!t.armed) {
            append(out, armCommands(t, true));
        }
        const float amsl = t.homeAltMslM ? static_cast<float>(*t.homeAltMslM + altRelM) : kNaN;
        out.push_back(commandLong(t.sys, t.comp, cmd::NavTakeoff, params(-1.0F, 0, 0, kNaN, kNaN, kNaN, amsl)));
        return out;
    }
    if (t.autopilot != Autopilot::ArduPilot) {
        return out;
    }
    if (t.airframe == Airframe::FixedWing) {
        append(out, setModeCommands(t, "Takeoff"));
        if (!t.armed) {
            append(out, armCommands(t, true));
        }
        return out;
    }
    append(out, setModeCommands(t, "Guided"));
    if (!t.armed) {
        append(out, armCommands(t, true));
    }
    out.push_back(commandLong(t.sys, t.comp, cmd::NavTakeoff, params(0, 0, 0, 0, 0, 0, alt)));
    return out;
}

std::vector<Outgoing> landCommands(const Target& t) {
    if (t.autopilot == Autopilot::ArduPilot && t.airframe == Airframe::FixedWing) {
        return {commandLong(t.sys, t.comp, cmd::DoLandStart, params())};
    }
    const std::string mode = modeFor(t.autopilot, t.airframe, Role::Land);
    if (mode.empty()) {
        return {};
    }
    return setModeCommands(t, mode);
}

std::vector<Outgoing> returnCommands(const Target& t) {
    const std::string mode = modeFor(t.autopilot, t.airframe, Role::Return);
    if (mode.empty()) {
        return {};
    }
    return setModeCommands(t, mode);
}

std::vector<Outgoing> holdCommands(const Target& t) {
    const std::string mode = modeFor(t.autopilot, t.airframe, Role::Hold);
    if (mode.empty()) {
        return {};
    }
    return setModeCommands(t, mode);
}

std::vector<Outgoing> goToCommands(const Target& t, double lat, double lon, double altRelM) {
    std::vector<Outgoing> out;
    if (t.autopilot == Autopilot::Px4) {
        constexpr float kChangeMode = 1.0F;
        if (t.homeAltMslM) {
            out.push_back(commandInt(t.sys, t.comp, frame::GlobalInt, cmd::DoReposition, -1.0F, kChangeMode, 0.0F, kNaN,
                                     lat, lon, static_cast<float>(*t.homeAltMslM + altRelM)));
        } else {
            out.push_back(commandInt(t.sys, t.comp, frame::GlobalRelativeAltInt, cmd::DoReposition, -1.0F, kChangeMode,
                                     0.0F, kNaN, lat, lon, static_cast<float>(altRelM)));
        }
        return out;
    }
    if (t.autopilot != Autopilot::ArduPilot) {
        return out;
    }
    append(out, setModeCommands(t, "Guided"));
    if (t.airframe == Airframe::FixedWing || t.airframe == Airframe::Vtol) {
        out.push_back(commandInt(t.sys, t.comp, frame::GlobalRelativeAltInt, cmd::DoReposition, -1.0F, 1.0F, 0.0F, kNaN,
                                 lat, lon, static_cast<float>(altRelM)));
    } else {
        out.push_back(setPositionTargetGlobalInt(t.sys, t.comp, lat, lon, static_cast<float>(altRelM)));
    }
    return out;
}

std::vector<Outgoing> orbitCommands(const Target& t, double lat, double lon, double radiusM, double altRelM) {
    std::vector<Outgoing> out;
    if (t.autopilot == Autopilot::Px4 && hovers(t.airframe)) {
        if (t.homeAltMslM) {
            out.push_back(commandInt(t.sys, t.comp, frame::GlobalInt, cmd::DoOrbit, static_cast<float>(radiusM), kNaN, 0.0F,
                                     0.0F, lat, lon, static_cast<float>(*t.homeAltMslM + altRelM)));
        } else {
            out.push_back(commandInt(t.sys, t.comp, frame::GlobalRelativeAltInt, cmd::DoOrbit, static_cast<float>(radiusM),
                                     kNaN, 0.0F, 0.0F, lat, lon, static_cast<float>(altRelM)));
        }
        return out;
    }
    const bool planeLike = t.airframe == Airframe::FixedWing || t.airframe == Airframe::Vtol;
    if (planeLike && t.autopilot == Autopilot::ArduPilot) {
        append(out, setModeCommands(t, "Guided"));
        out.push_back(commandInt(t.sys, t.comp, frame::GlobalRelativeAltInt, cmd::DoReposition, -1.0F, 1.0F,
                                 static_cast<float>(radiusM), kNaN, lat, lon, static_cast<float>(altRelM)));
        return out;
    }
    if (planeLike && t.autopilot == Autopilot::Px4) {
        return goToCommands(t, lat, lon, altRelM);
    }
    return out;
}

std::vector<Outgoing> startMissionCommands(const Target& t) {
    std::vector<Outgoing> out;
    if (t.autopilot == Autopilot::Px4) {
        append(out, setModeCommands(t, "Mission"));
        if (!t.armed) {
            append(out, armCommands(t, true));
        }
        return out;
    }
    if (t.autopilot != Autopilot::ArduPilot) {
        return out;
    }
    if (t.armed) {
        append(out, setModeCommands(t, "Auto"));
        return out;
    }
    if (hovers(t.airframe)) {
        append(out, setModeCommands(t, "Guided"));
        append(out, armCommands(t, true));
        append(out, setModeCommands(t, "Auto"));
        out.push_back(commandLong(t.sys, t.comp, cmd::MissionStart, params()));
        return out;
    }
    append(out, setModeCommands(t, "Auto"));
    append(out, armCommands(t, true));
    return out;
}

std::vector<Outgoing> speedCommands(const Target& t, double mps) {
    return {commandLong(t.sys, t.comp, cmd::DoChangeSpeed, params(1.0F, static_cast<float>(mps), -1.0F))};
}

std::vector<Outgoing> lookAtCommands(const Target& t, double lat, double lon, double altMslM) {
    return {commandInt(t.sys, t.comp, frame::GlobalInt, cmd::DoSetRoiLocation, 0.0F, 0.0F, 0.0F, 0.0F, lat, lon,
                       static_cast<float>(altMslM))};
}

std::vector<Outgoing> lookAheadCommands(const Target& t) {
    return {commandLong(t.sys, t.comp, cmd::DoSetRoiNone, params())};
}

std::vector<Outgoing> gimbalCommands(const Target& t, double pitchDeg, double yawDeg) {
    return {commandLong(t.sys, t.comp, cmd::DoGimbalManagerPitchYaw,
                        params(static_cast<float>(pitchDeg), static_cast<float>(yawDeg), kNaN, kNaN, 0.0F, 0.0F, 0.0F))};
}

std::vector<Outgoing> photoCommands(const Target& t) {
    return {commandLong(t.sys, t.comp, cmd::ImageStartCapture, params(0.0F, 0.0F, 1.0F, 0.0F))};
}

std::vector<Outgoing> streamRequests(const Target& t) {
    std::vector<Outgoing> out;
    if (t.autopilot == Autopilot::ArduPilot) {
        out.push_back(requestDataStream(t.sys, t.comp, 0, 4, true));
    }
    Outgoing home = commandLong(t.sys, t.comp, cmd::RequestMessage, params(static_cast<float>(msg::HomePosition)));
    home.ackCommand.reset();
    out.push_back(std::move(home));
    return out;
}

std::vector<MissionItem> buildMission(const Target& t, const RoutePlan& plan) {
    std::vector<MissionItem> items;
    if (plan.points.empty()) {
        return items;
    }
    const RoutePoint& first = plan.points.front();
    const RoutePoint& last = plan.points.back();
    const auto home = plan.home.value_or(std::make_pair(first.lat, first.lon));
    const bool ardu = t.autopilot == Autopilot::ArduPilot;
    if (ardu) {
        MissionItem h;
        h.command = cmd::NavWaypoint;
        h.frameId = frame::Global;
        h.lat = home.first;
        h.lon = home.second;
        items.push_back(h);
    }
    if (plan.includeTakeoff && flies(t.airframe)) {
        MissionItem to;
        to.frameId = frame::GlobalRelativeAltInt;
        to.alt = static_cast<float>(plan.takeoffAltRelM);
        if (t.airframe == Airframe::Vtol) {
            to.command = cmd::NavVtolTakeoff;
            to.lat = first.lat;
            to.lon = first.lon;
        } else {
            to.command = cmd::NavTakeoff;
            if (t.airframe == Airframe::FixedWing) {
                to.p1 = 15.0F;
            }
            if (!ardu) {
                to.lat = home.first;
                to.lon = home.second;
                to.p4 = kNaN;
            }
        }
        items.push_back(to);
    }
    if (plan.speedMps) {
        MissionItem sp;
        sp.command = cmd::DoChangeSpeed;
        sp.frameId = frame::Mission;
        sp.p1 = 1.0F;
        sp.p2 = static_cast<float>(*plan.speedMps);
        sp.p3 = -1.0F;
        items.push_back(sp);
    }
    for (const RoutePoint& p : plan.points) {
        MissionItem w;
        w.frameId = frame::GlobalRelativeAltInt;
        w.lat = p.lat;
        w.lon = p.lon;
        w.alt = static_cast<float>(p.altRelM);
        if (p.orbitRadiusM > 0.0) {
            w.command = cmd::NavLoiterTurns;
            w.p1 = static_cast<float>(std::max(p.orbitTurns, 1.0));
            w.p3 = static_cast<float>(p.orbitRadiusM);
            w.p4 = ardu ? 0.0F : kNaN;
        } else {
            w.command = cmd::NavWaypoint;
            w.p1 = static_cast<float>(std::max(p.holdS, 0.0));
            w.p4 = ardu ? 0.0F : kNaN;
        }
        items.push_back(w);
    }
    EndAction end = plan.end;
    if (end == EndAction::Land && (t.airframe == Airframe::FixedWing || !flies(t.airframe))) {
        end = flies(t.airframe) ? EndAction::Return : EndAction::Hold;
    }
    MissionItem fin;
    fin.frameId = frame::GlobalRelativeAltInt;
    switch (end) {
        case EndAction::Return:
            fin.command = cmd::NavReturnToLaunch;
            fin.frameId = frame::Mission;
            break;
        case EndAction::Land:
            fin.command = t.airframe == Airframe::Vtol ? cmd::NavVtolLand : cmd::NavLand;
            fin.lat = last.lat;
            fin.lon = last.lon;
            fin.p4 = ardu ? 0.0F : kNaN;
            break;
        case EndAction::Hold:
            fin.command = cmd::NavLoiterUnlim;
            fin.lat = last.lat;
            fin.lon = last.lon;
            fin.alt = static_cast<float>(last.altRelM);
            fin.p4 = ardu ? 0.0F : kNaN;
            break;
    }
    items.push_back(fin);
    return items;
}

std::optional<Outgoing> MissionUpload::start(const Target& t, std::vector<MissionItem> items) {
    target_ = t;
    items_ = std::move(items);
    highest_ = 0;
    retries_ = 0;
    error_.clear();
    if (items_.empty()) {
        state_ = State::Failed;
        error_ = "The route has no points.";
        return std::nullopt;
    }
    state_ = State::Sending;
    last_ = missionCount(t.sys, t.comp, static_cast<std::uint16_t>(items_.size()));
    return last_;
}

std::optional<Outgoing> MissionUpload::onRequest(const MissionRequest& r) {
    if (state_ != State::Sending || r.missionType != 0 || r.seq >= items_.size()) {
        return std::nullopt;
    }
    retries_ = 0;
    highest_ = std::max<std::size_t>(highest_, r.seq + 1U);
    last_ = missionItemInt(target_.sys, target_.comp, r.seq, items_[r.seq]);
    return last_;
}

void MissionUpload::onAck(const MissionAck& a) {
    if (state_ != State::Sending || a.missionType != 0) {
        return;
    }
    if (a.type == 0) {
        state_ = State::Done;
        highest_ = items_.size();
    } else {
        state_ = State::Failed;
        error_ = "The autopilot refused the route: " + missionResultText(a.type) + ".";
    }
}

std::optional<Outgoing> MissionUpload::resend() {
    if (state_ != State::Sending || !last_) {
        return std::nullopt;
    }
    if (++retries_ > 5) {
        state_ = State::Failed;
        error_ = "The autopilot stopped answering while the route was sent.";
        return std::nullopt;
    }
    return last_;
}

void MissionUpload::cancel() {
    if (state_ == State::Sending) {
        state_ = State::Failed;
        error_ = "Cancelled.";
    }
}

bool VehicleState::apply(const Frame& f, const Message& m, std::int64_t nowMs) {
    if (const auto* h = std::get_if<Heartbeat>(&m)) {
        sys = f.sysid;
        comp = f.compid;
        autopilot = autopilotOf(h->autopilot);
        mavType = h->type;
        airframe = airframeOf(h->type);
        mode = modeName(autopilot, airframe, h->baseMode, h->customMode);
        if (h->armed() && !armed) {
            armedAtMs = nowMs;
        } else if (!h->armed()) {
            armedAtMs.reset();
        }
        armed = h->armed();
        systemStatus = h->systemStatus;
        return true;
    }
    if (const auto* s = std::get_if<SysStatus>(&m)) {
        voltageV = s->voltageV;
        currentA = s->currentA;
        batteryPct = s->remainingPct;
        return true;
    }
    if (const auto* g = std::get_if<GpsRaw>(&m)) {
        gpsFix = g->fixType;
        satellites = g->satellites;
        hdop = g->hdop;
        if (!lat && g->fixType >= 2) {
            lat = g->lat;
            lon = g->lon;
            altMslM = g->altMslM;
        }
        return true;
    }
    if (const auto* a = std::get_if<Attitude>(&m)) {
        rollDeg = a->rollDeg;
        pitchDeg = a->pitchDeg;
        if (!headingDeg) {
            headingDeg = a->yawDeg;
        }
        return true;
    }
    if (const auto* g = std::get_if<GlobalPosition>(&m)) {
        if (g->lat == 0.0 && g->lon == 0.0) {
            return false;
        }
        lat = g->lat;
        lon = g->lon;
        altMslM = g->altMslM;
        altRelM = g->altRelM;
        if (g->headingDeg) {
            headingDeg = g->headingDeg;
        }
        groundspeedMps = std::hypot(g->vnMps, g->veMps);
        climbMps = -g->vdMps;
        return true;
    }
    if (const auto* v = std::get_if<VfrHud>(&m)) {
        airspeedMps = v->airspeedMps;
        groundspeedMps = v->groundspeedMps;
        climbMps = v->climbMps;
        headingDeg = v->headingDeg;
        return true;
    }
    if (const auto* h = std::get_if<HomePosition>(&m)) {
        home = *h;
        return true;
    }
    if (const auto* e = std::get_if<ExtendedSysState>(&m)) {
        landedState = e->landedState;
        return true;
    }
    if (const auto* mo = std::get_if<MountOrientation>(&m)) {
        gimbalPitchDeg = mo->pitchDeg;
        gimbalYawDeg = mo->yawDeg;
        gimbalYawEarth = false;
        return true;
    }
    if (const auto* g = std::get_if<GimbalAttitude>(&m)) {
        gimbalPitchDeg = g->pitchDeg;
        gimbalYawDeg = g->yawDeg;
        gimbalYawEarth = g->yawInEarthFrame;
        return true;
    }
    if (const auto* c = std::get_if<MissionCurrent>(&m)) {
        missionSeq = c->seq;
        if (c->total && *c->total != 0xFFFF) {
            missionTotal = c->total;
        }
        return true;
    }
    return false;
}

Target VehicleState::target() const {
    Target t;
    t.sys = sys;
    t.comp = comp;
    t.autopilot = autopilot;
    t.airframe = airframe;
    t.armed = armed;
    if (home) {
        t.homeAltMslM = home->altMslM;
    }
    return t;
}

bool VehicleState::inAir() const {
    if (landedState >= 2 && landedState <= 4) {
        return true;
    }
    if (landedState == 1) {
        return false;
    }
    return armed && altRelM.value_or(0.0) > 1.0;
}

std::string gpsFixText(int fixType) {
    switch (fixType) {
        case 0: return "No GPS";
        case 1: return "No fix";
        case 2: return "2D fix";
        case 3: return "3D fix";
        case 4: return "DGPS";
        case 5: return "RTK float";
        case 6: return "RTK fixed";
        case 7: return "Static";
        case 8: return "PPP";
        default: return "Fix " + std::to_string(fixType);
    }
}

std::string landedText(std::uint8_t landedState) {
    switch (landedState) {
        case 1: return "On the ground";
        case 2: return "In the air";
        case 3: return "Taking off";
        case 4: return "Landing";
        default: return "";
    }
}

}
