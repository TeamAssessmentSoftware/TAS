#include "sa/gis/Conditions.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <map>
#include <regex>
#include <vector>

#include "sa/js/Number.h"

namespace sa::gis {
namespace {

using json = nlohmann::json;

const json* path(const json& j, std::initializer_list<const char*> keys) {
    const json* at = &j;
    for (const char* k : keys) {
        if (!at->is_object() || !at->contains(k)) {
            return nullptr;
        }
        at = &at->at(k);
    }
    return at;
}

std::optional<double> number(const json* j) {
    if (j == nullptr || !j->is_number()) {
        return std::nullopt;
    }
    return j->get<double>();
}

}  // namespace

std::string openMeteoCurrentUrl(double lat, double lon, bool imperial) {
    return "https://api.open-meteo.com/v1/forecast?latitude=" + js::toFixed(lat, 3) + "&longitude=" +
           js::toFixed(lon, 3) + "&current=temperature_2m,weather_code,wind_speed_10m&temperature_unit=" +
           (imperial ? "fahrenheit" : "celsius") + "&wind_speed_unit=" + (imperial ? "mph" : "kmh");
}

std::string metNoUrl(double lat, double lon) {
    return "https://api.met.no/weatherapi/locationforecast/2.0/compact?lat=" + js::toFixed(lat, 3) +
           "&lon=" + js::toFixed(lon, 3);
}

std::optional<CurrentWeather> parseOpenMeteoCurrent(std::string_view text, bool imperial) {
    const json j = json::parse(text, nullptr, false);
    if (j.is_discarded()) {
        return std::nullopt;
    }
    const json* c = path(j, {"current"});
    const auto t = number(c != nullptr ? path(*c, {"temperature_2m"}) : nullptr);
    if (!t) {
        return std::nullopt;
    }
    CurrentWeather w;
    w.temperature = *t;
    w.windSpeed = number(path(*c, {"wind_speed_10m"})).value_or(std::nan(""));
    w.code = number(path(*c, {"weather_code"}));
    w.imperial = imperial;
    return w;
}

std::optional<CurrentWeather> parseMetNo(std::string_view text, bool imperial) {
    static const std::map<std::string, double> kSymbols{
        {"clearsky", 0},          {"fair", 1},          {"partlycloudy", 2},       {"cloudy", 3},
        {"fog", 45},              {"lightrain", 61},    {"rain", 63},              {"heavyrain", 65},
        {"lightrainshowers", 80}, {"rainshowers", 80},  {"heavyrainshowers", 82},  {"lightsleet", 66},
        {"sleet", 66},            {"heavysleet", 67},   {"lightsleetshowers", 66}, {"sleetshowers", 66},
        {"heavysleetshowers", 67}, {"lightsnow", 71},   {"snow", 73},              {"heavysnow", 75},
        {"lightsnowshowers", 85}, {"snowshowers", 85},  {"heavysnowshowers", 86},
    };
    const json j = json::parse(text, nullptr, false);
    if (j.is_discarded()) {
        return std::nullopt;
    }
    const json* series = path(j, {"properties", "timeseries"});
    if (series == nullptr || !series->is_array() || series->empty()) {
        return std::nullopt;
    }
    const json& ts = series->at(0);
    const json* det = path(ts, {"data", "instant", "details"});
    const auto temp = number(det != nullptr ? path(*det, {"air_temperature"}) : nullptr);
    if (!temp) {
        return std::nullopt;
    }
    std::string symbol;
    for (const char* window : {"next_1_hours", "next_6_hours"}) {
        const json* s = path(ts, {"data", window, "summary", "symbol_code"});
        if (s != nullptr && s->is_string() && !s->get<std::string>().empty()) {
            symbol = s->get<std::string>();
            break;
        }
    }
    static const std::regex kSuffix("_(day|night|polartwilight)$");
    symbol = std::regex_replace(symbol, kSuffix, "");
    CurrentWeather w;
    const auto it = kSymbols.find(symbol);
    w.code = it != kSymbols.end() ? it->second : (symbol.find("thunder") != std::string::npos ? 95.0 : 3.0);
    const double wind = number(path(*det, {"wind_speed"})).value_or(std::nan(""));
    w.temperature = imperial ? *temp * 9.0 / 5.0 + 32.0 : *temp;
    w.windSpeed = wind * (imperial ? 2.23694 : 3.6);
    w.imperial = imperial;
    return w;
}

WeatherLabel weatherLabel(std::optional<double> code) {
    static const std::map<int, WeatherLabel> kLabels{
        {0, {"Clear", "sun"}},          {1, {"Mostly clear", "sun"}},      {2, {"Partly cloudy", "partly"}},
        {3, {"Overcast", "cloud"}},     {45, {"Fog", "fog"}},              {48, {"Rime fog", "fog"}},
        {51, {"Drizzle", "rain"}},      {53, {"Drizzle", "rain"}},         {55, {"Drizzle", "rain"}},
        {56, {"Freezing drizzle", "rain"}}, {57, {"Freezing drizzle", "rain"}}, {61, {"Rain", "rain"}},
        {63, {"Rain", "rain"}},         {65, {"Heavy rain", "rain"}},      {66, {"Freezing rain", "rain"}},
        {67, {"Freezing rain", "rain"}}, {71, {"Snow", "snow"}},           {73, {"Snow", "snow"}},
        {75, {"Heavy snow", "snow"}},   {77, {"Snow grains", "snow"}},     {80, {"Showers", "rain"}},
        {81, {"Showers", "rain"}},      {82, {"Violent showers", "rain"}}, {85, {"Snow showers", "snow"}},
        {86, {"Snow showers", "snow"}}, {95, {"Thunderstorm", "storm"}},   {96, {"Thunderstorm", "storm"}},
        {99, {"Thunderstorm", "storm"}},
    };
    if (code && *code == std::floor(*code)) {
        const auto it = kLabels.find(static_cast<int>(*code));
        if (it != kLabels.end()) {
            return it->second;
        }
    }
    return {"\xE2\x80\x94", "cloud"};
}

std::string tideUrl(double lat, double lon) {
    return "https://marine-api.open-meteo.com/v1/marine?latitude=" + js::toFixed(lat, 3) + "&longitude=" +
           js::toFixed(lon, 3) + "&hourly=sea_level_height_msl&timeformat=unixtime&forecast_days=3&cell_selection=sea";
}

std::optional<Tide> parseTide(std::string_view text, double lat, double lon, double nowMs) {
    const json j = json::parse(text, nullptr, false);
    if (j.is_discarded()) {
        return std::nullopt;
    }
    const auto cellLat = number(path(j, {"latitude"}));
    const auto cellLon = number(path(j, {"longitude"}));
    if (cellLat && cellLon) {
        const double dLat = *cellLat - lat;
        const double dLon = (*cellLon - lon) * std::cos(lat * 3.141592653589793 / 180.0);
        if (std::hypot(dLat, dLon) > 0.6) {
            return std::nullopt;
        }
    }
    const json* times = path(j, {"hourly", "time"});
    const json* heights = path(j, {"hourly", "sea_level_height_msl"});
    if (times == nullptr || heights == nullptr || !times->is_array() || !heights->is_array()) {
        return std::nullopt;
    }
    std::vector<TidePoint> pts;
    for (std::size_t i = 0; i < times->size() && i < heights->size(); ++i) {
        const json& h = heights->at(i);
        if (h.is_number() && std::isfinite(h.get<double>())) {
            const json& t = times->at(i);
            pts.push_back(TidePoint{(t.is_number() ? t.get<double>() : std::nan("")) * 1000.0, h.get<double>()});
        }
    }
    if (pts.size() < 8) {
        return std::nullopt;
    }
    Tide tide;
    for (std::size_t i = 1; i < pts.size(); ++i) {
        if (pts[i].t >= nowMs && pts[i - 1].t <= nowMs) {
            const double span = pts[i].t - pts[i - 1].t;
            const double f = (nowMs - pts[i - 1].t) / (span != 0.0 ? span : 1.0);
            tide.current = pts[i - 1].h + f * (pts[i].h - pts[i - 1].h);
            tide.rising = pts[i].h > pts[i - 1].h;
            break;
        }
    }
    for (std::size_t i = 1; i + 1 < pts.size() && !(tide.nextHigh && tide.nextLow); ++i) {
        if (pts[i].t <= nowMs) {
            continue;
        }
        const double a = pts[i - 1].h;
        const double b = pts[i].h;
        const double c = pts[i + 1].h;
        const bool isMax = b >= a && b >= c;
        const bool isMin = b <= a && b <= c;
        if (!isMax && !isMin) {
            continue;
        }
        const double denom = a - 2.0 * b + c;
        const double off = denom != 0.0 ? std::max(-1.0, std::min(1.0, 0.5 * (a - c) / denom)) : 0.0;
        const TidePoint at{pts[i].t + off * (pts[i + 1].t - pts[i].t), b - 0.25 * (a - c) * off};
        if (isMax && !tide.nextHigh) {
            tide.nextHigh = at;
        }
        if (isMin && !tide.nextLow) {
            tide.nextLow = at;
        }
    }
    if (!tide.current && !tide.nextHigh && !tide.nextLow) {
        return std::nullopt;
    }
    return tide;
}

}  // namespace sa::gis
