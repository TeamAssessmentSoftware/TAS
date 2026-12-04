#pragma once

#include <optional>
#include <string>
#include <vector>

#include "sa/gis/Feature.h"

namespace sa::gis {

struct ToolResult {
    std::optional<FeatureSet> output;
    std::string error;
    std::vector<std::string> notes;
};

ToolResult buffer(const FeatureSet& input, double distanceM, int segmentsPerQuarter, bool dissolveAll);
ToolResult dissolve(const FeatureSet& input, int field);
ToolResult clip(const FeatureSet& input, const FeatureSet& clipper);
ToolResult erase(const FeatureSet& input, const FeatureSet& eraser);
ToolResult intersect(const FeatureSet& a, const FeatureSet& b);
ToolResult unionOverlay(const FeatureSet& a, const FeatureSet& b);
ToolResult merge(const std::vector<const FeatureSet*>& inputs, const std::string& name);
ToolResult convexHull(const FeatureSet& input, bool perFeature);
ToolResult concaveHull(const FeatureSet& input, double ratio);
ToolResult delaunay(const FeatureSet& points);
ToolResult voronoi(const FeatureSet& points);
ToolResult spatialJoin(const FeatureSet& target, const FeatureSet& join, bool keepAll);
ToolResult makeValid(const FeatureSet& input);
ToolResult explode(const FeatureSet& input);
bool evaluateExpression(const FeatureSet& input, const std::string& expression, std::vector<Value>& out,
                        std::string& error);
ToolResult selectByAttribute(const FeatureSet& input, const std::string& where, std::vector<std::size_t>& matches);

struct Projected {
    double x = 0.0;
    double y = 0.0;
};

std::optional<Projected> projectPoint(double lon, double lat, const std::string& crs, std::string& error);
std::optional<Coord> unprojectPoint(double x, double y, const std::string& crs, std::string& error);
std::string crsName(const std::string& crs);

}
