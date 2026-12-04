#include "sa/geo/CoordParse.h"

#include <array>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <optional>
#include <regex>
#include <string>
#include <vector>

#include "sa/geo/Utm.h"
#include "sa/js/Number.h"

namespace sa::geo {

namespace {

// Byte sequences for characters that get folded.
constexpr const char* kDegree = "\xC2\xB0";  // U+00B0, the target of the folds

// Reads a number from checked digits.
double jsNumber(const std::string& s) { return sa::js::numberFromString(s); }

// Replace every occurrence of `from` with `to`.
void replaceAll(std::string& s, const std::string& from, const std::string& to) {
    if (from.empty()) {
        return;
    }
    std::size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
}

std::string trimAscii(const std::string& s) {
    const char* ws = " \t\n\r\f\v";
    const auto start = s.find_first_not_of(ws);
    if (start == std::string::npos) {
        return "";
    }
    const auto end = s.find_last_not_of(ws);
    return s.substr(start, end - start + 1);
}

char upperAscii(char c) { return static_cast<char>(std::toupper(static_cast<unsigned char>(c))); }

std::string toUpperAscii(std::string s) {
    for (char& c : s) {
        c = upperAscii(c);
    }
    return s;
}

// Splits at a character and keeps empty fields.
std::vector<std::string> splitChar(const std::string& s, char sep) {
    std::vector<std::string> out;
    std::size_t start = 0;
    while (true) {
        const std::size_t pos = s.find(sep, start);
        if (pos == std::string::npos) {
            out.push_back(s.substr(start));
            break;
        }
        out.push_back(s.substr(start, pos - start));
        start = pos + 1;
    }
    return out;
}

// Splits at a pattern and keeps empty fields.
std::vector<std::string> splitRegex(const std::string& s, const std::regex& re) {
    std::vector<std::string> out;
    std::sregex_token_iterator it(s.begin(), s.end(), re, -1);
    const std::sregex_token_iterator end;
    for (; it != end; ++it) {
        out.push_back(*it);
    }
    return out;
}

// The `°` byte pair confuses a byte-oriented regex char class.
std::string foldDegreeToSpace(std::string s) {
    replaceAll(s, kDegree, " ");
    return s;
}

// ── Decimal degrees ─────────────────────────────────────────────────────────

struct Component {
    double val = 0.0;
    char hemi = '\0';  // '\0' means no hemisphere letter was present
};

std::optional<Component> ddComponent(const std::string& tokRaw) {
    // The degree sign is optional.
    const std::string tok = foldDegreeToSpace(trimAscii(tokRaw));
    static const std::regex re(R"(^(?:([NSEW])\s*)?([+-]?\d+(?:\.\d+)?)\s*([NSEW])?$)",
                               std::regex::ECMAScript | std::regex::icase);
    std::smatch m;
    if (!std::regex_match(tok, m, re)) {
        return std::nullopt;
    }
    if (m[1].matched && m[3].matched) {
        return std::nullopt;  // a letter at both ends is not a coordinate
    }
    double val = jsNumber(m[2].str());
    if (!std::isfinite(val)) {
        return std::nullopt;
    }
    std::string hemiStr = m[1].matched ? m[1].str() : (m[3].matched ? m[3].str() : "");
    const char hemi = hemiStr.empty() ? '\0' : upperAscii(hemiStr[0]);
    // The letter is the stated intent.
    if (hemi == 'S' || hemi == 'W') {
        return Component{-std::fabs(val), hemi};
    }
    if (hemi == 'N' || hemi == 'E') {
        return Component{std::fabs(val), hemi};
    }
    return Component{val, '\0'};
}

std::optional<ParsedCoord> parseLooseDD(const std::string& s) {
    // Glue a hemisphere letter to the number it belongs to.
    std::string glued = s;
    static const std::regex glue1(R"(\b([NSEW])\s+(?=[-+.\d]))",
                                  std::regex::ECMAScript | std::regex::icase);
    static const std::regex glue2(R"((\d)\s+([NSEW])\b)",
                                  std::regex::ECMAScript | std::regex::icase);
    glued = std::regex_replace(glued, glue1, "$1");
    glued = std::regex_replace(glued, glue2, "$1$2");

    std::vector<std::string> parts;
    if (glued.find(',') != std::string::npos) {
        parts = splitChar(glued, ',');
    } else {
        static const std::regex ws(R"(\s+)");
        parts = splitRegex(glued, ws);
    }
    if (parts.size() != 2) {
        return std::nullopt;
    }
    const auto a = ddComponent(parts[0]);
    const auto b = ddComponent(parts[1]);
    if (!a || !b) {
        return std::nullopt;
    }

    double lat = a->val;
    double lon = b->val;
    bool swapped = false;
    if (a->hemi == 'E' || a->hemi == 'W' || b->hemi == 'N' || b->hemi == 'S') {
        // The letters mark latitude and longitude.
        lat = b->val;
        lon = a->val;
    } else if (std::fabs(lat) > 90 && std::fabs(lat) <= 180 && std::fabs(lon) <= 90) {
        // A first value outside the latitude range means longitude comes first.
        lat = b->val;
        lon = a->val;
        swapped = true;
    }

    if (std::fabs(lat) > 90 || std::fabs(lon) > 180) {
        return std::nullopt;
    }
    return ParsedCoord{lat, lon, CoordKind::Decimal, swapped};
}

// ── MGRS / UTM ──────────────────────────────────────────────────────────────

const std::array<std::string, 3> kMgrsCols = {"ABCDEFGH", "JKLMNPQR", "STUVWXYZ"};
const std::string kMgrsRows = "ABCDEFGHJKLMNPQRSTUV";

// The lowest northing of each latitude band.
std::int64_t mgrsBandMinN(char band) {
    switch (band) {
        case 'C': return 1100000;
        case 'D': return 2000000;
        case 'E': return 2800000;
        case 'F': return 3700000;
        case 'G': return 4600000;
        case 'H': return 5500000;
        case 'J': return 6400000;
        case 'K': return 7300000;
        case 'L': return 8200000;
        case 'M': return 9100000;
        case 'N': return 0;
        case 'P': return 800000;
        case 'Q': return 1500000;
        case 'R': return 2400000;
        case 'S': return 3500000;
        case 'T': return 4400000;
        case 'U': return 5300000;
        case 'V': return 6200000;
        case 'W': return 7000000;
        case 'X': return 7900000;
        default: return 0;
    }
}

std::optional<ParsedCoord> parseMgrs(const std::string& q) {
    std::string s = toUpperAscii(trimAscii(q));
    static const std::regex ws(R"(\s+)");
    s = std::regex_replace(s, ws, "");
    static const std::regex re(R"(^(\d{1,2})([C-HJ-NP-X])([A-HJ-NP-Z])([A-HJ-NP-V])(\d*)$)");
    std::smatch m;
    if (!std::regex_match(s, m, re)) {
        return std::nullopt;
    }
    const int zone = std::stoi(m[1].str());
    if (zone < 1 || zone > 60) {
        return std::nullopt;
    }
    const char band = m[2].str()[0];
    const char colL = m[3].str()[0];
    const char rowL = m[4].str()[0];
    const std::string digits = m[5].matched ? m[5].str() : "";
    if (digits.size() % 2 != 0 || digits.size() > 10) {
        return std::nullopt;
    }
    const std::size_t half = digits.size() / 2;
    const double scale = half ? std::pow(10.0, 5.0 - static_cast<double>(half)) : 100000.0;
    const double eDigits = half ? jsNumber(digits.substr(0, half)) * scale : 0.0;
    const double nDigits = half ? jsNumber(digits.substr(half)) * scale : 0.0;
    const std::size_t colIdx = kMgrsCols[static_cast<std::size_t>((zone - 1) % 3)].find(colL);
    if (colIdx == std::string::npos) {
        return std::nullopt;
    }
    const double easting = (static_cast<double>(colIdx) + 1) * 100000 + eDigits;
    const std::size_t rowFound = kMgrsRows.find(rowL);
    if (rowFound == std::string::npos) {
        return std::nullopt;
    }
    std::int64_t rowIdx = static_cast<std::int64_t>(rowFound);
    if (zone % 2 == 0) {
        rowIdx = (rowIdx - 5 + 20) % 20;
    }
    double northing = static_cast<double>(rowIdx) * 100000 + nDigits;
    const std::int64_t minN = mgrsBandMinN(band);
    while (northing < static_cast<double>(minN)) {
        northing += 2000000;  // recover the 2,000,000 m cycle
    }
    const LatLon ll = toLatLon(zone, band >= 'N', easting, northing);
    if (!std::isfinite(ll.lat) || !std::isfinite(ll.lon) || std::fabs(ll.lat) > 90 ||
        std::fabs(ll.lon) > 180) {
        return std::nullopt;
    }
    return ParsedCoord{ll.lat, ll.lon, CoordKind::Mgrs, false};
}

std::optional<ParsedCoord> parseUtm(const std::string& q) {
    static const std::regex re(
        R"(^\s*(\d{1,2})\s*([C-HJ-NP-X])?\s+(\d{3,7})\s*m?E?\s+(\d{3,8})\s*m?N?\s*$)",
        std::regex::ECMAScript | std::regex::icase);
    std::smatch m;
    if (!std::regex_match(q, m, re)) {
        return std::nullopt;
    }
    const int zone = std::stoi(m[1].str());
    if (zone < 1 || zone > 60) {
        return std::nullopt;
    }
    const std::string band = m[2].matched ? toUpperAscii(m[2].str()) : "";
    const double easting = jsNumber(m[3].str());
    const double northing = jsNumber(m[4].str());
    const bool isNorth = band.empty() ? true : band[0] >= 'N';
    const LatLon ll = toLatLon(zone, isNorth, easting, northing);
    if (!std::isfinite(ll.lat) || !std::isfinite(ll.lon) || std::fabs(ll.lat) > 90 ||
        std::fabs(ll.lon) > 180) {
        return std::nullopt;
    }
    return ParsedCoord{ll.lat, ll.lon, CoordKind::Utm, false};
}

// ── DMS ─────────────────────────────────────────────────────────────────────

std::optional<Component> parseDmsComponent(const std::string& strRaw) {
    // Fold `°` to a space.
    const std::string str = foldDegreeToSpace(strRaw);
    static const std::regex re(
        R"((-?\d+(?:\.\d+)?)[\s:]+(?:(\d+(?:\.\d+)?)['\s:]*)?(?:(\d+(?:\.\d+)?)["\s]*)?\s*([NSEW])?)",
        std::regex::ECMAScript | std::regex::icase);
    std::smatch m;
    if (!std::regex_search(str, m, re)) {
        return std::nullopt;
    }
    const double deg = jsNumber(m[1].str());
    if (!std::isfinite(deg)) {
        return std::nullopt;
    }
    const double min = m[2].matched ? jsNumber(m[2].str()) : 0.0;
    const double sec = m[3].matched ? jsNumber(m[3].str()) : 0.0;
    double val = std::fabs(deg) + min / 60.0 + sec / 3600.0;
    if (deg < 0) {
        val = -val;
    }
    std::string hemiStr = m[4].matched ? m[4].str() : "";
    const char hemi = hemiStr.empty() ? '\0' : upperAscii(hemiStr[0]);
    if (hemi == 'S' || hemi == 'W') {
        val = -std::fabs(val);
    }
    if (hemi == 'N' || hemi == 'E') {
        val = std::fabs(val);
    }
    return Component{val, hemi};
}

