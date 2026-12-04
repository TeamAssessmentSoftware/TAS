#include "sa/gnss/BaudSweep.h"

#include <cstdint>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

namespace sa::gnss {

const char* baudOutcomeName(BaudOutcome o) {
    switch (o) {
        case BaudOutcome::Found: return "found";
        case BaudOutcome::Garbage: return "garbage";
        case BaudOutcome::Silent: return "silent";
    }
    return "silent";
}

BaudSweep::BaudSweep() : BaudSweep(std::vector<int>(kCommonBaudRates.begin(), kCommonBaudRates.end())) {}

BaudSweep::BaudSweep(std::vector<int> rates) : rates_(std::move(rates)) {}

std::optional<int> BaudSweep::nextRate() const {
    if (found_ || index_ >= rates_.size()) {
        return std::nullopt;
    }
    return rates_[index_];
}

void BaudSweep::record(int sentences, std::uint64_t bytes) {
    const auto rate = nextRate();
    if (!rate) {
        return;
    }
    tried_.push_back(ProbeResult{*rate, sentences, bytes, false});
    if (bytes > 0) {
        sawBytes_ = true;
    }
    if (sentences > 0) {
        found_ = *rate;
    }
    ++index_;
}

void BaudSweep::recordFailure() {
    const auto rate = nextRate();
    if (!rate) {
        return;
    }
    tried_.push_back(ProbeResult{*rate, 0, 0, true});
    ++index_;
}

BaudDetection BaudSweep::result() const {
    BaudDetection d;
    d.tried = tried_;
    if (found_) {
        d.outcome = BaudOutcome::Found;
        d.rate = found_;
    } else {
        d.outcome = sawBytes_ ? BaudOutcome::Garbage : BaudOutcome::Silent;
    }
    return d;
}

ProbeCounter::ProbeCounter() : decoder_(true, [] { return std::int64_t{0}; }) {}

void ProbeCounter::onBytes(std::string_view bytes) {
    bytes_ += bytes.size();
    sentences_ += static_cast<int>(decoder_.push(bytes).size());
}

}  // namespace sa::gnss
