#include "sa/gis/Analysis.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <numbers>
#include <numeric>

namespace sa::gis {
namespace {

constexpr double kPi = std::numbers::pi;
constexpr double kRadiusM = 6371008.8;
constexpr double kAreaRadiusM = 6378137.0;
constexpr double kMetresPerDegree = kPi * kRadiusM / 180.0;

double rad(double d) { return d * kPi / 180.0; }
double deg(double r) { return r * 180.0 / kPi; }

double haversine(const Coord& a, const Coord& b) {
    const double dLat = rad(b.lat - a.lat);
    const double dLon = rad(b.lon - a.lon);
    const double h = std::sin(dLat / 2) * std::sin(dLat / 2) +
                     std::cos(rad(a.lat)) * std::cos(rad(b.lat)) * std::sin(dLon / 2) * std::sin(dLon / 2);
    return 2.0 * kRadiusM * std::asin(std::min(1.0, std::sqrt(h)));
}

double pathLength(const Path& p) {
    double total = 0.0;
    for (std::size_t i = 1; i < p.size(); ++i) {
        total += haversine(p[i - 1], p[i]);
    }
    return total;
}

double ringLength(const Path& ring) {
    double total = pathLength(ring);
    if (ring.size() >= 3 && (ring.front().lon != ring.back().lon || ring.front().lat != ring.back().lat)) {
        total += haversine(ring.back(), ring.front());
    }
    return total;
}

double ringArea(const Path& ring) {
    const std::size_t n = ring.size();
    if (n < 3) {
        return 0.0;
    }
    double total = 0.0;
    for (std::size_t i = 0; i < n; ++i) {
        const Coord& p1 = ring[i];
        const Coord& p2 = ring[(i + 1) % n];
        total += rad(p2.lon - p1.lon) * (2.0 + std::sin(rad(p1.lat)) + std::sin(rad(p2.lat)));
    }
    return std::abs(total * kAreaRadiusM * kAreaRadiusM / 2.0);
}

struct Local {
    double lon0 = 0.0;
    double lat0 = 0.0;
    double kx = 1.0;
    double ky = kMetresPerDegree;

    Local(double lon, double lat) : lon0(lon), lat0(lat), kx(kMetresPerDegree * std::cos(rad(lat))) {}

