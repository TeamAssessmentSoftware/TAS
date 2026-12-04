// The basemap catalog, as data.

#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace sa::basemaps {

enum class Category {
    Topo,
    Imagery,
    Aeronautical,
    Water,
    Street,
};

// Which order the server wants the tile indices in.
enum class TileOrder {
    ZXY,  // Column before row
    ZYX,  // Row before column
};

struct Basemap {
    std::string id;
    std::string label;
    Category category = Category::Topo;
    std::string urlTemplate;
    TileOrder order = TileOrder::ZXY;

    // The deepest zoom the server actually has tiles for.
    int nativeMaxZoom = 19;

    std::string attribution;

    bool offlineAllowed = true;

    std::string provider{};
};

struct KeyProvider {
    std::string id;
    std::string name;
    std::string keyName;
    std::string signupUrl;
    std::string note;
};

// Every basemap, in picker order.
const std::vector<Basemap>& all();

// Look one up by id.
const Basemap* byId(const std::string& id);

// The id the app opens on.
std::string defaultId();

// Expand a template for one tile.
std::string tileUrl(const Basemap& b, int z, int x, int y);

const char* categoryLabel(Category c);

const std::vector<KeyProvider>& keyProviders();
const KeyProvider* keyProvider(const std::string& id);
bool needsKey(const Basemap& b);
bool isUrlTemplate(const Basemap& b);
// Asks an ArcGIS tile service for an error instead of a picture when it has no tile.
std::string withoutBlankTiles(const std::string& urlTemplate);
std::string withKey(const std::string& urlTemplate, const std::string& key);
std::vector<const Basemap*> byProvider(const std::string& provider);

std::string googleType(const Basemap& b);
bool isGoogle(const Basemap& b);
std::string googleTileTemplate(const std::string& session, const std::string& key);
std::string googleSessionBody(const std::string& type, const std::string& language, const std::string& region);

}  // namespace sa::basemaps
