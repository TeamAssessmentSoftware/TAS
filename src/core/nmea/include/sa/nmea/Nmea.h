// Decodes NMEA 0183.

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace sa::nmea {

// Longest legal NMEA 0183 sentence, including `$` and CRLF.
inline constexpr std::size_t kMaxSentenceLen = 82;

// How much unterminated data the stream decoder holds before dropping it.
inline constexpr std::size_t kMaxBufferBytes = kMaxSentenceLen * 10;

// Knots to meters per second.
inline constexpr double kKnotsToMps = 1852.0 / 3600.0;

// GGA fix-quality codes.
enum class FixQuality {
    Invalid,     // 0
    Gps,         // 1
    Dgps,        // 2
    Pps,         // 3
    RtkFixed,    // 4
    RtkFloat,    // 5
    Estimated,   // Dead reckoning
    Manual,      // 7
    Simulation,  // 8
};

// The value's name.
const char* qualityName(FixQuality q);

// Whether the quality describes a position actually derived from satellites.
bool isTrustedQuality(FixQuality q);

enum class FixMode { None, TwoD, ThreeD };

// The value's name.
const char* fixModeName(FixMode m);

// -- checksum and sentence structure -----------------------------------------

// XOR of every byte between the `$`/`!` start delimiter and the `*`.
int checksumOf(std::string_view body);

struct Split {
    std::string body;
    bool checksumPresent = false;
    bool checksumOk = false;
};

// Split a raw line into body and checksum verdict, or empty if it is not a sentence.
std::optional<Split> splitSentence(std::string_view line);

struct Parsed {
    std::string talker;  // empty for a proprietary sentence
    std::string type;
    std::vector<std::string> fields;
    bool proprietary = false;
};

// Splits one line into talker, type and fields.
std::optional<Parsed> parseSentence(std::string_view line, bool requireChecksum = true);

// -- field decoding ------------------------------------------------------------

enum class CoordKind { Lat, Lon };

// Converts degrees and minutes to signed degrees.
std::optional<double> parseCoordinate(std::string_view value, std::string_view hemisphere, CoordKind kind);

// A numeric field, or empty.
std::optional<double> num(std::string_view value);

// Reads a time of day as seconds.
std::optional<double> parseTimeOfDay(std::string_view value);

struct Date {
    int year = 0;
    int month = 0;  // 1-12
    int day = 0;
    friend bool operator==(const Date&, const Date&) = default;
};

// Reads a date.
std::optional<Date> parseDate(std::string_view value);

// An NMEA date and time of day as epoch milliseconds, or empty if either half is missing.
std::optional<std::int64_t> toEpochMs(const std::optional<Date>& date, std::optional<double> secondsOfDay);

// -- sentence types --------------------------------------------------------------

// Position, quality, satellites and altitude.
struct Gga {
    std::optional<double> timeOfDay;
    std::optional<double> latitude;
    std::optional<double> longitude;
    FixQuality quality = FixQuality::Invalid;
    std::optional<double> satellitesUsed;
    std::optional<double> hdop;
    std::optional<double> mslAltitude;
    std::optional<double> geoidSeparation;
    std::optional<double> altitude;
    std::optional<double> dgpsAgeSeconds;
};

// Position, speed, course and date.
struct Rmc {
    std::optional<double> timeOfDay;
    bool valid = false;
    std::optional<double> latitude;
    std::optional<double> longitude;
    std::optional<double> speedKnots;
    std::optional<double> speed;  // m/s
    std::optional<double> course;
    std::optional<Date> date;
    std::optional<double> magneticVariation;
};

// Fix mode, satellites used and precision.
struct Gsa {
    bool autoMode = false;
    FixMode fixMode = FixMode::None;
    std::vector<double> satellitePrns;
    std::optional<double> pdop;
    std::optional<double> hdop;
    std::optional<double> vdop;
};

struct SatelliteInView {
    double prn = 0.0;
    std::optional<double> elevation;
    std::optional<double> azimuth;
    std::optional<double> snr;  // empty when the satellite is in view but not tracked
};

// Satellites in view.
struct Gsv {
    std::optional<double> totalSentences;
    std::optional<double> sentenceNumber;
    std::optional<double> satellitesInView;
    std::vector<SatelliteInView> satellites;
};

// Course and ground speed.
struct Vtg {
    std::optional<double> courseTrue;
    std::optional<double> courseMagnetic;
    std::optional<double> speedKnots;
    std::optional<double> speed;  // m/s, from the km/h field
};

struct Record {
    std::string talker;
    std::variant<Gga, Rmc, Gsa, Gsv, Vtg> sentence;

    // "GGA", "RMC", "GSA", "GSV" or "VTG".
    const char* type() const;
};

Gga parseGga(const std::vector<std::string>& fields);
Rmc parseRmc(const std::vector<std::string>& fields);
Gsa parseGsa(const std::vector<std::string>& fields);
Gsv parseGsv(const std::vector<std::string>& fields);
Vtg parseVtg(const std::vector<std::string>& fields);

// Decodes one line, or returns empty.
std::optional<Record> decodeLine(std::string_view line, bool requireChecksum = true);

// Estimates accuracy in meters from HDOP.
std::optional<double> estimateAccuracyMeters(std::optional<double> hdop, double uereMeters = 5.0);

}  // namespace sa::nmea
