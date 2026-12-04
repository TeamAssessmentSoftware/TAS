#include "sa/reports/Report.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <map>

#include "sa/datapkg/Zip.h"
#include "sa/tak/Event.h"
#include "sa/js/Number.h"

namespace sa::reports {
namespace {

using tak::Node;

std::string lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

bool contains(std::string_view hay, std::string_view needle) { return lower(hay).find(lower(needle)) != std::string::npos; }

bool endsWithNoCase(std::string_view s, std::string_view suffix) {
    return s.size() >= suffix.size() && lower(s.substr(s.size() - suffix.size())) == lower(suffix);
}

std::string_view withoutBom(std::string_view xml) {
    if (xml.size() >= 3 && static_cast<unsigned char>(xml[0]) == 0xEF && static_cast<unsigned char>(xml[1]) == 0xBB &&
        static_cast<unsigned char>(xml[2]) == 0xBF) {
        xml.remove_prefix(3);
    }
    return xml;
}

Field fieldFrom(const Node& node, bool nested) {
    Field f;
    f.kind = node.name == "section" ? Kind::Section : node.name == "list" ? Kind::List : Kind::Option;
    f.title = node.attrOr("title");
    f.type = node.attrOr("type");
    f.role = node.attrOr("role");
    f.required = node.attrOr("required") == "true";
    f.multiple = node.attrOr("multiple") == "true";
    f.selected = node.attrOr("selected") == "true";
    f.value = node.attrOr("value");
    if (f.kind == Kind::Option && f.type.empty()) {
        f.type = "string";
    }
    if (f.kind == Kind::Section && f.role.empty() && nested) {
        f.role = "All";
    }
    for (const Node& child : node.children) {
        if (child.name == "section" || child.name == "list" || child.name == "option") {
            f.children.push_back(fieldFrom(child, true));
        }
    }
    return f;
}

Node nodeFrom(const Field& f) {
    Node n(f.kind == Kind::Section ? "section" : f.kind == Kind::List ? "list" : "option");
    n.setAttr("title", f.title);
    switch (f.kind) {
    case Kind::Section:
        n.setAttr("role", f.role.empty() ? "All" : f.role);
        break;
    case Kind::List:
        if (f.required) {
            n.setAttr("required", "true");
        }
        if (f.multiple) {
            n.setAttr("multiple", "true");
        }
        break;
    case Kind::Option:
        n.setAttr("required", f.required ? "true" : "false");
        n.setAttr("type", f.type.empty() ? "string" : f.type);
        if (!f.value.empty()) {
            n.setAttr("value", f.value);
        }
        break;
    }
    if (f.selected) {
        n.setAttr("selected", "true");
    }
    for (const Field& child : f.children) {
        n.add(nodeFrom(child));
    }
    return n;
}

void stampTimes(std::vector<Field>& fields, const std::string& when) {
    for (Field& f : fields) {
        if (f.kind == Kind::Option && f.type == "dateTime" && f.value.empty()) {
            f.value = when;
        }
        if (f.kind != Kind::List) {
            stampTimes(f.children, when);
        }
    }
}

void collectMissing(const std::vector<Field>& fields, std::vector<std::string>& out) {
    for (const Field& f : fields) {
        switch (f.kind) {
        case Kind::Option:
            if (f.required && f.value.empty()) {
                out.push_back(f.title);
            }
            break;
        case Kind::Section:
            collectMissing(f.children, out);
            break;
        case Kind::List: {
            bool any = false;
            for (const Field& c : f.children) {
                if (c.selected) {
                    any = true;
                    if (c.kind == Kind::Section) {
                        collectMissing(c.children, out);
                    }
                }
            }
            if (f.required && !any) {
                out.push_back(f.title);
            }
            break;
        }
        }
    }
}

std::vector<double> numbers(std::string_view s) {
    std::vector<double> out;
    std::size_t i = 0;
    while (i < s.size()) {
        const char c = s[i];
        if ((c >= '0' && c <= '9') || c == '-' || c == '+' || c == '.') {
            std::size_t j = i;
            while (j < s.size() && ((s[j] >= '0' && s[j] <= '9') || s[j] == '-' || s[j] == '+' || s[j] == '.' || s[j] == 'e' || s[j] == 'E')) {
                ++j;
            }
            double v = 0.0;
            const char* begin = s.data() + i + (s[i] == '+' ? 1 : 0);
            const auto [ptr, ec] = sa::js::decimalFromChars(begin, s.data() + j, v);
            if (ec == std::errc() && ptr == s.data() + j) {
                out.push_back(v);
            }
            i = j;
        } else {
            ++i;
        }
    }
    return out;
}

std::string number(double v) {
    std::string s = tak::formatFloat(v);
    if (s.size() > 2 && s.compare(s.size() - 2, 2, ".0") == 0) {
        s.resize(s.size() - 2);
    }
    return s;
}

std::string pairs(const std::vector<std::pair<double, double>>& points) {
    std::string out;
    for (const auto& [lat, lon] : points) {
        if (!out.empty()) {
            out += ", ";
        }
        out += tak::formatFloat(lon) + " " + tak::formatFloat(lat);
    }
    return out;
}

std::size_t rank(const std::vector<std::string>& order, const std::string& value) {
    const auto it = std::find(order.begin(), order.end(), value);
    return it == order.end() ? order.size() : static_cast<std::size_t>(it - order.begin());
}

std::string folderFor(std::string_view packageUid) {
    std::string hex;
    for (const char c : packageUid) {
        if (std::isxdigit(static_cast<unsigned char>(c)) != 0) {
            hex += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        }
    }
    if (hex.size() < 32) {
        char buffer[9];
        std::snprintf(buffer, sizeof buffer, "%08x", datapkg::crc32(packageUid));
        hex += buffer;
        while (hex.size() < 32) {
            hex += hex;
        }
    }
    return hex.substr(0, 32);
}

std::string baseName(std::string_view path) {
    const auto slash = path.find_last_of('/');
    return std::string(slash == std::string_view::npos ? path : path.substr(slash + 1));
}

}  // namespace

std::vector<Template> parseTemplates(std::string_view xml) {
    std::vector<Template> out;
    const auto root = tak::parseXml(withoutBom(xml));
    if (!root) {
        return out;
    }
    std::vector<const Node*> reports;
    if (root->name == "report") {
        reports.push_back(&*root);
    } else {
        reports = root->all("report");
    }
    for (const Node* r : reports) {
        Template t;
        t.type = r->attrOr("type");
        if (t.type.empty()) {
            continue;
        }
        for (const Node& child : r->children) {
            if (child.name == "section" || child.name == "list" || child.name == "option") {
                t.fields.push_back(fieldFrom(child, false));
            }
        }
        out.push_back(std::move(t));
    }
    return out;
}

std::string abbreviation(std::string_view type) {
    std::string out;
    for (const char c : type) {
        if (std::isalnum(static_cast<unsigned char>(c)) != 0) {
            out += static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            if (out.size() == 3) {
                break;
            }
        }
    }
    return out;
}

std::string isoTime(std::int64_t epochMs) {
    const std::string full = tak::formatTime(epochMs);
    return full.size() >= 24 ? full.substr(0, 22) + "Z" : full;
}

std::optional<std::int64_t> parseIsoTime(std::string_view text) { return tak::parseTime(text); }

std::string titleFor(std::string_view type, std::int64_t epochMs) {
    const std::string t = tak::formatTime(epochMs);
    return abbreviation(type) + " " + t.substr(8, 2) + t.substr(5, 2) + t.substr(0, 4) + " " + t.substr(11, 5);
}

Report fromTemplate(const Template& tmpl, std::string id, std::string callsign, std::int64_t nowMs) {
    Report r;
    r.id = std::move(id);
    r.type = tmpl.type;
    r.title = titleFor(tmpl.type, nowMs);
    r.userCallsign = std::move(callsign);
    r.dateTime = isoTime(nowMs);
    r.eventScale = kScale.front();
    r.fields = tmpl.fields;
    stampTimes(r.fields, r.dateTime);
    return r;
}

std::string reportXml(const Report& r) {
    Node root("report");
    root.setAttr("id", r.id);
    root.setAttr("title", r.title);
    root.setAttr("type", r.type);
    root.setAttr("userCallsign", r.userCallsign);
    root.setAttr("location", r.location);
    root.setAttr("eventScale", r.eventScale);
    root.setAttr("status", r.status);
    root.setAttr("importance", r.importance);
    root.setAttr("dateTime", r.dateTime);
    root.setAttr("dateTimeDescription", r.dateTimeDescription);
    root.setAttr("userDescription", r.userDescription);
    root.setAttr("locationDescription", r.locationDescription);
    root.setAttr("scaleDescription", r.scaleDescription);
    for (const Field& f : r.fields) {
        root.add(nodeFrom(f));
    }
    return "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n" + root.xml();
}

std::optional<Report> parseReport(std::string_view xml) {
    const auto root = tak::parseXml(withoutBom(xml));
    if (!root || root->name != "report") {
        return std::nullopt;
    }
    Report r;
    r.id = root->attrOr("id");
    r.title = root->attrOr("title");
    r.type = root->attrOr("type");
    r.userCallsign = root->attrOr("userCallsign");
    r.location = root->attrOr("location");
    r.eventScale = root->attrOr("eventScale");
    r.status = root->attrOr("status", "None");
    r.importance = root->attrOr("importance", "Routine");
    r.dateTime = root->attrOr("dateTime");
    r.dateTimeDescription = root->attrOr("dateTimeDescription");
    r.userDescription = root->attrOr("userDescription");
    r.locationDescription = root->attrOr("locationDescription");
    r.scaleDescription = root->attrOr("scaleDescription");
    for (const Node& child : root->children) {
        if (child.name == "section" || child.name == "list" || child.name == "option") {
            r.fields.push_back(fieldFrom(child, false));
        }
    }
    return r;
}

std::string reportZip(const Report& report, const std::vector<Attachment>& attachments, std::string_view packageUid) {
    const std::string folder = folderFor(packageUid);
    Node manifest("MissionPackageManifest", {{"version", "2"}});
    Node& config = manifest.addNew("Configuration");
    config.addNew("Parameter", {{"name", "name"}, {"value", report.id}});
    config.addNew("Parameter", {{"name", "uid"}, {"value", packageUid}});
    Node& contents = manifest.addNew("Contents");
    std::vector<datapkg::ZipEntry> entries;
    entries.push_back({folder + "/report.xml", reportXml(report)});
    for (const Attachment& a : attachments) {
        const std::string name = baseName(a.name);
        if (!name.empty() && lower(name) != "report.xml") {
            entries.push_back({folder + "/" + name, a.data});
        }
    }
    for (const datapkg::ZipEntry& e : entries) {
        contents.addNew("Content", {{"zipEntry", e.name}, {"ignore", "false"}});
    }
    entries.insert(entries.begin(), {"MANIFEST/manifest.xml", manifest.xml()});
    return datapkg::writeZip(entries);
}

std::optional<Report> reportFromZip(std::string_view bytes, std::vector<Attachment>* attachments) {
    const auto entries = datapkg::readZip(bytes, 64u << 20);
    if (!entries) {
        return std::nullopt;
    }
    std::optional<Report> report;
    for (const datapkg::ZipEntry& e : *entries) {
        if (!report && endsWithNoCase(e.name, "report.xml")) {
            report = parseReport(e.data);
        } else if (attachments != nullptr && lower(e.name).rfind("manifest/", 0) != 0 && !e.name.empty() && e.name.back() != '/') {
            attachments->push_back({baseName(e.name), e.data});
        }
    }
    return report;
}

std::string toWkt(const Geometry& g) {
    if (g.points.empty()) {
        return {};
    }
    switch (g.shape) {
    case Geometry::Shape::Point:
        return "POINT (" + pairs({g.points.front()}) + ")";
    case Geometry::Shape::Line:
        return "LINESTRING (" + pairs(g.points) + ")";
    case Geometry::Shape::Polygon: {
        auto ring = g.points;
        if (ring.front() != ring.back()) {
            ring.push_back(ring.front());
        }
        return "POLYGON ((" + pairs(ring) + "))";
    }
    case Geometry::Shape::None:
        break;
    }
    return {};
}

Geometry parseWkt(std::string_view wkt) {
    Geometry g;
    while (!wkt.empty() && std::isspace(static_cast<unsigned char>(wkt.front())) != 0) {
        wkt.remove_prefix(1);
    }
    const std::string head = lower(wkt.substr(0, std::min<std::size_t>(wkt.size(), 16)));
    if (head.rfind("point", 0) == 0) {
        g.shape = Geometry::Shape::Point;
    } else if (head.rfind("linestring", 0) == 0) {
        g.shape = Geometry::Shape::Line;
    } else if (head.rfind("polygon", 0) == 0) {
        g.shape = Geometry::Shape::Polygon;
    } else {
        return g;
    }
    const std::vector<double> v = numbers(wkt);
    for (std::size_t i = 0; i + 1 < v.size(); i += 2) {
        if (std::abs(v[i + 1]) <= 90.0 && std::abs(v[i]) <= 180.0) {
            g.points.emplace_back(v[i + 1], v[i]);
        }
    }
    if (g.shape == Geometry::Shape::Polygon && g.points.size() > 3 && g.points.front() == g.points.back()) {
        g.points.pop_back();
    }
    const std::size_t need = g.shape == Geometry::Shape::Point ? 1 : g.shape == Geometry::Shape::Line ? 2 : 3;
    if (g.points.size() < need) {
        return {};
    }
    if (g.shape == Geometry::Shape::Point) {
        g.points.resize(1);
    }
    return g;
}

std::optional<std::pair<double, double>> anchor(const Geometry& g) {
    if (g.points.empty()) {
        return std::nullopt;
    }
    if (g.shape != Geometry::Shape::Polygon) {
        return g.points.front();
    }
    double lat = 0.0;
    double lon = 0.0;
    for (const auto& [a, b] : g.points) {
        lat += a;
        lon += b;
    }
    const auto n = static_cast<double>(g.points.size());
    return std::make_pair(lat / n, lon / n);
}

std::string rangeBearing(double metres, double degrees) { return number(metres) + ":" + number(degrees); }

std::optional<std::pair<double, double>> parseRangeBearing(std::string_view value) {
    const auto colon = value.find(':');
    if (colon == std::string_view::npos) {
        return std::nullopt;
    }
    const auto a = numbers(value.substr(0, colon));
    const auto b = numbers(value.substr(colon + 1));
    if (a.size() != 1 || b.size() != 1) {
        return std::nullopt;
    }
    return std::make_pair(a.front(), b.front());
}

std::vector<std::string> missingRequired(const Report& report) {
    std::vector<std::string> out;
    if (report.location.empty()) {
        out.emplace_back("Location");
    }
    collectMissing(report.fields, out);
    return out;
}

bool matches(const Report& r, const Filter& f) {
    if (!f.text.empty() && !contains(r.title, f.text) && !contains(r.userDescription, f.text) && !contains(r.type, f.text) &&
        !contains(r.userCallsign, f.text) && !contains(r.locationDescription, f.text)) {
        return false;
    }
    if (f.from || f.to) {
        const auto when = parseIsoTime(r.dateTime);
        if (!when || (f.from && *when < *f.from) || (f.to && *when > *f.to)) {
            return false;
        }
    }
    if ((!f.types.empty() && f.types.count(r.type) == 0) || (!f.statuses.empty() && f.statuses.count(r.status) == 0) ||
        (!f.importances.empty() && f.importances.count(r.importance) == 0) ||
        (!f.callsigns.empty() && f.callsigns.count(r.userCallsign) == 0)) {
        return false;
    }
    if (f.view) {
        const auto at = anchor(parseWkt(r.location));
        const auto [sw, ne] = *f.view;
        if (!at || at->first < sw.first || at->first > ne.first) {
            return false;
        }
        const bool wraps = sw.second > ne.second;
        const bool inLon = wraps ? (at->second >= sw.second || at->second <= ne.second) : (at->second >= sw.second && at->second <= ne.second);
        if (!inLon) {
            return false;
        }
    }
    return true;
}

void sortReports(std::vector<Report>& reports, SortBy by, bool descending) {
    const auto key = [by](const Report& r) -> std::string {
        switch (by) {
        case SortBy::Date: {
            const auto t = parseIsoTime(r.dateTime);
            char buffer[24];
            std::snprintf(buffer, sizeof buffer, "%020lld", static_cast<long long>(t.value_or(0) + 4000000000000LL));
            return buffer;
        }
        case SortBy::Callsign:
            return lower(r.userCallsign);
        case SortBy::Importance: {
            char buffer[8];
            std::snprintf(buffer, sizeof buffer, "%03zu", rank(kImportance, r.importance));
            return buffer;
        }
        case SortBy::Status:
            return lower(r.status);
        case SortBy::Title:
            return lower(r.title);
        case SortBy::Type:
            return lower(r.type);
        }
        return {};
    };
    std::stable_sort(reports.begin(), reports.end(), [&](const Report& a, const Report& b) {
        const std::string ka = key(a);
        const std::string kb = key(b);
        return descending ? kb < ka : ka < kb;
    });
}

std::string_view chartLabel(ChartBy by) {
    switch (by) {
    case ChartBy::Importance:
        return "Importance";
    case ChartBy::Scale:
        return "Scale";
    case ChartBy::Status:
        return "Status";
    case ChartBy::Type:
        return "Type";
    case ChartBy::Callsign:
        return "User Callsign";
    }
    return {};
}

std::vector<std::pair<std::string, int>> tally(const std::vector<Report>& reports, ChartBy by) {
    std::map<std::string, int> counts;
    for (const Report& r : reports) {
        std::string v;
        switch (by) {
        case ChartBy::Importance:
            v = r.importance;
            break;
        case ChartBy::Scale:
            v = r.eventScale;
            break;
        case ChartBy::Status:
            v = r.status;
            break;
        case ChartBy::Type:
            v = r.type;
            break;
        case ChartBy::Callsign:
            v = r.userCallsign;
            break;
        }
        ++counts[v.empty() ? std::string("None") : v];
    }
    std::vector<std::pair<std::string, int>> out(counts.begin(), counts.end());
    const std::vector<std::string>* order = by == ChartBy::Importance ? &kImportance : by == ChartBy::Scale ? &kScale : by == ChartBy::Status ? &kStatus : nullptr;
    if (order != nullptr) {
        std::stable_sort(out.begin(), out.end(), [order](const auto& a, const auto& b) { return rank(*order, a.first) < rank(*order, b.first); });
    }
    return out;
}

}  // namespace sa::reports
