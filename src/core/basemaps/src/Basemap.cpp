#include "sa/basemaps/Basemap.h"

#include "sa/basemaps/ArcgisExport.h"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <string_view>

namespace sa::basemaps {
namespace {

std::string replaceAll(std::string s, const std::string& from, const std::string& to) {
    for (std::size_t at = s.find(from); at != std::string::npos; at = s.find(from, at + to.size())) {
        s.replace(at, from.size(), to);
    }
    return s;
}

const std::vector<Basemap>& catalogue() {
    // The basemap catalog.
    static const std::vector<Basemap> k = {
        // -- Topo / terrain ---------------------------------------------------
        {"usgsTopoBase", "USGS Topo", Category::Topo,
         "https://basemap.nationalmap.gov/arcgis/rest/services/USGSTopo/MapServer/tile/{z}/{y}/{x}",
         TileOrder::ZYX, 15, "USGS The National Map: National Boundaries Dataset, 3DEP Elevation Program, Geographic Names Information System, National Hydrography Dataset, National Land Cover Database, National Structures Dataset, and National Transportation Dataset; USGS Global Ecosystems; U.S. Census Bureau TIGER/Line data; USFS Road data; Natural Earth Data; U.S. Department of State HIU; NOAA National Centers for Environmental Information"},

        {"usgsImageryTopo", "USGS Imagery + Topo", Category::Topo,
         "https://basemap.nationalmap.gov/arcgis/rest/services/USGSImageryTopo/MapServer/tile/{z}/{y}/{x}",
         TileOrder::ZYX, 15, "USGS The National Map: Orthoimagery and US Topo"},

        {"topo", "OpenTopoMap", Category::Topo,
         "https://a.tile.opentopomap.org/{z}/{x}/{y}.png",
         TileOrder::ZXY, 17, "Map data \xC2\xA9 OpenStreetMap contributors, SRTM \xC2\xB7 Map style \xC2\xA9 OpenTopoMap (CC-BY-SA)"},

        {"natgeo", "NatGeo World", Category::Topo,
         "https://server.arcgisonline.com/ArcGIS/rest/services/NatGeo_World_Map/MapServer/tile/{z}/{y}/{x}",
         TileOrder::ZYX, 16, "Powered by Esri \xC2\xB7 National Geographic, Esri, Garmin, HERE, UNEP-WCMC, USGS, NASA, ESA, METI, NRCAN, GEBCO, NOAA, increment P Corp."},

        {"esriTopo", "Esri World Topo", Category::Topo,
         "https://server.arcgisonline.com/ArcGIS/rest/services/World_Topo_Map/MapServer/tile/{z}/{y}/{x}",
         TileOrder::ZYX, 19, "Powered by Esri \xC2\xB7 Sources: Esri, HERE, Garmin, Intermap, increment P Corp., GEBCO, USGS, FAO, NPS, NRCAN, GeoBase, IGN, Kadaster NL, Ordnance Survey, Esri Japan, METI, Esri China (Hong Kong), \xC2\xA9 OpenStreetMap contributors, and the GIS User Community"},

        {"usaTopo", "Esri USA Topo (Historical)", Category::Topo,
         "https://server.arcgisonline.com/ArcGIS/rest/services/USA_Topo_Maps/MapServer/tile/{z}/{y}/{x}",
         TileOrder::ZYX, 15, "Powered by Esri \xC2\xB7 \xC2\xA9 2013 National Geographic Society, i-cubed"},

        // -- Imagery ----------------------------------------------------------
        {"satellite", "Esri Satellite", Category::Imagery,
         "https://server.arcgisonline.com/ArcGIS/rest/services/World_Imagery/MapServer/tile/{z}/{y}/{x}",
         TileOrder::ZYX, 20, "Powered by Esri \xC2\xB7 Source: Esri, Vantor, Earthstar Geographics, and the GIS User Community"},

        {"vtSatellite", "VersaTiles Satellite", Category::Imagery,
         "https://tiles.versatiles.org/tiles/satellite/{z}/{x}/{y}",
         TileOrder::ZXY, 17, "\xC2\xA9 VersaTiles sources"},

        {"googleSatellite", "Google Satellite", Category::Imagery,
         "google-tiles://satellite/{z}/{x}/{y}",
         TileOrder::ZXY, 21, "\xC2\xA9 Google", false, "google"},

        {"googleHybrid", "Google Hybrid", Category::Imagery,
         "google-tiles://hybrid/{z}/{x}/{y}",
         TileOrder::ZXY, 21, "\xC2\xA9 Google", false, "google"},

        {"usgsImagery", "USGS Imagery", Category::Imagery,
         "https://basemap.nationalmap.gov/arcgis/rest/services/USGSImageryOnly/MapServer/tile/{z}/{y}/{x}",
         TileOrder::ZYX, 16, "USDA, USGS The National Map: Orthoimagery"},

        {"fireflyImagery", "Esri Firefly Imagery", Category::Imagery,
         "https://fly.maptiles.arcgis.com/arcgis/rest/services/World_Imagery_Firefly/MapServer/tile/{z}/{y}/{x}",
         TileOrder::ZYX, 19, "Powered by Esri \xC2\xB7 Source: Esri, Vantor, Earthstar Geographics, and the GIS User Community"},

        {"sentinel2", "Sentinel-2 Cloudless", Category::Imagery,
         "https://tiles.maps.eox.at/wmts/1.0.0/s2cloudless-2024_3857/default/GoogleMapsCompatible/{z}/{y}/{x}.jpg",
         TileOrder::ZYX, 13,
         "Sentinel-2 cloudless 2024 by EOX IT Services GmbH (CC BY 4.0) \xC2\xB7 contains modified Copernicus "
         "Sentinel data 2024"},

        // -- Aeronautical -----------------------------------------------------
        {"faaSectional", "FAA VFR Sectional", Category::Aeronautical,
         "https://tiles.arcgis.com/tiles/ssFJjBXIUyZDrSYZ/arcgis/rest/services/VFR_Sectional/MapServer/tile/{z}/{y}/{x}",
         TileOrder::ZYX, 12, "Federal Aviation Administration, Aeronautical Information Services \xC2\xB7 public domain"},

        // -- Water / bathymetric ----------------------------------------------
        {"esriOcean", "Esri Ocean Basemap", Category::Water,
         "https://server.arcgisonline.com/ArcGIS/rest/services/Ocean/World_Ocean_Base/MapServer/tile/{z}/{y}/{x}",
         TileOrder::ZYX, 16, "Powered by Esri \xC2\xB7 Esri, Garmin, GEBCO, NOAA NGDC, and other contributors"},

        {"emodnetBathy", "EMODnet Bathymetry", Category::Water,
         "https://tiles.emodnet-bathymetry.eu/2020/baselayer/web_mercator/{z}/{x}/{y}.png",
         TileOrder::ZXY, 12, "\xC2\xA9 EMODnet Bathymetry Consortium"},

        {"noaaEnc", "NOAA Nautical Charts (ENC)", Category::Water,
         "https://gis.charttools.noaa.gov/arcgis/rest/services/MCS/NOAAChartDisplay/MapServer/exts/"
         "MaritimeChartService/MapServer/export"
         "?bbox={bbox-epsg-3857}&bboxSR=3857&imageSR=3857&size=256,256&dpi=96&format=png32&transparent=true&f=image",
         TileOrder::ZXY, 17, "NOAA ENC \xC2\xA9 NOAA Office of Coast Survey"},

        // -- Street -----------------------------------------------------------
        {"osm", "OpenStreetMap", Category::Street,
         "https://a.tile.openstreetmap.org/{z}/{x}/{y}.png",
         TileOrder::ZXY, 19, "\xC2\xA9 OpenStreetMap contributors"},

        {"esriStreet", "Esri World Street", Category::Street,
         "https://server.arcgisonline.com/ArcGIS/rest/services/World_Street_Map/MapServer/tile/{z}/{y}/{x}",
         TileOrder::ZYX, 19, "Powered by Esri \xC2\xB7 Sources: Esri, HERE, Garmin, USGS, Intermap, INCREMENT P, NRCan, Esri Japan, METI, Esri China (Hong Kong), Esri Korea, Esri (Thailand), NGCC, \xC2\xA9 OpenStreetMap contributors, and the GIS User Community"},

        {"humanitarian", "OSM Humanitarian", Category::Street,
         "https://a.tile.openstreetmap.fr/hot/{z}/{x}/{y}.png",
         TileOrder::ZXY, 19, "\xC2\xA9 OpenStreetMap contributors \xC2\xB7 Tiles style by Humanitarian OpenStreetMap Team, hosted by OpenStreetMap France"},

        {"cyclosm", "CyclOSM", Category::Street,
         "https://a.tile-cyclosm.openstreetmap.fr/cyclosm/{z}/{x}/{y}.png",
         TileOrder::ZXY, 18, "\xC2\xA9 OpenStreetMap contributors \xC2\xB7 CyclOSM, hosted by OpenStreetMap France"},

        // -- With your own key -------------------------------------------------
        {"googleRoadmap", "Google Roadmap", Category::Street,
         "google-tiles://roadmap/{z}/{x}/{y}",
         TileOrder::ZXY, 22, "\xC2\xA9 Google", false, "google"},
        {"googleTerrain", "Google Terrain", Category::Topo,
         "google-tiles://terrain/{z}/{x}/{y}",
         TileOrder::ZXY, 15, "\xC2\xA9 Google", false, "google"},
        {"bingAerial", "Bing Aerial", Category::Imagery,
         "bing:Aerial",
         TileOrder::ZXY, 20, "\xC2\xA9 Microsoft Corporation \xC2\xB7 Bing Maps", false, "bing"},
        {"bingHybrid", "Bing Aerial with Labels", Category::Imagery,
         "bing:AerialWithLabelsOnDemand",
         TileOrder::ZXY, 20, "\xC2\xA9 Microsoft Corporation \xC2\xB7 Bing Maps", false, "bing"},
        {"bingRoad", "Bing Road", Category::Street,
         "bing:RoadOnDemand",
         TileOrder::ZXY, 20, "\xC2\xA9 Microsoft Corporation \xC2\xB7 Bing Maps", false, "bing"},
        {"bingCanvasLight", "Bing Light", Category::Street,
         "bing:CanvasLight",
         TileOrder::ZXY, 20, "\xC2\xA9 Microsoft Corporation \xC2\xB7 Bing Maps", false, "bing"},
        {"bingCanvasDark", "Bing Dark", Category::Street,
         "bing:CanvasDark",
         TileOrder::ZXY, 20, "\xC2\xA9 Microsoft Corporation \xC2\xB7 Bing Maps", false, "bing"},
        {"bingCanvasGray", "Bing Gray", Category::Street,
         "bing:CanvasGray",
         TileOrder::ZXY, 20, "\xC2\xA9 Microsoft Corporation \xC2\xB7 Bing Maps", false, "bing"},
        {"azureImagery", "Azure Maps Satellite", Category::Imagery,
         "azure:microsoft.imagery",
         TileOrder::ZXY, 19, "\xC2\xA9 Microsoft Corporation \xC2\xB7 Azure Maps", false, "azure"},
        {"azureRoad", "Azure Maps Road", Category::Street,
         "azure:microsoft.base.road",
         TileOrder::ZXY, 22, "\xC2\xA9 Microsoft Corporation \xC2\xB7 Azure Maps \xC2\xB7 \xC2\xA9 TomTom", false, "azure"},
        {"azureDarkGrey", "Azure Maps Dark Grey", Category::Street,
         "azure:microsoft.base.darkgrey",
         TileOrder::ZXY, 22, "\xC2\xA9 Microsoft Corporation \xC2\xB7 Azure Maps \xC2\xB7 \xC2\xA9 TomTom", false, "azure"},
        {"ionBingAerial", "Bing Aerial (Cesium ion)", Category::Imagery,
         "ion:2",
         TileOrder::ZXY, 20, "\xC2\xA9 Microsoft Corporation \xC2\xB7 Bing Maps via Cesium ion", false, "ion"},
        {"ionBingHybrid", "Bing Aerial with Labels (Cesium ion)", Category::Imagery,
         "ion:3",
         TileOrder::ZXY, 20, "\xC2\xA9 Microsoft Corporation \xC2\xB7 Bing Maps via Cesium ion", false, "ion"},
        {"ionBingRoad", "Bing Road (Cesium ion)", Category::Street,
         "ion:4",
         TileOrder::ZXY, 20, "\xC2\xA9 Microsoft Corporation \xC2\xB7 Bing Maps via Cesium ion", false, "ion"},
        {"ionGoogleSatellite", "Google Satellite (Cesium ion)", Category::Imagery,
         "ion:3830184?{\"mapType\":\"satellite\"}",
         TileOrder::ZXY, 21, "\xC2\xA9 Google via Cesium ion", false, "ion"},
        {"ionGoogleHybrid", "Google Satellite with Labels (Cesium ion)", Category::Imagery,
         "ion:3830183",
         TileOrder::ZXY, 21, "\xC2\xA9 Google via Cesium ion", false, "ion"},
        {"ionGoogleRoadmap", "Google Roadmap (Cesium ion)", Category::Street,
         "ion:3830184?{\"mapType\":\"roadmap\"}",
         TileOrder::ZXY, 22, "\xC2\xA9 Google via Cesium ion", false, "ion"},
        {"mapboxSatellite", "Mapbox Satellite", Category::Imagery,
         "https://api.mapbox.com/v4/mapbox.satellite/{z}/{x}/{y}@2x.jpg90?access_token={key}",
         TileOrder::ZXY, 20, "\xC2\xA9 Mapbox \xC2\xB7 \xC2\xA9 Maxar", false, "mapbox"},
        {"mapboxSatelliteStreets", "Mapbox Satellite Streets", Category::Imagery,
         "https://api.mapbox.com/styles/v1/mapbox/satellite-streets-v12/tiles/256/{z}/{x}/{y}@2x?access_token={key}",
         TileOrder::ZXY, 20, "\xC2\xA9 Mapbox \xC2\xB7 \xC2\xA9 OpenStreetMap contributors \xC2\xB7 \xC2\xA9 Maxar", false, "mapbox"},
        {"mapboxStreets", "Mapbox Streets", Category::Street,
         "https://api.mapbox.com/styles/v1/mapbox/streets-v12/tiles/256/{z}/{x}/{y}@2x?access_token={key}",
         TileOrder::ZXY, 22, "\xC2\xA9 Mapbox \xC2\xB7 \xC2\xA9 OpenStreetMap contributors", false, "mapbox"},
        {"mapboxOutdoors", "Mapbox Outdoors", Category::Topo,
         "https://api.mapbox.com/styles/v1/mapbox/outdoors-v12/tiles/256/{z}/{x}/{y}@2x?access_token={key}",
         TileOrder::ZXY, 22, "\xC2\xA9 Mapbox \xC2\xB7 \xC2\xA9 OpenStreetMap contributors", false, "mapbox"},
        {"mapboxLight", "Mapbox Light", Category::Street,
         "https://api.mapbox.com/styles/v1/mapbox/light-v11/tiles/256/{z}/{x}/{y}@2x?access_token={key}",
         TileOrder::ZXY, 22, "\xC2\xA9 Mapbox \xC2\xB7 \xC2\xA9 OpenStreetMap contributors", false, "mapbox"},
        {"mapboxDark", "Mapbox Dark", Category::Street,
         "https://api.mapbox.com/styles/v1/mapbox/dark-v11/tiles/256/{z}/{x}/{y}@2x?access_token={key}",
         TileOrder::ZXY, 22, "\xC2\xA9 Mapbox \xC2\xB7 \xC2\xA9 OpenStreetMap contributors", false, "mapbox"},
        {"maptilerSatellite", "MapTiler Satellite", Category::Imagery,
         "https://api.maptiler.com/tiles/satellite-v2/{z}/{x}/{y}.jpg?key={key}",
         TileOrder::ZXY, 20, "\xC2\xA9 MapTiler \xC2\xB7 \xC2\xA9 OpenStreetMap contributors", false, "maptiler"},
        {"maptilerHybrid", "MapTiler Hybrid", Category::Imagery,
         "https://api.maptiler.com/maps/hybrid/256/{z}/{x}/{y}@2x.jpg?key={key}",
         TileOrder::ZXY, 20, "\xC2\xA9 MapTiler \xC2\xB7 \xC2\xA9 OpenStreetMap contributors", false, "maptiler"},
        {"maptilerStreets", "MapTiler Streets", Category::Street,
         "https://api.maptiler.com/maps/streets-v2/256/{z}/{x}/{y}@2x.png?key={key}",
         TileOrder::ZXY, 22, "\xC2\xA9 MapTiler \xC2\xB7 \xC2\xA9 OpenStreetMap contributors", false, "maptiler"},
        {"maptilerOutdoor", "MapTiler Outdoor", Category::Topo,
         "https://api.maptiler.com/maps/outdoor-v2/256/{z}/{x}/{y}@2x.png?key={key}",
         TileOrder::ZXY, 22, "\xC2\xA9 MapTiler \xC2\xB7 \xC2\xA9 OpenStreetMap contributors", false, "maptiler"},
        {"maptilerTopo", "MapTiler Topo", Category::Topo,
         "https://api.maptiler.com/maps/topo-v2/256/{z}/{x}/{y}@2x.png?key={key}",
         TileOrder::ZXY, 22, "\xC2\xA9 MapTiler \xC2\xB7 \xC2\xA9 OpenStreetMap contributors", false, "maptiler"},
        {"maptilerWinter", "MapTiler Winter", Category::Topo,
         "https://api.maptiler.com/maps/winter-v2/256/{z}/{x}/{y}@2x.png?key={key}",
         TileOrder::ZXY, 22, "\xC2\xA9 MapTiler \xC2\xB7 \xC2\xA9 OpenStreetMap contributors", false, "maptiler"},
        {"hereSatellite", "HERE Satellite", Category::Imagery,
         "https://maps.hereapi.com/v3/base/mc/{z}/{x}/{y}/jpeg?style=satellite.day&size=512&apiKey={key}",
         TileOrder::ZXY, 20, "\xC2\xA9 HERE", false, "here"},
        {"hereHybrid", "HERE Hybrid", Category::Imagery,
         "https://maps.hereapi.com/v3/base/mc/{z}/{x}/{y}/jpeg?style=explore.satellite.day&size=512&apiKey={key}",
         TileOrder::ZXY, 20, "\xC2\xA9 HERE", false, "here"},
        {"hereExplore", "HERE Explore", Category::Street,
         "https://maps.hereapi.com/v3/base/mc/{z}/{x}/{y}/png8?style=explore.day&size=512&apiKey={key}",
         TileOrder::ZXY, 20, "\xC2\xA9 HERE", false, "here"},
        {"hereExploreNight", "HERE Explore Night", Category::Street,
         "https://maps.hereapi.com/v3/base/mc/{z}/{x}/{y}/png8?style=explore.night&size=512&apiKey={key}",
         TileOrder::ZXY, 20, "\xC2\xA9 HERE", false, "here"},
        {"hereTopo", "HERE Topographic", Category::Topo,
         "https://maps.hereapi.com/v3/base/mc/{z}/{x}/{y}/png8?style=topo.day&size=512&apiKey={key}",
         TileOrder::ZXY, 20, "\xC2\xA9 HERE", false, "here"},
        {"tomtomSatellite", "TomTom Satellite", Category::Imagery,
         "https://api.tomtom.com/map/1/tile/sat/main/{z}/{x}/{y}.jpg?key={key}",
         TileOrder::ZXY, 19, "\xC2\xA9 TomTom", false, "tomtom"},
        {"tomtomBasic", "TomTom Basic", Category::Street,
         "https://api.tomtom.com/map/1/tile/basic/main/{z}/{x}/{y}.png?tileSize=512&key={key}",
         TileOrder::ZXY, 22, "\xC2\xA9 TomTom", false, "tomtom"},
        {"tomtomNight", "TomTom Night", Category::Street,
         "https://api.tomtom.com/map/1/tile/basic/night/{z}/{x}/{y}.png?tileSize=512&key={key}",
         TileOrder::ZXY, 22, "\xC2\xA9 TomTom", false, "tomtom"},
        {"stadiaSatellite", "Stadia Alidade Satellite", Category::Imagery,
         "https://tiles.stadiamaps.com/tiles/alidade_satellite/{z}/{x}/{y}@2x.jpg?api_key={key}",
         TileOrder::ZXY, 20, "\xC2\xA9 CNES, Distribution Airbus DS, \xC2\xA9 Airbus DS, \xC2\xA9 PlanetObserver (contains Copernicus data) \xC2\xB7 \xC2\xA9 Stadia Maps \xC2\xB7 \xC2\xA9 OpenMapTiles \xC2\xB7 \xC2\xA9 OpenStreetMap contributors", false, "stadia"},
        {"stadiaSmooth", "Stadia Alidade Smooth", Category::Street,
         "https://tiles.stadiamaps.com/tiles/alidade_smooth/{z}/{x}/{y}@2x.png?api_key={key}",
         TileOrder::ZXY, 20, "\xC2\xA9 Stadia Maps \xC2\xB7 \xC2\xA9 OpenMapTiles \xC2\xB7 \xC2\xA9 OpenStreetMap contributors", false, "stadia"},
        {"stadiaSmoothDark", "Stadia Alidade Smooth Dark", Category::Street,
         "https://tiles.stadiamaps.com/tiles/alidade_smooth_dark/{z}/{x}/{y}@2x.png?api_key={key}",
         TileOrder::ZXY, 20, "\xC2\xA9 Stadia Maps \xC2\xB7 \xC2\xA9 OpenMapTiles \xC2\xB7 \xC2\xA9 OpenStreetMap contributors", false, "stadia"},
        {"stadiaOutdoors", "Stadia Outdoors", Category::Topo,
         "https://tiles.stadiamaps.com/tiles/outdoors/{z}/{x}/{y}@2x.png?api_key={key}",
         TileOrder::ZXY, 20, "\xC2\xA9 Stadia Maps \xC2\xB7 \xC2\xA9 OpenMapTiles \xC2\xB7 \xC2\xA9 OpenStreetMap contributors", false, "stadia"},
        {"stamenTerrain", "Stamen Terrain", Category::Topo,
         "https://tiles.stadiamaps.com/tiles/stamen_terrain/{z}/{x}/{y}@2x.png?api_key={key}",
         TileOrder::ZXY, 18, "\xC2\xA9 Stadia Maps \xC2\xB7 \xC2\xA9 Stamen Design \xC2\xB7 \xC2\xA9 OpenMapTiles \xC2\xB7 \xC2\xA9 OpenStreetMap contributors", false, "stadia"},
        {"stamenToner", "Stamen Toner", Category::Street,
         "https://tiles.stadiamaps.com/tiles/stamen_toner/{z}/{x}/{y}@2x.png?api_key={key}",
         TileOrder::ZXY, 20, "\xC2\xA9 Stadia Maps \xC2\xB7 \xC2\xA9 Stamen Design \xC2\xB7 \xC2\xA9 OpenMapTiles \xC2\xB7 \xC2\xA9 OpenStreetMap contributors", false, "stadia"},
        {"stamenWatercolor", "Stamen Watercolor", Category::Street,
         "https://tiles.stadiamaps.com/tiles/stamen_watercolor/{z}/{x}/{y}.jpg?api_key={key}",
         TileOrder::ZXY, 16, "\xC2\xA9 Stadia Maps \xC2\xB7 \xC2\xA9 Stamen Design \xC2\xB7 \xC2\xA9 OpenMapTiles \xC2\xB7 \xC2\xA9 OpenStreetMap contributors", false, "stadia"},
        {"tfOutdoors", "Thunderforest Outdoors", Category::Topo,
         "https://tile.thunderforest.com/outdoors/{z}/{x}/{y}@2x.png?apikey={key}",
         TileOrder::ZXY, 22, "Maps \xC2\xA9 Thunderforest \xC2\xB7 Data \xC2\xA9 OpenStreetMap contributors", false, "thunderforest"},
        {"tfLandscape", "Thunderforest Landscape", Category::Topo,
         "https://tile.thunderforest.com/landscape/{z}/{x}/{y}@2x.png?apikey={key}",
         TileOrder::ZXY, 22, "Maps \xC2\xA9 Thunderforest \xC2\xB7 Data \xC2\xA9 OpenStreetMap contributors", false, "thunderforest"},
        {"tfCycle", "OpenCycleMap", Category::Street,
         "https://tile.thunderforest.com/cycle/{z}/{x}/{y}@2x.png?apikey={key}",
         TileOrder::ZXY, 22, "Maps \xC2\xA9 Thunderforest \xC2\xB7 Data \xC2\xA9 OpenStreetMap contributors", false, "thunderforest"},
        {"tfTransport", "Thunderforest Transport", Category::Street,
         "https://tile.thunderforest.com/transport/{z}/{x}/{y}@2x.png?apikey={key}",
         TileOrder::ZXY, 22, "Maps \xC2\xA9 Thunderforest \xC2\xB7 Data \xC2\xA9 OpenStreetMap contributors", false, "thunderforest"},
        {"tfAtlas", "Thunderforest Atlas", Category::Street,
         "https://tile.thunderforest.com/atlas/{z}/{x}/{y}@2x.png?apikey={key}",
         TileOrder::ZXY, 22, "Maps \xC2\xA9 Thunderforest \xC2\xB7 Data \xC2\xA9 OpenStreetMap contributors", false, "thunderforest"},
        {"osOutdoor", "OS Outdoor (Great Britain)", Category::Topo,
         "https://api.os.uk/maps/raster/v1/zxy/Outdoor_3857/{z}/{x}/{y}.png?key={key}",
         TileOrder::ZXY, 16, "Contains OS data \xC2\xA9 Crown copyright and database rights", false, "os"},
        {"osRoad", "OS Road (Great Britain)", Category::Street,
         "https://api.os.uk/maps/raster/v1/zxy/Road_3857/{z}/{x}/{y}.png?key={key}",
         TileOrder::ZXY, 16, "Contains OS data \xC2\xA9 Crown copyright and database rights", false, "os"},
        {"osLight", "OS Light (Great Britain)", Category::Street,
         "https://api.os.uk/maps/raster/v1/zxy/Light_3857/{z}/{x}/{y}.png?key={key}",
         TileOrder::ZXY, 16, "Contains OS data \xC2\xA9 Crown copyright and database rights", false, "os"},
    };
    return k;
}

}  // namespace

const std::vector<Basemap>& all() { return catalogue(); }

const std::vector<KeyProvider>& keyProviders() {
    static const std::vector<KeyProvider> k = {
        {"google", "Google Maps", "API key", "https://console.cloud.google.com/google/maps-apis/credentials",
         "Enable the Map Tiles API in the key's Google Cloud project. Google needs a billing account on that project "
         "and bills only past its free monthly allowance. Google's demo keys do not include the Map Tiles API, so "
         "they cannot load map tiles."},
        {"bing", "Bing Maps", "key", "https://www.bingmapsportal.com/",
         "Microsoft stopped issuing new Bing Maps keys to most accounts; existing Enterprise keys keep working. "
         "Bing imagery also comes through Cesium ion with a free account."},
        {"azure", "Azure Maps", "subscription key", "https://portal.azure.com/#create/Microsoft.Maps",
         "Create an Azure Maps account, then copy its primary key from Authentication."},
        {"ion", "Cesium ion", "access token", "https://ion.cesium.com/tokens",
         "A free Cesium ion account's default token opens Bing Maps imagery and Google Maps 2D."},
        {"mapbox", "Mapbox", "access token", "https://account.mapbox.com/access-tokens/",
         "Your default public token works. Free up to Mapbox's monthly allowance."},
        {"maptiler", "MapTiler", "API key", "https://cloud.maptiler.com/account/keys/",
         "The free plan covers non-commercial use."},
        {"here", "HERE", "API key", "https://platform.here.com/admin/apps",
         "Create an app, then an API key under its credentials."},
        {"tomtom", "TomTom", "API key", "https://developer.tomtom.com/user/me/apps",
         "Create an app; its key includes the Map Display API."},
        {"stadia", "Stadia Maps", "API key", "https://client.stadiamaps.com/dashboard/",
         "Create a property and copy its API key. Free for non-commercial use."},
        {"thunderforest", "Thunderforest", "API key", "https://manage.thunderforest.com/dashboard",
         "The free Hobby Project plan includes a key."},
        {"os", "Ordnance Survey", "API key", "https://osdatahub.os.uk/",
         "Add the OS Maps API to a project. Great Britain only; the free plan covers zooms up to 16."},
    };
    return k;
}

const KeyProvider* keyProvider(const std::string& id) {
    const auto& k = keyProviders();
    const auto it = std::find_if(k.begin(), k.end(), [&](const KeyProvider& p) { return p.id == id; });
    return it == k.end() ? nullptr : &*it;
}

bool needsKey(const Basemap& b) { return !b.provider.empty(); }

bool isUrlTemplate(const Basemap& b) {
    return b.urlTemplate.rfind("https://", 0) == 0 || b.urlTemplate.rfind("http://", 0) == 0;
}

std::string withoutBlankTiles(const std::string& urlTemplate) {
    const bool tiles = urlTemplate.find("/MapServer/tile/") != std::string::npos ||
                       urlTemplate.find("/ImageServer/tile/") != std::string::npos;
    if (!tiles || urlTemplate.find("blankTile=") != std::string::npos) {
        return urlTemplate;
    }
    return urlTemplate + (urlTemplate.find('?') == std::string::npos ? "?" : "&") + "blankTile=false";
}

std::string withKey(const std::string& urlTemplate, const std::string& key) {
    return replaceAll(urlTemplate, "{key}", key);
}

std::vector<const Basemap*> byProvider(const std::string& provider) {
    std::vector<const Basemap*> out;
    for (const Basemap& b : catalogue()) {
        if (b.provider == provider) {
            out.push_back(&b);
        }
    }
    return out;
}

std::string googleType(const Basemap& b) {
    static const std::string kPrefix = "google-tiles://";
    if (b.urlTemplate.rfind(kPrefix, 0) != 0) {
        return {};
    }
    const std::size_t end = b.urlTemplate.find('/', kPrefix.size());
    return b.urlTemplate.substr(kPrefix.size(), end == std::string::npos ? std::string::npos : end - kPrefix.size());
}

bool isGoogle(const Basemap& b) { return !googleType(b).empty(); }

std::string googleTileTemplate(const std::string& session, const std::string& key) {
    return "https://tile.googleapis.com/v1/2dtiles/{z}/{x}/{y}?session=" + session + "&key=" + key;
}

std::string googleSessionBody(const std::string& type, const std::string& language, const std::string& region) {
    const std::string mapType = type == "roadmap" || type == "terrain" ? type : "satellite";
    const std::string layers =
        type == "hybrid" || type == "terrain" ? R"("layerTypes":["layerRoadmap"],)" : "";
    return R"({"mapType":")" + mapType + R"(",)" + layers + R"("language":")" + language + R"(","region":")" + region +
           R"("})";
}