    std::pair<double, double> to(const Coord& c) const { return {(c.lon - lon0) * kx, (c.lat - lat0) * ky}; }
    Coord from(double x, double y) const { return Coord{lon0 + x / kx, lat0 + y / ky}; }
};

double segmentDistance(double px, double py, double ax, double ay, double bx, double by) {
    const double dx = bx - ax;
    const double dy = by - ay;
    const double len = dx * dx + dy * dy;
    double t = len > 0.0 ? ((px - ax) * dx + (py - ay) * dy) / len : 0.0;
    t = std::clamp(t, 0.0, 1.0);
    return std::hypot(px - (ax + t * dx), py - (ay + t * dy));
}

bool ringContains(const Path& ring, double lon, double lat) {
    bool inside = false;
    const std::size_t n = ring.size();
    for (std::size_t i = 0, j = n - 1; i < n; j = i++) {
        const Coord& a = ring[i];
        const Coord& b = ring[j];
        if ((a.lat > lat) != (b.lat > lat) && lon < (b.lon - a.lon) * (lat - a.lat) / (b.lat - a.lat) + a.lon) {
            inside = !inside;
        }
    }
    return inside;
}

bool segmentsCross(const Coord& a, const Coord& b, const Coord& c, const Coord& d) {
    const auto orient = [](const Coord& p, const Coord& q, const Coord& r) {
        const double v = (q.lon - p.lon) * (r.lat - p.lat) - (q.lat - p.lat) * (r.lon - p.lon);
        return v > 0 ? 1 : (v < 0 ? -1 : 0);
    };
    const int o1 = orient(a, b, c);
    const int o2 = orient(a, b, d);
    const int o3 = orient(c, d, a);
    const int o4 = orient(c, d, b);
    return o1 != o2 && o3 != o4;
}

std::vector<std::pair<Coord, Coord>> edgesOf(const Geometry& g) {
    std::vector<std::pair<Coord, Coord>> edges;
    if (g.type == GeomType::Line) {
        for (const Path& p : g.paths) {
            for (std::size_t i = 1; i < p.size(); ++i) {
                edges.emplace_back(p[i - 1], p[i]);
            }
        }
    }
    for (const Polygon& poly : g.polygons) {
        for (const Path& ring : poly) {
            for (std::size_t i = 0; i < ring.size(); ++i) {
                edges.emplace_back(ring[i], ring[(i + 1) % ring.size()]);
            }
        }
    }
    return edges;
}

std::vector<Coord> verticesOf(const Geometry& g) {
    std::vector<Coord> out;
    for (const Path& p : g.paths) {
        out.insert(out.end(), p.begin(), p.end());
    }
    for (const Polygon& poly : g.polygons) {
        for (const Path& ring : poly) {
            out.insert(out.end(), ring.begin(), ring.end());
        }
    }
    return out;
}

bool geometriesIntersect(const Geometry& a, const Geometry& b) {
    if (!boundsOf(a).intersects(boundsOf(b))) {
        return false;
    }
    for (const Coord& c : verticesOf(a)) {
        if (pointInGeometry(b, c.lon, c.lat)) {
            return true;
        }
    }
    for (const Coord& c : verticesOf(b)) {
        if (pointInGeometry(a, c.lon, c.lat)) {
            return true;
        }
    }
    const auto ea = edgesOf(a);
    const auto eb = edgesOf(b);
    for (const auto& [p, q] : ea) {
        for (const auto& [r, s] : eb) {
            if (segmentsCross(p, q, r, s)) {
                return true;
            }
        }
    }
    return false;
}

void douglasPeucker(const std::vector<std::pair<double, double>>& pts, std::size_t first, std::size_t last,
                    double tolerance, std::vector<bool>& keep) {
    if (last <= first + 1) {
        return;
    }
    double worst = -1.0;
    std::size_t at = first;
    for (std::size_t i = first + 1; i < last; ++i) {
        const double d = segmentDistance(pts[i].first, pts[i].second, pts[first].first, pts[first].second,
                                         pts[last].first, pts[last].second);
        if (d > worst) {
            worst = d;
            at = i;
        }
    }
    if (worst > tolerance) {
        keep[at] = true;
        douglasPeucker(pts, first, at, tolerance, keep);
        douglasPeucker(pts, at, last, tolerance, keep);
    }
}

Path simplifyPath(const Path& path, double toleranceM, std::size_t minimum) {
    if (path.size() <= minimum) {
        return path;
    }
    const Local local(path.front().lon, path.front().lat);
    std::vector<std::pair<double, double>> pts;
    pts.reserve(path.size());
    for (const Coord& c : path) {
        pts.push_back(local.to(c));
    }
    std::vector<bool> keep(path.size(), false);
    keep.front() = true;
    keep.back() = true;
    douglasPeucker(pts, 0, path.size() - 1, toleranceM, keep);
    Path out;
    for (std::size_t i = 0; i < path.size(); ++i) {
        if (keep[i]) {
            out.push_back(path[i]);
        }
    }
    if (out.size() < minimum) {
        return path;
    }
    return out;
}

Path densifyPath(const Path& path, double stepM, bool closed) {
    if (path.size() < 2 || stepM <= 0.0) {
        return path;
    }
    Path out;
    const std::size_t segments = closed ? path.size() : path.size() - 1;
    for (std::size_t i = 0; i < segments; ++i) {
        const Coord& a = path[i];
        const Coord& b = path[(i + 1) % path.size()];
        const double d = haversine(a, b);
        const int n = std::clamp(static_cast<int>(std::ceil(d / stepM)), 1, 100000);
        for (int k = 0; k < n; ++k) {
            const double t = static_cast<double>(k) / n;
            out.push_back(Coord{a.lon + (b.lon - a.lon) * t, a.lat + (b.lat - a.lat) * t});
        }
    }
    if (!closed) {
        out.push_back(path.back());
    }
    return out;
}

Coord interpolate(const Coord& a, const Coord& b, double t) { return Coord{a.lon + (b.lon - a.lon) * t, a.lat + (b.lat - a.lat) * t}; }

std::vector<double> jenks(const std::vector<double>& sorted, int k) {
    const int n = static_cast<int>(sorted.size());
    std::vector<std::vector<int>> lower(static_cast<std::size_t>(n + 1), std::vector<int>(static_cast<std::size_t>(k + 1), 0));
    std::vector<std::vector<double>> var(static_cast<std::size_t>(n + 1),
                                         std::vector<double>(static_cast<std::size_t>(k + 1), std::numeric_limits<double>::max()));
    for (int j = 1; j <= k; ++j) {
        lower[1][static_cast<std::size_t>(j)] = 1;
        var[1][static_cast<std::size_t>(j)] = 0.0;
    }
    for (int l = 2; l <= n; ++l) {
        double s1 = 0.0;
        double s2 = 0.0;
        double w = 0.0;
        double v = 0.0;
        for (int m = 1; m <= l; ++m) {
            const int i3 = l - m + 1;
            const double val = sorted[static_cast<std::size_t>(i3 - 1)];
            s2 += val * val;
            s1 += val;
            w += 1.0;
            v = s2 - (s1 * s1) / w;
            const int i4 = i3 - 1;
            if (i4 != 0) {
                for (int j = 2; j <= k; ++j) {
                    const double candidate = v + var[static_cast<std::size_t>(i4)][static_cast<std::size_t>(j - 1)];
                    if (var[static_cast<std::size_t>(l)][static_cast<std::size_t>(j)] >= candidate) {
                        lower[static_cast<std::size_t>(l)][static_cast<std::size_t>(j)] = i3;
                        var[static_cast<std::size_t>(l)][static_cast<std::size_t>(j)] = candidate;
                    }
                }
            }
        }
        lower[static_cast<std::size_t>(l)][1] = 1;
        var[static_cast<std::size_t>(l)][1] = v;
    }
    std::vector<double> breaks(static_cast<std::size_t>(k));
    breaks[static_cast<std::size_t>(k - 1)] = sorted.back();
    int top = n;
    for (int j = k; j >= 2; --j) {
        const int id = lower[static_cast<std::size_t>(top)][static_cast<std::size_t>(j)] - 2;
        breaks[static_cast<std::size_t>(j - 2)] = sorted[static_cast<std::size_t>(std::max(id, 0))];
        top = lower[static_cast<std::size_t>(top)][static_cast<std::size_t>(j)] - 1;
        if (top < 1) {
            top = 1;
        }
    }
    return breaks;
}

struct Stop {
    double t;
    Rgb c;
};

const std::map<std::string, std::vector<Stop>>& rampTable() {
    static const std::map<std::string, std::vector<Stop>> table{
        {"Viridis", {{0.0, {68, 1, 84}}, {0.25, {59, 82, 139}}, {0.5, {33, 145, 140}}, {0.75, {94, 201, 98}}, {1.0, {253, 231, 37}}}},
        {"Magma", {{0.0, {0, 0, 4}}, {0.25, {81, 18, 124}}, {0.5, {183, 55, 121}}, {0.75, {252, 137, 97}}, {1.0, {252, 253, 191}}}},
        {"Yellow-Orange-Red", {{0.0, {255, 255, 178}}, {0.33, {254, 204, 92}}, {0.66, {253, 141, 60}}, {1.0, {189, 0, 38}}}},
        {"Blues", {{0.0, {239, 243, 255}}, {0.5, {107, 174, 214}}, {1.0, {8, 69, 148}}}},
        {"Greens", {{0.0, {237, 248, 233}}, {0.5, {116, 196, 118}}, {1.0, {0, 90, 50}}}},
        {"Purples", {{0.0, {242, 240, 247}}, {0.5, {158, 154, 200}}, {1.0, {84, 39, 143}}}},
        {"Grays", {{0.0, {247, 247, 247}}, {1.0, {37, 37, 37}}}},
        {"Red-Yellow-Green", {{0.0, {215, 48, 39}}, {0.5, {255, 255, 191}}, {1.0, {26, 152, 80}}}},
        {"Red-Blue", {{0.0, {202, 0, 32}}, {0.5, {247, 247, 247}}, {1.0, {5, 113, 176}}}},
        {"Spectral", {{0.0, {158, 1, 66}}, {0.25, {244, 109, 67}}, {0.5, {255, 255, 191}}, {0.75, {102, 194, 165}}, {1.0, {94, 79, 162}}}},
        {"Terrain", {{0.0, {0, 104, 55}}, {0.3, {120, 198, 121}}, {0.55, {254, 224, 139}}, {0.8, {166, 97, 26}}, {1.0, {255, 255, 255}}}},
        {"Heat", {{0.0, {0, 0, 0}}, {0.35, {180, 20, 10}}, {0.7, {250, 160, 20}}, {1.0, {255, 255, 220}}}},
    };
    return table;
}

}

std::vector<double> classBreaks(std::vector<double> values, int classes, ClassMethod method) {
    values.erase(std::remove_if(values.begin(), values.end(), [](double v) { return !std::isfinite(v); }), values.end());
    if (values.empty() || classes <= 0) {
        return {};
    }
    std::sort(values.begin(), values.end());
    const double lo = values.front();
    const double hi = values.back();
    std::vector<double> breaks;
    const int k = classes;
    switch (method) {
        case ClassMethod::EqualInterval:
            for (int i = 1; i <= k; ++i) {
                breaks.push_back(lo + (hi - lo) * i / k);
            }
            break;
        case ClassMethod::Quantile:
            for (int i = 1; i <= k; ++i) {
                const auto at = static_cast<std::size_t>(
                    std::clamp(static_cast<long long>(std::ceil(static_cast<double>(values.size()) * static_cast<double>(i) / k)) - 1, 0LL,
                               static_cast<long long>(values.size()) - 1));
                breaks.push_back(values[at]);
            }
            break;
        case ClassMethod::NaturalBreaks: {
            std::vector<double> sample = values;
            constexpr std::size_t kMaxSample = 1500;
            if (sample.size() > kMaxSample) {
                std::vector<double> reduced;
                reduced.reserve(kMaxSample);
                for (std::size_t i = 0; i < kMaxSample; ++i) {
                    reduced.push_back(values[i * (values.size() - 1) / (kMaxSample - 1)]);
                }
                sample = std::move(reduced);
            }
            if (static_cast<int>(sample.size()) <= k) {
                breaks = sample;
            } else {
                breaks = jenks(sample, k);
            }
            break;
        }
        case ClassMethod::StandardDeviation: {
            const double mean = std::accumulate(values.begin(), values.end(), 0.0) / static_cast<double>(values.size());
            double sq = 0.0;
            for (double v : values) {
                sq += (v - mean) * (v - mean);
            }
            const double sd = std::sqrt(sq / static_cast<double>(values.size()));
            for (int i = 1; i < k; ++i) {
                breaks.push_back(std::clamp(mean + (i - k / 2.0) * sd, lo, hi));
            }
            breaks.push_back(hi);
            break;
        }
    }
    breaks.back() = hi;
    for (std::size_t i = 1; i < breaks.size(); ++i) {
        breaks[i] = std::max(breaks[i], breaks[i - 1]);
    }
    breaks.erase(std::unique(breaks.begin(), breaks.end()), breaks.end());
    return breaks;
}

int classOf(double value, const std::vector<double>& breaks) {
    for (std::size_t i = 0; i < breaks.size(); ++i) {
        if (value <= breaks[i]) {
            return static_cast<int>(i);
        }
    }
    return breaks.empty() ? -1 : static_cast<int>(breaks.size() - 1);
}

FieldStats fieldStats(const FeatureSet& set, int field, const std::vector<std::size_t>* only) {
    FieldStats s;
    if (field < 0 || static_cast<std::size_t>(field) >= set.fields.size()) {
        return s;
    }
    const auto f = static_cast<std::size_t>(field);
    const FieldType type = set.fields[f].type;
    s.numeric = type == FieldType::Integer || type == FieldType::Real;
    std::vector<double> numbers;
    std::vector<std::string> texts;
    const auto visit = [&](const Feature& feature) {
        ++s.count;
        const Value v = f < feature.values.size() ? feature.values[f] : Value{};
        if (isNull(v)) {
            ++s.nulls;
            return;
        }
        texts.push_back(toText(v));
        if (s.numeric) {
            if (const auto n = toNumber(v)) {
                numbers.push_back(*n);
            }
        }
    };
    if (only != nullptr) {
        for (std::size_t i : *only) {
            if (i < set.features.size()) {
                visit(set.features[i]);
            }
        }
    } else {
        for (const Feature& feature : set.features) {
            visit(feature);
        }
    }
    std::sort(texts.begin(), texts.end());
    s.unique = static_cast<std::size_t>(std::unique(texts.begin(), texts.end()) - texts.begin());
    if (!numbers.empty()) {
        std::sort(numbers.begin(), numbers.end());
        s.min = numbers.front();
        s.max = numbers.back();
        const double sum = std::accumulate(numbers.begin(), numbers.end(), 0.0);
        s.sum = sum;
        const double mean = sum / static_cast<double>(numbers.size());
        s.mean = mean;
        const std::size_t n = numbers.size();
        s.median = n % 2 == 1 ? numbers[n / 2] : (numbers[n / 2 - 1] + numbers[n / 2]) / 2.0;
        double sq = 0.0;
        for (double v : numbers) {
            sq += (v - mean) * (v - mean);
        }
        s.stddev = std::sqrt(sq / static_cast<double>(n));
    }
    return s;
}

std::vector<std::pair<Value, std::size_t>> uniqueValues(const FeatureSet& set, int field, std::size_t limit) {
    std::vector<std::pair<Value, std::size_t>> out;
    if (field < 0 || static_cast<std::size_t>(field) >= set.fields.size()) {
        return out;
    }
    const auto f = static_cast<std::size_t>(field);
    std::map<std::string, std::size_t> index;
    for (const Feature& feature : set.features) {
        const Value v = f < feature.values.size() ? feature.values[f] : Value{};
        const std::string key = isNull(v) ? std::string("\x01null") : toText(v);
        const auto it = index.find(key);
        if (it != index.end()) {
            ++out[it->second].second;
            continue;
        }
        if (out.size() >= limit) {
            continue;
        }
        index.emplace(key, out.size());
        out.emplace_back(v, 1);
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return compareValues(a.first, b.first) < 0; });
    return out;
}

