#pragma once

#include <optional>
#include <string>

namespace sa::geo {

double munterHours(double distanceM, double ascentM = 0.0, double descentM = 0.0, double rateKmh = 4.0);

std::string formatHours(double hours);

struct MoonPhase {
    double fraction = 0.0;
    double phase = 0.0;
    std::string name;
};

struct MoonDay {
    std::optional<double> riseMs;
    std::optional<double> setMs;
    bool alwaysUp = false;
    bool alwaysDown = false;
};

MoonPhase moonIllumination(double whenMs);

MoonDay moonTimes(double lat, double lon, double dayStartMs);

}
