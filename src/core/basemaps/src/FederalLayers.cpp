#include <sa/basemaps/FederalLayers.h>
#include "Product.h"

#include <algorithm>

#include <sa/basemaps/ArcgisExport.h>

namespace sa::basemaps {
namespace {

constexpr std::string_view kTransportation = "https://carto.nationalmap.gov/arcgis/rest/services/transportation/MapServer";
constexpr std::string_view kStructures = "https://carto.nationalmap.gov/arcgis/rest/services/structures/MapServer";
constexpr std::string_view kGovUnits = "https://carto.nationalmap.gov/arcgis/rest/services/govunits/MapServer";
constexpr std::string_view kUsgsAttribution = "\xC2\xA9 USGS The National Map";
constexpr std::string_view kUsfsAttribution = "\xC2\xA9 USDA Forest Service";

}

const std::vector<FederalLayer>& federalLayers() {
    static const std::vector<FederalLayer> layers{
        {"usfsTrails", "Trails on national forests (USFS)", "Trails & recreation",
         "Every published Forest Service trail, not only the motorised ones",
         "https://apps.fs.usda.gov/arcx/rest/services/EDW/EDW_TrailNFSPublish_01/MapServer", "",
         FederalService::ArcgisExport, 11, 16, 0.9, kUsfsAttribution},
        {"tnmTrails", "Trails nationwide (USGS)", "Trails & recreation",
         "The named National Trails and the National Map's own trail layer",
         kTransportation, "show:5,11,24,37", FederalService::ArcgisExport, 6, 16, 0.9, kUsgsAttribution},
        {"usfsMvum", "Motor vehicle use (MVUM)", "Trails & recreation",
         "Where a vehicle may legally be driven on Forest Service land",
         "https://apps.fs.usda.gov/arcx/rest/services/EDW/EDW_MVUM_01/MapServer", "",
         FederalService::ArcgisExport, 9, 16, 0.9, kUsfsAttribution},
        {"usfsRecSites", "USFS recreation sites", "Trails & recreation",
         "Campgrounds, trailheads, boat launches and ranger stations on FS land",
         "https://apps.fs.usda.gov/arcx/rest/services/EDW/EDW_RecreationOpportunities_01/MapServer", "",
         FederalService::ArcgisExport, 9, 16, 0.9, kUsfsAttribution},
        
        {"usfsRoads", "USFS roads", "Access & transport",
         "National Forest System roads, including those closed to motor vehicles",
         "https://apps.fs.usda.gov/arcx/rest/services/EDW/EDW_RoadBasic_01/MapServer", "",
         FederalService::ArcgisExport, 9, 16, 0.85, kUsfsAttribution},
        {"tnmRoads", "Roads incl. 4WD", "Access & transport",
         "Highways down to 4WD and closed roads, which no street map carries",
         kTransportation, "show:29,30,31,32,33,35,36", FederalService::ArcgisExport, 9, 16, 0.85, kUsgsAttribution},
        
        {"tnmWilderness", "Wilderness areas", "Land status", "Designated wilderness, with labels",
         kGovUnits, "show:11,32", FederalService::ArcgisExport, 5, 16, 0.9, kUsgsAttribution},
        {"tnmForests", "National forests & grasslands", "Land status", "Forest and grassland boundaries",
         kGovUnits, "show:10,12,31,33", FederalService::ArcgisExport, 5, 16, 0.9, kUsgsAttribution},
        {"tnmRefuges", "Wildlife refuges", "Land status", "US Fish & Wildlife Service land",
         kGovUnits, "show:14,35", FederalService::ArcgisExport, 5, 16, 0.9, kUsgsAttribution},
                {"usgsWatersheds", "Watersheds (WBD)", "Water & hazards", "HUC drainage basins",
         "https://hydro.nationalmap.gov/arcgis/rest/services/wbd/MapServer", "show:2,3,4,5,6",
         FederalService::ArcgisExport, 6, 16, 0.85, "\xC2\xA9 USGS WBD"},
        {"femaFlood", "Flood zones (FEMA)", "Water & hazards",
         "The regulatory floodplain, where NFHL has been published",
         "https://hazards.fema.gov/arcgis/rest/services/public/NFHL/MapServer", "show:28",
         FederalService::ArcgisExport, 14, 16, 0.55, "\xC2\xA9 FEMA NFHL"},
        {"nwiWetlands", "Wetlands (NWI)", "Water & hazards", "National Wetlands Inventory polygons",
         "https://fwspublicservices.wim.usgs.gov/wetlandsmapservice/rest/services/Wetlands/MapServer", "show:0",
         FederalService::ArcgisExport, 9, 16, 0.6, "\xC2\xA9 USFWS NWI"},

        {"tnmEmergency", "Hospitals, fire & police", "Field data",
         "Medical, fire, ambulance and law enforcement structures",
         kStructures, "show:14,15,16,18", FederalService::ArcgisExport, 9, 16, 0.95, kUsgsAttribution},
        {"gnisNames", "Place names (GNIS)", "Field data",
         "Named summits, valleys, springs, mines and historical sites",
         "https://carto.nationalmap.gov/arcgis/rest/services/geonames/MapServer", "show:1,2,3,5,7",
         FederalService::ArcgisExport, 8, 16, 0.9, "\xC2\xA9 USGS GNIS"},
        {"blmPlss", "PLSS survey grid", "Field data", "Township, range and section lines",
         "https://gis.blm.gov/arcgis/rest/services/Cadastral/BLM_Natl_PLSS_CadNSDI/MapServer", "show:1,2,3",
         FederalService::ArcgisExport, 10, 17, 0.55, "\xC2\xA9 BLM"},
        {"usfsOwnership", "USFS ownership", "Field data", "Forest Service land against private inholdings",
         "https://apps.fs.usda.gov/arcx/rest/services/EDW/EDW_BasicOwnership_01/MapServer", "",
         FederalService::ArcgisExport, 8, 16, 0.55, kUsfsAttribution},

        {"nlcdLandCover", "Land cover (NLCD)", "Ground cover", "The 2021 national land-cover classification",
         "https://www.mrlc.gov/geoserver/mrlc_display/wms", "NLCD_2021_Land_Cover_L48", FederalService::Wms, 6, 16,
         0.45, "\xC2\xA9 USGS MRLC (NLCD 2021)"},
        {"cdlCropland", "Cropland (USDA CDL)", "Ground cover", "What is growing in each field this season",
         SA_API_URL "/v1/tiles/cdl", "", FederalService::TileXyz, 8, 16,
         0.45, "\xC2\xA9 USDA NASS CDL"},

        {"usgsHydroCached", "Hydrography (USGS NHD)", "Water & hazards",
         "The National Hydrography Dataset as USGS publish it cached, so it saves offline",
         "https://basemap.nationalmap.gov/arcgis/rest/services/USGSHydroCached/MapServer/tile/{z}/{y}/{x}", "",
         FederalService::TileXyz, 0, 16, 0.85, "\xC2\xA9 USGS NHD \xC2\xB7 The National Map"},

        {"usgs3depTint", "3DEP elevation tint (USGS)", "Ground cover",
         "Elevation as color with the relief shaded into it, from the 3D Elevation Program",
         "https://elevation.nationalmap.gov/arcgis/rest/services/3DEPElevation/ImageServer/exportImage"
         "?bbox={bbox-epsg-3857}&bboxSR=3857&imageSR=3857&size=256,256&format=png32&transparent=true&f=image"
         "&renderingRule=%7B%22rasterFunction%22%3A%22Hillshade%20Elevation%20Tinted%22%7D", "",
         FederalService::TileXyz, 0, 16, 0.75, "\xC2\xA9 USGS 3DEP \xC2\xB7 The National Map"},

        
        {"usgsQuadIndex", "Quad index, 7.5' (USGS)", "Field data",
         "The 7.5-minute quadrangle grid and its sheet names",
         "https://carto.nationalmap.gov/arcgis/rest/services/map_indices/MapServer", "show:4,10",
         FederalService::ArcgisExport, 6, 16, 0.8, kUsgsAttribution},

        {"usgsShadedRelief", "Shaded relief (USGS, US only)", "Ground cover",
         "Public-domain hillshade from The National Map, draped over the basemap",
         "https://basemap.nationalmap.gov/arcgis/rest/services/USGSShadedReliefOnly/MapServer/tile/{z}/{y}/{x}", "",
         FederalService::TileXyz, 0, 16, 0.55, kUsgsAttribution},
    };
    return layers;
}

const std::vector<MergedLayer>& mergedLayers() {
    static const std::vector<MergedLayer> merged{
        {"federal/nhdHydro", "federal/usgsHydroCached"},
        {"federal/usgs3depHillshade", "federal/usgsShadedRelief"},
        {"federal/tnmAirports", "poi/aviation"},
        {"federal/tnmRecSites", "poi/trailheads"},
    };
    return merged;
}

const FederalLayer* federalLayer(std::string_view key) {
    const auto& all = federalLayers();
    const auto it = std::find_if(all.begin(), all.end(), [key](const FederalLayer& l) { return l.key == key; });
    return it == all.end() ? nullptr : &*it;
}

std::string wmsTileUrl(std::string_view serviceUrl, std::string_view layers, int x, int y, int z) {
    const double span = 2.0 * kWebMercatorHalf / static_cast<double>(1LL << z);
    const double minX = -kWebMercatorHalf + span * x;
    const double maxX = minX + span;
    const double maxY = kWebMercatorHalf - span * y;
    const double minY = maxY - span;

    std::string url(serviceUrl);
    url += url.find('?') == std::string::npos ? '?' : '&';
    url += "service=WMS&version=1.1.1&request=GetMap&srs=EPSG%3A3857&width=256&height=256";
    url += "&format=image%2Fpng&transparent=true&styles=&layers=";
    for (char c : layers) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-' ||
            c == '.' || c == ',') {
            url += c;
        } else {
            static constexpr char kHex[] = "0123456789ABCDEF";
            url += '%';
            url += kHex[(static_cast<unsigned char>(c) >> 4) & 0xF];
            url += kHex[static_cast<unsigned char>(c) & 0xF];
        }
    }
    url += "&bbox=" + arcgisBbox(minX, minY, maxX, maxY);
    return url;
}

}