std::vector<double> numericValues(const FeatureSet& set, int field) {
    std::vector<double> out;
    if (field < 0 || static_cast<std::size_t>(field) >= set.fields.size()) {
        return out;
    }
    const auto f = static_cast<std::size_t>(field);
    for (const Feature& feature : set.features) {
        if (f < feature.values.size()) {
            if (const auto n = toNumber(feature.values[f])) {
                out.push_back(*n);
            }
        }
    }
    return out;
}

const std::vector<std::string>& rampNames() {
    static const std::vector<std::string> names = [] {
        std::vector<std::string> n;
        for (const auto& [name, stops] : rampTable()) {
            n.push_back(name);
        }
        return n;
    }();
    return names;
}

std::vector<Rgb> ramp(const std::string& name, int n) {
    const auto& table = rampTable();
    auto it = table.find(name);
    if (it == table.end()) {
        it = table.find("Viridis");
    }
    const std::vector<Stop>& stops = it->second;
    std::vector<Rgb> out;
    for (int i = 0; i < n; ++i) {
        const double t = n <= 1 ? 0.5 : static_cast<double>(i) / (n - 1);
        std::size_t s = 0;
        while (s + 1 < stops.size() - 1 && t > stops[s + 1].t) {
            ++s;
        }
        const Stop& a = stops[s];
        const Stop& b = stops[std::min(s + 1, stops.size() - 1)];
        const double u = b.t > a.t ? std::clamp((t - a.t) / (b.t - a.t), 0.0, 1.0) : 0.0;
        const auto mix = [u](std::uint8_t x, std::uint8_t y) {
            return static_cast<std::uint8_t>(std::lround(x + (y - x) * u));
        };
        out.push_back(Rgb{mix(a.c.r, b.c.r), mix(a.c.g, b.c.g), mix(a.c.b, b.c.b)});
    }
    return out;
}

