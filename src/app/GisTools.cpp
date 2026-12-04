#include "GisTools.h"

#include <QLocale>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>
#include <limits>

#include "sa/geo/CoordParse.h"
#include "sa/gis/Analysis.h"
#include "sa/gis/Geoprocess.h"
#include "sa/map/MapFacade.h"

namespace sa::app {
namespace {

using gis::GeomType;

const QStringList kUnits{QStringLiteral("Meters"), QStringLiteral("Kilometers"), QStringLiteral("Feet"),
                         QStringLiteral("Miles"), QStringLiteral("Nautical miles")};
const QStringList kResolutions{QStringLiteral("Draft (256 cells)"), QStringLiteral("Standard (512 cells)"),
                               QStringLiteral("Fine (1024 cells)")};

ToolParam layer(const QString& key, const QString& label, std::vector<GeomType> accepts = {}, bool optional = false) {
    ToolParam p;
    p.kind = ParamKind::Layer;
    p.key = key;
    p.label = label;
    p.accepts = std::move(accepts);
    p.optional = optional;
    p.noneText = key == QLatin1String("extent") ? QStringLiteral("The current view") : QStringLiteral("(none)");
    return p;
}

ToolParam field(const QString& key, const QString& label, const QString& of, bool numeric, bool optional = false) {
    ToolParam p;
    p.kind = ParamKind::Field;
    p.key = key;
    p.label = label;
    p.fieldOf = of;
    p.numericField = numeric;
    p.optional = optional;
    return p;
}

ToolParam number(const QString& key, const QString& label, double value, double min, double max, int decimals = 2,
                 const QString& suffix = QString()) {
    ToolParam p;
    p.kind = ParamKind::Number;
    p.key = key;
    p.label = label;
    p.value = value;
    p.min = min;
    p.max = max;
    p.decimals = decimals;
    p.suffix = suffix;
    return p;
}

ToolParam integer(const QString& key, const QString& label, int value, int min, int max) {
    ToolParam p;
    p.kind = ParamKind::Integer;
    p.key = key;
    p.label = label;
    p.value = value;
    p.min = min;
    p.max = max;
    return p;
}

ToolParam choice(const QString& key, const QString& label, const QStringList& choices, int index = 0) {
    ToolParam p;
    p.kind = ParamKind::Choice;
    p.key = key;
    p.label = label;
    p.choices = choices;
    p.value = index;
    return p;
}

ToolParam flag(const QString& key, const QString& label, bool on) {
    ToolParam p;
    p.kind = ParamKind::Bool;
    p.key = key;
    p.label = label;
    p.flag = on;
    return p;
}

ToolParam text(const QString& key, const QString& label, const QString& value, const QString& help = QString()) {
    ToolParam p;
    p.kind = ParamKind::Text;
    p.key = key;
    p.label = label;
    p.text = value;
    p.help = help;
    return p;
}

ToolParam point(const QString& key, const QString& label) {
    ToolParam p;
    p.kind = ParamKind::Point;
    p.key = key;
    p.label = label;
    return p;
}

ToolOutput fail(const QString& why) {
    ToolOutput out;
    out.error = why;
    return out;
}

ToolOutput from(gis::ToolResult r) {
    ToolOutput out;
    if (!r.error.empty()) {
        out.error = QString::fromStdString(r.error);
        return out;
    }
    if (r.output) {
        out.layers.push_back(std::move(*r.output));
    }
    for (const std::string& n : r.notes) {
        out.report += QString::fromStdString(n) + QLatin1Char('\n');
    }
    return out;
}

const gis::FeatureSet* chosenFeatures(const ToolInput& in, const QString& key, gis::FeatureSet& scratch) {
    const gis::FeatureSet* set = in.layer(key);
    if (set == nullptr) {
        return nullptr;
    }
    const auto sel = in.selections.find(key);
    if (sel == in.selections.end() || sel->second.empty()) {
        return set;
    }
    scratch = *set;
    scratch.features.clear();
    for (std::size_t i : sel->second) {
        if (i < set->features.size()) {
            scratch.features.push_back(set->features[i]);
        }
    }
    return &scratch;
}

std::optional<gis::Bounds> region(const ToolInput& in, const QString& key) {
    if (const gis::FeatureSet* set = in.layer(key)) {
        gis::Bounds b = set->bounds();
        if (b.valid()) {
            const double padX = std::max((b.east - b.west) * 0.03, 0.001);
            const double padY = std::max((b.north - b.south) * 0.03, 0.001);
            b.west -= padX;
            b.east += padX;
            b.south -= padY;
            b.north += padY;
            return b;
        }
    }
    return in.view;
}

int cellsOf(const ToolInput& in) {
    switch (in.integer(QStringLiteral("resolution"))) {
        case 0:
            return 256;
        case 2:
            return 1024;
        default:
            return 512;
    }
}

RasterOutput raster(const QString& name, const gis::Grid& grid, const QString& ramp, double lo, double hi,
                    const QString& units, std::uint8_t alpha = 230) {
    RasterOutput r;
    r.name = name;
    r.grid = grid;
    r.ramp = ramp;
    r.lo = lo;
    r.hi = hi;
    r.units = units;
    r.image = gis::colourise(grid, gis::ramp(ramp.toStdString(), 64), lo, hi, alpha);
    return r;
}

LayerStyle lineStyle(const QColor& c, double width) {
    LayerStyle s = defaultStyle(GeomType::Line, 0);
    s.symbol.stroke = c;
    s.symbol.width = width;
    return s;
}

LayerStyle areaStyle(const QColor& c, int alpha) {
    LayerStyle s = defaultStyle(GeomType::Polygon, 0);
    s.symbol.stroke = c;
    QColor f = c;
    f.setAlpha(alpha);
    s.symbol.fill = f;
    return s;
}

std::vector<double> parseList(const QString& text, double factor) {
    std::vector<double> out;
    for (const QString& part : text.split(QRegularExpression(QStringLiteral("[,;\\s]+")), Qt::SkipEmptyParts)) {
        bool ok = false;
        const double v = QLocale::c().toDouble(part, &ok);
        if (ok && v > 0.0) {
            out.push_back(v * factor);
        }
    }
    return out;
}

ToolOutput surface(const ToolInput& in, gis::Surface kind) {
    if (in.engine == nullptr) {
        return fail(QStringLiteral("no elevation is available"));
    }
    const auto box = region(in, QStringLiteral("extent"));
    if (!box) {
        return fail(QStringLiteral("the view shows no ground to analyze; tilt down or zoom in"));
    }
    const gis::Grid dem = sampleElevation(*in.engine, *box, cellsOf(in));
    if (!gis::gridRange(dem)) {
        return fail(QStringLiteral("no elevation could be read for the area"));
    }
    ToolOutput out;
    const double z = std::max(in.number(QStringLiteral("zFactor")), 0.01);
    switch (kind) {
        case gis::Surface::Hillshade: {
            const gis::Grid g = gis::derive(dem, kind, in.number(QStringLiteral("azimuth")),
                                            in.number(QStringLiteral("altitude")), z);
            RasterOutput r;
            r.name = QStringLiteral("Hillshade");
            r.grid = g;
            r.ramp = QStringLiteral("Grays");
            r.lo = 0;
            r.hi = 255;
            r.image.width = g.width;
            r.image.height = g.height;
            r.image.rgba.assign(static_cast<std::size_t>(g.width) * static_cast<std::size_t>(g.height) * 4, 0);
            for (std::size_t i = 0; i < g.values.size(); ++i) {
                const float v = g.values[i];
                if (std::isnan(v)) {
                    continue;
                }
                const double lit = std::clamp(v / 255.0, 0.0, 1.0);
                if (lit >= 0.7) {
                    r.image.rgba[i * 4] = 255;
                    r.image.rgba[i * 4 + 1] = 255;
                    r.image.rgba[i * 4 + 2] = 255;
                    r.image.rgba[i * 4 + 3] = static_cast<std::uint8_t>(std::lround((lit - 0.7) / 0.3 * 90.0));
                } else {
                    r.image.rgba[i * 4 + 3] = static_cast<std::uint8_t>(std::lround((0.7 - lit) / 0.7 * 210.0));
                }
            }
            out.rasters.push_back(std::move(r));
            break;
        }
        case gis::Surface::Slope: {
            const gis::Grid g = gis::derive(dem, kind, 315, 45, z);
            out.rasters.push_back(raster(QStringLiteral("Slope"), g, QStringLiteral("Yellow-Orange-Red"), 0, 60, QStringLiteral("°")));
            break;
        }
        case gis::Surface::Aspect: {
            const gis::Grid g = gis::derive(dem, kind, 315, 45, z);
            RasterOutput r;
            r.name = QStringLiteral("Aspect");
            r.grid = g;
            r.lo = 0;
            r.hi = 360;
            r.units = QStringLiteral("°");
            r.ramp = QStringLiteral("Compass");
            const std::vector<gis::Rgb> wheel{{230, 60, 60},  {245, 150, 50}, {240, 225, 70},  {110, 200, 90},
                                              {70, 200, 210}, {70, 120, 230}, {150, 90, 220},  {220, 80, 190},
                                              {230, 60, 60}};
            r.image = gis::colourise(g, wheel, 0.0, 360.0, 220);
            out.rasters.push_back(std::move(r));
            break;
        }
        case gis::Surface::Roughness:
        case gis::Surface::Tri: {
            const gis::Grid g = gis::derive(dem, kind, 315, 45, z);
            const auto range = gis::gridRange(g);
            out.rasters.push_back(raster(QString::fromLatin1(gis::surfaceName(kind)), g, QStringLiteral("Magma"), 0,
                                         range ? range->hi : 1.0, QStringLiteral("m")));
            break;
        }
        case gis::Surface::Tpi:
        case gis::Surface::Curvature: {
            const gis::Grid g = gis::derive(dem, kind, 315, 45, z);
            const auto range = gis::gridRange(g);
            const double m = range ? std::max(std::abs(range->lo), std::abs(range->hi)) : 1.0;
            out.rasters.push_back(raster(QString::fromLatin1(gis::surfaceName(kind)), g, QStringLiteral("Red-Blue"), -m, m,
                                         kind == gis::Surface::Tpi ? QStringLiteral("m") : QString()));
            break;
        }
    }
    return out;
}

std::vector<ToolSpec> buildRegistry() {
    std::vector<ToolSpec> tools;
    const std::vector<GeomType> areas{GeomType::Polygon};
    const std::vector<GeomType> points{GeomType::Point};
    const std::vector<GeomType> lines{GeomType::Line};
    const std::vector<GeomType> spatial{GeomType::Point, GeomType::Line, GeomType::Polygon};

    tools.push_back({QStringLiteral("buffer"), QStringLiteral("Buffer"), QStringLiteral("Overlay"), QStringLiteral("adjust"),
                     QStringLiteral("Areas within a distance of every feature, measured on the ground. Uses the selected "
                                    "features when there are any."),
                     {layer(QStringLiteral("input"), QStringLiteral("Input layer"), spatial),
                      number(QStringLiteral("distance"), QStringLiteral("Distance"), 500, 0.001, 1.0e7, 3),
                      choice(QStringLiteral("unit"), QStringLiteral("Units"), kUnits),
                      flag(QStringLiteral("dissolve"), QStringLiteral("Dissolve into one area"), false),
                      integer(QStringLiteral("segments"), QStringLiteral("Segments per quarter circle"), 16, 2, 64)},
                     false,
                     [](const ToolInput& in) {
                         gis::FeatureSet scratch;
                         const gis::FeatureSet* input = chosenFeatures(in, QStringLiteral("input"), scratch);
                         const double d = in.number(QStringLiteral("distance")) *
                                          unitFactor(kUnits.value(in.integer(QStringLiteral("unit"))));
                         ToolOutput out = from(gis::buffer(*input, d, in.integer(QStringLiteral("segments")),
                                                           in.flag(QStringLiteral("dissolve"))));
                         out.styles.push_back(areaStyle(QColor(0x38, 0xBD, 0xF8), 60));
                         return out;
                     }});
    tools.push_back({QStringLiteral("clip"), QStringLiteral("Clip"), QStringLiteral("Overlay"), QStringLiteral("content_cut"),
                     QStringLiteral("The parts of the input inside the clip layer's areas."),
                     {layer(QStringLiteral("input"), QStringLiteral("Input layer"), spatial),
                      layer(QStringLiteral("clip"), QStringLiteral("Clip areas"), areas)},
                     false,
                     [](const ToolInput& in) {
                         gis::FeatureSet scratch;
                         return from(gis::clip(*in.layer(QStringLiteral("input")),
                                               *chosenFeatures(in, QStringLiteral("clip"), scratch)));
                     }});
    tools.push_back({QStringLiteral("erase"), QStringLiteral("Erase"), QStringLiteral("Overlay"), QStringLiteral("layers_clear"),
                     QStringLiteral("The parts of the input outside the erase layer's areas."),
                     {layer(QStringLiteral("input"), QStringLiteral("Input layer"), spatial),
                      layer(QStringLiteral("erase"), QStringLiteral("Erase areas"), areas)},
                     false,
                     [](const ToolInput& in) {
                         gis::FeatureSet scratch;
                         return from(gis::erase(*in.layer(QStringLiteral("input")),
                                                *chosenFeatures(in, QStringLiteral("erase"), scratch)));
                     }});
    tools.push_back({QStringLiteral("intersect"), QStringLiteral("Intersect"), QStringLiteral("Overlay"),
                     QStringLiteral("join_inner"),
                     QStringLiteral("Where two layers overlap, with the fields of both."),
                     {layer(QStringLiteral("a"), QStringLiteral("First layer"), spatial),
                      layer(QStringLiteral("b"), QStringLiteral("Second layer"), spatial)},
                     false,
                     [](const ToolInput& in) {
                         return from(gis::intersect(*in.layer(QStringLiteral("a")), *in.layer(QStringLiteral("b"))));
                     }});
    tools.push_back({QStringLiteral("union"), QStringLiteral("Union"), QStringLiteral("Overlay"), QStringLiteral("join"),
                     QStringLiteral("Every piece of two area layers: where they overlap and where each stands alone."),
                     {layer(QStringLiteral("a"), QStringLiteral("First areas"), areas),
                      layer(QStringLiteral("b"), QStringLiteral("Second areas"), areas)},
                     false,
                     [](const ToolInput& in) {
                         return from(gis::unionOverlay(*in.layer(QStringLiteral("a")), *in.layer(QStringLiteral("b"))));
                     }});
    tools.push_back({QStringLiteral("dissolve"), QStringLiteral("Dissolve"), QStringLiteral("Overlay"), QStringLiteral("merge"),
                     QStringLiteral("Merge features that share a value, or all of them, into one."),
                     {layer(QStringLiteral("input"), QStringLiteral("Input layer"), spatial),
                      field(QStringLiteral("field"), QStringLiteral("Dissolve field"), QStringLiteral("input"), false, true)},
                     false,
                     [](const ToolInput& in) {
                         return from(gis::dissolve(*in.layer(QStringLiteral("input")),
                                                   in.fieldIndex(QStringLiteral("input"), QStringLiteral("field"))));
                     }});
    tools.push_back({QStringLiteral("merge"), QStringLiteral("Merge"), QStringLiteral("Overlay"), QStringLiteral("call_split"),
                     QStringLiteral("Two layers of the same kind combined into one, their fields matched by name."),
                     {layer(QStringLiteral("a"), QStringLiteral("First layer"), spatial),
                      layer(QStringLiteral("b"), QStringLiteral("Second layer"), spatial)},
                     false,
                     [](const ToolInput& in) {
                         return from(gis::merge({in.layer(QStringLiteral("a")), in.layer(QStringLiteral("b"))},
                                                in.layer(QStringLiteral("a"))->name + " merged"));
                     }});
    tools.push_back({QStringLiteral("spatialjoin"), QStringLiteral("Spatial Join"), QStringLiteral("Overlay"),
                     QStringLiteral("hub"),
                     QStringLiteral("The target's features with the fields of the first join feature each touches, and a "
                                    "count of how many it touches."),
                     {layer(QStringLiteral("target"), QStringLiteral("Target layer"), spatial),
                      layer(QStringLiteral("join"), QStringLiteral("Join layer"), spatial),
                      flag(QStringLiteral("keep"), QStringLiteral("Keep targets that touch nothing"), true)},
                     false,
                     [](const ToolInput& in) {
                         return from(gis::spatialJoin(*in.layer(QStringLiteral("target")), *in.layer(QStringLiteral("join")),
                                                      in.flag(QStringLiteral("keep"))));
                     }});
    tools.push_back({QStringLiteral("countpoints"), QStringLiteral("Count Points in Areas"), QStringLiteral("Overlay"),
                     QStringLiteral("scatter_plot"), QStringLiteral("How many points fall in each area, as a new field."),
                     {layer(QStringLiteral("areas"), QStringLiteral("Areas"), areas),
                      layer(QStringLiteral("points"), QStringLiteral("Points"), points),
                      text(QStringLiteral("name"), QStringLiteral("Count field"), QStringLiteral("point_count"))},
                     false,
                     [](const ToolInput& in) {
                         ToolOutput out;
                         gis::FeatureSet result = gis::pointsInPolygonCount(*in.layer(QStringLiteral("areas")),
                                                                            *in.layer(QStringLiteral("points")),
                                                                            in.text(QStringLiteral("name")).toStdString());
                         LayerStyle s = areaStyle(QColor(0xF9, 0x73, 0x16), 150);
                         s.renderer = RendererKind::Graduated;
                         s.field = in.text(QStringLiteral("name"));
                         s.ramp = QStringLiteral("Yellow-Orange-Red");
                         out.layers.push_back(std::move(result));
                         out.styles.push_back(s);
                         return out;
                     }});
    tools.push_back({QStringLiteral("near"), QStringLiteral("Near"), QStringLiteral("Overlay"), QStringLiteral("straighten"),
                     QStringLiteral("The distance from each input feature to the nearest feature of another layer."),
                     {layer(QStringLiteral("input"), QStringLiteral("Input layer"), spatial),
                      layer(QStringLiteral("near"), QStringLiteral("Near layer"), spatial)},
                     false,
                     [](const ToolInput& in) {
                         gis::FeatureSet out = *in.layer(QStringLiteral("input"));
                         const gis::FeatureSet& near = *in.layer(QStringLiteral("near"));
                         out.name += " near";
                         const int fid = out.addField("near_fid", gis::FieldType::Integer);
                         const int dist = out.addField("near_m", gis::FieldType::Real);
                         for (gis::Feature& f : out.features) {
                             const auto c = gis::labelPoint(f.geometry);
                             f.values.resize(out.fields.size());
                             if (!c) {
                                 continue;
                             }
                             double best = std::numeric_limits<double>::max();
                             std::int64_t bestId = -1;
                             for (const gis::Feature& n : near.features) {
                                 const double d = gis::distanceToGeometryM(n.geometry, c->lon, c->lat);
                                 if (d < best) {
                                     best = d;
                                     bestId = n.id;
                                 }
                             }
                             if (bestId >= 0) {
                                 f.values[static_cast<std::size_t>(fid)] = bestId;
                                 f.values[static_cast<std::size_t>(dist)] = best;
                             }
                         }
                         ToolOutput o;
                         o.layers.push_back(std::move(out));
                         return o;
                     }});

    tools.push_back({QStringLiteral("convexhull"), QStringLiteral("Convex Hull"), QStringLiteral("Geometry"),
                     QStringLiteral("pentagon"), QStringLiteral("The smallest convex area around the features."),
                     {layer(QStringLiteral("input"), QStringLiteral("Input layer"), spatial),
                      flag(QStringLiteral("each"), QStringLiteral("One hull per feature"), false)},
                     false,
                     [](const ToolInput& in) {
                         gis::FeatureSet scratch;
                         return from(gis::convexHull(*chosenFeatures(in, QStringLiteral("input"), scratch),
                                                     in.flag(QStringLiteral("each"))));
                     }});
    tools.push_back({QStringLiteral("concavehull"), QStringLiteral("Concave Hull"), QStringLiteral("Geometry"),
                     QStringLiteral("shape_line"),
                     QStringLiteral("A tighter outline around the features: 0 hugs them, 1 is the convex hull."),
                     {layer(QStringLiteral("input"), QStringLiteral("Input layer"), spatial),
                      number(QStringLiteral("ratio"), QStringLiteral("Concavity"), 0.3, 0.0, 1.0, 2)},
                     false,
                     [](const ToolInput& in) {
                         gis::FeatureSet scratch;
                         return from(gis::concaveHull(*chosenFeatures(in, QStringLiteral("input"), scratch),
                                                      in.number(QStringLiteral("ratio"))));
                     }});
    tools.push_back({QStringLiteral("centroids"), QStringLiteral("Centroids"), QStringLiteral("Geometry"),
                     QStringLiteral("filter_center_focus"), QStringLiteral("A point at the center of each feature."),
                     {layer(QStringLiteral("input"), QStringLiteral("Input layer"), spatial)}, false,
                     [](const ToolInput& in) {
                         ToolOutput out;
                         out.layers.push_back(gis::centroids(*in.layer(QStringLiteral("input"))));
                         return out;
                     }});
    tools.push_back({QStringLiteral("envelopes"), QStringLiteral("Bounding Boxes"), QStringLiteral("Geometry"),
                     QStringLiteral("crop_square"), QStringLiteral("The north-up box around each feature."),
                     {layer(QStringLiteral("input"), QStringLiteral("Input layer"), spatial)}, false,
                     [](const ToolInput& in) {
                         ToolOutput out;
                         out.layers.push_back(gis::boundingBoxes(*in.layer(QStringLiteral("input"))));
                         return out;
                     }});
    tools.push_back({QStringLiteral("vertices"), QStringLiteral("Vertices to Points"), QStringLiteral("Geometry"),
                     QStringLiteral("grain"), QStringLiteral("A point at every vertex."),
                     {layer(QStringLiteral("input"), QStringLiteral("Input layer"), {GeomType::Line, GeomType::Polygon})}, false,
                     [](const ToolInput& in) {
                         ToolOutput out;
                         out.layers.push_back(gis::verticesToPoints(*in.layer(QStringLiteral("input"))));
                         return out;
                     }});
    tools.push_back({QStringLiteral("polytolines"), QStringLiteral("Polygons to Lines"), QStringLiteral("Geometry"),
                     QStringLiteral("polyline"), QStringLiteral("The outline of each area as a line."),
                     {layer(QStringLiteral("input"), QStringLiteral("Areas"), areas)}, false,
                     [](const ToolInput& in) {
                         ToolOutput out;
                         out.layers.push_back(gis::polygonsToLines(*in.layer(QStringLiteral("input"))));
                         return out;
                     }});
    tools.push_back({QStringLiteral("linestopolys"), QStringLiteral("Lines to Polygons"), QStringLiteral("Geometry"),
                     QStringLiteral("pentagon"), QStringLiteral("Each line closed into an area."),
                     {layer(QStringLiteral("input"), QStringLiteral("Lines"), lines)}, false,
                     [](const ToolInput& in) {
                         ToolOutput out;
                         out.layers.push_back(gis::linesToPolygons(*in.layer(QStringLiteral("input"))));
                         return out;
                     }});
    tools.push_back({QStringLiteral("explode"), QStringLiteral("Multipart to Singlepart"), QStringLiteral("Geometry"),
                     QStringLiteral("call_split"), QStringLiteral("Each part of a multipart feature as a feature of its own."),
                     {layer(QStringLiteral("input"), QStringLiteral("Input layer"), spatial)}, false,
                     [](const ToolInput& in) { return from(gis::explode(*in.layer(QStringLiteral("input")))); }});
    tools.push_back({QStringLiteral("simplify"), QStringLiteral("Simplify"), QStringLiteral("Geometry"),
                     QStringLiteral("line_axis"),
                     QStringLiteral("Fewer vertices, none moving the shape further than the tolerance (Douglas–Peucker)."),
                     {layer(QStringLiteral("input"), QStringLiteral("Input layer"), {GeomType::Line, GeomType::Polygon}),
                      number(QStringLiteral("tolerance"), QStringLiteral("Tolerance"), 10, 0.01, 1.0e6, 2, QStringLiteral(" m"))},
                     false,
                     [](const ToolInput& in) {
                         gis::FeatureSet out = *in.layer(QStringLiteral("input"));
                         std::size_t before = 0;
                         std::size_t after = 0;
                         for (gis::Feature& f : out.features) {
                             before += f.geometry.vertexCount();
                             f.geometry = gis::simplify(f.geometry, in.number(QStringLiteral("tolerance")));
                             after += f.geometry.vertexCount();
                         }
                         out.name += " simplified";
                         ToolOutput o;
                         o.report = QStringLiteral("%1 vertices became %2").arg(before).arg(after);
                         o.layers.push_back(std::move(out));
                         return o;
                     }});
    tools.push_back({QStringLiteral("densify"), QStringLiteral("Densify"), QStringLiteral("Geometry"),
                     QStringLiteral("more_horiz"), QStringLiteral("A vertex at least every step along each edge."),
                     {layer(QStringLiteral("input"), QStringLiteral("Input layer"), {GeomType::Line, GeomType::Polygon}),
                      number(QStringLiteral("step"), QStringLiteral("Step"), 100, 1, 1.0e6, 1, QStringLiteral(" m"))},
                     false,
                     [](const ToolInput& in) {
                         gis::FeatureSet out = *in.layer(QStringLiteral("input"));
                         for (gis::Feature& f : out.features) {
                             f.geometry = gis::densify(f.geometry, in.number(QStringLiteral("step")));
                         }
                         out.name += " densified";
                         ToolOutput o;
                         o.layers.push_back(std::move(out));
                         return o;
                     }});
    tools.push_back({QStringLiteral("repair"), QStringLiteral("Repair Geometry"), QStringLiteral("Geometry"),
                     QStringLiteral("handyman"), QStringLiteral("Self-intersecting and otherwise invalid shapes made valid."),
                     {layer(QStringLiteral("input"), QStringLiteral("Input layer"), spatial)}, false,
                     [](const ToolInput& in) { return from(gis::makeValid(*in.layer(QStringLiteral("input")))); }});
    tools.push_back({QStringLiteral("geomattrs"), QStringLiteral("Add Geometry Attributes"), QStringLiteral("Geometry"),
                     QStringLiteral("square_foot"),
                     QStringLiteral("Length, area, perimeter and center coordinates, measured on the ellipsoid, as fields."),
                     {layer(QStringLiteral("input"), QStringLiteral("Input layer"), spatial),
                      choice(QStringLiteral("system"), QStringLiteral("Units"),
                             {QStringLiteral("Metric (km, km²)"), QStringLiteral("Imperial (mi, acres)")})},
                     false,
                     [](const ToolInput& in) {
                         ToolOutput out;
                         out.layers.push_back(gis::addGeometryAttributes(*in.layer(QStringLiteral("input")),
                                                                         in.integer(QStringLiteral("system")) == 0));
                         return out;
                     }});

    tools.push_back({QStringLiteral("grid"), QStringLiteral("Grid"), QStringLiteral("Create"), QStringLiteral("grid_view"),
                     QStringLiteral("Square or hexagonal cells over the view or a layer, labeled A1, B1… — search "
                                    "segments, sampling frames."),
                     {layer(QStringLiteral("extent"), QStringLiteral("Cover"), spatial, true),
                      number(QStringLiteral("size"), QStringLiteral("Cell size"), 500, 1, 1.0e6, 1),
                      choice(QStringLiteral("unit"), QStringLiteral("Units"), kUnits),
                      choice(QStringLiteral("shape"), QStringLiteral("Shape"), {QStringLiteral("Square"), QStringLiteral("Hexagon")})},
                     false,
                     [](const ToolInput& in) {
                         const auto box = region(in, QStringLiteral("extent"));
                         if (!box) {
                             return fail(QStringLiteral("there is no area to cover"));
                         }
                         const double size = in.number(QStringLiteral("size")) *
                                             unitFactor(kUnits.value(in.integer(QStringLiteral("unit"))));
                         gis::FeatureSet g = gis::makeGrid(
                             *box, size, in.integer(QStringLiteral("shape")) == 1 ? gis::GridShape::Hexagon : gis::GridShape::Square,
                             "Grid");
                         if (g.features.empty()) {
                             return fail(QStringLiteral("that makes more than 40,000 cells; choose a larger cell"));
                         }
                         ToolOutput out;
                         LayerStyle s = areaStyle(QColor(0xFA, 0xCC, 0x15), 0);
                         s.labelField = QStringLiteral("cell");
                         s.labelSize = 11;
                         out.layers.push_back(std::move(g));
                         out.styles.push_back(s);
                         return out;
                     }});
    tools.push_back({QStringLiteral("rings"), QStringLiteral("Range Rings"), QStringLiteral("Create"), QStringLiteral("adjust"),
                     QStringLiteral("Rings at set distances around a point."),
                     {point(QStringLiteral("centre"), QStringLiteral("Center")),
                      text(QStringLiteral("radii"), QStringLiteral("Radii"), QStringLiteral("1, 2, 3, 5"),
                           QStringLiteral("Distances, separated by commas")),
                      choice(QStringLiteral("unit"), QStringLiteral("Units"), kUnits, 1)},
                     false,
                     [](const ToolInput& in) {
                         const auto parsed = geo::parseCoordinate(in.text(QStringLiteral("centre")).toStdString());
                         if (!parsed) {
                             return fail(QStringLiteral("the center is not a coordinate"));
                         }
                         const std::vector<double> radii = parseList(
                             in.text(QStringLiteral("radii")), unitFactor(kUnits.value(in.integer(QStringLiteral("unit")))));
                         if (radii.empty()) {
                             return fail(QStringLiteral("give at least one radius"));
                         }
                         ToolOutput out;
                         gis::FeatureSet rings = gis::rangeRings(parsed->lon, parsed->lat, radii, 128, "Range rings");
                         const int label = rings.addField("label", gis::FieldType::String);
                         const QString unit = kUnits.value(in.integer(QStringLiteral("unit")));
                         const double factor = unitFactor(unit);
                         for (gis::Feature& f : rings.features) {
                             f.values.resize(rings.fields.size());
                             f.values[static_cast<std::size_t>(label)] =
                                 QStringLiteral("%1 %2").arg(*gis::toNumber(f.values[0]) / factor, 0, 'g', 6).arg(unit.toLower()).toStdString();
                         }
                         LayerStyle s = lineStyle(QColor(0xE8, 0x79, 0xF9), 2.0);
                         s.labelField = QStringLiteral("label");
                         out.layers.push_back(std::move(rings));
                         out.styles.push_back(s);
                         return out;
                     }});
    tools.push_back({QStringLiteral("delaunay"), QStringLiteral("Delaunay Triangulation"), QStringLiteral("Create"),
                     QStringLiteral("change_history"), QStringLiteral("Triangles joining the points, none holding another point."),
                     {layer(QStringLiteral("input"), QStringLiteral("Points"), points)}, false,
                     [](const ToolInput& in) {
                         ToolOutput out = from(gis::delaunay(*in.layer(QStringLiteral("input"))));
                         out.styles.push_back(areaStyle(QColor(0x2D, 0xD4, 0xBF), 30));
                         return out;
                     }});
    tools.push_back({QStringLiteral("thiessen"), QStringLiteral("Thiessen Polygons"), QStringLiteral("Create"),
                     QStringLiteral("hexagon"),
                     QStringLiteral("The area nearer to each point than to any other (Voronoi), with its fields."),
                     {layer(QStringLiteral("input"), QStringLiteral("Points"), points)}, false,
                     [](const ToolInput& in) {
                         ToolOutput out = from(gis::voronoi(*in.layer(QStringLiteral("input"))));
                         out.styles.push_back(areaStyle(QColor(0x81, 0x8C, 0xF8), 40));
                         return out;
                     }});

    const std::vector<ToolParam> terrainArea{layer(QStringLiteral("extent"), QStringLiteral("Area"), spatial, true),
                                             choice(QStringLiteral("resolution"), QStringLiteral("Resolution"), kResolutions, 1)};
    auto withArea = [&](std::vector<ToolParam> extra) {
        std::vector<ToolParam> all = terrainArea;
        all.insert(all.end(), extra.begin(), extra.end());
        return all;
    };
    tools.push_back({QStringLiteral("contours"), QStringLiteral("Contours"), QStringLiteral("Terrain"), QStringLiteral("waves"),
                     QStringLiteral("Lines of equal elevation traced from the terrain, every fifth an index line."),
                     withArea({number(QStringLiteral("interval"), QStringLiteral("Interval"), 20, 0.1, 5000, 1),
                               choice(QStringLiteral("unit"), QStringLiteral("Units"), {QStringLiteral("Meters"), QStringLiteral("Feet")})}),
                     true,
                     [](const ToolInput& in) {
                         const auto box = region(in, QStringLiteral("extent"));
                         if (!box || in.engine == nullptr) {
                             return fail(QStringLiteral("the view shows no ground; tilt down or zoom in"));
                         }
                         gis::Grid dem = sampleElevation(*in.engine, *box, cellsOf(in));
                         if (!gis::gridRange(dem)) {
                             return fail(QStringLiteral("no elevation could be read for the area"));
                         }
                         const bool feet = in.integer(QStringLiteral("unit")) == 1;
                         if (feet) {
                             for (float& v : dem.values) {
                                 v = static_cast<float>(v * 3.28083989501);
                             }
                         }
                         std::string error;
                         gis::FeatureSet c = gis::contours(dem, in.number(QStringLiteral("interval")), 0.0, 5, error);
                         if (!error.empty()) {
                             return fail(QString::fromStdString(error));
                         }
                         if (feet) {
                             c.fields[0].name = "elev_ft";
                         }
                         c.name = feet ? "Contours (ft)" : "Contours (m)";
                         ToolOutput out;
                         LayerStyle s = lineStyle(QColor(0xC0, 0x7A, 0x45), 1.3);
                         s.renderer = RendererKind::Categories;
                         s.field = QStringLiteral("kind");
                         s.categories = {{QStringLiteral("Index"), QColor(0x8B, 0x45, 0x13)},
                                         {QStringLiteral("Intermediate"), QColor(0xC0, 0x7A, 0x45, 200)}};
                         out.layers.push_back(std::move(c));
                         out.styles.push_back(s);
                         return out;
                     }});
    tools.push_back({QStringLiteral("hillshade"), QStringLiteral("Hillshade"), QStringLiteral("Terrain"),
                     QStringLiteral("landslide"), QStringLiteral("The terrain lit from a direction, shaded over the map."),
                     withArea({number(QStringLiteral("azimuth"), QStringLiteral("Sun azimuth"), 315, 0, 360, 0, QStringLiteral("°")),
                               number(QStringLiteral("altitude"), QStringLiteral("Sun altitude"), 45, 1, 90, 0, QStringLiteral("°")),
                               number(QStringLiteral("zFactor"), QStringLiteral("Vertical exaggeration"), 1, 0.1, 10, 1)}),
                     true, [](const ToolInput& in) { return surface(in, gis::Surface::Hillshade); }});
    tools.push_back({QStringLiteral("slope"), QStringLiteral("Slope"), QStringLiteral("Terrain"), QStringLiteral("trending_up"),
                     QStringLiteral("How steep the ground is, in degrees, from 0 to 60 and over."),
                     withArea({number(QStringLiteral("zFactor"), QStringLiteral("Vertical exaggeration"), 1, 0.1, 10, 1)}), true,
                     [](const ToolInput& in) { return surface(in, gis::Surface::Slope); }});
    tools.push_back({QStringLiteral("aspect"), QStringLiteral("Aspect"), QStringLiteral("Terrain"), QStringLiteral("explore"),
                     QStringLiteral("Which way the ground faces, on a compass color wheel."),
                     withArea({number(QStringLiteral("zFactor"), QStringLiteral("Vertical exaggeration"), 1, 0.1, 10, 1)}), true,
                     [](const ToolInput& in) { return surface(in, gis::Surface::Aspect); }});
    tools.push_back({QStringLiteral("roughness"), QStringLiteral("Terrain Ruggedness"), QStringLiteral("Terrain"),
                     QStringLiteral("mountain_flag"),
                     QStringLiteral("The mean height difference between each cell and its neighbors (Riley's TRI)."),
                     withArea({number(QStringLiteral("zFactor"), QStringLiteral("Vertical exaggeration"), 1, 0.1, 10, 1)}), true,
                     [](const ToolInput& in) { return surface(in, gis::Surface::Tri); }});
    tools.push_back({QStringLiteral("tpi"), QStringLiteral("Topographic Position"), QStringLiteral("Terrain"),
                     QStringLiteral("altitude"), QStringLiteral("Ridges above their surroundings, valleys below them."),
                     withArea({number(QStringLiteral("zFactor"), QStringLiteral("Vertical exaggeration"), 1, 0.1, 10, 1)}), true,
                     [](const ToolInput& in) { return surface(in, gis::Surface::Tpi); }});
    tools.push_back({QStringLiteral("curvature"), QStringLiteral("Curvature"), QStringLiteral("Terrain"),
                     QStringLiteral("ssid_chart"), QStringLiteral("Where the ground is convex or concave."),
                     withArea({number(QStringLiteral("zFactor"), QStringLiteral("Vertical exaggeration"), 1, 0.1, 10, 1)}), true,
                     [](const ToolInput& in) { return surface(in, gis::Surface::Curvature); }});
    tools.push_back({QStringLiteral("tint"), QStringLiteral("Elevation Tint"), QStringLiteral("Terrain"),
                     QStringLiteral("gradient"), QStringLiteral("The terrain colored by height, low to high."),
                     withArea({choice(QStringLiteral("ramp"), QStringLiteral("Colors"),
                                      {QStringLiteral("Terrain"), QStringLiteral("Viridis"), QStringLiteral("Spectral"), QStringLiteral("Magma")})}),
                     true,
                     [](const ToolInput& in) {
                         const auto box = region(in, QStringLiteral("extent"));
                         if (!box || in.engine == nullptr) {
                             return fail(QStringLiteral("the view shows no ground; tilt down or zoom in"));
                         }
                         const gis::Grid dem = sampleElevation(*in.engine, *box, cellsOf(in));
                         const auto range = gis::gridRange(dem);
                         if (!range) {
                             return fail(QStringLiteral("no elevation could be read for the area"));
                         }
                         const QStringList ramps{QStringLiteral("Terrain"), QStringLiteral("Viridis"), QStringLiteral("Spectral"),
                                                 QStringLiteral("Magma")};
                         ToolOutput out;
                         out.rasters.push_back(raster(QStringLiteral("Elevation"), dem, ramps.value(in.integer(QStringLiteral("ramp"))),
                                                      range->lo, range->hi, QStringLiteral("m"), 200));
                         out.report = QStringLiteral("Elevation %1 m to %2 m").arg(range->lo, 0, 'f', 0).arg(range->hi, 0, 'f', 0);
                         return out;
                     }});
    tools.push_back({QStringLiteral("zonal"), QStringLiteral("Elevation Statistics"), QStringLiteral("Terrain"),
                     QStringLiteral("bar_chart"),
                     QStringLiteral("The lowest, highest and mean ground in each area, and its relief, as fields."),
                     {layer(QStringLiteral("input"), QStringLiteral("Areas"), areas)}, true,
                     [](const ToolInput& in) {
                         gis::FeatureSet out = *in.layer(QStringLiteral("input"));
                         out.name += " elevation";
                         const int lo = out.addField("elev_min", gis::FieldType::Real);
                         const int hi = out.addField("elev_max", gis::FieldType::Real);
                         const int mean = out.addField("elev_mean", gis::FieldType::Real);
                         const int relief = out.addField("relief_m", gis::FieldType::Real);
                         for (gis::Feature& f : out.features) {
                             f.values.resize(out.fields.size());
                             const gis::Bounds b = gis::boundsOf(f.geometry);
                             if (!b.valid()) {
                                 continue;
                             }
                             const gis::Grid dem = sampleElevation(*in.engine, b, 96);
                             const gis::GridStats s = gis::gridStats(dem, &f.geometry);
                             if (s.cells == 0) {
                                 continue;
                             }
                             f.values[static_cast<std::size_t>(lo)] = s.min;
                             f.values[static_cast<std::size_t>(hi)] = s.max;
                             f.values[static_cast<std::size_t>(mean)] = s.mean;
                             f.values[static_cast<std::size_t>(relief)] = s.max - s.min;
                         }
                         ToolOutput o;
                         o.layers.push_back(std::move(out));
                         return o;
                     }});
    tools.push_back({QStringLiteral("cutfill"), QStringLiteral("Cut and Fill"), QStringLiteral("Terrain"),
                     QStringLiteral("stack"),
                     QStringLiteral("The volume of ground above and below a level surface inside each area."),
                     {layer(QStringLiteral("input"), QStringLiteral("Areas"), areas),
                      number(QStringLiteral("level"), QStringLiteral("Level"), 0, -500, 9000, 1, QStringLiteral(" m")),
                      flag(QStringLiteral("mean"), QStringLiteral("Use each area's mean height as its level"), true)},
                     true,
                     [](const ToolInput& in) {
                         gis::FeatureSet out = *in.layer(QStringLiteral("input"));
                         out.name += " cut fill";
                         const int cut = out.addField("cut_m3", gis::FieldType::Real);
                         const int fill = out.addField("fill_m3", gis::FieldType::Real);
                         const int level = out.addField("level_m", gis::FieldType::Real);
                         double totalCut = 0.0;
                         double totalFill = 0.0;
                         for (gis::Feature& f : out.features) {
                             f.values.resize(out.fields.size());
                             const gis::Bounds b = gis::boundsOf(f.geometry);
                             if (!b.valid()) {
                                 continue;
                             }
                             const gis::Grid dem = sampleElevation(*in.engine, b, 128);
                             double plane = in.number(QStringLiteral("level"));
                             if (in.flag(QStringLiteral("mean"))) {
                                 plane = gis::gridStats(dem, &f.geometry).mean;
                             }
                             const gis::CutFill cf = gis::cutFill(dem, plane, &f.geometry);
                             f.values[static_cast<std::size_t>(cut)] = cf.cutM3;
                             f.values[static_cast<std::size_t>(fill)] = cf.fillM3;
                             f.values[static_cast<std::size_t>(level)] = plane;
                             totalCut += cf.cutM3;
                             totalFill += cf.fillM3;
                         }
                         ToolOutput o;
                         o.report = QStringLiteral("Cut %1 m³, fill %2 m³")
                                        .arg(QLocale().toString(totalCut, 'f', 0), QLocale().toString(totalFill, 'f', 0));
                         o.layers.push_back(std::move(out));
                         return o;
                     }});

    tools.push_back({QStringLiteral("density"), QStringLiteral("Kernel Density"), QStringLiteral("Density"),
                     QStringLiteral("heat"), QStringLiteral("A smooth surface of how densely the points gather — a heat map."),
                     {layer(QStringLiteral("input"), QStringLiteral("Points"), points),
                      field(QStringLiteral("weight"), QStringLiteral("Weight field"), QStringLiteral("input"), true, true),
                      number(QStringLiteral("radius"), QStringLiteral("Search radius"), 1000, 1, 1.0e6, 0, QStringLiteral(" m")),
                      choice(QStringLiteral("resolution"), QStringLiteral("Resolution"), kResolutions, 0)},
                     false,
                     [](const ToolInput& in) {
                         const gis::FeatureSet& pts = *in.layer(QStringLiteral("input"));
                         gis::Bounds b = pts.bounds();
                         if (!b.valid()) {
                             return fail(QStringLiteral("the layer has no points"));
                         }
                         const double r = in.number(QStringLiteral("radius"));
                         const double padLat = r / 111320.0;
                         const double padLon = padLat / std::max(std::cos((b.north + b.south) / 2.0 * 3.14159265358979 / 180.0), 1e-6);
                         b.west -= padLon;
                         b.east += padLon;
                         b.south -= padLat;
                         b.north += padLat;
                         const int n = cellsOf(in);
                         gis::Grid g = gis::kernelDensity(pts, in.fieldIndex(QStringLiteral("input"), QStringLiteral("weight")),
                                                          b, n, n, r);
                         const auto range = gis::gridRange(g);
                         if (!range || range->hi <= 0.0) {
                             return fail(QStringLiteral("the density is empty"));
                         }
                         for (float& v : g.values) {
                             if (v <= range->hi * 0.02) {
                                 v = std::numeric_limits<float>::quiet_NaN();
                             }
                         }
                         ToolOutput out;
                         RasterOutput ro = raster(QStringLiteral("Density"), g, QStringLiteral("Heat"), 0.0, range->hi,
                                                  QStringLiteral("per km²"), 210);
                         out.rasters.push_back(std::move(ro));
                         return out;
                     }});
    tools.push_back({QStringLiteral("idw"), QStringLiteral("Interpolate (IDW)"), QStringLiteral("Density"),
                     QStringLiteral("blur_on"),
                     QStringLiteral("A continuous surface from values measured at points, by inverse distance weighting."),
                     {layer(QStringLiteral("input"), QStringLiteral("Points"), points),
                      field(QStringLiteral("value"), QStringLiteral("Value field"), QStringLiteral("input"), true),
                      number(QStringLiteral("power"), QStringLiteral("Power"), 2, 0.5, 6, 1),
                      number(QStringLiteral("radius"), QStringLiteral("Search radius (0: any)"), 0, 0, 1.0e6, 0, QStringLiteral(" m")),
                      choice(QStringLiteral("resolution"), QStringLiteral("Resolution"), kResolutions, 0)},
                     false,
                     [](const ToolInput& in) {
                         const gis::FeatureSet& pts = *in.layer(QStringLiteral("input"));
                         gis::Bounds b = pts.bounds();
                         if (!b.valid()) {
                             return fail(QStringLiteral("the layer has no points"));
                         }
                         const double padX = std::max((b.east - b.west) * 0.05, 0.001);
                         const double padY = std::max((b.north - b.south) * 0.05, 0.001);
                         b.west -= padX;
                         b.east += padX;
                         b.south -= padY;
                         b.north += padY;
                         const int n = cellsOf(in);
                         std::string error;
                         const gis::Grid g = gis::interpolateIdw(pts, in.fieldIndex(QStringLiteral("input"), QStringLiteral("value")),
                                                                 b, n, n, in.number(QStringLiteral("power")),
                                                                 in.number(QStringLiteral("radius")), error);
                         if (!error.empty()) {
                             return fail(QString::fromStdString(error));
                         }
                         const auto range = gis::gridRange(g);
                         if (!range) {
                             return fail(QStringLiteral("the surface is empty"));
                         }
                         ToolOutput out;
                         out.rasters.push_back(raster(QStringLiteral("Interpolated %1").arg(in.text(QStringLiteral("value"))), g,
                                                      QStringLiteral("Viridis"), range->lo, range->hi, QString(), 200));
                         return out;
                     }});

    tools.push_back({QStringLiteral("selattr"), QStringLiteral("Select by Attributes"), QStringLiteral("Selection"),
                     QStringLiteral("filter_alt"),
                     QStringLiteral("Select the features whose fields match an expression, in OGR SQL."),
                     {layer(QStringLiteral("input"), QStringLiteral("Layer"), {}),
                      text(QStringLiteral("where"), QStringLiteral("Where"), QString(),
                           QStringLiteral("elev_m > 2000 AND name LIKE 'North%'"))},
                     false,
                     [](const ToolInput& in) {
                         std::vector<std::size_t> hits;
                         const gis::ToolResult r = gis::selectByAttribute(*in.layer(QStringLiteral("input")),
                                                                          in.text(QStringLiteral("where")).toStdString(), hits);
                         if (!r.error.empty()) {
                             return fail(QString::fromStdString(r.error));
                         }
                         ToolOutput out;
                         out.report = QStringLiteral("%1 features selected").arg(hits.size());
                         out.selections[QStringLiteral("input")] = std::move(hits);
                         return out;
                     }});
    tools.push_back({QStringLiteral("selloc"), QStringLiteral("Select by Location"), QStringLiteral("Selection"),
                     QStringLiteral("ads_click"),
                     QStringLiteral("Select features that touch, or come within a distance of, another layer's features "
                                    "(its selected ones when there are any)."),
                     {layer(QStringLiteral("target"), QStringLiteral("Select from"), spatial),
                      layer(QStringLiteral("source"), QStringLiteral("Near to"), spatial),
                      number(QStringLiteral("distance"), QStringLiteral("Within"), 0, 0, 1.0e7, 1, QStringLiteral(" m"))},
                     false,
                     [](const ToolInput& in) {
                         gis::FeatureSet scratch;
                         const gis::FeatureSet* source = chosenFeatures(in, QStringLiteral("source"), scratch);
                         const double d = in.number(QStringLiteral("distance"));
                         gis::FeatureSet buffered;
                         const gis::FeatureSet* against = source;
                         if (d > 0.0) {
                             gis::ToolResult r = gis::buffer(*source, d, 8, false);
                             if (!r.output) {
                                 return fail(QString::fromStdString(r.error));
                             }
                             buffered = std::move(*r.output);
                             against = &buffered;
                         }
                         std::vector<std::size_t> hits;
                         for (const gis::Feature& f : against->features) {
                             const std::vector<std::size_t> part = gis::selectWithin(*in.layer(QStringLiteral("target")), f.geometry);
                             hits.insert(hits.end(), part.begin(), part.end());
                         }
                         std::sort(hits.begin(), hits.end());
                         hits.erase(std::unique(hits.begin(), hits.end()), hits.end());
                         ToolOutput out;
                         out.report = QStringLiteral("%1 features selected").arg(hits.size());
                         out.selections[QStringLiteral("target")] = std::move(hits);
                         return out;
                     }});
    tools.push_back({QStringLiteral("summary"), QStringLiteral("Summary Statistics"), QStringLiteral("Selection"),
                     QStringLiteral("query_stats"),
                     QStringLiteral("Count, total, range, mean, median and spread of a field — of the selected features "
                                    "when there are any."),
                     {layer(QStringLiteral("input"), QStringLiteral("Layer"), {}),
                      field(QStringLiteral("field"), QStringLiteral("Field"), QStringLiteral("input"), false)},
                     false,
                     [](const ToolInput& in) {
                         const gis::FeatureSet& set = *in.layer(QStringLiteral("input"));
                         const auto sel = in.selections.find(QStringLiteral("input"));
                         const std::vector<std::size_t>* only =
                             sel != in.selections.end() && !sel->second.empty() ? &sel->second : nullptr;
                         const gis::FieldStats s =
                             gis::fieldStats(set, in.fieldIndex(QStringLiteral("input"), QStringLiteral("field")), only);
                         const QLocale loc;
                         QString r = QStringLiteral("%1\nCount %2   Null %3   Unique %4")
                                         .arg(in.text(QStringLiteral("field")))
                                         .arg(s.count)
                                         .arg(s.nulls)
                                         .arg(s.unique);
                         if (s.min) {
                             r += QStringLiteral("\nMin %1   Max %2\nSum %3\nMean %4   Median %5\nStd dev %6")
                                      .arg(loc.toString(*s.min, 'g', 10), loc.toString(*s.max, 'g', 10),
                                           loc.toString(*s.sum, 'g', 12), loc.toString(*s.mean, 'g', 8),
                                           loc.toString(*s.median, 'g', 8), loc.toString(*s.stddev, 'g', 8));
                         }
                         ToolOutput out;
                         out.report = r;
                         return out;
                     }});
    return tools;
}

}

double ToolInput::number(const QString& key) const {
    const auto it = values.find(key);
    return it == values.end() ? 0.0 : it->second.toDouble();
}

int ToolInput::integer(const QString& key) const {
    const auto it = values.find(key);
    return it == values.end() ? 0 : it->second.toInt();
}

bool ToolInput::flag(const QString& key) const {
    const auto it = values.find(key);
    return it != values.end() && it->second.toBool();
}

QString ToolInput::text(const QString& key) const {
    const auto it = values.find(key);
    return it == values.end() ? QString() : it->second.toString();
}

const gis::FeatureSet* ToolInput::layer(const QString& key) const {
    const auto it = layers.find(key);
    return it == layers.end() ? nullptr : it->second;
}

int ToolInput::fieldIndex(const QString& layerKey, const QString& fieldKey) const {
    const gis::FeatureSet* set = layer(layerKey);
    const QString name = text(fieldKey);
    if (set == nullptr || name.isEmpty()) {
        return -1;
    }
    return set->fieldIndex(name.toStdString());
}

const std::vector<ToolSpec>& toolRegistry() {
    static const std::vector<ToolSpec> tools = buildRegistry();
    return tools;
}

const ToolSpec* findTool(const QString& id) {
    for (const ToolSpec& t : toolRegistry()) {
        if (t.id == id) {
            return &t;
        }
    }
    return nullptr;
}

gis::Grid sampleElevation(const map::MapFacade& engine, const gis::Bounds& box, int cells) {
    gis::Grid g;
    g.width = cells;
    g.height = cells;
    g.west = box.west;
    g.east = box.east;
    g.south = box.south;
    g.north = box.north;
    const double widthM = (box.east - box.west) * 111320.0 * std::cos((box.north + box.south) / 2.0 * 3.14159265358979 / 180.0);
    const double heightM = (box.north - box.south) * 111320.0;
    const double resolution = std::max(std::max(widthM, heightM) / cells, 1.0);
    const map::ElevationGrid e = engine.elevationGrid(box.south, box.west, box.north, box.east, cells, resolution);
    g.values = e.metres;
    if (g.values.size() != static_cast<std::size_t>(cells) * static_cast<std::size_t>(cells)) {
        g.values.assign(static_cast<std::size_t>(cells) * static_cast<std::size_t>(cells), std::numeric_limits<float>::quiet_NaN());
    }
    return g;
}

double unitFactor(const QString& unit) {
    if (unit == QLatin1String("Kilometers")) {
        return 1000.0;
    }
    if (unit == QLatin1String("Feet")) {
        return 0.3048;
    }
    if (unit == QLatin1String("Miles")) {
        return 1609.344;
    }
    if (unit == QLatin1String("Nautical miles")) {
        return 1852.0;
    }
    return 1.0;
}

}
