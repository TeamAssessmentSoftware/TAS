// Checks that untrusted positions are refused.

#include <catch2/catch_test_macros.hpp>
#include <catch2/matchers/catch_matchers_floating_point.hpp>

#include <cstdint>
#include <initializer_list>
#include <string>

#include "sa/nmea/Decoder.h"
#include "sa/nmea/Nmea.h"

using namespace sa::nmea;
using Catch::Matchers::WithinAbs;

namespace {

const std::string kGga3d = "$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*47";

Decoder decoderWith(std::initializer_list<std::string> lines) {
    Decoder dec(false, [] { return std::int64_t{1'755'606'896'000}; });
    for (const auto& line : lines) {
        dec.push(line + "\r\n");
    }
    return dec;
}

}  // namespace

TEST_CASE("accuracy is never fabricated from HDOP", "[nmea][failclosed]") {
    // Unknown accuracy stays empty.
    const auto fix = decoderWith({kGga3d}).position();
    REQUIRE(fix.has_value());
    CHECK(fix->hdop == 0.9);
    CHECK_FALSE(fix->accuracy.has_value());
}

TEST_CASE("estimateAccuracyMeters is opt-in, and refuses useless geometry", "[nmea][failclosed]") {
    CHECK(estimateAccuracyMeters(1.0) == 5.0);
    CHECK_FALSE(estimateAccuracyMeters(0.0).has_value());
    CHECK_FALSE(estimateAccuracyMeters(50.1).has_value());  // "no useful geometry", not "250 m"
    CHECK_FALSE(estimateAccuracyMeters(std::nullopt).has_value());
}

TEST_CASE("simulation and dead reckoning never become a position", "[nmea][failclosed]") {
    // Simulated positions are refused.
    CHECK_FALSE(decoderWith({"$GPGGA,123519,4807.038,N,01131.000,E,8,08,0.9,545.4,M,46.9,M,,"})
                    .position()
                    .has_value());
    CHECK_FALSE(decoderWith({"$GPGGA,123519,4807.038,N,01131.000,E,6,08,0.9,545.4,M,46.9,M,,"})
                    .position()
                    .has_value());
}

TEST_CASE("simulation beside RMC status A is still no position", "[nmea][failclosed]") {
    // Simulation mode emits both.
    CHECK_FALSE(decoderWith({"$GPGGA,123519,4807.038,N,01131.000,E,8,08,0.9,545.4,M,46.9,M,,",
                             "$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W"})
                    .position()
                    .has_value());
}

TEST_CASE("the first no-fix sentence after losing sky is not a fresh fix", "[nmea][failclosed]") {
    // A void sentence never renews an old position.
    const std::string rmcA = "$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W";
    CHECK_FALSE(decoderWith({rmcA, kGga3d, "$GPRMC,123520,V,4807.038,N,01131.000,E,,,230394,,"})
                    .position()
                    .has_value());
    CHECK_FALSE(decoderWith({rmcA, kGga3d, "$GPGGA,123520,,,,,0,00,,,M,,M,,"}).position().has_value());
}

TEST_CASE("a fractional quality code is no code, not a truncated one", "[nmea][failclosed]") {
    // A decimal quality is not a valid fix.
    CHECK_FALSE(decoderWith({"$GPGGA,123519,4807.038,N,01131.000,E,1.5,08,0.9,545.4,M,46.9,M,,"})
                    .position()
                    .has_value());
    CHECK(decoderWith({"$GPGGA,123519,4807.038,N,01131.000,E,1.0,08,0.9,545.4,M,46.9,M,,"})
              .position()
              .has_value());
}

TEST_CASE("a void RMC yields nothing even with coordinates present", "[nmea][failclosed]") {
    // Many receivers send coordinates without a fix.
    const auto dec = decoderWith({"$GPRMC,123519,V,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W"});
    CHECK(dec.state().latitude.has_value());  // it was parsed
    CHECK_FALSE(dec.position().has_value());  // and deliberately not offered
}

TEST_CASE("exact zero zero is never built", "[nmea][failclosed]") {
    CHECK_FALSE(decoderWith({"$GPGGA,123519,0000.000,N,00000.000,E,1,08,0.9,545.4,M,46.9,M,,"})
                    .position()
                    .has_value());
}

