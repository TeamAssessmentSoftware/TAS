#include "sa/nmea/Decoder.h"

#include <chrono>
#include <cstddef>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace sa::nmea {

namespace {

bool isBlank(std::string_view s) {
    for (const char c : s) {
        if (c != ' ' && c != '\t' && c != '\n' && c != '\v' && c != '\f' && c != '\r') {
            return false;
        }
    }
    return true;
}

// Keeps the old value when the new sentence has none.
void keepUnlessGiven(std::optional<double>& into, const std::optional<double>& given) {
    if (given) {
        into = given;
    }
}

}  // namespace

const char* timestampSourceName(TimestampSource s) {
    return s == TimestampSource::Gnss ? "gnss" : "received";
}

std::int64_t Decoder::systemNowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

Decoder::Decoder(bool requireChecksum, Clock now) : requireChecksum_(requireChecksum), now_(std::move(now)) {}

std::vector<Record> Decoder::push(std::string_view bytes) {
    if (bytes.empty()) {
        return {};
    }
    buffer_.append(bytes);

    std::vector<Record> out;
    std::size_t start = 0;
    while (true) {
        const std::size_t idx = buffer_.find_first_of("\r\n", start);
        if (idx == std::string::npos) {
            break;
        }
        const std::string_view line(buffer_.data() + start, idx - start);
        const bool crlf = buffer_[idx] == '\r' && idx + 1 < buffer_.size() && buffer_[idx + 1] == '\n';
        start = idx + (crlf ? 2 : 1);
        if (isBlank(line)) {
            continue;
        }
        if (auto rec = decodeLine(line, requireChecksum_)) {
            apply(*rec);
            out.push_back(std::move(*rec));
        }
    }
    buffer_.erase(0, start);

    // The cap applies to what is left.
    if (buffer_.size() > kMaxBufferBytes) {
        const std::size_t excess = buffer_.size() - kMaxBufferBytes;
        dropped_ += excess;
        buffer_.erase(0, excess);
    }
    return out;
}

void Decoder::apply(const Record& rec) {
    if (const auto* g = std::get_if<Gga>(&rec.sentence)) {
        keepUnlessGiven(state_.latitude, g->latitude);
        keepUnlessGiven(state_.longitude, g->longitude);
        state_.quality = g->quality;
        state_.ggaTrusted = isTrustedQuality(g->quality);
        keepUnlessGiven(state_.hdop, g->hdop);
        keepUnlessGiven(state_.satellitesUsed, g->satellitesUsed);
        keepUnlessGiven(state_.altitude, g->altitude);
        keepUnlessGiven(state_.mslAltitude, g->mslAltitude);
        keepUnlessGiven(state_.timeOfDay, g->timeOfDay);
    } else if (const auto* r = std::get_if<Rmc>(&rec.sentence)) {
        state_.rmcValid = r->valid;
        keepUnlessGiven(state_.latitude, r->latitude);
        keepUnlessGiven(state_.longitude, r->longitude);
        keepUnlessGiven(state_.speed, r->speed);
        keepUnlessGiven(state_.course, r->course);
        if (r->date) {
            state_.date = r->date;
        }
        keepUnlessGiven(state_.timeOfDay, r->timeOfDay);
    } else if (const auto* a = std::get_if<Gsa>(&rec.sentence)) {
        state_.fixMode = a->fixMode;
        keepUnlessGiven(state_.pdop, a->pdop);
        keepUnlessGiven(state_.hdop, a->hdop);
        keepUnlessGiven(state_.vdop, a->vdop);
    } else if (const auto* v = std::get_if<Gsv>(&rec.sentence)) {
        keepUnlessGiven(state_.satellitesInView, v->satellitesInView);
    } else if (const auto* t = std::get_if<Vtg>(&rec.sentence)) {
        keepUnlessGiven(state_.speed, t->speed);
        keepUnlessGiven(state_.course, t->courseTrue);
    }
    if (!rec.talker.empty()) {
        state_.talker = rec.talker;
    }
}

std::optional<Position> Decoder::position() const {
    const DecoderState& s = state_;
    if (!s.latitude || !s.longitude) {
        return std::nullopt;
    }
    // Any "no fix" wins, and at least one sentence type must have said "fix".
    if (s.ggaTrusted == false || s.rmcValid == false) {
        return std::nullopt;
    }
    if (s.ggaTrusted != true && s.rmcValid != true) {
        return std::nullopt;
    }
    if (*s.latitude == 0 && *s.longitude == 0) {
        return std::nullopt;
    }

    const auto gnssMs = toEpochMs(s.date, s.timeOfDay);

    Position p;
    p.latitude = *s.latitude;
    p.longitude = *s.longitude;
    p.altitude = s.altitude;
    p.heading = s.course;
    p.speed = s.speed;
    // GNSS time when the date is known.
    p.timestampMs = gnssMs ? *gnssMs : now_();
    p.timestampSource = gnssMs ? TimestampSource::Gnss : TimestampSource::Received;
    p.quality = s.quality;
    p.fixMode = s.fixMode;
    p.hdop = s.hdop;
    p.pdop = s.pdop;
    p.vdop = s.vdop;
    p.satellitesUsed = s.satellitesUsed;
    p.satellitesInView = s.satellitesInView;
    p.talker = s.talker;
    p.mslAltitude = s.mslAltitude;
    return p;
}

void Decoder::reset() {
    buffer_.clear();
    dropped_ = 0;
    state_ = DecoderState{};
}

}  // namespace sa::nmea
