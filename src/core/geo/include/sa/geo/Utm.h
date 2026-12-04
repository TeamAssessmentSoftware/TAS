// Converts to and from UTM and MGRS.

#pragma once

#include <cstdint>
#include <string>
#include <utility>

namespace sa::geo {

struct UtmComponents {
    int zone = 0;
    char band = 'Z';
    std::int64_t easting = 0;
    std::int64_t northing = 0;
};

struct LatLon {
    double lat = 0.0;
    double lon = 0.0;
};

// Normalize a longitude into [-180, 180).
double wrapLongitude(double lon);

// The UTM zone for a longitude.
int zoneFor(double lat, double lon);

// The latitude band letter.
char bandFor(double lat);

// Projects a position to UTM.
UtmComponents components(double lat, double lon);

// Projects a position into a given zone.
std::pair<double, double> projectInto(double lat, double lon, int zone);

// `"12S 500000E 4649776N"` form.
std::string toUtmString(double lat, double lon);

// Formats an MGRS reference.
std::string toMgrs(double lat, double lon);

// Inverse projection.
LatLon toLatLon(int zone, bool isNorth, double easting, double northing);

// True when a position is inside the UTM-lettered grid at all.
bool isInsideUtm(double lat);

}  // namespace sa::geo
