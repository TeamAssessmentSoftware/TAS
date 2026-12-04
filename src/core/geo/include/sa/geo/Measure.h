// The measure tools' math and text.

#pragma once

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "sa/geo/Bounds.h"

namespace sa::geo {

// The initial bearing in degrees from true north.
double initialBearingDeg(LatLng from, LatLng to);

// A ring's area in square meters.
double ringAreaSqM(std::span<const LatLng> ring);

// The magnetic declination today in degrees east.
double declinationDeg(double lat, double lon);

double declinationDegAt(double lat, double lon, double decimalYear);

void setDeclinationYearForTesting(std::optional<double> decimalYear);

// The World Magnetic Model's stated accuracy at mid-latitudes, in degrees.
inline constexpr double kDeclinationUncertaintyDeg = 1.0;

// Formats a distance.
std::string formatDistance(double metres, bool metric);

// Formats an area.
std::string formatArea(double squareMetres, bool metric);

// Formats an area in both systems.
std::string formatAreaBoth(double squareMetres);

// The bearing tool's answer.
std::string bearingReadout(LatLng from, LatLng to, double declinationDegrees, bool metric);

// The running line while a distance or a profile is drawn.
std::optional<std::string> legStatus(std::span<const LatLng> points, LatLng pointer, bool metric);

enum class MeasureTool { Distance, Bearing, Area, Profile };

// A measurement in progress.
struct MeasureSession {
    std::optional<MeasureTool> tool;  // empty when nothing is measuring
    std::vector<LatLng> points;       // in the order they were put down
    bool settled = false;             // Done taking points.

    // The fewest points at which `tool` has an answer.
    static std::size_t minimumPoints(MeasureTool tool);

    // Starts a new measurement.
    static MeasureSession start(MeasureTool next);

    bool armed() const { return tool.has_value() && !settled; }
    bool canFinish() const { return armed() && points.size() >= minimumPoints(*tool); }
    bool canUndo() const { return armed() && !points.empty(); }

    // Adds a point.
    MeasureSession tap(LatLng at) const;
    // The last point taken back.
    MeasureSession undo() const;
    // Finishes the measurement unless it has too few points.
    MeasureSession finish() const;

    // What the tool says, or empty while there is nothing honest to show yet.
    std::optional<std::string> readout(bool metric) const;

    // The hint shown while the tool is armed.
    std::string prompt() const;
};

}  // namespace sa::geo
