#include "sa/gis/VectorIO.h"

#include "OgrConvert.h"

#include <cpl_conv.h>
#include <cpl_string.h>
#include <cpl_vsi.h>
#include <gdal_priv.h>
#include <ogr_spatialref.h>
#include <ogrsf_frmts.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <map>
#include <memory>

namespace sa::gis {
namespace {

using detail::ensureRegistered;
using detail::toOgr;
using detail::Parts;
using detail::collect;

std::string lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string extensionOf(const std::string& path) {
    const auto slash = path.find_last_of("/\\");
    const auto dot = path.find_last_of('.');
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) {
        return {};
    }
    return lower(path.substr(dot + 1));
}

std::string stemOf(const std::string& path) {
    const auto slash = path.find_last_of("/\\");
    std::string name = slash == std::string::npos ? path : path.substr(slash + 1);
    const auto dot = name.find_last_of('.');
    if (dot != std::string::npos && dot > 0) {
        name = name.substr(0, dot);
    }
    return name;
}

struct ErrorCapture {
    std::string last;
    static void CPL_STDCALL handler(CPLErr level, CPLErrorNum, const char* message) {
        auto* self = static_cast<ErrorCapture*>(CPLGetErrorHandlerUserData());
        if (self != nullptr && level >= CE_Failure && message != nullptr) {
            self->last = message;
        }
    }
    ErrorCapture() { CPLPushErrorHandlerEx(&ErrorCapture::handler, this); }
    ~ErrorCapture() { CPLPopErrorHandler(); }
    ErrorCapture(const ErrorCapture&) = delete;
    ErrorCapture& operator=(const ErrorCapture&) = delete;
};

FieldType fieldTypeOf(const OGRFieldDefn& f) {
    switch (f.GetType()) {
        case OFTInteger:
            return f.GetSubType() == OFSTBoolean ? FieldType::Boolean : FieldType::Integer;
        case OFTInteger64:
            return FieldType::Integer;
        case OFTReal:
            return FieldType::Real;
        case OFTDate:
        case OFTDateTime:
        case OFTTime:
            return FieldType::Date;
        default:
            return FieldType::String;
    }
}

Value valueOf(OGRFeature& feature, int i, FieldType type) {
    if (!feature.IsFieldSetAndNotNull(i)) {
        return {};
    }
    switch (type) {
        case FieldType::Integer:
            return static_cast<std::int64_t>(feature.GetFieldAsInteger64(i));
        case FieldType::Boolean:
            return feature.GetFieldAsInteger(i) != 0;
        case FieldType::Real:
            return feature.GetFieldAsDouble(i);
        default:
            return std::string(feature.GetFieldAsString(i));
    }
}

const std::map<std::string, const char*>& writeDrivers() {
    static const std::map<std::string, const char*> drivers{
        {"geojson", "GeoJSON"}, {"json", "GeoJSON"},        {"kml", "KML"},         {"gpx", "GPX"},
        {"shp", "ESRI Shapefile"}, {"gpkg", "GPKG"},        {"csv", "CSV"},         {"fgb", "FlatGeobuf"},
        {"gml", "GML"},         {"dxf", "DXF"},             {"sqlite", "SQLite"},   {"tab", "MapInfo File"},
        {"geojsonl", "GeoJSONSeq"}};
    return drivers;
}

std::string findInZip(const std::string& zipPath, const std::vector<std::string>& wanted) {
    const std::string root = "/vsizip/" + zipPath;
    std::vector<std::string> stack{root};
    while (!stack.empty()) {
        const std::string dir = stack.back();
        stack.pop_back();
        char** entries = VSIReadDir(dir.c_str());
        if (entries == nullptr) {
            continue;
        }
        for (int i = 0; entries[i] != nullptr; ++i) {
            const std::string child = dir + "/" + entries[i];
            const std::string ext = extensionOf(entries[i]);
            if (std::find(wanted.begin(), wanted.end(), ext) != wanted.end()) {
                CSLDestroy(entries);
                return child;
            }
            VSIStatBufL stat;
            if (VSIStatL(child.c_str(), &stat) == 0 && VSI_ISDIR(stat.st_mode)) {
                stack.push_back(child);
            }
        }
        CSLDestroy(entries);
    }
    return {};
}

void assignSrs(OGRSpatialReference& srs) {
    srs.importFromEPSG(4326);
    srs.SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
}

OGRFieldType ogrTypeOf(FieldType t) {
    switch (t) {
        case FieldType::Integer:
            return OFTInteger64;
        case FieldType::Real:
            return OFTReal;
        case FieldType::Boolean:
            return OFTInteger;
        default:
            return OFTString;
    }
}

int findNameField(const FeatureSet& set) {
    for (const char* candidate : {"name", "title", "label", "id"}) {
        const int i = set.fieldIndex(candidate);
        if (i >= 0) {
            return i;
        }
    }
    return -1;
}

bool writeLayer(GDALDataset& ds, const std::string& driver, const FeatureSet& set, const std::string& layerName,
                std::string& error) {
    OGRSpatialReference srs;
    assignSrs(srs);
    OGRwkbGeometryType type = wkbUnknown;
    bool multi = false;
    for (const Feature& f : set.features) {
        multi = multi || f.geometry.paths.size() > 1 || f.geometry.polygons.size() > 1;
    }
    switch (set.geomType) {
        case GeomType::Point:
            type = wkbPoint;
            break;
        case GeomType::Line:
            type = multi ? wkbMultiLineString : wkbLineString;
            break;
        case GeomType::Polygon:
            type = multi ? wkbMultiPolygon : wkbPolygon;
            break;
        case GeomType::None:
            type = wkbNone;
            break;
    }
    std::string name = layerName;
    if (driver == "GPX") {
        if (set.geomType == GeomType::Point) {
            name = "waypoints";
        } else if (set.geomType == GeomType::Line) {
            name = "tracks";
            type = wkbMultiLineString;
        } else {
            error = "GPX holds waypoints and tracks, not polygons";
            return false;
        }
    }
    char** options = nullptr;
    if (driver == "CSV") {
        options = CSLSetNameValue(options, "GEOMETRY", "AS_WKT");
    }
    if (driver == "GPKG" || driver == "SQLite") {
        options = CSLSetNameValue(options, "SPATIAL_INDEX", "YES");
    }
    OGRLayer* layer = ds.CreateLayer(name.c_str(), type == wkbNone ? nullptr : &srs, type, options);
    CSLDestroy(options);
    if (layer == nullptr) {
        error = "could not create layer \"" + name + "\"";
        return false;
    }
    std::vector<int> map(set.fields.size(), -1);
    const int nameField = findNameField(set);
    for (std::size_t i = 0; i < set.fields.size(); ++i) {
        std::string fieldName = set.fields[i].name;
        if (driver == "GPX" && static_cast<int>(i) == nameField) {
            fieldName = "name";
        }
        OGRFieldDefn defn(fieldName.c_str(), ogrTypeOf(set.fields[i].type));
        if (set.fields[i].type == FieldType::Boolean) {
            defn.SetSubType(OFSTBoolean);
        }
        if (layer->CreateField(&defn) == OGRERR_NONE) {
            map[i] = layer->GetLayerDefn()->GetFieldIndex(fieldName.c_str());
            if (map[i] < 0) {
                map[i] = layer->GetLayerDefn()->GetFieldCount() - 1;
            }
        }
    }
    const bool transaction = layer->StartTransaction() == OGRERR_NONE;
    for (const Feature& f : set.features) {
        OGRFeature* out = OGRFeature::CreateFeature(layer->GetLayerDefn());
        for (std::size_t i = 0; i < set.fields.size() && i < f.values.size(); ++i) {
            if (map[i] < 0) {
                continue;
            }
            const Value& v = f.values[i];
            if (isNull(v)) {
                out->SetFieldNull(map[i]);
            } else if (const auto* b = std::get_if<bool>(&v)) {
                out->SetField(map[i], *b ? 1 : 0);
            } else if (const auto* n = std::get_if<std::int64_t>(&v)) {
                out->SetField(map[i], static_cast<GIntBig>(*n));
            } else if (const auto* d = std::get_if<double>(&v)) {
                out->SetField(map[i], *d);
            } else {
                out->SetField(map[i], std::get<std::string>(v).c_str());
            }
        }
        if (auto geometry = toOgr(f.geometry)) {
            if (driver == "GPX" && set.geomType == GeomType::Line &&
                wkbFlatten(geometry->getGeometryType()) == wkbLineString) {
                auto multiLine = std::make_unique<OGRMultiLineString>();
                multiLine->addGeometry(geometry.get());
                geometry = std::move(multiLine);
            }
            if (type == wkbMultiPolygon && wkbFlatten(geometry->getGeometryType()) == wkbPolygon) {
                geometry.reset(OGRGeometryFactory::forceToMultiPolygon(geometry.release()));
            }
            if (type == wkbMultiLineString && wkbFlatten(geometry->getGeometryType()) == wkbLineString) {
                geometry.reset(OGRGeometryFactory::forceToMultiLineString(geometry.release()));
            }
            out->SetGeometryDirectly(geometry.release());
        }
        const OGRErr err = layer->CreateFeature(out);
        OGRFeature::DestroyFeature(out);
        if (err != OGRERR_NONE) {
            if (transaction) {
                [[maybe_unused]] const OGRErr commitErr = layer->CommitTransaction();
            }
            error = "a feature could not be written";
            return false;
        }
    }
    if (transaction) {
        if (layer->CommitTransaction() != OGRERR_NONE) {
            error = "the features could not be committed";
            return false;
        }
    }
    return true;
}

ReadResult readDataset(const std::string& openPath, const std::string& displayName, char** openOptions,
                       const std::string& only = std::string()) {
    ReadResult result;
    ErrorCapture errors;
    std::unique_ptr<GDALDataset> ds(
        GDALDataset::Open(openPath.c_str(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, openOptions, nullptr));
    if (!ds) {
        result.error = errors.last.empty() ? "not a vector format this program can read" : errors.last;
        return result;
    }
    OGRSpatialReference wgs84;
    assignSrs(wgs84);
    const int layerCount = ds->GetLayerCount();
    for (int li = 0; li < layerCount; ++li) {
        OGRLayer* layer = ds->GetLayer(li);
        if (layer == nullptr || (!only.empty() && only != layer->GetName())) {
            continue;
        }
        std::unique_ptr<OGRCoordinateTransformation> transform;
        if (const OGRSpatialReference* src = layer->GetSpatialRef()) {
            if (!src->IsSame(&wgs84)) {
                std::unique_ptr<OGRSpatialReference> source(src->Clone());
                source->SetAxisMappingStrategy(OAMS_TRADITIONAL_GIS_ORDER);
                transform.reset(OGRCreateCoordinateTransformation(source.get(), &wgs84));
                if (!transform) {
                    result.notes.push_back(std::string("layer \"") + layer->GetName() +
                                           "\" is in a coordinate system that cannot be converted to WGS84");
                    continue;
                }
            }
        }
        OGRFeatureDefn* defn = layer->GetLayerDefn();
        FeatureSet base;
        const std::string layerName = layer->GetName();
        base.name = layerCount > 1 || !only.empty() ? layerName : displayName;
        for (int i = 0; i < defn->GetFieldCount(); ++i) {
            const OGRFieldDefn* f = defn->GetFieldDefn(i);
            base.fields.push_back(Field{f->GetNameRef(), fieldTypeOf(*f)});
        }
        FeatureSet points = base;
        FeatureSet lines = base;
        FeatureSet polygons = base;
        FeatureSet table = base;
        points.geomType = GeomType::Point;
        lines.geomType = GeomType::Line;
        polygons.geomType = GeomType::Polygon;
        table.geomType = GeomType::None;
        layer->ResetReading();
        std::int64_t serial = 0;
        std::size_t failedTransforms = 0;
        for (OGRFeature* raw = layer->GetNextFeature(); raw != nullptr; raw = layer->GetNextFeature()) {
            std::unique_ptr<OGRFeature, void (*)(OGRFeature*)> feature(raw, OGRFeature::DestroyFeature);
            ++serial;
            std::vector<Value> values;
            values.reserve(base.fields.size());
            for (std::size_t i = 0; i < base.fields.size(); ++i) {
                values.push_back(valueOf(*feature, static_cast<int>(i), base.fields[i].type));
            }
            const std::int64_t id = feature->GetFID() == OGRNullFID ? serial : static_cast<std::int64_t>(feature->GetFID());
            OGRGeometry* geometry = feature->GetGeometryRef();
            if (geometry == nullptr || geometry->IsEmpty()) {
                table.features.push_back(Feature{id, Geometry{}, std::move(values)});
                continue;
            }
            if (transform && geometry->transform(transform.get()) != OGRERR_NONE) {
                ++failedTransforms;
                continue;
            }
            Parts parts;
            collect(geometry, parts);
            if (!parts.points.empty()) {
                points.features.push_back(Feature{id, parts.points, values});
            }
            if (!parts.lines.empty()) {
                lines.features.push_back(Feature{id, parts.lines, values});
            }
            if (!parts.polygons.empty()) {
                polygons.features.push_back(Feature{id, parts.polygons, values});
            }
        }
        if (failedTransforms > 0) {
            result.notes.push_back(std::to_string(failedTransforms) + " features of \"" + layerName +
                                   "\" could not be placed in WGS84 and were left out");
        }
        const int kinds = (points.features.empty() ? 0 : 1) + (lines.features.empty() ? 0 : 1) +
                          (polygons.features.empty() ? 0 : 1);
        const auto push = [&](FeatureSet& set, const char* suffix) {
            if (set.features.empty()) {
                return;
            }
            if (kinds > 1) {
                set.name += std::string(" (") + suffix + ")";
            }
            result.layers.push_back(std::move(set));
        };
        push(points, "points");
        push(lines, "lines");
        push(polygons, "polygons");
        if (kinds == 0 && !table.features.empty()) {
            result.layers.push_back(std::move(table));
        }
    }
    if (result.layers.empty() && result.error.empty()) {
        result.error = "the file holds no features";
    }
    return result;
}

}

const std::vector<VectorFormat>& vectorFormats() {
    static const std::vector<VectorFormat> formats{
        {"GeoJSON", {"geojson", "json"}, "GeoJSON", true},
        {"KML / KMZ", {"kml", "kmz"}, "KML", true},
        {"GPX", {"gpx"}, "GPX", true},
        {"Shapefile", {"shp", "zip"}, "ESRI Shapefile", true},
        {"GeoPackage", {"gpkg"}, "GPKG", true},
        {"CSV with coordinates", {"csv", "txt"}, "CSV", true},
        {"FlatGeobuf", {"fgb"}, "FlatGeobuf", true},
        {"GML", {"gml"}, "GML", true},
        {"AutoCAD DXF", {"dxf"}, "DXF", true},
        {"MapInfo", {"tab", "mif"}, "MapInfo File", true},
        {"SpatiaLite / SQLite", {"sqlite", "db"}, "SQLite", true},
        {"GeoJSON Lines", {"geojsonl", "geojsons"}, "GeoJSONSeq", true},
        {"Esri File Geodatabase", {"gdb"}, "OpenFileGDB", false},
        {"OpenStreetMap", {"osm", "pbf"}, "OSM", false},
    };
    return formats;
}

void initialiseGdal(const std::string& dataDir) {
    if (!dataDir.empty()) {
        CPLSetConfigOption("GDAL_DATA", (dataDir + "/gdal").c_str());
        const std::string proj = dataDir + "/proj";
        const char* paths[] = {proj.c_str(), nullptr};
        OSRSetPROJSearchPaths(paths);
    }
    ensureRegistered();
}

std::string gdalVersion() { return GDALVersionInfo("RELEASE_NAME"); }

ReadResult readVector(const std::string& pathUtf8) {
    ensureRegistered();
    const std::string ext = extensionOf(pathUtf8);
    const std::string stem = stemOf(pathUtf8);
    std::string open = pathUtf8;
    char** options = nullptr;
    if (ext == "kmz") {
        const std::string inner = findInZip(pathUtf8, {"kml"});
        if (inner.empty()) {
            ReadResult r;
            r.error = "the KMZ holds no KML document";
            return r;
        }
        open = inner;
    } else if (ext == "zip") {
        const std::string inner = findInZip(pathUtf8, {"shp", "gpkg", "geojson", "kml", "gpx", "fgb", "gml", "tab"});
        open = inner.empty() ? "/vsizip/" + pathUtf8 : inner;
    } else if (ext == "csv" || ext == "txt") {
        options = CSLSetNameValue(options, "X_POSSIBLE_NAMES", "lon,lng,long,longitude,x,x_lon,easting,*lon*");
        options = CSLSetNameValue(options, "Y_POSSIBLE_NAMES", "lat,latitude,y,y_lat,northing,*lat*");
        options = CSLSetNameValue(options, "GEOM_POSSIBLE_NAMES", "wkt,geometry,geom,the_geom");
        options = CSLSetNameValue(options, "KEEP_GEOM_COLUMNS", "YES");
        options = CSLSetNameValue(options, "AUTODETECT_TYPE", "YES");
        options = CSLSetNameValue(options, "EMPTY_STRING_AS_NULL", "YES");
    }
    ReadResult r = readDataset(open, stem, options);
    CSLDestroy(options);
    return r;
}

ReadResult readVectorText(const std::string& text, const std::string& nameHint) {
    ensureRegistered();
    static int serial = 0;
    std::string ext = extensionOf(nameHint);
    if (ext.empty()) {
        const auto first = text.find_first_not_of(" \t\r\n");
        ext = (first != std::string::npos && text[first] == '<') ? "kml" : "geojson";
        if (text.find("<gpx") != std::string::npos) {
            ext = "gpx";
        }
    }
    const std::string path = "/vsimem/sa_text_" + std::to_string(++serial) + "." + ext;
    VSILFILE* f = VSIFileFromMemBuffer(path.c_str(), reinterpret_cast<GByte*>(const_cast<char*>(text.data())),
                                       static_cast<vsi_l_offset>(text.size()), FALSE);
    if (f == nullptr) {
        ReadResult r;
        r.error = "the text could not be read";
        return r;
    }
    VSIFCloseL(f);
    ReadResult r = readVector(path);
    VSIUnlink(path.c_str());
    for (FeatureSet& set : r.layers) {
        if (set.name.rfind("sa_text_", 0) == 0) {
            set.name = stemOf(nameHint).empty() ? std::string("Pasted features") : stemOf(nameHint);
        }
    }
    return r;
}

bool writeVector(const std::string& pathUtf8, const FeatureSet& set, std::string& error) {
    return writeVectorLayers(pathUtf8, {&set}, error);
}

bool writeVectorLayers(const std::string& pathUtf8, const std::vector<const FeatureSet*>& sets, std::string& error) {
    ensureRegistered();
    ErrorCapture errors;
    const std::string ext = extensionOf(pathUtf8);
    const auto it = writeDrivers().find(ext);
    if (it == writeDrivers().end()) {
        error = "this program cannot write ." + ext + " files";
        return false;
    }
    const std::string driverName = it->second;
    GDALDriver* driver = GetGDALDriverManager()->GetDriverByName(driverName.c_str());
    if (driver == nullptr) {
        error = "the " + driverName + " writer is not available";
        return false;
    }
    VSIStatBufL stat;
    if (VSIStatL(pathUtf8.c_str(), &stat) == 0) {
        driver->Delete(pathUtf8.c_str());
        VSIUnlink(pathUtf8.c_str());
    }
    char** options = nullptr;
    if (driverName == "GPX") {
        options = CSLSetNameValue(options, "GPX_USE_EXTENSIONS", "YES");
    }
    if (driverName == "KML" && !sets.empty()) {
        const int nameField = findNameField(*sets.front());
        if (nameField >= 0) {
            options = CSLSetNameValue(options, "NameField", sets.front()->fields[static_cast<std::size_t>(nameField)].name.c_str());
        }
        const int desc = sets.front()->fieldIndex("description");
        if (desc >= 0) {
            options = CSLSetNameValue(options, "DescriptionField", sets.front()->fields[static_cast<std::size_t>(desc)].name.c_str());
        }
    }
    std::unique_ptr<GDALDataset> ds(driver->Create(pathUtf8.c_str(), 0, 0, 0, GDT_Unknown, options));
    CSLDestroy(options);
    if (!ds) {
        error = errors.last.empty() ? "the file could not be created" : errors.last;
        return false;
    }
    const bool single = driverName == "ESRI Shapefile" || driverName == "CSV" || driverName == "FlatGeobuf" ||
                  driverName == "GeoJSON" || driverName == "GeoJSONSeq" || driverName == "MapInfo File";
    if (single && sets.size() > 1) {
        error = "a ." + ext + " file holds one layer; export each layer on its own";
        return false;
    }
    for (const FeatureSet* set : sets) {
        std::string layerName = set->name.empty() ? stemOf(pathUtf8) : set->name;
        if (single) {
            layerName = stemOf(pathUtf8);
        }
        if (!writeLayer(*ds, driverName, *set, layerName, error)) {
            return false;
        }
    }
    ds.reset();
    return true;
}

std::vector<std::string> layerNames(const std::string& source, std::string& error) {
    ensureRegistered();
    ErrorCapture errors;
    std::vector<std::string> out;
    std::unique_ptr<GDALDataset> ds(
        GDALDataset::Open(source.c_str(), GDAL_OF_VECTOR | GDAL_OF_READONLY, nullptr, nullptr, nullptr));
    if (!ds) {
        error = errors.last.empty() ? "the service did not answer as a vector source" : errors.last;
        return out;
    }
    for (int i = 0; i < ds->GetLayerCount(); ++i) {
        if (OGRLayer* layer = ds->GetLayer(i)) {
            out.emplace_back(layer->GetName());
        }
    }
    return out;
}

ReadResult readVectorLayer(const std::string& source, const std::string& layer) {
    ensureRegistered();
    return readDataset(source, layer, nullptr, layer);
}

namespace {

std::optional<double> rational(const std::string& text) {
    std::vector<double> parts;
    std::string current;
    for (char c : text) {
        if ((c >= '0' && c <= '9') || c == '.' || c == '-') {
            current += c;
        } else if (!current.empty()) {
            parts.push_back(std::strtod(current.c_str(), nullptr));
            current.clear();
        }
    }
    if (!current.empty()) {
        parts.push_back(std::strtod(current.c_str(), nullptr));
    }
    if (parts.empty()) {
        return std::nullopt;
    }
    double v = parts[0];
    if (parts.size() > 1) {
        v += parts[1] / 60.0;
    }
    if (parts.size() > 2) {
        v += parts[2] / 3600.0;
    }
    return v;
}

}

std::optional<PhotoInfo> photoLocation(const std::string& path, std::string& error) {
    ensureRegistered();
    ErrorCapture errors;
    std::unique_ptr<GDALDataset> ds(GDALDataset::Open(path.c_str(), GDAL_OF_RASTER | GDAL_OF_READONLY));
    if (!ds) {
        error = "the photo could not be read";
        return std::nullopt;
    }
    const auto item = [&ds](const char* key) {
        const char* v = ds->GetMetadataItem(key);
        return v != nullptr ? std::string(v) : std::string();
    };
    const auto lat = rational(item("EXIF_GPSLatitude"));
    const auto lon = rational(item("EXIF_GPSLongitude"));
    if (!lat || !lon) {
        error = "the photo carries no GPS position";
        return std::nullopt;
    }
    PhotoInfo info;
    info.lat = item("EXIF_GPSLatitudeRef").rfind('S', 0) == 0 ? -*lat : *lat;
    info.lon = item("EXIF_GPSLongitudeRef").rfind('W', 0) == 0 ? -*lon : *lon;
    if (const auto alt = rational(item("EXIF_GPSAltitude"))) {
        info.altitudeM = item("EXIF_GPSAltitudeRef").find('1') != std::string::npos ? -*alt : *alt;
    }
    info.directionDeg = rational(item("EXIF_GPSImgDirection"));
    info.taken = item("EXIF_DateTimeOriginal");
    if (info.taken.empty()) {
        info.taken = item("EXIF_DateTime");
    }
    return info;
}

std::string toGeoJson(const FeatureSet& set) {

    ensureRegistered();
    static int serial = 0;
    const std::string path = "/vsimem/sa_out_" + std::to_string(++serial) + ".geojson";
    std::string error;
    if (!writeVector(path, set, error)) {
        return {};
    }
    vsi_l_offset length = 0;
    GByte* bytes = VSIGetMemFileBuffer(path.c_str(), &length, FALSE);
    std::string out = bytes != nullptr ? std::string(reinterpret_cast<const char*>(bytes), static_cast<std::size_t>(length)) : std::string();
    VSIUnlink(path.c_str());
    return out;
}

}
