// An external GNSS receiver's feed.

#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

#include "sa/nmea/Decoder.h"

namespace sa::gnss {

// Silence this long after a fix means the receiver has stopped reporting one.
inline constexpr std::int64_t kFixTimeoutMs = 12'000;

// How long after opening before "no fix yet" becomes "connected but no fix".
inline constexpr std::int64_t kFirstFixTimeoutMs = 45'000;

// How often the caller should call `onTick`.
inline constexpr std::int64_t kWatchdogIntervalMs = 2'000;

enum class FeedState { Idle, Connecting, Live, Stale, Error };

// The value's name.
const char* feedStateName(FeedState s);

enum class AlertKind {
    Stale,      // Had a fix, then silence.
    NoFix,      // Connected without a fix.
    Transport,  // The port reported an error.
};

// "EXTERNAL_GNSS_STALE", "EXTERNAL_GNSS_NO_FIX", or empty for a transport error.
std::optional<std::string> alertCode(AlertKind k);

struct Alert {
    AlertKind kind = AlertKind::Transport;
    std::optional<std::int64_t> sinceMs;  // how long the silence was, for the watchdog kinds
    std::string message;
};

class ExternalFeed {
public:
    explicit ExternalFeed(bool requireChecksum = true);

    // The decoder's clock reads this object, so it cannot move or copy.
    ExternalFeed(const ExternalFeed&) = delete;
    ExternalFeed& operator=(const ExternalFeed&) = delete;

    // The transport is being opened.
    void beginConnect(std::int64_t nowMs);

    // The transport opened.
    void opened(std::int64_t nowMs);

    // The transport could not be opened.
    void openFailed(std::string message);

    // Bytes from the receiver.
    std::optional<nmea::Position> onBytes(std::string_view bytes, std::int64_t nowMs);

    // Reports once when the receiver goes silent.
    std::optional<Alert> onTick(std::int64_t nowMs);

    // The transport reported an error.
    Alert onTransportError(std::string message);

    // Closes the feed and drops its state.
    void disconnect();

    // The current fix for a newcomer, without waiting for the next sentence.
    std::optional<nmea::Position> current(std::int64_t nowMs) const;

    bool isActive() const { return opened_; }
    FeedState state() const { return state_; }
    std::optional<std::int64_t> lastFixAt() const { return lastFixAt_; }
    const std::optional<std::string>& lastError() const { return lastError_; }
    const nmea::Decoder* decoder() const { return decoder_ ? &*decoder_ : nullptr; }

private:
    struct Signature {
        std::int64_t timestamp = 0;
        double latitude = 0.0;
        double longitude = 0.0;
        std::optional<double> altitude;
        std::optional<double> speed;
        std::optional<double> heading;
        nmea::FixQuality quality = nmea::FixQuality::Invalid;
        nmea::FixMode fixMode = nmea::FixMode::None;
        std::optional<double> hdop;
        std::optional<double> satellitesUsed;
        friend bool operator==(const Signature&, const Signature&) = default;
    };
    static Signature signatureOf(const nmea::Position& p);

    bool requireChecksum_;
    mutable std::int64_t clockMs_ = 0;  // what the decoder's `now` reads
    std::optional<nmea::Decoder> decoder_;
    bool opened_ = false;
    std::int64_t openedAt_ = 0;
    std::optional<std::int64_t> lastFixAt_;  // Empty before the first fix.
    std::optional<Signature> lastEmitted_;
    FeedState state_ = FeedState::Idle;
    std::optional<std::string> lastError_;
};

}  // namespace sa::gnss
