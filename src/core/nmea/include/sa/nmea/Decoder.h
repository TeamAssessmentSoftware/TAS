// The stateful NMEA stream decoder.

#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "sa/nmea/Nmea.h"

namespace sa::nmea {

// Where a position's timestamp came from.
enum class TimestampSource {
    Gnss,      // the receiver supplied a date and a time
    Received,  // The time the sentence arrived.
};

// The value's name.
const char* timestampSourceName(TimestampSource s);

// Everything the decoder knows right now, merged across sentence types.
struct DecoderState {
    std::optional<double> latitude;
    std::optional<double> longitude;
    std::optional<double> altitude;  // ellipsoidal
    std::optional<double> mslAltitude;
    std::optional<double> speed;
    std::optional<double> course;
    FixQuality quality = FixQuality::Invalid;
    FixMode fixMode = FixMode::None;
    std::optional<double> hdop;
    std::optional<double> pdop;
    std::optional<double> vdop;
    std::optional<double> satellitesUsed;
    std::optional<double> satellitesInView;
    std::optional<double> timeOfDay;
    // Each sentence type's latest verdict on a fix.
    std::optional<bool> ggaTrusted;
    std::optional<bool> rmcValid;
    std::optional<std::string> talker;
    std::optional<Date> date;
};

// A position from an external receiver.
struct Position {
    double latitude = 0.0;
    double longitude = 0.0;
    // Always empty because NMEA has no accuracy.
    std::optional<double> accuracy;
    std::optional<double> altitude;  // Height above the ellipsoid.
    std::optional<double> heading;
    std::optional<double> speed;
    std::int64_t timestampMs = 0;
    TimestampSource timestampSource = TimestampSource::Received;

    // NMEA context, for a diagnostics view.
    FixQuality quality = FixQuality::Invalid;
    FixMode fixMode = FixMode::None;
    std::optional<double> hdop;
    std::optional<double> pdop;
    std::optional<double> vdop;
    std::optional<double> satellitesUsed;
    std::optional<double> satellitesInView;
    std::optional<std::string> talker;
    std::optional<double> mslAltitude;  // what a person reading a map expects
};

class Decoder {
public:
    using Clock = std::function<std::int64_t()>;

    // The system clock in epoch milliseconds.
    static std::int64_t systemNowMs();

    explicit Decoder(bool requireChecksum = true, Clock now = &Decoder::systemNowMs);

    // Feed bytes from the stream.
    std::vector<Record> push(std::string_view bytes);

    // The merged state as a position, or empty when nothing trustworthy is known.
    std::optional<Position> position() const;

    const DecoderState& state() const { return state_; }
    std::uint64_t droppedBytes() const { return dropped_; }
    std::size_t pendingBytes() const { return buffer_.size(); }

    // Forgets everything including the date.
    void reset();

private:
    void apply(const Record& rec);

    bool requireChecksum_;
    Clock now_;
    std::string buffer_;
    std::uint64_t dropped_ = 0;
    DecoderState state_;
};

}  // namespace sa::nmea
