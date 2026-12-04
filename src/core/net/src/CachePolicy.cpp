#include "sa/net/CachePolicy.h"

#include <array>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace sa::net {

namespace {

using namespace std::string_view_literals;

// A test checks the order.
constexpr std::array kTileHosts{
    "tile.openstreetmap.org"sv,
    "tile.openstreetmap.fr"sv,
    "tile-cyclosm.openstreetmap.fr"sv,
    "tile.opentopomap.org"sv,
    "server.arcgisonline.com"sv,
    "services.arcgisonline.com"sv,
    "basemap.nationalmap.gov"sv,
    "elevation.nationalmap.gov"sv,
    "carto.nationalmap.gov"sv,
    "hydro.nationalmap.gov"sv,
    "imagery.nationalmap.gov"sv,
    "fwspublicservices.wim.usgs.gov"sv,
    "basemaps.cartocdn.com"sv,
    "gis.blm.gov"sv,
    "tile.waymarkedtrails.org"sv,
    "tiles.openseamap.org"sv,
    "tiles.mapterhorn.com"sv,
    "tiles.openfreemap.org"sv,
    "tiles.versatiles.org"sv,
    "tiles.emodnet-bathymetry.eu"sv,
    "gis.charttools.noaa.gov"sv,
    "maritimeboundaries.noaa.gov"sv,
    "tigerweb.geo.census.gov"sv,
    "fly.maptiles.arcgis.com"sv,
    "tiles.arcgis.com"sv,
    "tiles.maps.eox.at"sv,
    "tiles.opensnowmap.org"sv,
    "tiles.openrailwaymap.org"sv,
    "openinframap.org"sv,
    "apps.fs.usda.gov"sv,
    "wmflabs.org"sv,
};


constexpr std::array kStreamOnlyHosts{
    "google.com"sv,
    "tile.googleapis.com"sv,
    "virtualearth.net"sv,
    "atlas.microsoft.com"sv,
    "api.cesium.com"sv,
    "api.mapbox.com"sv,
    "api.maptiler.com"sv,
    "maps.hereapi.com"sv,
    "api.tomtom.com"sv,
    "tiles.stadiamaps.com"sv,
    "tile.thunderforest.com"sv,
    "api.os.uk"sv,
};

constexpr std::array kApiNoCacheHosts{
    "tas-services.pages.dev"sv,
    "api.open-meteo.com"sv,
    "marine-api.open-meteo.com"sv,
    "api.met.no"sv,
    "api.opentopodata.org"sv,
    "api.open-elevation.com"sv,
    "nominatim.openstreetmap.org"sv,
    "brouter.de"sv,
    "mesonet.agron.iastate.edu"sv,
    "services3.arcgis.com"sv,
    "api.avalanche.org"sv,
};

template <std::size_t N>
bool anyMatches(std::string_view host, const std::array<std::string_view, N>& list) {
    for (const std::string_view listed : list) {
        if (hostMatches(host, listed)) {
            return true;
        }
    }
    return false;
}

}  // namespace

bool hostMatches(std::string_view hostname, std::string_view listed) {
    if (hostname == listed) {
        return true;
    }
    return hostname.size() > listed.size() && hostname.ends_with(listed) &&
           hostname[hostname.size() - listed.size() - 1] == '.';
}

std::optional<std::string> hostOf(std::string_view url) {
    const std::size_t scheme = url.find("://");
    if (scheme == std::string_view::npos) {
        return std::nullopt;
    }
    std::string_view rest = url.substr(scheme + 3);
    if (rest.empty()) {
        return std::nullopt;
    }
    // The authority ends at the first '/', '?' or '#'.
    const std::size_t end = rest.find_first_of("/?#");
    std::string_view authority = rest.substr(0, end);
    // Drops credentials and the port.
    if (const std::size_t at = authority.rfind('@'); at != std::string_view::npos) {
        authority = authority.substr(at + 1);
    }
    if (const std::size_t colon = authority.find(':'); colon != std::string_view::npos) {
        authority = authority.substr(0, colon);
    }
    if (authority.empty()) {
        return std::nullopt;
    }
    std::string host(authority);
    for (char& c : host) {
        if (c >= 'A' && c <= 'Z') {
            c = static_cast<char>(c - 'A' + 'a');
        }
    }
    return host;
}

bool isCacheable(std::string_view url) {
    const auto host = hostOf(url);
    if (!host) {
        return false;
    }
    if (anyMatches(*host, kApiNoCacheHosts) || anyMatches(*host, kStreamOnlyHosts)) {
        return false;
    }
    return anyMatches(*host, kTileHosts);
}

std::span<const std::string_view> tileHosts() { return kTileHosts; }
std::span<const std::string_view> apiNoCacheHosts() { return kApiNoCacheHosts; }
std::span<const std::string_view> streamOnlyHosts() { return kStreamOnlyHosts; }

}  // namespace sa::net