const Basemap* byId(const std::string& id) {
    const auto& c = catalogue();
    const auto it = std::find_if(c.begin(), c.end(), [&](const Basemap& b) { return b.id == id; });
    return it == c.end() ? nullptr : &*it;
}

std::string defaultId() { return "satellite"; }

std::string tileUrl(const Basemap& b, int z, int x, int y) {
    std::string s = withoutBlankTiles(b.urlTemplate);
    if (s.find("{bbox-epsg-3857}") != std::string::npos) {
        const double span = (2.0 * kWebMercatorHalf) / std::pow(2.0, static_cast<double>(z));
        const double minX = -kWebMercatorHalf + span * static_cast<double>(x);
        const double maxY = kWebMercatorHalf - span * static_cast<double>(y);
        s = replaceAll(s, "{bbox-epsg-3857}", arcgisBbox(minX, maxY - span, minX + span, maxY));
    }
    s = replaceAll(s, "{z}", std::to_string(z));
    // The template already carries the server's own axis order.
    s = replaceAll(s, "{x}", std::to_string(x));
    s = replaceAll(s, "{y}", std::to_string(y));
    return s;
}

const char* categoryLabel(Category c) {
    switch (c) {
        case Category::Topo: return "Topographic";
        case Category::Imagery: return "Imagery";
        case Category::Aeronautical: return "Aeronautical";
        case Category::Water: return "Water & bathymetric";
        case Category::Street: return "Street";
    }
    return "Other";
}

}  // namespace sa::basemaps