bool isIntegerValue(double v) { return v == std::floor(v); }

// Checks the original text for degree marks.
bool hasDegreeOrQuote(const std::string& q) {
    return q.find(kDegree) != std::string::npos || q.find('\'') != std::string::npos ||
           q.find('"') != std::string::npos;
}

std::optional<ParsedCoord> parseDms(const std::string& q) {
    const std::string qs = foldDegreeToSpace(q);

    static const std::regex commaRe(R"(\s*,\s*)");
    std::vector<std::string> parts = splitRegex(qs, commaRe);
    if (parts.size() != 2) {
        static const std::regex hemiSplit(R"(^(.*?[NSns])\s+(.*[EWew].*)$)");
        std::smatch m;
        if (std::regex_match(qs, m, hemiSplit)) {
            parts = {m[1].str(), m[2].str()};
        } else {
            // Two whitespace-separated DMS blobs without hemisphere letters.
            static const std::regex halvesRe(
                R"(^([-\d][\d'":.\s]*?[NSns]?)\s+([-\d][\d'":.\s]*[EWew]?)$)");
            std::smatch h;
            const std::string trimmed = trimAscii(qs);
            if (std::regex_match(trimmed, h, halvesRe)) {
                parts = {h[1].str(), h[2].str()};
            }
        }
    }
    if (parts.size() != 2) {
        return std::nullopt;
    }
    const auto a = parseDmsComponent(parts[0]);
    const auto b = parseDmsComponent(parts[1]);
    if (!a || !b) {
        return std::nullopt;
    }
    double lat = 0.0;
    double lon = 0.0;
    if (a->hemi == 'E' || a->hemi == 'W' || b->hemi == 'N' || b->hemi == 'S') {
        lat = b->val;
        lon = a->val;
    } else {
        lat = a->val;
        lon = b->val;
    }
    if (std::fabs(lat) > 90 || std::fabs(lon) > 180) {
        return std::nullopt;
    }
    // Avoid eating plain ints.
    if (isIntegerValue(a->val) && isIntegerValue(b->val) && !hasDegreeOrQuote(q)) {
        return std::nullopt;
    }
    return ParsedCoord{lat, lon, CoordKind::Dms, false};
}

}  // namespace

