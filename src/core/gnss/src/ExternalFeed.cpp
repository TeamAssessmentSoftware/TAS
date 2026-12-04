#include "sa/gnss/ExternalFeed.h"

#include <optional>
#include <string>
#include <string_view>
#include <utility>

namespace sa::gnss {

const char* feedStateName(FeedState s) {
    switch (s) {
        case FeedState::Idle: return "idle";
        case FeedState::Connecting: return "connecting";
        case FeedState::Live: return "live";
        case FeedState::Stale: return "stale";
        case FeedState::Error: return "error";
    }
    return "idle";
}

std::optional<std::string> alertCode(AlertKind k) {
    switch (k) {
        case AlertKind::Stale: return std::string("EXTERNAL_GNSS_STALE");
        case AlertKind::NoFix: return std::string("EXTERNAL_GNSS_NO_FIX");
        case AlertKind::Transport: return std::nullopt;
    }
    return std::nullopt;
}

ExternalFeed::ExternalFeed(bool requireChecksum) : requireChecksum_(requireChecksum) {}

ExternalFeed::Signature ExternalFeed::signatureOf(const nmea::Position& p) {
    return Signature{p.timestampMs, p.latitude, p.longitude, p.altitude, p.speed,
                     p.heading, p.quality, p.fixMode, p.hdop, p.satellitesUsed};
}

void ExternalFeed::beginConnect(std::int64_t nowMs) {
    clockMs_ = nowMs;
    if (opened_ || decoder_) {
        return;  // idempotent while connected or connecting
    }
    state_ = FeedState::Connecting;
    lastError_.reset();
    decoder_.emplace(requireChecksum_, [this] { return clockMs_; });
}

void ExternalFeed::opened(std::int64_t nowMs) {
    clockMs_ = nowMs;
    if (!decoder_ || opened_) {
        return;
    }
    opened_ = true;
    openedAt_ = nowMs;
    lastFixAt_.reset();
    lastEmitted_.reset();
}

void ExternalFeed::openFailed(std::string message) {
    decoder_.reset();
    state_ = FeedState::Error;
    lastError_ = std::move(message);
}

std::optional<nmea::Position> ExternalFeed::onBytes(std::string_view bytes, std::int64_t nowMs) {
    clockMs_ = nowMs;
    if (!decoder_) {
        return std::nullopt;
    }
    decoder_->push(bytes);

    auto pos = decoder_->position();
    if (!pos) {
        return std::nullopt;
    }
    const Signature sig = signatureOf(*pos);
    if (lastEmitted_ && *lastEmitted_ == sig) {
        return std::nullopt;
    }
    lastEmitted_ = sig;
    lastFixAt_ = nowMs;
    state_ = FeedState::Live;
    return pos;
}

std::optional<Alert> ExternalFeed::onTick(std::int64_t nowMs) {
    clockMs_ = nowMs;
    if (!opened_) {
        return std::nullopt;
    }
    const bool hadFix = lastFixAt_.has_value();
    const std::int64_t since = nowMs - (hadFix ? *lastFixAt_ : openedAt_);
    const std::int64_t limit = hadFix ? kFixTimeoutMs : kFirstFixTimeoutMs;
    if (since <= limit || state_ == FeedState::Stale) {
        return std::nullopt;  // say it once, not every tick
    }
    state_ = FeedState::Stale;
    Alert alert;
    alert.kind = hadFix ? AlertKind::Stale : AlertKind::NoFix;
    alert.sinceMs = since;
    alert.message = hadFix ? "External GNSS stopped reporting a position"
                           : "External GNSS connected but has not produced a fix";
    lastError_ = alert.message;
    return alert;
}

Alert ExternalFeed::onTransportError(std::string message) {
    state_ = FeedState::Error;
    lastError_ = message;
    return Alert{AlertKind::Transport, std::nullopt, std::move(message)};
}

void ExternalFeed::disconnect() {
    opened_ = false;
    if (decoder_) {
        decoder_->reset();
    }
    decoder_.reset();
    lastEmitted_.reset();
    lastFixAt_.reset();
    openedAt_ = 0;
    state_ = FeedState::Idle;
}

std::optional<nmea::Position> ExternalFeed::current(std::int64_t nowMs) const {
    clockMs_ = nowMs;
    return decoder_ ? decoder_->position() : std::nullopt;
}

}  // namespace sa::gnss
