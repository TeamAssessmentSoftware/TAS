#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "sa/tak/Event.h"

namespace sa::tak {

enum class EmergencyType { Alert, RingTheBell, GeofenceBreached, InContact, Cancel };

std::string_view emergencyLabel(EmergencyType type);
std::string_view emergencyCotType(EmergencyType type);
std::optional<EmergencyType> emergencyFromCotType(std::string_view cotType);

struct Emergency {
    std::string uid;
    std::string senderUid;
    std::string callsign;
    EmergencyType type = EmergencyType::Alert;
    double lat = 0.0;
    double lon = 0.0;
    double hae = kUnknown;
    bool cancelled = false;
    std::int64_t time = 0;
};

std::string emergencyUid(std::string_view senderUid);
Event emergencyEvent(const Emergency& emergency, std::int64_t nowMs);
std::optional<Emergency> emergencyFrom(const Event& event);

struct Zmist {
    std::string title;
    std::string z;
    std::string m;
    std::string i;
    std::string s;
    std::string t;
};

struct Casevac {
    std::string uid;
    std::string title;
    double lat = 0.0;
    double lon = 0.0;
    double hae = kUnknown;
    std::string freq;
    std::string callsignLine;
    int urgent = 0;
    int priority = 0;
    int routine = 0;
    bool equipmentNone = true;
    bool hoist = false;
    bool extraction = false;
    bool ventilator = false;
    bool equipmentOther = false;
    std::string equipmentDetail;
    int litter = 0;
    int ambulatory = 0;
    int security = 0;
    int hlzMarking = 3;
    std::string hlzOther;
    int usMilitary = 0;
    int usCivilian = 0;
    int nonUsMilitary = 0;
    int nonUsCivilian = 0;
    int epw = 0;
    int child = 0;
    bool terrainNone = true;
    bool terrainSlope = false;
    std::string terrainSlopeDir = "N";
    bool terrainRough = false;
    bool terrainLoose = false;
    bool terrainOther = false;
    std::string terrainOtherDetail;
    std::string obstacles = "None";
    std::string windsFrom;
    std::string friendlies;
    std::string enemy;
    std::string hlzRemarks;
    std::string markedBy;
    std::string remarks;
    std::optional<std::pair<double, double>> zone;
    std::vector<Zmist> zmist;
};

std::string_view securityLabel(int security);
std::string_view markingLabel(int marking);
std::string casevacTitle(std::int64_t localMs, int dayOfMonth);
Event casevacEvent(const Casevac& casevac, std::string_view senderUid, std::string_view senderCallsign, std::int64_t nowMs);
std::optional<Casevac> casevacFrom(const Event& event);
std::string casevacSummary(const Casevac& casevac);

enum class FenceTrigger { Entry, Exit, Both };
enum class FenceMonitor { TakUsers, Friendly, Hostile, Custom, All };

std::string_view triggerLabel(FenceTrigger trigger);
std::string_view monitorLabel(FenceMonitor monitor);

struct Geofence {
    std::string shapeUid;
    std::string name;
    bool enabled = true;
    FenceTrigger trigger = FenceTrigger::Entry;
    FenceMonitor monitor = FenceMonitor::All;
    bool elevationMonitored = false;
    double minElevationM = 0.0;
    double maxElevationM = 0.0;
    double boundingSphereKm = 0.0;
    std::vector<std::pair<double, double>> ring;
};

Node geofenceNode(const Geofence& fence);
std::optional<Geofence> geofenceFrom(const Event& event);

struct Tracked {
    std::string uid;
    std::string callsign;
    std::string cotType;
    double lat = 0.0;
    double lon = 0.0;
    double hae = kUnknown;
    bool takUser = false;
};

bool monitors(const Geofence& fence, const Tracked& item);
bool inside(const std::vector<std::pair<double, double>>& ring, double lat, double lon);
bool insideFence(const Geofence& fence, double lat, double lon, double hae);

enum class Crossing { None, Entered, Exited };

class FenceWatch {
public:
    // An item first seen inside counts as entering unless it was already known.
    Crossing update(const Geofence& fence, const Tracked& item, bool alreadyKnown = false);
    void forget(std::string_view shapeUid);
    void forgetItem(std::string_view itemUid);
    std::size_t tracking(std::string_view shapeUid) const;

private:
    struct State {
        std::string shapeUid;
        std::string itemUid;
        bool inside = false;
    };
    std::vector<State> states_;
};

inline constexpr std::string_view kPointerType = "b-m-p-s-p-i";
inline constexpr std::int64_t kPointerStaleMs = 20000;

struct Pointer {
    std::string uid;
    std::string callsign;
    std::string ownerUid;
    std::string ownerType = "a-f-G-U-C";
    double lat = 0.0;
    double lon = 0.0;
    std::int64_t time = 0;
    std::int64_t stale = 0;
};

std::string pointerUid(std::string_view ownerUid, int index);
std::string pointerCallsign(std::string_view callsign, int index);
Event pointerEvent(const Pointer& pointer, std::int64_t nowMs, bool remove = false);
std::optional<Pointer> pointerFrom(const Event& event);

}  // namespace sa::tak
