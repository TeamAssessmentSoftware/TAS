#pragma once

#include <QString>

#include <optional>
#include <utility>
#include <vector>

namespace sa::app {

struct LivePoint {
    double lat = 0.0;
    double lon = 0.0;
    QString name{};
    QString description{};
    QString colour{};
    QString icon{};
    std::optional<double> course{};
};

struct LiveLine {
    std::vector<std::vector<std::pair<double, double>>> parts;
    QString name;
};

enum class LiveShapeKind { Point, Line, Area };

struct LiveShape {
    std::vector<std::vector<std::pair<double, double>>> parts;
    QString name;
    QString description;
    QString colour;
};

struct LiveShapeStyle {
    QString colour = QStringLiteral("#f97316");
    double width = 2.0;
    double fillOpacity = 0.25;
    double size = 14.0;
};

}
