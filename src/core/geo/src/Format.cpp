#include "sa/geo/Format.h"

#include <cmath>
#include <string>

#include "sa/js/Number.h"

namespace sa::geo {

namespace {

// The degree sign as UTF-8 bytes.
constexpr const char* kDegree = "\xC2\xB0";

using sa::js::toFixed;

// Reads a formatted number back.
double numberOf(const std::string& s) { return sa::js::numberFromString(s); }

struct DmsParts {
    int d = 0;
    int m = 0;
    std::string s;
};

// Splits a value into degrees, minutes and seconds.
DmsParts dmsParts(double v, int decimals) {
    const double abs = std::fabs(v);
    int d = static_cast<int>(std::floor(abs));
    int m = static_cast<int>(std::floor((abs - d) * 60.0));
    std::string s = toFixed(((abs - d) * 60.0 - m) * 60.0, decimals);
    if (numberOf(s) >= 60.0) {
        s = toFixed(0.0, decimals);
        m += 1;
    }
    if (m >= 60) {
        m -= 60;
        d += 1;
    }
    return {d, m, s};
}

struct DdmParts {
    int d = 0;
    std::string m;
};

// Splits a value into degrees and decimal minutes.
DdmParts ddmParts(double v, int decimals) {
    const double abs = std::fabs(v);
    int d = static_cast<int>(std::floor(abs));
    std::string m = toFixed((abs - d) * 60.0, decimals);
    if (numberOf(m) >= 60.0) {
        m = toFixed(0.0, decimals);
        d += 1;
    }
    return {d, m};
}

}  // namespace

std::string toDMS(double lat, double lon) {
    const auto fmt = [](double v, char pos, char neg) {
        const DmsParts p = dmsParts(v, 1);
        return std::to_string(p.d) + kDegree + std::to_string(p.m) + "'" + p.s + "\" " +
               (v >= 0 ? pos : neg);
    };
    return fmt(lat, 'N', 'S') + " " + fmt(lon, 'E', 'W');
}

std::string toDDM(double lat, double lon) {
    const auto fmt = [](double v, char pos, char neg) {
        const DdmParts p = ddmParts(v, 3);
        return std::to_string(p.d) + kDegree + " " + p.m + "' " + (v >= 0 ? pos : neg);
    };
    return fmt(lat, 'N', 'S') + " " + fmt(lon, 'E', 'W');
}

std::string toDD(double lat, double lon) {
    return toFixed(lat, 5) + kDegree + ", " + toFixed(lon, 5) + kDegree;
}

}  // namespace sa::geo