TEST_CASE("altitude is ellipsoidal, and MSL is kept separately", "[nmea][failclosed]") {
    // Altitude keeps its datum.
    const auto fix = decoderWith({kGga3d}).position();
    REQUIRE(fix.has_value());
    REQUIRE(fix->mslAltitude.has_value());
    REQUIRE(fix->altitude.has_value());
    CHECK_THAT(*fix->mslAltitude, WithinAbs(545.4, 1e-9));
    CHECK_THAT(*fix->altitude, WithinAbs(545.4 + 46.9, 1e-9));
}

TEST_CASE("a corrupted checksum is refused even in lenient mode", "[nmea][failclosed]") {
    // Lenient mode accepts sentences with no checksum.
    const std::string corrupt = "$GPGGA,123519,4807.038,N,01131.000,E,1,08,0.9,545.4,M,46.9,M,,*00";
    CHECK_FALSE(parseSentence(corrupt, false).has_value());
    CHECK_FALSE(parseSentence(corrupt, true).has_value());
}

TEST_CASE("the buffer is bounded at the wrong baud rate", "[nmea][failclosed]") {
    // Wrong-baud bytes never contain a newline.
    Decoder dec;
    for (int i = 0; i < 50; ++i) {
        dec.push(std::string(100, '\xC3'));
    }
    CHECK(dec.pendingBytes() <= kMaxBufferBytes);
    CHECK(dec.droppedBytes() > 0);
    CHECK_FALSE(dec.position().has_value());
}

TEST_CASE("a burst larger than the cap loses no sentence", "[nmea][failclosed]") {
    // What a serial port hands over after the app has been busy.
    Decoder dec(true, [] { return std::int64_t{1}; });
    std::string burst;
    for (int i = 0; i < 40; ++i) {
        burst += kGga3d + "\r\n";
    }
    REQUIRE(burst.size() > kMaxBufferBytes);
    CHECK(dec.push(burst).size() == 40);
    CHECK(dec.droppedBytes() == 0);
    CHECK(dec.pendingBytes() == 0);
}

TEST_CASE("garbage then a good sentence resynchronises", "[nmea][failclosed]") {
    Decoder dec(false, [] { return std::int64_t{1}; });
    dec.push(std::string(2000, 'x'));
    dec.push("\r\n" + kGga3d + "\r\n");
    CHECK(dec.position().has_value());
}

TEST_CASE("a read boundary mid-sentence loses nothing", "[nmea][failclosed]") {
    Decoder dec(false, [] { return std::int64_t{1}; });
    for (const char c : kGga3d + "\r\n") {
        dec.push(std::string(1, c));  // one byte at a time, CR and LF split too
    }
    CHECK(dec.position().has_value());
}

TEST_CASE("reset clears everything, including the date", "[nmea][failclosed]") {
    auto dec = decoderWith({kGga3d, "$GPRMC,123519,A,4807.038,N,01131.000,E,022.4,084.4,230394,003.1,W"});
    REQUIRE(dec.position().has_value());
    CHECK(dec.position()->timestampSource == TimestampSource::Gnss);
    dec.reset();
    CHECK_FALSE(dec.position().has_value());
    CHECK_FALSE(dec.state().date.has_value());
    CHECK(dec.droppedBytes() == 0);
}

TEST_CASE("dates the calendar does not have are refused", "[nmea][failclosed]") {
    // Impossible dates are refused.
    CHECK_FALSE(parseDate("310294").has_value());
    CHECK_FALSE(parseDate("290294").has_value());  // 1994 is not a leap year
    CHECK(parseDate("290200") == Date{2000, 2, 29});  // 2000 is
    CHECK(parseDate("010179")->year == 2079);  // the pivot is 80
    CHECK(parseDate("010180")->year == 1980);
}

TEST_CASE("sixty minutes is a malfunction, not a degree", "[nmea][failclosed]") {
    CHECK_FALSE(parseCoordinate("4860.000", "N", CoordKind::Lat).has_value());
}

TEST_CASE("an empty numeric field is unknown, never zero", "[nmea][failclosed]") {
    CHECK_FALSE(num("").has_value());
    CHECK_FALSE(num("  ").has_value());
    CHECK(num("0") == 0.0);
}
