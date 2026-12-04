#pragma once

#include <QString>
#include <QStringList>
#include <QVariant>

#include <functional>
#include <map>
#include <optional>
#include <vector>

#include "GisDocument.h"
#include "sa/gis/Feature.h"
#include "sa/gis/Raster.h"

namespace sa::map {
class MapFacade;
}

namespace sa::app {

enum class ParamKind { Layer, Field, Number, Integer, Choice, Bool, Text, Point };

struct ToolParam {
    ParamKind kind = ParamKind::Number;
    QString key;
    QString label;
    QString help;
    std::vector<gis::GeomType> accepts;
    QString fieldOf;
    bool numericField = false;
    bool optional = false;
    QString noneText;
    double value = 0.0;
    double min = 0.0;
    double max = 1.0e9;
    int decimals = 2;
    QString suffix;
    QStringList choices;
    bool flag = false;
    QString text;
};

struct ToolInput {
    std::map<QString, const gis::FeatureSet*> layers;
    std::map<QString, std::vector<std::size_t>> selections;
    std::map<QString, QVariant> values;
    std::optional<gis::Bounds> view;
    const map::MapFacade* engine = nullptr;
    bool metric = false;
    std::map<QString, std::uint64_t> layerIds;

    double number(const QString& key) const;
    int integer(const QString& key) const;
    bool flag(const QString& key) const;
    QString text(const QString& key) const;
    int fieldIndex(const QString& layerKey, const QString& fieldKey) const;
    const gis::FeatureSet* layer(const QString& key) const;
};

struct RasterOutput {
    QString name;
    gis::Grid grid;
    gis::Image image;
    QString units;
    QString ramp;
    double lo = 0.0;
    double hi = 0.0;
    double opacity = 1.0;
};

struct ToolOutput {
    std::vector<gis::FeatureSet> layers;
    std::vector<LayerStyle> styles;
    std::vector<RasterOutput> rasters;
    std::map<QString, std::vector<std::size_t>> selections;
    std::map<QString, std::uint64_t> selectionLayers;
    QString report;
    QString error;
};

struct ToolSpec {
    QString id;
    QString name;
    QString group;
    QString icon;
    QString description;
    std::vector<ToolParam> params;
    bool usesElevation = false;
    std::function<ToolOutput(const ToolInput&)> run;
};

const std::vector<ToolSpec>& toolRegistry();
const ToolSpec* findTool(const QString& id);

gis::Grid sampleElevation(const map::MapFacade& engine, const gis::Bounds& box, int cells);
double unitFactor(const QString& unit);

}