Rgb categoryColour(std::size_t index) {
    static constexpr std::array<Rgb, 20> palette{{
        {78, 121, 167},  {242, 142, 43}, {225, 87, 89},   {118, 183, 178}, {89, 161, 79},
        {237, 201, 72},  {176, 122, 161}, {255, 157, 167}, {156, 117, 95},  {186, 176, 172},
        {31, 119, 180},  {255, 127, 14}, {44, 160, 44},   {214, 39, 40},   {148, 103, 189},
        {140, 86, 75},   {227, 119, 194}, {127, 127, 127}, {188, 189, 34},  {23, 190, 207},
    }};
    return palette[index % palette.size()];
}

double lengthM(const Geometry& g) {
    double total = 0.0;
    if (g.type == GeomType::Line) {
        for (const Path& p : g.paths) {
            total += pathLength(p);
        }
    }
    return total;
}

double areaSqM(const Geometry& g) {
    double total = 0.0;
    for (const Polygon& poly : g.polygons) {
        if (poly.empty()) {
            continue;
        }
        double a = ringArea(poly.front());
        for (std::size_t i = 1; i < poly.size(); ++i) {
            a -= ringArea(poly[i]);
        }
        total += std::max(a, 0.0);
    }
    return total;
}

double perimeterM(const Geometry& g) {
    double total = 0.0;
    for (const Polygon& poly : g.polygons) {
        for (const Path& ring : poly) {
            total += ringLength(ring);
        }
    }
    return total;
}

