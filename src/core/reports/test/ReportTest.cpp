#include <catch2/catch_test_macros.hpp>

#include "sa/reports/Report.h"

using namespace sa::reports;

namespace {

const char* kWinTakReport =
    "\xEF\xBB\xBF<?xml version=\"1.0\" encoding=\"utf-8\"?>\n"
    R"(<report id="7d64df04-27a4-49b0-9449-1b66d67cff7b" title="OTH 16102026 01:19" type="Other" userCallsign="INDIA" )"
    R"x(location="POINT (-104.754519203784 47.104155339567868)" eventScale="Country" status="None" importance="Routine" )x"
    R"(dateTime="2026-10-16T01:19:20.09Z" dateTimeDescription="Morning" userDescription="Vehicle parked at gate" locationDescription="" scaleDescription="">
  <section title="Collector Portion" role="All">
    <option title="Time Observed" required="true" type="dateTime" value="2026-10-16T01:19:20.09Z" />
    <list title="Duration of Event">
      <option title="Persistent" required="false" type="string" />
      <option title="All day" required="false" type="string" selected="true" />
      <section title="Specific" role="All">
        <option title="Specific Duration" required="false" type="time" />
      </section>
    </list>
    <option title="Location" required="false" type="geometry" />
    <option title="Range &amp; Bearing to Activity" required="false" type="rangeBearing" value="500:45" />
  </section>
  <section title="Agent Portion" role="Admin">
    <list title="Assessed Threats" multiple="true">
      <option title="Threat to Force" required="false" type="string" />
    </list>
  </section>
</report>)";

const char* kTemplates = R"(<?xml version="1.0" encoding="UTF-8" ?>
<reports>
    <report type="Suspicious Activity">
        <section title="Observer" role="All">
            <option required="true" type="dateTime" title="Seen At"/>
            <list required="true" title="How Long">
                <option title="Moments" />
                <section title="Longer">
                    <option type="time" title="Duration"/>
                </section>
            </list>
            <option title="Notes"/>
        </section>
    </report>
    <report type="Other">
        <option title="Event Description" type="string"/>
    </report>
</reports>)";

Report make(std::string type, std::string importance, std::string status, std::string callsign, std::string when) {
    Report r;
    r.type = std::move(type);
    r.importance = std::move(importance);
    r.status = std::move(status);
    r.userCallsign = std::move(callsign);
    r.dateTime = std::move(when);
    r.title = r.type + " " + r.userCallsign;
    return r;
}

}  // namespace

TEST_CASE("a report WinTAK published reads back with its form and answers") {
    const auto r = parseReport(kWinTakReport);
    REQUIRE(r);
    CHECK(r->id == "7d64df04-27a4-49b0-9449-1b66d67cff7b");
    CHECK(r->type == "Other");
    CHECK(r->userCallsign == "INDIA");
    CHECK(r->importance == "Routine");
    CHECK(r->dateTimeDescription == "Morning");
    REQUIRE(r->fields.size() == 2);
    const Field& collector = r->fields[0];
    CHECK(collector.kind == Kind::Section);
    CHECK(collector.role == "All");
    REQUIRE(collector.children.size() == 4);
    CHECK(collector.children[0].value == "2026-10-16T01:19:20.09Z");
    const Field& duration = collector.children[1];
    CHECK(duration.kind == Kind::List);
    CHECK_FALSE(duration.children[0].selected);
    CHECK(duration.children[1].selected);
    CHECK(duration.children[2].kind == Kind::Section);
    CHECK(collector.children[3].value == "500:45");
    CHECK(r->fields[1].role == "Admin");
    CHECK(r->fields[1].children[0].multiple);

    const auto at = anchor(parseWkt(r->location));
    REQUIRE(at);
    CHECK(at->first > 47.1041);
    CHECK(at->second < -104.7545);

    const auto again = parseReport(reportXml(*r));
    REQUIRE(again);
    CHECK(reportXml(*again) == reportXml(*r));
    CHECK(reportXml(*r).find("<option title=\"All day\" required=\"false\" type=\"string\" selected=\"true\"/>") != std::string::npos);
}

TEST_CASE("templates start a new report the way WinTAK does") {
    const auto templates = parseTemplates(kTemplates);
    REQUIRE(templates.size() == 2);
    CHECK(templates[0].type == "Suspicious Activity");
    CHECK(templates[0].fields[0].children[2].type == "string");
    CHECK(templates[0].fields[0].children[1].children[1].role == "All");

    const std::int64_t now = 1792113560090;
    const Report r = fromTemplate(templates[1], "abc", "CEDAR", now);
    CHECK(r.title == "OTH 16102026 01:19");
    CHECK(r.dateTime == "2026-10-16T01:19:20.09Z");
    CHECK(r.eventScale == "Country");
    CHECK(r.status == "None");
    CHECK(r.importance == "Routine");
    CHECK(abbreviation("Suspicious Activity") == "SUS");

    Report s = fromTemplate(templates[0], "def", "CEDAR", now);
    CHECK(s.fields[0].children[0].value == r.dateTime);
    auto missing = missingRequired(s);
    REQUIRE(missing.size() == 2);
    CHECK(missing[0] == "Location");
    CHECK(missing[1] == "How Long");
    s.location = toWkt({Geometry::Shape::Point, {{47.1, -104.7}}});
    s.fields[0].children[1].children[1].selected = true;
    CHECK(missingRequired(s).empty());
}

