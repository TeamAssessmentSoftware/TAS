// Finds a receiver's baud rate.

#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>
#include <vector>

#include "sa/nmea/Decoder.h"

namespace sa::gnss {

// The most common rates come first.
inline constexpr std::array<int, 6> kCommonBaudRates{9600, 38400, 4800, 19200, 57600, 115200};

// How long to listen at one rate.
inline constexpr std::int64_t kBaudProbeMs = 2'500;

enum class BaudOutcome { Found, Garbage, Silent };

// The value's name.
const char* baudOutcomeName(BaudOutcome o);

struct ProbeResult {
    int rate = 0;
    int sentences = 0;
    std::uint64_t bytes = 0;
    bool failed = false;  // the port would not open at this rate
};

struct BaudDetection {
    BaudOutcome outcome = BaudOutcome::Silent;
    std::optional<int> rate;  // set only when found
    std::vector<ProbeResult> tried;
};

class BaudSweep {
public:
    BaudSweep();
    explicit BaudSweep(std::vector<int> rates);

    // The rate to probe next, or empty once the sweep has an answer.
    std::optional<int> nextRate() const;

    // What the probe at `nextRate()` counted.
    void record(int sentences, std::uint64_t bytes);

    // The port would not open at `nextRate()`.
    void recordFailure();

    bool finished() const { return !nextRate().has_value(); }
    BaudDetection result() const;

private:
    std::vector<int> rates_;
    std::size_t index_ = 0;
    std::vector<ProbeResult> tried_;
    std::optional<int> found_;
    bool sawBytes_ = false;
};

// Counts what arrives during one probe window.
class ProbeCounter {
public:
    ProbeCounter();
    void onBytes(std::string_view bytes);
    int sentences() const { return sentences_; }
    std::uint64_t bytes() const { return bytes_; }

private:
    nmea::Decoder decoder_;
    int sentences_ = 0;
    std::uint64_t bytes_ = 0;
};

}  // namespace sa::gnss