std::optional<Coord> centroid(const Geometry& g) {
    const Bounds b = boundsOf(g);
    if (!b.valid()) {
        return std::nullopt;
    }
    const Local local((b.west + b.east) / 2.0, (b.south + b.north) / 2.0);
    if (g.type == GeomType::Polygon) {
        double cx = 0.0;
        double cy = 0.0;
        double area = 0.0;
        for (const Polygon& poly : g.polygons) {
            for (std::size_t r = 0; r < poly.size(); ++r) {
                const Path& ring = poly[r];
                const double sign = r == 0 ? 1.0 : -1.0;
                double ringA = 0.0;
                double rx = 0.0;
                double ry = 0.0;
                for (std::size_t i = 0; i < ring.size(); ++i) {
                    const auto [x0, y0] = local.to(ring[i]);
                    const auto [x1, y1] = local.to(ring[(i + 1) % ring.size()]);
                    const double cross = x0 * y1 - x1 * y0;
                    ringA += cross;
                    rx += (x0 + x1) * cross;
                    ry += (y0 + y1) * cross;
                }
                if (std::abs(ringA) < 1e-12) {
                    continue;
                }
                const double s = (ringA < 0 ? -1.0 : 1.0) * sign;
                area += s * ringA / 2.0;
                cx += s * rx / 6.0;
                cy += s * ry / 6.0;
            }
        }
        if (std::abs(area) > 1e-9) {
            return local.from(cx / area, cy / area);
        }
    }
    if (g.type == GeomType::Line) {
        double total = 0.0;
        double cx = 0.0;
        double cy = 0.0;
        for (const Path& p : g.paths) {
            for (std::size_t i = 1; i < p.size(); ++i) {
                const auto [x0, y0] = local.to(p[i - 1]);
                const auto [x1, y1] = local.to(p[i]);
                const double len = std::hypot(x1 - x0, y1 - y0);
                total += len;
                cx += (x0 + x1) / 2.0 * len;
                cy += (y0 + y1) / 2.0 * len;
            }
        }
        if (total > 0.0) {
            return local.from(cx / total, cy / total);
        }
    }
    const std::vector<Coord> vertices = verticesOf(g);
    if (vertices.empty()) {
        return std::nullopt;
    }
    double sx = 0.0;
    double sy = 0.0;
    for (const Coord& c : vertices) {
        sx += c.lon;
        sy += c.lat;
    }
    return Coord{sx / static_cast<double>(vertices.size()), sy / static_cast<double>(vertices.size())};
}

std::optional<Coord> labelPoint(const Geometry& g) {
    if (g.type == GeomType::Point) {
        for (const Path& p : g.paths) {
            if (!p.empty()) {
                return p.front();
            }
        }
        return std::nullopt;
    }
    if (g.type == GeomType::Line) {
        const Path* longest = nullptr;
        double best = -1.0;
        for (const Path& p : g.paths) {
            const double len = pathLength(p);
            if (len > best) {
                best = len;
                longest = &p;
            }
        }
        if (longest == nullptr || longest->empty()) {
            return std::nullopt;
        }
        double half = best / 2.0;
        for (std::size_t i = 1; i < longest->size(); ++i) {
            const double seg = haversine((*longest)[i - 1], (*longest)[i]);
            if (half <= seg && seg > 0.0) {
                return interpolate((*longest)[i - 1], (*longest)[i], half / seg);
            }
            half -= seg;
        }
        return longest->front();
    }
    if (g.type == GeomType::Polygon) {
        const auto c = centroid(g);
        if (c && pointInGeometry(g, c->lon, c->lat)) {
            return c;
        }
        const Polygon* largest = nullptr;
        double best = -1.0;
        for (const Polygon& poly : g.polygons) {
            if (poly.empty()) {
                continue;
            }
            const double a = ringArea(poly.front());
            if (a > best) {
                best = a;
                largest = &poly;
            }
        }
        if (largest == nullptr) {
            return c;
        }
        Geometry one;
        one.type = GeomType::Polygon;
        one.polygons.push_back(*largest);
        const Bounds b = boundsOf(one);
        const Local local((b.west + b.east) / 2.0, (b.south + b.north) / 2.0);
        std::optional<Coord> bestPoint;
        double bestDistance = -1.0;
        constexpr int kSteps = 24;
        for (int i = 1; i < kSteps; ++i) {
            for (int j = 1; j < kSteps; ++j) {
                const double lon = b.west + (b.east - b.west) * i / kSteps;
                const double lat = b.south + (b.north - b.south) * j / kSteps;
                if (!pointInPolygon(*largest, lon, lat)) {
                    continue;
                }
                const auto [px, py] = local.to(Coord{lon, lat});
                double nearest = std::numeric_limits<double>::max();
                for (const Path& ring : *largest) {
                    for (std::size_t k = 0; k < ring.size(); ++k) {
                        const auto [ax, ay] = local.to(ring[k]);
                        const auto [bx, by] = local.to(ring[(k + 1) % ring.size()]);
                        nearest = std::min(nearest, segmentDistance(px, py, ax, ay, bx, by));
                    }
                }
                if (nearest > bestDistance) {
                    bestDistance = nearest;
                    bestPoint = Coord{lon, lat};
                }
            }
        }
        return bestPoint ? bestPoint : c;
    }
    return std::nullopt;
}