TEST_CASE("a report travels as the zip TAK servers keep") {
    auto r = parseReport(kWinTakReport);
    REQUIRE(r);
    const std::string zip = reportZip(*r, {{"photo.jpg", "jpegbytes"}}, "83dff18c-e24c-4bb3-bf58-fa8864635f7b");
    std::vector<Attachment> files;
    const auto back = reportFromZip(zip, &files);
    REQUIRE(back);
    CHECK(back->id == r->id);
    CHECK(back->fields.size() == r->fields.size());
    REQUIRE(files.size() == 1);
    CHECK(files[0].name == "photo.jpg");
    CHECK(files[0].data == "jpegbytes");
    CHECK_FALSE(reportFromZip("not a zip"));
}

TEST_CASE("locations are WKT as WinTAK writes them") {
    CHECK(toWkt({Geometry::Shape::Point, {{47.25, -104.5}}}) == "POINT (-104.5 47.25)");
    CHECK(toWkt({Geometry::Shape::Line, {{1.0, 2.0}, {3.5, 4.0}}}) == "LINESTRING (2.0 1.0, 4.0 3.5)");
    CHECK(toWkt({Geometry::Shape::Polygon, {{0.0, 0.0}, {0.0, 1.0}, {1.0, 1.0}}}) == "POLYGON ((0.0 0.0, 1.0 0.0, 1.0 1.0, 0.0 0.0))");
    const Geometry poly = parseWkt("POLYGON ((0 0, 1 0, 1 1, 0 0))");
    CHECK(poly.shape == Geometry::Shape::Polygon);
    CHECK(poly.points.size() == 3);
    const auto centre = anchor(poly);
    REQUIRE(centre);
    CHECK(centre->first > 0.3);
    CHECK(parseWkt("  point(10 20)").shape == Geometry::Shape::Point);
    CHECK(parseWkt("CIRCLE (1 2)").shape == Geometry::Shape::None);
    CHECK(rangeBearing(500, 45) == "500:45");
    CHECK(rangeBearing(12.5, 270) == "12.5:270");
    const auto rb = parseRangeBearing("500:45");
    REQUIRE(rb);
    CHECK(rb->first == 500.0);
    CHECK_FALSE(parseRangeBearing(":"));
}

TEST_CASE("the list and the dashboard filter, sort and count reports") {
    std::vector<Report> all{make("Other", "Routine", "None", "INDIA", "2026-10-16T01:19:20.09Z"),
                            make("Surveillance", "Immediate", "Reviewed", "CEDAR", "2026-10-15T08:00:00.00Z"),
                            make("Surveillance", "Priority", "None", "CEDAR", "2026-10-17T08:00:00.00Z")};
    all[0].location = "POINT (-104.75 47.10)";

    Filter f;
    f.types = {"Surveillance"};
    CHECK_FALSE(matches(all[0], f));
    CHECK(matches(all[1], f));
    f = {};
    f.text = "india";
    CHECK(matches(all[0], f));
    CHECK_FALSE(matches(all[1], f));
    f = {};
    f.from = parseIsoTime("2026-10-16T00:00:00Z");
    CHECK(matches(all[0], f));
    CHECK_FALSE(matches(all[1], f));
    f = {};
    f.view = std::make_pair(std::make_pair(47.0, -105.0), std::make_pair(47.2, -104.5));
    CHECK(matches(all[0], f));
    CHECK_FALSE(matches(all[1], f));

    sortReports(all, SortBy::Date, true);
    CHECK(all[0].dateTime.rfind("2026-10-17", 0) == 0);
    sortReports(all, SortBy::Importance, false);
    CHECK(all[0].importance == "Routine");
    CHECK(all[2].importance == "Immediate");
    sortReports(all, SortBy::Callsign, false);
    CHECK(all[0].userCallsign == "CEDAR");

    const auto byType = tally(all, ChartBy::Type);
    REQUIRE(byType.size() == 2);
    CHECK(byType[1].first == "Surveillance");
    CHECK(byType[1].second == 2);
    const auto byImportance = tally(all, ChartBy::Importance);
    REQUIRE(byImportance.size() == 3);
    CHECK(byImportance[0].first == "Routine");
    CHECK(byImportance[2].first == "Immediate");
    CHECK(chartLabel(ChartBy::Callsign) == "User Callsign");
}
