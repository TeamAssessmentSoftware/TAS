#pragma once

#include <optional>
#include <string>
#include <vector>

#include "sa/gis/Feature.h"

namespace sa::gis {

struct VectorFormat {
    std::string name;
    std::vector<std::string> extensions;
    std::string driver;
    bool canWrite = false;
};

const std::vector<VectorFormat>& vectorFormats();

void initialiseGdal(const std::string& dataDir);

std::string gdalVersion();

struct ReadResult {
    std::vector<FeatureSet> layers;
    std::string error;
    std::vector<std::string> notes;
};

ReadResult readVector(const std::string& pathUtf8);

ReadResult readVectorText(const std::string& text, const std::string& nameHint);

bool writeVector(const std::string& pathUtf8, const FeatureSet& set, std::string& error);

bool writeVectorLayers(const std::string& pathUtf8, const std::vector<const FeatureSet*>& sets, std::string& error);

std::string toGeoJson(const FeatureSet& set);

std::vector<std::string> layerNames(const std::string& source, std::string& error);

ReadResult readVectorLayer(const std::string& source, const std::string& layer);

struct PhotoInfo {
    double lat = 0.0;
    double lon = 0.0;
    std::optional<double> altitudeM;
    std::optional<double> directionDeg;
    std::string taken;
};

std::optional<PhotoInfo> photoLocation(const std::string& path, std::string& error);


}
