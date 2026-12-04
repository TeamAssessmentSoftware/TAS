// Formats coordinates for display.

#pragma once

#include <string>

namespace sa::geo {

// `48°7'2.3" N 11°31'0.1" E` form.
std::string toDMS(double lat, double lon);

// `48° 7.038' N 11° 31.002' E` form.
std::string toDDM(double lat, double lon);

// `48.11730°, 11.51670°` form.
std::string toDD(double lat, double lon);

}  // namespace sa::geo
