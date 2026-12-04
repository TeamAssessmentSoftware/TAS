#include "sa/basemaps/ArcgisExport.h"

#include <cctype>
#include <cmath>
#include <string>
#include <utility>
#include <vector>

#include "sa/js/Number.h"

namespace sa::basemaps {

namespace {

// Encodes a query value.
std::string encode(std::string_view value) {
    static const char* kHex = "0123456789ABCDEF";
    std::string out;
    for (const char c : value) {
        const auto b = static_cast<unsigned char>(c);
        const bool alnum = (b < 0x80) && (std::isalnum(b) != 0);
        if (alnum || c == '*' || c == '-' || c == '.' || c == '_') {
            out.push_back(c);
        } else if (c == ' ') {
            out.push_back('+');
        } else {
            out.push_back('%');
            out.push_back(kHex[b >> 4]);
            out.push_back(kHex[b & 0x0F]);
        }
    }
    return out;
}

}  // namespace

std::string arcgisBbox(double minX, double minY, double maxX, double maxY) {
    // Writes each number in its shortest form.
    return sa::js::numberToString(minX) + "," + sa::js::numberToString(minY) + "," +
           sa::js::numberToString(maxX) + "," + sa::js::numberToString(maxY);
}

std::string arcgisExportTileUrl(std::string_view serviceUrl, int x, int y, int z,
                                std::optional<std::string_view> arcgisLayers) {
    return arcgisExportTileUrl(serviceUrl, x, y, z, arcgisLayers, std::nullopt);
}

std::string arcgisExportTileUrl(std::string_view serviceUrl, int x, int y, int z,
                                std::optional<std::string_view> arcgisLayers,
                                std::optional<std::string_view> arcgisDrawing) {
    // The tile's edges.
    const double n = std::pow(2.0, static_cast<double>(z));
    const double span = (2.0 * kWebMercatorHalf) / n;
    const double minX = -kWebMercatorHalf + static_cast<double>(x) * span;
    const double maxY = kWebMercatorHalf - static_cast<double>(y) * span;

    const std::string bbox = arcgisBbox(minX, maxY - span, minX + span, maxY);

    // Keeps a fixed parameter order.
    std::vector<std::pair<std::string, std::string>> params = {
        {"bbox", bbox},   {"bboxSR", "3857"},  {"imageSR", "3857"},
        {"size", "256,256"}, {"dpi", "96"},    {"format", "png32"},
        {"transparent", "true"}, {"f", "image"},
    };
    if (arcgisDrawing) {
        params.emplace_back("dynamicLayers", std::string(*arcgisDrawing));
    } else if (arcgisLayers) {
        params.emplace_back("layers", std::string(*arcgisLayers));
    }

    // Strips one trailing slash.
    std::string base(serviceUrl);
    if (!base.empty() && base.back() == '/') base.pop_back();

    std::string out = base + "/export?";
    bool first = true;
    for (const auto& [k, v] : params) {
        if (!first) out.push_back('&');
        first = false;
        out.append(encode(k)).push_back('=');
        out.append(encode(v));
    }
    return out;
}

}  // namespace sa::basemaps
