#include <sa/terrain/TerrainCompute.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <regex>

#include <sa/js/Number.h>

namespace sa::terrain {
namespace {

constexpr double kPi = 3.14159265358979323846;
constexpr double kRad = kPi / 180.0;
constexpr double kDayMs = 86400000.0;
constexpr double kJ1970 = 2440588.0;
constexpr double kJ2000 = 2451545.0;
constexpr double kE = kRad * 23.4397;
constexpr int kOut = 256;
constexpr double kShadowReachM = 3000.0;
constexpr std::size_t kMaxBands = 12;
constexpr double kFeetPerMetre = 3.28084;

double decode(std::uint8_t r, std::uint8_t g, std::uint8_t b) {
    return r * 256.0 + g + b / 256.0 - 32768;
}

std::vector<float> elevationGrid(std::span<const std::uint8_t> src, int n) {
    std::vector<float> elev(static_cast<std::size_t>(n) * static_cast<std::size_t>(n));
    for (std::size_t i = 0; i < elev.size(); ++i) {
        elev[i] = static_cast<float>(decode(src[i * 4], src[i * 4 + 1], src[i * 4 + 2]));
    }
    return elev;
}

void gradients(const std::vector<float>& elev, int n, double mpp, std::vector<float>& dx, std::vector<float>& dy) {
    dx.assign(elev.size(), 0.0f);
    dy.assign(elev.size(), 0.0f);
    for (int y = 0; y < n; ++y) {
        const int y0 = std::max(0, y - 1);
        const int y1 = std::min(n - 1, y + 1);
        for (int x = 0; x < n; ++x) {
            const int x0 = std::max(0, x - 1);
            const int x1 = std::min(n - 1, x + 1);
            double spanX = (x1 - x0) * mpp;
            double spanY = (y1 - y0) * mpp;
            if (spanX == 0.0) spanX = mpp;
            if (spanY == 0.0) spanY = mpp;
            const std::size_t i = static_cast<std::size_t>(y) * static_cast<std::size_t>(n) + static_cast<std::size_t>(x);
            dx[i] = static_cast<float>((static_cast<double>(elev[static_cast<std::size_t>(y) * static_cast<std::size_t>(n) + static_cast<std::size_t>(x1)]) -
                                        static_cast<double>(elev[static_cast<std::size_t>(y) * static_cast<std::size_t>(n) + static_cast<std::size_t>(x0)])) / spanX);
            dy[i] = static_cast<float>((static_cast<double>(elev[static_cast<std::size_t>(y1) * static_cast<std::size_t>(n) + static_cast<std::size_t>(x)]) -
                                        static_cast<double>(elev[static_cast<std::size_t>(y0) * static_cast<std::size_t>(n) + static_cast<std::size_t>(x)])) / spanY);
        }
    }
}

void paint(std::vector<std::uint8_t>& out, std::size_t o, const std::array<std::uint8_t, 4>& c) {
    out[o] = c[0];
    out[o + 1] = c[1];
    out[o + 2] = c[2];
    out[o + 3] = c[3];
}

long long jsRound(double v) { return static_cast<long long>(std::floor(v + 0.5)); }

bool validColour(const std::string& c) {
    if (c.size() != 7 || c[0] != '#') return false;
    return std::all_of(c.begin() + 1, c.end(), [](char ch) { return std::isxdigit(static_cast<unsigned char>(ch)) != 0; });
}

}

SunPosition sunPosition(double whenMs, double lat, double lon) {
    const double d = whenMs / kDayMs - 0.5 + kJ1970 - kJ2000;
    const double m = kRad * (357.5291 + 0.98560028 * d);
    const double c = kRad * (1.9148 * std::sin(m) + 0.02 * std::sin(2 * m) + 0.0003 * std::sin(3 * m));
    const double l = m + c + kRad * 102.9372 + kPi;
    const double dec = std::asin(std::sin(l) * std::sin(kE));
    const double ra = std::atan2(std::sin(l) * std::cos(kE), std::cos(l));
    const double lw = kRad * -lon;
    const double phi = kRad * lat;
    const double h = kRad * (280.16 + 360.9856235 * d) - lw - ra;
    const double alt = std::asin(std::sin(phi) * std::sin(dec) + std::cos(phi) * std::cos(dec) * std::cos(h));
    const double az = std::atan2(std::sin(h), std::cos(h) * std::sin(phi) - std::tan(dec) * std::cos(phi));
    return {alt / kRad, std::fmod((az / kRad) + 180 + 360, 360.0)};
}

TileCentre tileCentre(int z, int x, int y) {
    const double n = static_cast<double>(1LL << z);
    const double lon = ((x + 0.5) / n) * 360 - 180;
    const double t = kPi - (2 * kPi * (y + 0.5)) / n;
    return {std::atan(std::sinh(t)) / kRad, lon};
}

double metresPerDemPixel(int z, double lat, int size) {
    return ((156543.03392 * std::cos(lat * kRad)) / static_cast<double>(1LL << z)) * (256.0 / size);
}

std::vector<std::uint8_t> sunShadeTile(std::span<const std::uint8_t> src, int n, double mpp, SunPosition sun) {
    std::vector<std::uint8_t> out(static_cast<std::size_t>(kOut) * kOut * 4, 0);
    if (sun.altitudeDeg <= 0) {
        for (std::size_t o = 0; o < out.size(); o += 4) paint(out, o, kNightColour);
        return out;
    }
    const std::vector<float> elev = elevationGrid(src, n);
    std::vector<float> dx;
    std::vector<float> dy;
    gradients(elev, n, mpp, dx, dy);
    const double alt = sun.altitudeDeg * kRad;
    const double az = sun.azimuthDeg * kRad;
    const double sx = std::sin(az);
    const double sy = -std::cos(az);
    const double rise = std::tan(alt);
    std::vector<std::uint8_t> lit(elev.size(), 0);
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            const std::size_t i = static_cast<std::size_t>(y) * static_cast<std::size_t>(n) + static_cast<std::size_t>(x);
            const double nx = -static_cast<double>(dx[i]);
            const double ny = static_cast<double>(dy[i]);
            const double incidence = (std::sin(alt) + std::cos(alt) * (nx * std::sin(az) + ny * std::cos(az))) /
                                     std::sqrt(1 + nx * nx + ny * ny);
            if (incidence <= 0) continue;
            bool shadowed = false;
            const double h0 = elev[i];
            for (int step = 1; step < n; ++step) {
                const long long px = jsRound(x + sx * step);
                const long long py = jsRound(y + sy * step);
                if (px < 0 || py < 0 || px >= n || py >= n) break;
                const double need = h0 + step * mpp * rise;
                if (static_cast<double>(elev[static_cast<std::size_t>(py) * static_cast<std::size_t>(n) + static_cast<std::size_t>(px)]) > need) {
                    shadowed = true;
                    break;
                }
                if (need > h0 + kShadowReachM) break;
            }
            if (!shadowed) lit[i] = 1;
        }
    }
    for (int oy = 0; oy < kOut; ++oy) {
        const int sy2 = std::min(n - 1, oy * n / kOut);
        for (int ox = 0; ox < kOut; ++ox) {
            const int sx2 = std::min(n - 1, ox * n / kOut);
            paint(out, (static_cast<std::size_t>(oy) * static_cast<std::size_t>(kOut) + static_cast<std::size_t>(ox)) * 4,
                  lit[static_cast<std::size_t>(sy2) * static_cast<std::size_t>(n) + static_cast<std::size_t>(sx2)] ? kSunColour : kShadeColour);
        }
    }
    return out;
}

