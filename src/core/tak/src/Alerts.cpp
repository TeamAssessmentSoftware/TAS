#include "sa/tak/Alerts.h"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <numbers>
#include "sa/js/Number.h"

namespace sa::tak {
namespace {

constexpr std::int64_t kEmergencyStaleMs = 10LL * 60 * 1000;
constexpr std::int64_t kCasevacStaleMs = 365LL * 24 * 3600 * 1000;

std::string number(int value) { return std::to_string(value); }

int toInt(const Node& node, std::string_view key, int fallback = 0) {
    const std::string* v = node.attr(key);
    if (v == nullptr || v->empty()) {
        return fallback;
    }
    double d = 0.0;
    const auto [ptr, ec] = sa::js::decimalFromChars(v->data(), v->data() + v->size(), d);
    if (ec != std::errc()) {
        return fallback;
    }
    return static_cast<int>(std::lround(d));
}

double toDouble(std::string_view text, double fallback = 0.0) {
    double d = 0.0;
    const auto [ptr, ec] = sa::js::decimalFromChars(text.data(), text.data() + text.size(), d);
    return ec == std::errc() ? d : fallback;
}

bool toBool(const Node& node, std::string_view key, bool fallback = false) {
    const std::string* v = node.attr(key);
    if (v == nullptr || v->empty()) {
        return fallback;
    }
    return *v == "true" || *v == "1" || *v == "True";
}

std::string boolText(bool value) { return value ? "true" : "false"; }

double haversineKm(double lat1, double lon1, double lat2, double lon2) {
    constexpr double kR = 6371.0088;
    const double rad = std::numbers::pi / 180.0;
    const double dLat = (lat2 - lat1) * rad;
    const double dLon = (lon2 - lon1) * rad;
    const double a = std::sin(dLat / 2) * std::sin(dLat / 2) +
                     std::cos(lat1 * rad) * std::cos(lat2 * rad) * std::sin(dLon / 2) * std::sin(dLon / 2);
    return 2.0 * kR * std::asin(std::min(1.0, std::sqrt(a)));
}

}  // namespace

std::string_view emergencyLabel(EmergencyType type) {
    switch (type) {
        case EmergencyType::Alert: return "Alert";
        case EmergencyType::RingTheBell: return "Ring The Bell";
        case EmergencyType::GeofenceBreached: return "Geo-fence Breached";
        case EmergencyType::InContact: return "In Contact";
        case EmergencyType::Cancel: return "Cancel";
    }
    return "Alert";
}

std::string_view emergencyCotType(EmergencyType type) {
    switch (type) {
        case EmergencyType::Alert: return "b-a-o-tbl";
        case EmergencyType::RingTheBell: return "b-a-o-pan";
        case EmergencyType::GeofenceBreached: return "b-a-g";
        case EmergencyType::InContact: return "b-a-o-opn";
        case EmergencyType::Cancel: return "b-a-o-can";
    }
    return "b-a-o-tbl";
}

std::optional<EmergencyType> emergencyFromCotType(std::string_view cotType) {
    for (const EmergencyType t : {EmergencyType::Alert, EmergencyType::RingTheBell, EmergencyType::GeofenceBreached,
                                  EmergencyType::InContact, EmergencyType::Cancel}) {
        if (cotType == emergencyCotType(t)) {
            return t;
        }
    }
    return std::nullopt;
}

std::string emergencyUid(std::string_view senderUid) { return std::string(senderUid) + "-9-1-1"; }

Event emergencyEvent(const Emergency& emergency, std::int64_t nowMs) {
    Event e = makeEvent(emergency.uid.empty() ? emergencyUid(emergency.senderUid) : emergency.uid,
                        std::string(emergencyCotType(emergency.cancelled ? EmergencyType::Cancel : emergency.type)),
                        "h-e", nowMs, kEmergencyStaleMs);
    e.point.lat = emergency.lat;
    e.point.lon = emergency.lon;
    e.point.hae = emergency.hae;
    const std::string alertName = emergency.callsign + "-Alert";
    e.detail.addNew("link", {{"uid", emergency.senderUid}, {"type", "a-f-G-U-C"}, {"relation", "p-p"}});
    e.detail.addNew("contact", {{"callsign", alertName}});
    Node node("emergency", {{"type", emergencyLabel(emergency.type)}});
    if (emergency.cancelled) {
        node.setAttr("cancel", "true");
    }
    node.text = emergency.callsign;
    e.detail.add(std::move(node));
    return e;
}

std::optional<Emergency> emergencyFrom(const Event& event) {
    const Node* node = event.detail.child("emergency");
    const auto fromType = emergencyFromCotType(event.type);
    if (node == nullptr && !fromType) {
        return std::nullopt;
    }
    if (node == nullptr && event.type.rfind("b-a-", 0) != 0) {
        return std::nullopt;
    }
    Emergency out;
    out.uid = event.uid;
    out.lat = event.point.lat;
    out.lon = event.point.lon;
    out.hae = event.point.hae;
    out.time = event.time;
    if (const Node* link = event.detail.child("link")) {
        out.senderUid = link->attrOr("uid");
    }
    if (out.senderUid.empty()) {
        const std::string suffix = "-9-1-1";
        out.senderUid = event.uid.size() > suffix.size() && event.uid.ends_with(suffix)
                            ? event.uid.substr(0, event.uid.size() - suffix.size())
                            : event.uid;
    }
    std::string label = node != nullptr ? node->attrOr("type") : std::string();
    out.type = fromType.value_or(EmergencyType::Alert);
    for (const EmergencyType t : {EmergencyType::Alert, EmergencyType::RingTheBell, EmergencyType::GeofenceBreached,
                                  EmergencyType::InContact}) {
        if (!label.empty() && (label == emergencyLabel(t) || (t == EmergencyType::Alert && label == "911 Alert"))) {
            out.type = t;
        }
    }
    out.cancelled = event.type == emergencyCotType(EmergencyType::Cancel) || (node != nullptr && toBool(*node, "cancel"));
    if (node != nullptr && !node->text.empty()) {
        out.callsign = node->text;
    } else {
        std::string c = event.callsign();
        if (c.ends_with("-Alert")) {
            c.resize(c.size() - 6);
        }
        out.callsign = c;
    }
    return out;
}

std::string_view securityLabel(int security) {
    switch (security) {
        case 1: return "P - Possible enemy troops in area";
        case 2: return "E - Enemy Troops, approach with caution";
        case 3: return "X - Enemy Troops, armed escort required";
        default: return "N - No enemy troops in area";
    }
}

std::string_view markingLabel(int marking) {
    switch (marking) {
        case 0: return "A - Panels";
        case 1: return "B - Pyrotechnic Signal";
        case 2: return "C - Smoke";
        case 4: return "E - Other";
        default: return "D - None";
    }
}

std::string casevacTitle(std::int64_t localMs, int dayOfMonth) {
    const std::int64_t seconds = (localMs / 1000) % 86400;
    char buffer[32];
    std::snprintf(buffer, sizeof buffer, "MED.%02d.%02d%02d%02d", dayOfMonth, static_cast<int>(seconds / 3600),
                  static_cast<int>((seconds / 60) % 60), static_cast<int>(seconds % 60));
    return buffer;
}

Event casevacEvent(const Casevac& c, std::string_view senderUid, std::string_view senderCallsign, std::int64_t nowMs) {
    Event e = makeEvent(c.uid.empty() ? newUid() : c.uid, "b-r-f-h-c", "h-g-i-g-o", nowMs, kCasevacStaleMs);
    e.point.lat = c.lat;
    e.point.lon = c.lon;
    e.point.hae = c.hae;
    e.detail.addNew("status", {{"readiness", "false"}});
    e.detail.addNew("archive");
    e.detail.addNew("contact", {{"callsign", c.title}});
    e.detail.addNew("link", {{"uid", senderUid},
                             {"production_time", formatTime(nowMs)},
                             {"type", "a-f-G-U-C"},
                             {"parent_callsign", senderCallsign},
                             {"relation", "p-p"}});
    Node m("_medevac_");
    m.setAttr("title", c.title);
    m.setAttr("casevac", "true");
    m.setAttr("freq", c.freq.empty() ? "0.0" : c.freq);
    m.setAttr("urgent", number(c.urgent));
    m.setAttr("priority", number(c.priority));
    m.setAttr("routine", number(c.routine));
    m.setAttr("equipment_none", boolText(c.equipmentNone));
    m.setAttr("hoist", boolText(c.hoist));
    m.setAttr("extraction_equipment", boolText(c.extraction));
    m.setAttr("ventilator", boolText(c.ventilator));
    m.setAttr("equipment_other", boolText(c.equipmentOther));
    if (!c.equipmentDetail.empty()) {
        m.setAttr("equipment_detail", c.equipmentDetail);
    }
    m.setAttr("litter", number(c.litter));
    m.setAttr("ambulatory", number(c.ambulatory));
    m.setAttr("security", number(c.security));
    m.setAttr("hlz_marking", number(c.hlzMarking));
    if (!c.hlzOther.empty()) {
        m.setAttr("hlz_other", c.hlzOther);
    }
    m.setAttr("us_military", number(c.usMilitary));
    m.setAttr("us_civilian", number(c.usCivilian));
    m.setAttr("nonus_military", number(c.nonUsMilitary));
    m.setAttr("nonus_civilian", number(c.nonUsCivilian));
    m.setAttr("epw", number(c.epw));
    m.setAttr("child", number(c.child));
    m.setAttr("terrain_none", boolText(c.terrainNone));
    m.setAttr("terrain_slope", boolText(c.terrainSlope));
    if (c.terrainSlope) {
        m.setAttr("terrain_slope_dir", c.terrainSlopeDir);
    }
    m.setAttr("terrain_rough", boolText(c.terrainRough));
    m.setAttr("terrain_loose", boolText(c.terrainLoose));
    m.setAttr("terrain_other", boolText(c.terrainOther));
    if (!c.terrainOtherDetail.empty()) {
        m.setAttr("terrain_other_detail", c.terrainOtherDetail);
    }
    m.setAttr("obstacles", c.obstacles.empty() ? "None" : c.obstacles);
    if (!c.windsFrom.empty()) {
        m.setAttr("winds_are_from", c.windsFrom);
    }
    if (!c.friendlies.empty()) {
        m.setAttr("friendlies", c.friendlies);
    }
    if (!c.enemy.empty()) {
        m.setAttr("enemy", c.enemy);
    }
    if (!c.hlzRemarks.empty()) {
        m.setAttr("hlz_remarks", c.hlzRemarks);
    }
    if (!c.markedBy.empty()) {
        m.setAttr("marked_by", c.markedBy);
    }
    if (!c.remarks.empty()) {
        m.setAttr("medline_remarks", c.remarks);
    }
    if (c.zone) {
        m.setAttr("zone_prot_selection", "0");
        m.addNew("zone_protected_coord", {{"lat", formatFloat(c.zone->first)}, {"lon", formatFloat(c.zone->second)}});
    } else {
        m.setAttr("zone_prot_selection", "0");
    }
    if (!c.zmist.empty()) {
        Node zMistsMap("zMistsMap");
        for (const Zmist& z : c.zmist) {
            zMistsMap.addNew("zMist", {{"title", z.title}, {"z", z.z}, {"m", z.m}, {"i", z.i}, {"s", z.s}, {"t", z.t}});
        }
        m.add(std::move(zMistsMap));
    }
    e.detail.add(std::move(m));
    if (!c.remarks.empty()) {
        Node remarks("remarks");
        remarks.text = c.remarks;
        e.detail.add(std::move(remarks));
    }
    return e;
}

std::optional<Casevac> casevacFrom(const Event& event) {
    const Node* m = event.detail.child("_medevac_");
    if (m == nullptr) {
        return std::nullopt;
    }
    Casevac c;
    c.uid = event.uid;
    c.title = m->attrOr("title", event.callsign());
    c.lat = event.point.lat;
    c.lon = event.point.lon;
    c.hae = event.point.hae;
    c.freq = m->attrOr("freq");
    c.urgent = toInt(*m, "urgent");
    c.priority = toInt(*m, "priority");
    c.routine = toInt(*m, "routine");
    c.hoist = toBool(*m, "hoist");
    c.extraction = toBool(*m, "extraction_equipment");
    c.ventilator = toBool(*m, "ventilator");
    c.equipmentOther = toBool(*m, "equipment_other");
    c.equipmentDetail = m->attrOr("equipment_detail");
    c.equipmentNone = toBool(*m, "equipment_none", !(c.hoist || c.extraction || c.ventilator || c.equipmentOther));
    c.litter = toInt(*m, "litter");
    c.ambulatory = toInt(*m, "ambulatory");
    c.security = toInt(*m, "security");
    c.hlzMarking = toInt(*m, "hlz_marking", 3);
    c.hlzOther = m->attrOr("hlz_other");
    c.usMilitary = toInt(*m, "us_military");
    c.usCivilian = toInt(*m, "us_civilian");
    c.nonUsMilitary = toInt(*m, "nonus_military");
    c.nonUsCivilian = toInt(*m, "nonus_civilian");
    c.epw = toInt(*m, "epw");
    c.child = toInt(*m, "child");
    c.terrainSlope = toBool(*m, "terrain_slope");
    c.terrainSlopeDir = m->attrOr("terrain_slope_dir", "N");
    c.terrainRough = toBool(*m, "terrain_rough");
    c.terrainLoose = toBool(*m, "terrain_loose");
    c.terrainOther = toBool(*m, "terrain_other");
    c.terrainOtherDetail = m->attrOr("terrain_other_detail");
    c.terrainNone = toBool(*m, "terrain_none", !(c.terrainSlope || c.terrainRough || c.terrainLoose || c.terrainOther));
    c.obstacles = m->attrOr("obstacles", "None");
    c.windsFrom = m->attrOr("winds_are_from");
    c.friendlies = m->attrOr("friendlies");
    c.enemy = m->attrOr("enemy");
    c.hlzRemarks = m->attrOr("hlz_remarks");
    c.markedBy = m->attrOr("marked_by");
    c.remarks = m->attrOr("medline_remarks");
    if (c.remarks.empty()) {
        if (const Node* r = event.detail.child("remarks")) {
            c.remarks = r->text;
        }
    }
    if (const Node* zone = m->child("zone_protected_coord")) {
        c.zone = std::make_pair(toDouble(zone->attrOr("lat")), toDouble(zone->attrOr("lon")));
    }
    if (const Node* map = m->child("zMistsMap")) {
        for (const Node* z : map->all("zMist")) {
            c.zmist.push_back(Zmist{z->attrOr("title"), z->attrOr("z"), z->attrOr("m"), z->attrOr("i"), z->attrOr("s"), z->attrOr("t")});
        }
    }
    return c;
}

std::string casevacSummary(const Casevac& c) {
    std::string out;
    const int patients = c.urgent + c.priority + c.routine;
    const int total = patients > 0 ? patients : c.litter + c.ambulatory;
    out += std::to_string(total) + (total == 1 ? " patient" : " patients");
    if (c.urgent > 0) {
        out += ", " + std::to_string(c.urgent) + " urgent";
    }
    if (c.priority > 0) {
        out += ", " + std::to_string(c.priority) + " priority";
    }
    if (c.routine > 0) {
        out += ", " + std::to_string(c.routine) + " routine";
    }
    out += "; ";
    out += securityLabel(c.security);
    return out;
}

std::string_view triggerLabel(FenceTrigger trigger) {
    switch (trigger) {
        case FenceTrigger::Entry: return "Entry";
        case FenceTrigger::Exit: return "Exit";
        case FenceTrigger::Both: return "Both";
    }
    return "Entry";
}

std::string_view monitorLabel(FenceMonitor monitor) {
    switch (monitor) {
        case FenceMonitor::TakUsers: return "TAK Users";
        case FenceMonitor::Friendly: return "Friendly";
        case FenceMonitor::Hostile: return "Reds";
        case FenceMonitor::Custom: return "Custom";
        case FenceMonitor::All: return "All";
    }
    return "All";
}

namespace {

std::string_view monitorWire(FenceMonitor monitor) {
    switch (monitor) {
        case FenceMonitor::TakUsers: return "TAKUsers";
        case FenceMonitor::Friendly: return "Friendly";
        case FenceMonitor::Hostile: return "Hostile";
        case FenceMonitor::Custom: return "Custom";
        case FenceMonitor::All: return "All";
    }
    return "All";
}

}  // namespace

Node geofenceNode(const Geofence& fence) {
    Node node("__geofence");
    node.setAttr("elevationMonitored", boolText(fence.elevationMonitored));
    node.setAttr("minElevation", fence.elevationMonitored ? formatFloat(fence.minElevationM) : "NaN");
    node.setAttr("maxElevation", fence.elevationMonitored ? formatFloat(fence.maxElevationM) : "NaN");
    node.setAttr("monitor", monitorWire(fence.monitor));
    node.setAttr("trigger", triggerLabel(fence.trigger));
    node.setAttr("tracking", boolText(fence.enabled));
    node.setAttr("boundingSphere", formatFloat(fence.boundingSphereKm > 0.0 ? fence.boundingSphereKm * 1000.0 : 0.0));
    return node;
}

std::optional<Geofence> geofenceFrom(const Event& event) {
    const Node* node = event.detail.child("__geofence");
    if (node == nullptr) {
        return std::nullopt;
    }
    Geofence f;
    f.shapeUid = event.uid;
    f.name = event.callsign();
    f.enabled = toBool(*node, "tracking", true);
    const std::string trigger = node->attrOr("trigger", "Entry");
    f.trigger = trigger == "Exit" ? FenceTrigger::Exit : trigger == "Both" ? FenceTrigger::Both : FenceTrigger::Entry;
    const std::string monitor = node->attrOr("monitor", "All");
    f.monitor = monitor == "TAKUsers"   ? FenceMonitor::TakUsers
                : monitor == "Friendly" ? FenceMonitor::Friendly
                : monitor == "Hostile"  ? FenceMonitor::Hostile
                : monitor == "Custom"   ? FenceMonitor::Custom
                                        : FenceMonitor::All;
    f.elevationMonitored = toBool(*node, "elevationMonitored");
    f.minElevationM = toDouble(node->attrOr("minElevation"));
    f.maxElevationM = toDouble(node->attrOr("maxElevation"));
    f.boundingSphereKm = toDouble(node->attrOr("boundingSphere")) / 1000.0;
    for (const Node* link : event.detail.all("link")) {
        const std::string point = link->attrOr("point");
        const auto comma = point.find(',');
        if (comma == std::string::npos) {
            continue;
        }
        f.ring.emplace_back(toDouble(std::string_view(point).substr(0, comma)),
                            toDouble(std::string_view(point).substr(comma + 1, point.find(',', comma + 1) - comma - 1)));
    }
    return f;
}

bool monitors(const Geofence& fence, const Tracked& item) {
    const std::string_view type = item.cotType;
    switch (fence.monitor) {
        case FenceMonitor::All: return true;
        case FenceMonitor::TakUsers: return item.takUser;
        case FenceMonitor::Friendly: return type.rfind("a-f", 0) == 0 || type.rfind("a-a", 0) == 0;
        case FenceMonitor::Hostile:
            return type.rfind("a-h", 0) == 0 || type.rfind("a-s", 0) == 0 || type.rfind("a-j", 0) == 0 || type.rfind("a-k", 0) == 0;
        case FenceMonitor::Custom: return false;
    }
    return false;
}

bool inside(const std::vector<std::pair<double, double>>& ring, double lat, double lon) {
    const std::size_t n = ring.size();
    if (n < 3) {
        return false;
    }
    bool in = false;
    for (std::size_t i = 0, j = n - 1; i < n; j = i++) {
        const auto [yi, xi] = ring[i];
        const auto [yj, xj] = ring[j];
        if (((yi > lat) != (yj > lat)) && (lon < (xj - xi) * (lat - yi) / (yj - yi) + xi)) {
            in = !in;
        }
    }
    return in;
}

bool insideFence(const Geofence& fence, double lat, double lon, double hae) {
    if (fence.boundingSphereKm > 0.0 && fence.ring.size() == 1) {
        if (haversineKm(fence.ring.front().first, fence.ring.front().second, lat, lon) > fence.boundingSphereKm) {
            return false;
        }
    } else if (!inside(fence.ring, lat, lon)) {
        return false;
    }
    if (fence.elevationMonitored && hae < kUnknown) {
        return hae >= fence.minElevationM && hae <= fence.maxElevationM;
    }
    return true;
}

Crossing FenceWatch::update(const Geofence& fence, const Tracked& item, bool alreadyKnown) {
    const bool now = insideFence(fence, item.lat, item.lon, item.hae);
    const auto it = std::find_if(states_.begin(), states_.end(),
                                 [&](const State& s) { return s.shapeUid == fence.shapeUid && s.itemUid == item.uid; });
    if (it == states_.end()) {
        states_.push_back(State{fence.shapeUid, item.uid, now});
        const bool entry = fence.trigger == FenceTrigger::Entry || fence.trigger == FenceTrigger::Both;
        return now && entry && !alreadyKnown ? Crossing::Entered : Crossing::None;
    }
    const bool was = it->inside;
    it->inside = now;
    if (!was && now && (fence.trigger == FenceTrigger::Entry || fence.trigger == FenceTrigger::Both)) {
        return Crossing::Entered;
    }
    if (was && !now && (fence.trigger == FenceTrigger::Exit || fence.trigger == FenceTrigger::Both)) {
        return Crossing::Exited;
    }
    return Crossing::None;
}

void FenceWatch::forget(std::string_view shapeUid) {
    std::erase_if(states_, [&](const State& s) { return s.shapeUid == shapeUid; });
}

void FenceWatch::forgetItem(std::string_view itemUid) {
    std::erase_if(states_, [&](const State& s) { return s.itemUid == itemUid; });
}

std::size_t FenceWatch::tracking(std::string_view shapeUid) const {
    return static_cast<std::size_t>(std::count_if(states_.begin(), states_.end(), [&](const State& s) { return s.shapeUid == shapeUid; }));
}

std::string pointerUid(std::string_view ownerUid, int index) { return std::string(ownerUid) + ".SPI" + std::to_string(index); }

std::string pointerCallsign(std::string_view callsign, int index) { return std::string(callsign) + ".DP" + std::to_string(index); }

Event pointerEvent(const Pointer& pointer, std::int64_t nowMs, bool remove) {
    Event e = makeEvent(pointer.uid, std::string(kPointerType), "h-e", nowMs, remove ? 0 : kPointerStaleMs);
    e.point.lat = pointer.lat;
    e.point.lon = pointer.lon;
    e.detail.addNew("contact", {{"callsign", pointer.callsign}});
    e.detail.addNew("link", {{"uid", pointer.ownerUid}, {"type", pointer.ownerType}, {"relation", "p-p"}});
    return e;
}

std::optional<Pointer> pointerFrom(const Event& event) {
    if (event.type != kPointerType || event.uid.empty()) {
        return std::nullopt;
    }
    Pointer out;
    out.uid = event.uid;
    out.callsign = event.callsign();
    out.lat = event.point.lat;
    out.lon = event.point.lon;
    out.time = event.time;
    out.stale = event.stale;
    for (const Node* link : event.detail.all("link")) {
        if (link->attrOr("relation", "p-p") == "p-p" && !link->attrOr("uid").empty()) {
            out.ownerUid = link->attrOr("uid");
            out.ownerType = link->attrOr("type", out.ownerType);
            break;
        }
    }
    if (out.ownerUid.empty()) {
        const auto dot = event.uid.rfind(".SPI");
        out.ownerUid = dot == std::string::npos ? std::string() : event.uid.substr(0, dot);
    }
    if (out.callsign.empty()) {
        out.callsign = event.uid;
    }
    return out;
}

}  // namespace sa::tak
