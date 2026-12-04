// Where an external receiver says we are, as a map viewport draws it.

#pragma once

#include <QString>

#include <optional>

namespace sa::app {

struct ReceiverMark {
    double lat = 0.0;
    double lon = 0.0;
    std::optional<double> headingDeg;  // course over ground
    // The feed has gone quiet.
    bool stale = false;
    QString staleLabel;
    std::optional<double> accuracyM;
};

}  // namespace sa::app