std::string_view bandVariableName(BandVariable v) {
    switch (v) {
        case BandVariable::Slope: return "slope";
        case BandVariable::Aspect: return "aspect";
        case BandVariable::Elevation: break;
    }
    return "elevation";
}

std::optional<BandVariable> bandVariableFromName(std::string_view name) {
    if (name == "elevation") return BandVariable::Elevation;
    if (name == "slope") return BandVariable::Slope;
    if (name == "aspect") return BandVariable::Aspect;
    return std::nullopt;
}

TerrainBands normaliseBands(const TerrainBands& raw) {
    TerrainBands out{raw.variable, {}};
    for (const TerrainBand& b : raw.bands) {
        if (!std::isfinite(b.min) || !std::isfinite(b.max) || !validColour(b.colour) || !(b.max > b.min)) continue;
        out.bands.push_back(b);
        if (out.bands.size() == kMaxBands) break;
    }
    return out;
}

TerrainBands bandPreset(BandVariable v) {
    switch (v) {
        case BandVariable::Slope:
            return {v, {{0, 15, "#1a9850"}, {15, 25, "#fee08b"}, {25, 35, "#fc8d59"}, {35, 90, "#d73027"}}};
        case BandVariable::Aspect:
            return {v, {{315, 360, "#4575b4"}, {0, 45, "#4575b4"}, {45, 135, "#91bfdb"}, {135, 225, "#d73027"}, {225, 315, "#fc8d59"}}};
        case BandVariable::Elevation: break;
    }
    return {BandVariable::Elevation,
            {{-500, 1000, "#1a9850"}, {1000, 2000, "#91cf60"}, {2000, 2500, "#fee08b"}, {2500, 3000, "#fc8d59"}, {3000, 9000, "#d73027"}}};
}