bool pointInPolygon(const Polygon& polygon, double lon, double lat) {
    if (polygon.empty() || !ringContains(polygon.front(), lon, lat)) {
        return false;
    }
    for (std::size_t i = 1; i < polygon.size(); ++i) {
        if (ringContains(polygon[i], lon, lat)) {
            return false;
        }
    }
    return true;
}

bool pointInGeometry(const Geometry& g, double lon, double lat) {
    for (const Polygon& poly : g.polygons) {
        if (pointInPolygon(poly, lon, lat)) {
            return true;
        }
    }
    return false;
}

double distanceToGeometryM(const Geometry& g, double lon, double lat) {
    if (g.type == GeomType::Polygon && pointInGeometry(g, lon, lat)) {
        return 0.0;
    }
    const Local local(lon, lat);
    double best = std::numeric_limits<double>::max();
    if (g.type == GeomType::Point) {
        for (const Path& p : g.paths) {
            for (const Coord& c : p) {
                const auto [x, y] = local.to(c);
                best = std::min(best, std::hypot(x, y));
            }
        }
        return best;
    }
    for (const auto& [a, b] : edgesOf(g)) {
        const auto [ax, ay] = local.to(a);
        const auto [bx, by] = local.to(b);
        best = std::min(best, segmentDistance(0.0, 0.0, ax, ay, bx, by));
    }
    for (const Path& p : g.paths) {
        if (p.size() == 1) {
            const auto [x, y] = local.to(p.front());
            best = std::min(best, std::hypot(x, y));
        }
    }
    return best;
}

Geometry simplify(const Geometry& g, double toleranceM) {
    Geometry out = g;
    for (Path& p : out.paths) {
        if (g.type == GeomType::Line) {
            p = simplifyPath(p, toleranceM, 2);
        }
    }
    for (Polygon& poly : out.polygons) {
        for (Path& ring : poly) {
            ring = simplifyPath(ring, toleranceM, 4);
        }
    }
    return out;
}

Geometry densify(const Geometry& g, double stepM) {
    Geometry out = g;
    if (g.type == GeomType::Line) {
        for (Path& p : out.paths) {
            p = densifyPath(p, stepM, false);
        }
    }
    for (Polygon& poly : out.polygons) {
        for (Path& ring : poly) {
            ring = densifyPath(ring, stepM, true);
        }
    }
    return out;
}

Coord destination(double lon, double lat, double bearingDeg, double distanceM) {
    const double d = distanceM / kRadiusM;
    const double b = rad(bearingDeg);
    const double p1 = rad(lat);
    const double l1 = rad(lon);
    const double p2 = std::asin(std::sin(p1) * std::cos(d) + std::cos(p1) * std::sin(d) * std::cos(b));
    const double l2 = l1 + std::atan2(std::sin(b) * std::sin(d) * std::cos(p1), std::cos(d) - std::sin(p1) * std::sin(p2));
    double outLon = deg(l2);
    while (outLon > 180.0) {
        outLon -= 360.0;
    }
    while (outLon < -180.0) {
        outLon += 360.0;
    }
    return Coord{outLon, deg(p2)};
}

Path circle(double lon, double lat, double radiusM, int segments) {
    Path ring;
    segments = std::max(segments, 8);
    for (int i = 0; i < segments; ++i) {
        ring.push_back(destination(lon, lat, 360.0 * i / segments, radiusM));
    }
    return ring;
}

Path sector(double lon, double lat, double radiusM, double fromDeg, double toDeg, int segments) {
    Path ring;
    ring.push_back(Coord{lon, lat});
    double span = toDeg - fromDeg;
    while (span <= 0.0) {
        span += 360.0;
    }
    segments = std::max(segments, 4);
    for (int i = 0; i <= segments; ++i) {
        ring.push_back(destination(lon, lat, fromDeg + span * i / segments, radiusM));
    }
    return ring;
}

