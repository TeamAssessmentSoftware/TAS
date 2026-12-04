#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace sa::basemaps {

enum class FederalService { ArcgisExport, Wms, TileXyz };

struct FederalLayer {
    std::string_view key;
    std::string_view label;
    std::string_view group;
    std::string_view tooltip;
    std::string_view serviceUrl;
    std::string_view layers;
    FederalService service = FederalService::ArcgisExport;
    int minZoom = 0;
    int maxZoom = 16;
    double opacity = 0.9;
    std::string_view attribution;
};

const std::vector<FederalLayer>& federalLayers();

const FederalLayer* federalLayer(std::string_view key);

struct MergedLayer {
    std::string_view from;
    std::string_view to;
};

const std::vector<MergedLayer>& mergedLayers();

std::string wmsTileUrl(std::string_view serviceUrl, std::string_view layers, int x, int y, int z);

}
