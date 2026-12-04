#pragma once

#include <optional>
#include <string>
#include <string_view>

namespace sa::gis {

struct CurrentWeather {
    double temperature = 0.0;
    double windSpeed = 0.0;
    std::optional<double> code;
    bool imperial = false;
};

struct WeatherLabel {
    std::string label;
    std::string glyph;
};

std::string openMeteoCurrentUrl(double lat, double lon, bool imperial);

std::string metNoUrl(double lat, double lon);

std::optional<CurrentWeather> parseOpenMeteoCurrent(std::string_view json, bool imperial);

std::optional<CurrentWeather> parseMetNo(std::string_view json, bool imperial);

WeatherLabel weatherLabel(std::optional<double> code);

struct TidePoint {
    double t = 0.0;
    double h = 0.0;
};

struct Tide {
    std::optional<double> current;
    std::optional<bool> rising;
    std::optional<TidePoint> nextHigh;
    std::optional<TidePoint> nextLow;
};

std::string tideUrl(double lat, double lon);

std::optional<Tide> parseTide(std::string_view json, double lat, double lon, double nowMs);

}  // namespace sa::gis