FeatureSet makeGrid(const Bounds& bounds, double cellM, GridShape shape, const std::string& name) {
    FeatureSet set;
    set.name = name;
    set.geomType = GeomType::Polygon;
    set.fields = {Field{"cell", FieldType::String}, Field{"row", FieldType::Integer}, Field{"col", FieldType::Integer}};
    if (!bounds.valid() || cellM <= 0.0) {
        return set;
    }
    const double midLat = (bounds.south + bounds.north) / 2.0;
    const double dLat = cellM / kMetresPerDegree;
    const double dLon = cellM / (kMetresPerDegree * std::max(std::cos(rad(midLat)), 1e-6));
    const auto colName = [](long long c) {
        std::string s;
        long long n = c;
        do {
            s.insert(s.begin(), static_cast<char>('A' + n % 26));
            n = n / 26 - 1;
        } while (n >= 0);
        return s;
    };
    constexpr long long kMaxCells = 40000;
    std::int64_t id = 1;
    if (shape == GridShape::Square) {
        const auto cols = static_cast<long long>(std::ceil((bounds.east - bounds.west) / dLon));
        const auto rows = static_cast<long long>(std::ceil((bounds.north - bounds.south) / dLat));
        if (cols * rows > kMaxCells || cols <= 0 || rows <= 0) {
            return set;
        }
        for (long long r = 0; r < rows; ++r) {
            for (long long c = 0; c < cols; ++c) {
                const double w = bounds.west + static_cast<double>(c) * dLon;
                const double n = bounds.north - static_cast<double>(r) * dLat;
                Feature f;
                f.id = id++;
                f.geometry = Geometry::polygon(Path{Coord{w, n}, Coord{w + dLon, n}, Coord{w + dLon, n - dLat}, Coord{w, n - dLat}});
                f.values = {colName(c) + std::to_string(r + 1), static_cast<std::int64_t>(r + 1),
                            static_cast<std::int64_t>(c + 1)};
                set.features.push_back(std::move(f));
            }
        }
        return set;
    }
    const double size = cellM / std::sqrt(3.0);
    const double hx = size * 1.5;
    const double hy = cellM;
    const double stepLon = hx / (kMetresPerDegree * std::max(std::cos(rad(midLat)), 1e-6));
    const double stepLat = hy / kMetresPerDegree;
    const auto cols = static_cast<long long>(std::ceil((bounds.east - bounds.west) / stepLon)) + 1;
    const auto rows = static_cast<long long>(std::ceil((bounds.north - bounds.south) / stepLat)) + 1;
    if (cols * rows > kMaxCells || cols <= 0 || rows <= 0) {
        return set;
    }
    const double sizeLon = size / (kMetresPerDegree * std::max(std::cos(rad(midLat)), 1e-6));
    const double halfLat = hy / 2.0 / kMetresPerDegree;
    for (long long c = 0; c < cols; ++c) {
        for (long long r = 0; r < rows; ++r) {
            const double cx = bounds.west + static_cast<double>(c) * stepLon;
            const double cy = bounds.north - static_cast<double>(r) * stepLat - ((c % 2 != 0) ? halfLat : 0.0);
            Path ring;
            for (int k = 0; k < 6; ++k) {
                const double a = rad(60.0 * k);
                ring.push_back(Coord{cx + sizeLon * std::cos(a), cy + halfLat * std::sin(a) / std::sin(rad(60.0))});
            }
            Feature f;
            f.id = id++;
            f.geometry = Geometry::polygon(ring);
            f.values = {colName(c) + std::to_string(r + 1), static_cast<std::int64_t>(r + 1),
                        static_cast<std::int64_t>(c + 1)};
            set.features.push_back(std::move(f));
        }
    }
    return set;
}

FeatureSet rangeRings(double lon, double lat, const std::vector<double>& radiiM, int segments, const std::string& name) {
    FeatureSet set;
    set.name = name;
    set.geomType = GeomType::Line;
    set.fields = {Field{"radius_m", FieldType::Real}};
    std::int64_t id = 1;
    for (double r : radiiM) {
        if (r <= 0.0) {
            continue;
        }
        Path ring = circle(lon, lat, r, segments);
        ring.push_back(ring.front());
        Feature f;
        f.id = id++;
        f.geometry = Geometry::line(std::move(ring));
        f.values = {r};
        set.features.push_back(std::move(f));
    }
    return set;
}

std::vector<std::size_t> selectByBox(const FeatureSet& set, const Bounds& box) {
    Geometry area = Geometry::polygon(
        Path{Coord{box.west, box.south}, Coord{box.east, box.south}, Coord{box.east, box.north}, Coord{box.west, box.north}});
    return selectWithin(set, area);
}

std::vector<std::size_t> selectWithin(const FeatureSet& set, const Geometry& area) {
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < set.features.size(); ++i) {
        if (geometriesIntersect(set.features[i].geometry, area)) {
            out.push_back(i);
        }
    }
    return out;
}

FeatureSet pointsInPolygonCount(const FeatureSet& polygons, const FeatureSet& points, const std::string& countField) {
    FeatureSet out = polygons;
    out.name = polygons.name + " counts";
    const int field = out.addField(countField, FieldType::Integer);
    for (Feature& poly : out.features) {
        const Bounds b = boundsOf(poly.geometry);
        std::int64_t count = 0;
        for (const Feature& pt : points.features) {
            for (const Path& p : pt.geometry.paths) {
                for (const Coord& c : p) {
                    if (b.contains(c.lon, c.lat) && pointInGeometry(poly.geometry, c.lon, c.lat)) {
                        ++count;
                    }
                }
            }
        }
        poly.values.resize(out.fields.size());
        poly.values[static_cast<std::size_t>(field)] = count;
    }
    return out;
}

FeatureSet centroids(const FeatureSet& set) {
    FeatureSet out;
    out.name = set.name + " centroids";
    out.geomType = GeomType::Point;
    out.fields = set.fields;
    for (const Feature& f : set.features) {
        if (const auto c = centroid(f.geometry)) {
            Feature p = f;
            p.geometry = Geometry::point(c->lon, c->lat);
            out.features.push_back(std::move(p));
        }
    }
    return out;
}

