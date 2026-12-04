#pragma once

#include <cstdint>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace sa::reports {

enum class Kind { Section, List, Option };

struct Field {
    Kind kind = Kind::Option;
    std::string title;
    std::string type;
    std::string role;
    bool required = false;
    bool multiple = false;
    bool selected = false;
    std::string value;
    std::vector<Field> children;
};

struct Template {
    std::string type;
    std::vector<Field> fields;
};

struct Report {
    std::string id;
    std::string title;
    std::string type;
    std::string userCallsign;
    std::string location;
    std::string eventScale;
    std::string status = "None";
    std::string importance = "Routine";
    std::string dateTime;
    std::string dateTimeDescription;
    std::string userDescription;
    std::string locationDescription;
    std::string scaleDescription;
    std::vector<Field> fields;
};

inline const std::vector<std::string> kImportance{"Routine", "Priority", "Immediate"};
inline const std::vector<std::string> kScale{"Country", "Region", "District", "Village", "Neighborhood", "Street", "Building", "Other"};
inline const std::vector<std::string> kStatus{"None", "Further Investigation", "Removal", "Reviewed"};

std::vector<Template> parseTemplates(std::string_view xml);
std::string abbreviation(std::string_view type);
std::string isoTime(std::int64_t epochMs);
std::optional<std::int64_t> parseIsoTime(std::string_view text);
std::string titleFor(std::string_view type, std::int64_t epochMs);
Report fromTemplate(const Template& tmpl, std::string id, std::string callsign, std::int64_t nowMs);

std::string reportXml(const Report& report);
std::optional<Report> parseReport(std::string_view xml);

struct Attachment {
    std::string name;
    std::string data;
};

std::string reportZip(const Report& report, const std::vector<Attachment>& attachments, std::string_view packageUid);
std::optional<Report> reportFromZip(std::string_view bytes, std::vector<Attachment>* attachments = nullptr);

struct Geometry {
    enum class Shape { None, Point, Line, Polygon };
    Shape shape = Shape::None;
    std::vector<std::pair<double, double>> points;
};

std::string toWkt(const Geometry& geometry);
Geometry parseWkt(std::string_view wkt);
std::optional<std::pair<double, double>> anchor(const Geometry& geometry);

std::string rangeBearing(double metres, double degrees);
std::optional<std::pair<double, double>> parseRangeBearing(std::string_view value);

std::vector<std::string> missingRequired(const Report& report);

struct Filter {
    std::string text;
    std::optional<std::int64_t> from;
    std::optional<std::int64_t> to;
    std::set<std::string> types;
    std::set<std::string> statuses;
    std::set<std::string> importances;
    std::set<std::string> callsigns;
    std::optional<std::pair<std::pair<double, double>, std::pair<double, double>>> view;
};

bool matches(const Report& report, const Filter& filter);

enum class SortBy { Date, Callsign, Importance, Status, Title, Type };
void sortReports(std::vector<Report>& reports, SortBy by, bool descending);

enum class ChartBy { Importance, Scale, Status, Type, Callsign };
std::string_view chartLabel(ChartBy by);
std::vector<std::pair<std::string, int>> tally(const std::vector<Report>& reports, ChartBy by);

}  // namespace sa::reports