const char* kindName(CoordKind kind) {
    switch (kind) {
        case CoordKind::Decimal: return "DECIMAL";
        case CoordKind::Mgrs: return "MGRS";
        case CoordKind::Utm: return "UTM";
        case CoordKind::Dms: return "DMS";
    }
    return "DECIMAL";
}

std::string normalizeCoordText(const std::string& q) {
    if (q.size() > kMaxCoordinateInputBytes) {
        return q;  // Long input is not safe for std::regex.
    }
    std::string s = q;

    // Characters that mean the right thing but are the wrong codepoint.
    for (const char* dash : {"\xE2\x88\x92", "\xE2\x80\x92", "\xE2\x80\x93", "\xE2\x80\x94",
                             "\xE2\x80\x95"}) {
        replaceAll(s, dash, "-");
    }
    for (const char* prime : {"\xE2\x80\xB2", "\xE2\x80\x99", "\xCA\xBC", "\xC2\xB4"}) {
        replaceAll(s, prime, "'");
    }
    for (const char* dbl : {"\xE2\x80\xB3", "\xE2\x80\x9D", "\xE3\x80\x83"}) {
        replaceAll(s, dbl, "\"");
    }
    for (const char* deg : {"\xC2\xBA", "\xCB\x9A"}) {
        replaceAll(s, deg, kDegree);
    }

    s = trimAscii(s);

    // One layer of wrapping brackets, as arrives from code or a spreadsheet.
    static const std::regex wrapRe(R"(^\((.*)\)$|^\[(.*)\]$|^\{(.*)\}$)");
    std::smatch wm;
    if (std::regex_match(s, wm, wrapRe)) {
        const std::string inner = wm[1].matched ? wm[1].str() : (wm[2].matched ? wm[2].str() : wm[3].str());
        s = trimAscii(inner);
    }

    // `lat 39.7, lon -105.5`.
    static const std::regex labelRe(
        R"(\b(?:lat|latitude|lon|lng|long|longitude)\b\s*[:=]?\s*(?=[-+.\d]))",
        std::regex::ECMAScript | std::regex::icase);
    s = std::regex_replace(s, labelRe, "");

    // Separators that mean "comma".
    static const std::regex sepRe(R"([;|/\\])");
    s = std::regex_replace(s, sepRe, ",");

    // Trailing sentence punctuation, and any leading separator left behind.
    static const std::regex tailRe(R"([\s,;.]+$)");
    s = std::regex_replace(s, tailRe, "");
    static const std::regex headRe(R"(^[\s,;]+)");
    s = std::regex_replace(s, headRe, "");

    static const std::regex wsRe(R"(\s+)");
    s = std::regex_replace(s, wsRe, " ");
    static const std::regex commaSpaceRe(R"(\s*,\s*)");
    s = std::regex_replace(s, commaSpaceRe, ", ");
    return trimAscii(s);
}

std::optional<ParsedCoord> parseCoordinate(const std::string& q) {
    if (q.size() > kMaxCoordinateInputBytes) {
        return std::nullopt;
    }
    try {
        const std::string s = normalizeCoordText(q);
        if (s.empty()) {
            return std::nullopt;
        }
        if (auto dd = parseLooseDD(s)) {
            return dd;
        }
        if (auto mgrs = parseMgrs(s)) {
            return mgrs;
        }
        if (auto utm = parseUtm(s)) {
            return utm;
        }
        if (auto dms = parseDms(s)) {
            return dms;
        }
        return std::nullopt;
    } catch (const std::regex_error&) {
        // Unusual input can exceed the regex limit.
        return std::nullopt;
    }
}

}  // namespace sa::geo