FeatureSet boundingBoxes(const FeatureSet& set) {
    FeatureSet out;
    out.name = set.name + " envelopes";
    out.geomType = GeomType::Polygon;
    out.fields = set.fields;
    for (const Feature& f : set.features) {
        const Bounds b = boundsOf(f.geometry);
        if (!b.valid()) {
            continue;
        }
        Feature p = f;
        p.geometry = Geometry::polygon(
            Path{Coord{b.west, b.south}, Coord{b.east, b.south}, Coord{b.east, b.north}, Coord{b.west, b.north}});
        out.features.push_back(std::move(p));
    }
    return out;
}

FeatureSet verticesToPoints(const FeatureSet& set) {
    FeatureSet out;
    out.name = set.name + " vertices";
    out.geomType = GeomType::Point;
    out.fields = set.fields;
    const int part = out.addField("vertex", FieldType::Integer);
    std::int64_t id = 1;
    for (const Feature& f : set.features) {
        std::int64_t n = 0;
        for (const Coord& c : verticesOf(f.geometry)) {
            Feature p;
            p.id = id++;
            p.geometry = Geometry::point(c.lon, c.lat);
            p.values = f.values;
            p.values.resize(out.fields.size());
            p.values[static_cast<std::size_t>(part)] = ++n;
            out.features.push_back(std::move(p));
        }
    }
    return out;
}

FeatureSet linesToPolygons(const FeatureSet& set) {
    FeatureSet out;
    out.name = set.name + " polygons";
    out.geomType = GeomType::Polygon;
    out.fields = set.fields;
    for (const Feature& f : set.features) {
        Feature p = f;
        p.geometry = Geometry{};
        p.geometry.type = GeomType::Polygon;
        for (const Path& path : f.geometry.paths) {
            if (path.size() >= 3) {
                p.geometry.polygons.push_back(Polygon{path});
            }
        }
        if (!p.geometry.polygons.empty()) {
            out.features.push_back(std::move(p));
        }
    }
    return out;
}

FeatureSet polygonsToLines(const FeatureSet& set) {
    FeatureSet out;
    out.name = set.name + " outlines";
    out.geomType = GeomType::Line;
    out.fields = set.fields;
    for (const Feature& f : set.features) {
        Feature p = f;
        p.geometry = Geometry{};
        p.geometry.type = GeomType::Line;
        for (const Polygon& poly : f.geometry.polygons) {
            for (Path ring : poly) {
                if (!ring.empty()) {
                    ring.push_back(ring.front());
                    p.geometry.paths.push_back(std::move(ring));
                }
            }
        }
        if (!p.geometry.paths.empty()) {
            out.features.push_back(std::move(p));
        }
    }
    return out;
}

FeatureSet addGeometryAttributes(FeatureSet set, bool metric) {
    const double lengthFactor = metric ? 1.0 / 1000.0 : 1.0 / 1609.344;
    const double areaFactor = metric ? 1.0 / 1.0e6 : 1.0 / 4046.8564224;
    const std::string lengthName = metric ? "length_km" : "length_mi";
    const std::string areaName = metric ? "area_km2" : "area_acres";
    const std::string perimeterName = metric ? "perim_km" : "perim_mi";
    int length = -1;
    int area = -1;
    int perimeter = -1;
    int lonField = -1;
    int latField = -1;
    if (set.geomType == GeomType::Line) {
        length = set.addField(lengthName, FieldType::Real);
    } else if (set.geomType == GeomType::Polygon) {
        area = set.addField(areaName, FieldType::Real);
        perimeter = set.addField(perimeterName, FieldType::Real);
    }
    lonField = set.addField("x_lon", FieldType::Real);
    latField = set.addField("y_lat", FieldType::Real);
    for (Feature& f : set.features) {
        f.values.resize(set.fields.size());
        if (length >= 0) {
            f.values[static_cast<std::size_t>(length)] = lengthM(f.geometry) * lengthFactor;
        }
        if (area >= 0) {
            f.values[static_cast<std::size_t>(area)] = areaSqM(f.geometry) * areaFactor;
            f.values[static_cast<std::size_t>(perimeter)] = perimeterM(f.geometry) * lengthFactor;
        }
        if (const auto c = centroid(f.geometry)) {
            f.values[static_cast<std::size_t>(lonField)] = c->lon;
            f.values[static_cast<std::size_t>(latField)] = c->lat;
        }
    }
    return set;
}

std::optional<std::size_t> nearestFeature(const FeatureSet& set, double lon, double lat, double maxM) {
    std::optional<std::size_t> best;
    double bestDistance = maxM;
    const double pad = maxM / kMetresPerDegree;
    const double padLon = pad / std::max(std::cos(rad(lat)), 1e-6);
    for (std::size_t i = 0; i < set.features.size(); ++i) {
        const Bounds b = boundsOf(set.features[i].geometry);
        if (!b.valid() || lon < b.west - padLon || lon > b.east + padLon || lat < b.south - pad || lat > b.north + pad) {
            continue;
        }
        const double d = distanceToGeometryM(set.features[i].geometry, lon, lat);
        if (d <= bestDistance) {
            bestDistance = d;
            best = i;
        }
    }
    return best;
}

}
