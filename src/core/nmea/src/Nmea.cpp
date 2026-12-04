#include "sa/nmea/Nmea.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "sa/js/Number.h"

namespace sa::nmea {

namespace {

bool isSpace(char c) {
    return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r';
}

bool isDigit(char c) { return c >= '0' && c <= '9'; }

char upper(char c) { return (c >= 'a' && c <= 'z') ? static_cast<char>(c - 'a' + 'A') : c; }

// Trims ASCII whitespace.
std::string_view trim(std::string_view s) {
    while (!s.empty() && isSpace(s.front())) {
        s.remove_prefix(1);
    }
    while (!s.empty() && isSpace(s.back())) {
        s.remove_suffix(1);
    }
    return s;
}

// A field, or empty when missing.
std::string_view at(const std::vector<std::string>& fields, std::size_t i) {
    return i < fields.size() ? std::string_view(fields[i]) : std::string_view();
}

// True for an A field.
bool isLetterA(std::string_view field) { return field.size() == 1 && upper(field[0]) == 'A'; }

// Digits with an optional decimal part.
bool matchesDigitsThenFraction(std::string_view s, std::size_t exactIntDigits) {
    std::size_t i = 0;
    while (i < s.size() && isDigit(s[i])) {
        ++i;
    }
    if (exactIntDigits == 0 ? i == 0 : i != exactIntDigits) {
        return false;
    }
    if (i == s.size()) {
        return true;
    }
    if (s[i] != '.') {
        return false;
    }
    for (++i; i < s.size(); ++i) {
        if (!isDigit(s[i])) {
            return false;
        }
    }
    return true;
}

bool allDigits(std::string_view s) {
    for (const char c : s) {
        if (!isDigit(c)) {
            return false;
        }
    }
    return true;
}

double jsNumber(std::string_view s) { return sa::js::numberFromString(s); }

// Reads a field as a lookup key.
std::optional<int> exactCode(std::string_view field) {
    const double n = jsNumber(field);
    if (!std::isfinite(n) || n != std::floor(n) || n < 0.0 || n > 1000.0) {
        return std::nullopt;
    }
    return static_cast<int>(n);
}

bool isLeapYear(int year) { return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0; }

int daysInMonth(int year, int month) {
    static constexpr int kDays[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return month == 2 && isLeapYear(year) ? 29 : kDays[month - 1];
}

// Days since the start of 1970.
std::int64_t daysFromCivil(std::int64_t y, int m, int d) {
    y -= m <= 2 ? 1 : 0;
    const std::int64_t era = (y >= 0 ? y : y - 399) / 400;
    const std::int64_t yoe = y - era * 400;
    const std::int64_t mp = m > 2 ? m - 3 : m + 9;
    const std::int64_t doy = (153 * mp + 2) / 5 + d - 1;
    const std::int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + doe - 719468;
}

std::vector<std::string> splitOnComma(std::string_view body) {
    // Keeps empty fields.
    std::vector<std::string> out;
    std::size_t start = 0;
    while (true) {
        const std::size_t comma = body.find(',', start);
        if (comma == std::string_view::npos) {
            out.emplace_back(body.substr(start));
            return out;
        }
        out.emplace_back(body.substr(start, comma - start));
        start = comma + 1;
    }
}

}  // namespace

const char* qualityName(FixQuality q) {
    switch (q) {
        case FixQuality::Invalid: return "invalid";
        case FixQuality::Gps: return "gps";
        case FixQuality::Dgps: return "dgps";
        case FixQuality::Pps: return "pps";
        case FixQuality::RtkFixed: return "rtk-fixed";
        case FixQuality::RtkFloat: return "rtk-float";
        case FixQuality::Estimated: return "estimated";
        case FixQuality::Manual: return "manual";
        case FixQuality::Simulation: return "simulation";
    }
    return "invalid";
}

bool isTrustedQuality(FixQuality q) {
    return q == FixQuality::Gps || q == FixQuality::Dgps || q == FixQuality::Pps ||
           q == FixQuality::RtkFixed || q == FixQuality::RtkFloat;
}

const char* fixModeName(FixMode m) {
    switch (m) {
        case FixMode::None: return "none";
        case FixMode::TwoD: return "2d";
        case FixMode::ThreeD: return "3d";
    }
    return "none";
}

int checksumOf(std::string_view body) {
    int sum = 0;
    for (const char c : body) {
        sum ^= static_cast<unsigned char>(c);
    }
    return sum;
}

std::optional<Split> splitSentence(std::string_view line) {
    const std::string_view trimmed = trim(line);
    if (trimmed.size() < 2) {
        return std::nullopt;
    }
    if (trimmed[0] != '$' && trimmed[0] != '!') {
        return std::nullopt;
    }

    const std::size_t star = trimmed.rfind('*');
    if (star == std::string_view::npos) {
        return Split{std::string(trimmed.substr(1)), false, false};
    }
    Split out{std::string(trimmed.substr(1, star - 1)), true, false};
    const std::string_view given = trim(trimmed.substr(star + 1));
    const auto hex = [](char c) {
        const char u = upper(c);
        return isDigit(c) ? c - '0' : (u >= 'A' && u <= 'F' ? u - 'A' + 10 : -1);
    };
    if (given.size() != 2 || hex(given[0]) < 0 || hex(given[1]) < 0) {
        return out;  // present but unreadable
    }
    out.checksumOk = checksumOf(out.body) == hex(given[0]) * 16 + hex(given[1]);
    return out;
}

std::optional<Parsed> parseSentence(std::string_view line, bool requireChecksum) {
    const auto split = splitSentence(line);
    if (!split) {
        return std::nullopt;
    }
    if (split->checksumPresent && !split->checksumOk) {
        return std::nullopt;
    }
    if (requireChecksum && !split->checksumOk) {
        return std::nullopt;
    }

    std::vector<std::string> fields = splitOnComma(split->body);
    const std::string tag = fields.front();
    // Standard tags are a 2-letter talker and a 3-letter type.
    if (!tag.empty() && tag[0] == 'P') {
        return Parsed{"", tag, std::move(fields), true};
    }
    if (tag.size() < 5) {
        return std::nullopt;
    }
    return Parsed{tag.substr(0, 2), tag.substr(2), std::move(fields), false};
}

std::optional<double> parseCoordinate(std::string_view value, std::string_view hemisphere, CoordKind kind) {
    if (value.empty() || !matchesDigitsThenFraction(value, 0)) {
        return std::nullopt;
    }

    const std::size_t dot = value.find('.');
    const std::string_view intPart = dot == std::string_view::npos ? value : value.substr(0, dot);
    if (intPart.size() < 3) {
        return std::nullopt;  // no room for dd + mm
    }

    const std::string_view degStr = intPart.substr(0, intPart.size() - 2);
    std::string minStr(intPart.substr(intPart.size() - 2));
    if (dot != std::string_view::npos) {
        minStr += value.substr(dot);
    }
    const double deg = jsNumber(degStr);
    const double min = jsNumber(minStr);
    if (!std::isfinite(deg) || !std::isfinite(min)) {
        return std::nullopt;
    }
    if (min >= 60) {
        return std::nullopt;  // a whole degree of silent error
    }

    double out = deg + min / 60;
    const char h = hemisphere.size() == 1 ? upper(hemisphere[0]) : '\0';
    if (kind == CoordKind::Lat) {
        if (h != 'N' && h != 'S') {
            return std::nullopt;
        }
        if (h == 'S') {
            out = -out;
        }
        if (out < -90 || out > 90) {
            return std::nullopt;
        }
    } else {
        if (h != 'E' && h != 'W') {
            return std::nullopt;
        }
        if (h == 'W') {
            out = -out;
        }
        if (out < -180 || out > 180) {
            return std::nullopt;
        }
    }
    return out;
}

std::optional<double> num(std::string_view value) {
    if (trim(value).empty()) {
        return std::nullopt;  // An empty field is not zero.
    }
    const double n = jsNumber(value);
    return std::isfinite(n) ? std::optional<double>(n) : std::nullopt;
}

std::optional<double> parseTimeOfDay(std::string_view value) {
    if (!matchesDigitsThenFraction(value, 6)) {
        return std::nullopt;
    }
    const double h = jsNumber(value.substr(0, 2));
    const double m = jsNumber(value.substr(2, 2));
    const double s = jsNumber(value.substr(4));
    if (h > 23 || m > 59 || s >= 61) {
        return std::nullopt;  // 60 allows a leap second
    }
    return h * 3600 + m * 60 + s;
}

std::optional<Date> parseDate(std::string_view value) {
    if (value.size() != 6 || !allDigits(value)) {
        return std::nullopt;
    }
    const int day = (value[0] - '0') * 10 + (value[1] - '0');
    const int month = (value[2] - '0') * 10 + (value[3] - '0');
    const int yy = (value[4] - '0') * 10 + (value[5] - '0');
    if (month < 1 || month > 12) {
        return std::nullopt;
    }
    const int year = yy >= 80 ? 1900 + yy : 2000 + yy;
    if (day < 1 || day > daysInMonth(year, month)) {
        return std::nullopt;
    }
    return Date{year, month, day};
}

std::optional<std::int64_t> toEpochMs(const std::optional<Date>& date, std::optional<double> secondsOfDay) {
    if (!date || !secondsOfDay || !std::isfinite(*secondsOfDay)) {
        return std::nullopt;
    }
    const std::int64_t base = daysFromCivil(date->year, date->month, date->day) * 86'400'000;
    return base + static_cast<std::int64_t>(sa::js::mathRound(*secondsOfDay * 1000));
}

Gga parseGga(const std::vector<std::string>& f) {
    Gga g;
    g.timeOfDay = parseTimeOfDay(at(f, 1));
    g.latitude = parseCoordinate(at(f, 2), at(f, 3), CoordKind::Lat);
    g.longitude = parseCoordinate(at(f, 4), at(f, 5), CoordKind::Lon);
    const auto code = exactCode(at(f, 6));
    g.quality = code && *code <= 8 ? static_cast<FixQuality>(*code) : FixQuality::Invalid;
    g.satellitesUsed = num(at(f, 7));
    g.hdop = num(at(f, 8));
    g.mslAltitude = num(at(f, 9));
    g.geoidSeparation = num(at(f, 11));
    if (g.mslAltitude && g.geoidSeparation) {
        g.altitude = *g.mslAltitude + *g.geoidSeparation;
    }
    g.dgpsAgeSeconds = num(at(f, 13));
    return g;
}

Rmc parseRmc(const std::vector<std::string>& f) {
    Rmc r;
    r.timeOfDay = parseTimeOfDay(at(f, 1));
    r.valid = isLetterA(at(f, 2));
    r.latitude = parseCoordinate(at(f, 3), at(f, 4), CoordKind::Lat);
    r.longitude = parseCoordinate(at(f, 5), at(f, 6), CoordKind::Lon);
    r.speedKnots = num(at(f, 7));
    if (r.speedKnots) {
        r.speed = *r.speedKnots * kKnotsToMps;
    }
    r.course = num(at(f, 8));
    r.date = parseDate(at(f, 9));
    r.magneticVariation = num(at(f, 10));
    return r;
}

Gsa parseGsa(const std::vector<std::string>& f) {
    Gsa g;
    g.autoMode = isLetterA(at(f, 1));
    const auto mode = exactCode(at(f, 2));
    g.fixMode = mode == 3 ? FixMode::ThreeD : (mode == 2 ? FixMode::TwoD : FixMode::None);
    for (std::size_t i = 3; i < 15 && i < f.size(); ++i) {
        if (const auto prn = num(f[i])) {
            g.satellitePrns.push_back(*prn);
        }
    }
    g.pdop = num(at(f, 15));
    g.hdop = num(at(f, 16));
    g.vdop = num(at(f, 17));
    return g;
}

Gsv parseGsv(const std::vector<std::string>& f) {
    Gsv g;
    for (std::size_t i = 4; i + 3 < f.size(); i += 4) {
        const auto prn = num(f[i]);
        if (!prn) {
            continue;
        }
        g.satellites.push_back(SatelliteInView{*prn, num(f[i + 1]), num(f[i + 2]), num(f[i + 3])});
    }
    g.totalSentences = num(at(f, 1));
    g.sentenceNumber = num(at(f, 2));
    g.satellitesInView = num(at(f, 3));
    return g;
}

Vtg parseVtg(const std::vector<std::string>& f) {
    Vtg v;
    v.courseTrue = num(at(f, 1));
    v.courseMagnetic = num(at(f, 3));
    v.speedKnots = num(at(f, 5));
    if (const auto kph = num(at(f, 7))) {
        v.speed = *kph / 3.6;
    }
    return v;
}

const char* Record::type() const {
    switch (sentence.index()) {
        case 0: return "GGA";
        case 1: return "RMC";
        case 2: return "GSA";
        case 3: return "GSV";
        default: return "VTG";
    }
}

std::optional<Record> decodeLine(std::string_view line, bool requireChecksum) {
    const auto p = parseSentence(line, requireChecksum);
    if (!p || p->proprietary) {
        return std::nullopt;
    }
    if (p->type == "GGA") {
        return Record{p->talker, parseGga(p->fields)};
    }
    if (p->type == "RMC") {
        return Record{p->talker, parseRmc(p->fields)};
    }
    if (p->type == "GSA") {
        return Record{p->talker, parseGsa(p->fields)};
    }
    if (p->type == "GSV") {
        return Record{p->talker, parseGsv(p->fields)};
    }
    if (p->type == "VTG") {
        return Record{p->talker, parseVtg(p->fields)};
    }
    return std::nullopt;
}

std::optional<double> estimateAccuracyMeters(std::optional<double> hdop, double uereMeters) {
    if (!hdop || !std::isfinite(*hdop) || *hdop <= 0) {
        return std::nullopt;
    }
    if (*hdop > 50) {
        return std::nullopt;
    }
    return *hdop * uereMeters;
}

}  // namespace sa::nmea