std::string bandsKey(const TerrainBands& cfg) {
    const TerrainBands n = normaliseBands(cfg);
    std::string text(bandVariableName(n.variable));
    text += ':';
    for (std::size_t i = 0; i < n.bands.size(); ++i) {
        if (i) text += '.';
        text += js::numberToString(n.bands[i].min) + "_" + js::numberToString(n.bands[i].max) + "_" + n.bands[i].colour.substr(1);
    }
    std::uint32_t h = 2166136261u;
    for (const char c : text) {
        h = (h ^ static_cast<unsigned char>(c)) * 16777619u;
    }
    std::string out;
    std::uint32_t v = h;
    do {
        const std::uint32_t digit = v % 36;
        out.insert(out.begin(), static_cast<char>(digit < 10 ? '0' + digit : 'a' + digit - 10));
        v /= 36;
    } while (v);
    return out;
}

std::vector<std::uint8_t> bandsTile(std::span<const std::uint8_t> src, int n, double mpp, const TerrainBands& raw, int alpha) {
    std::vector<std::uint8_t> out(static_cast<std::size_t>(kOut) * kOut * 4, 0);
    const TerrainBands cfg = normaliseBands(raw);
    if (cfg.bands.empty()) return out;
    std::vector<std::array<std::uint8_t, 3>> rgb;
    for (const TerrainBand& b : cfg.bands) {
        rgb.push_back({static_cast<std::uint8_t>(std::strtol(b.colour.substr(1, 2).c_str(), nullptr, 16)),
                       static_cast<std::uint8_t>(std::strtol(b.colour.substr(3, 2).c_str(), nullptr, 16)),
                       static_cast<std::uint8_t>(std::strtol(b.colour.substr(5, 2).c_str(), nullptr, 16))});
    }
    const std::vector<float> elev = elevationGrid(src, n);
    std::vector<float> dx;
    std::vector<float> dy;
    if (cfg.variable != BandVariable::Elevation) gradients(elev, n, mpp, dx, dy);
    for (int oy = 0; oy < kOut; ++oy) {
        const int sy = std::min(n - 1, oy * n / kOut);
        for (int ox = 0; ox < kOut; ++ox) {
            const int sx = std::min(n - 1, ox * n / kOut);
            const std::size_t i = static_cast<std::size_t>(sy) * static_cast<std::size_t>(n) + static_cast<std::size_t>(sx);
            double v = 0;
            if (cfg.variable == BandVariable::Elevation) {
                v = elev[i];
            } else {
                const double gx = dx[i];
                const double gy = dy[i];
                v = cfg.variable == BandVariable::Slope ? std::atan(std::sqrt(gx * gx + gy * gy)) / kRad
                                                        : std::fmod((std::atan2(-gx, gy) / kRad) + 360, 360.0);
            }
            for (std::size_t k = 0; k < cfg.bands.size(); ++k) {
                if (v >= cfg.bands[k].min && v < cfg.bands[k].max) {
                    const std::size_t o = (static_cast<std::size_t>(oy) * static_cast<std::size_t>(kOut) + static_cast<std::size_t>(ox)) * 4;
                    out[o] = rgb[k][0];
                    out[o + 1] = rgb[k][1];
                    out[o + 2] = rgb[k][2];
                    out[o + 3] = static_cast<std::uint8_t>(alpha);
                    break;
                }
            }
        }
    }
    return out;
}

std::string bandUnit(BandVariable variable, bool feet) {
    if (variable != BandVariable::Elevation) return "\xC2\xB0";
    return feet ? "ft" : "m";
}

std::string formatBands(const TerrainBands& cfg, bool feet) {
    const bool convert = cfg.variable == BandVariable::Elevation && feet;
    std::string out;
    for (std::size_t i = 0; i < cfg.bands.size(); ++i) {
        if (i) out += "; ";
        const TerrainBand& b = cfg.bands[i];
        out += std::to_string(jsRound(convert ? b.min * kFeetPerMetre : b.min)) + "-" +
               std::to_string(jsRound(convert ? b.max * kFeetPerMetre : b.max)) + " " + b.colour;
    }
    return out;
}

std::optional<TerrainBands> parseBands(std::string_view text, BandVariable variable, bool feet) {
    static const std::regex kLine(R"(^(-?[\d.]+)\s*-\s*(-?[\d.]+)\s+(#[0-9a-fA-F]{6})$)");
    const bool convert = variable == BandVariable::Elevation && feet;
    TerrainBands cfg{variable, {}};
    std::string all(text);
    std::size_t start = 0;
    while (start <= all.size()) {
        const std::size_t end = all.find_first_of(";\n", start);
        std::string line = all.substr(start, end == std::string::npos ? std::string::npos : end - start);
        const auto first = line.find_first_not_of(" \t\r");
        const auto last = line.find_last_not_of(" \t\r");
        line = first == std::string::npos ? std::string() : line.substr(first, last - first + 1);
        std::smatch m;
        if (!line.empty() && std::regex_match(line, m, kLine)) {
            char* stop = nullptr;
            const double lo = std::strtod(m[1].str().c_str(), &stop);
            const double hi = std::strtod(m[2].str().c_str(), &stop);
            cfg.bands.push_back({convert ? lo / kFeetPerMetre : lo, convert ? hi / kFeetPerMetre : hi, m[3].str()});
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    cfg = normaliseBands(cfg);
    if (cfg.bands.empty()) return std::nullopt;
    return cfg;
}


std::string encodeBands(const TerrainBands& cfg) {
    std::string out(bandVariableName(cfg.variable));
    for (const TerrainBand& b : cfg.bands) {
        out += ';' + js::numberToString(b.min) + ',' + js::numberToString(b.max) + ',' + b.colour;
    }
    return out;
}

std::optional<TerrainBands> decodeBands(std::string_view text) {
    const std::string all(text);
    std::size_t at = all.find(';');
    const auto variable = bandVariableFromName(all.substr(0, at));
    if (!variable) return std::nullopt;
    TerrainBands cfg{*variable, {}};
    while (at != std::string::npos) {
        const std::size_t next = all.find(';', at + 1);
        const std::string part = all.substr(at + 1, next == std::string::npos ? std::string::npos : next - at - 1);
        const std::size_t c1 = part.find(',');
        const std::size_t c2 = c1 == std::string::npos ? std::string::npos : part.find(',', c1 + 1);
        if (c2 != std::string::npos) {
            cfg.bands.push_back({std::strtod(part.substr(0, c1).c_str(), nullptr),
                                 std::strtod(part.substr(c1 + 1, c2 - c1 - 1).c_str(), nullptr), part.substr(c2 + 1)});
        }
        at = next;
    }
    cfg = normaliseBands(cfg);
    if (cfg.bands.empty()) return std::nullopt;
    return cfg;
}

}
