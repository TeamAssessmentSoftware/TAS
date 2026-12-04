#include "MapItems.h"

#include <QColor>
#include <QDateTime>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRegularExpression>
#include <QSettings>
#include <QUuid>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <set>

#include "GisDocument.h"

namespace sa::app::mapitems {

namespace {

const std::set<std::string> kOpenTypes{"line", "track", "assignment-line", "bearing", "freedraw", "route"};
constexpr const char* kLedgerKey = "items/ledger";
constexpr const char* kTombKey = "items/tombstones";
constexpr const char* kExtrasKey = "items/extras";
const std::set<std::string> kAreaTypes{"polygon", "highlight", "assignment-area", "buffer"};
const std::set<std::string> kModelledKeys{"id", "name", "desc", "color", "pinIcon", "latlng", "latlngs", "updatedAt", "syncedAt", "photo"};
constexpr const char* kSymbolField = "symbol";

struct Entry {
    std::string h;
    std::int64_t t = 0;
};

struct Store {
    bool loaded = false;
    std::map<std::string, Entry> ledger;
    std::map<std::string, std::int64_t> tombs;
    std::map<std::string, std::uint64_t> seen;
    std::map<std::string, std::string> extras;
    bool ledgerDirty = false;
    bool tombsDirty = false;
    bool extrasDirty = false;
    int quiet = 0;
};

struct Quiet {
    explicit Quiet(Store& s) : store(s) { ++store.quiet; }
    ~Quiet() { --store.quiet; }
    Quiet(const Quiet&) = delete;
    Quiet& operator=(const Quiet&) = delete;
    Store& store;
};

std::int64_t nowMs() { return QDateTime::currentMSecsSinceEpoch(); }

Store& store() {
    static Store s;
    if (!s.loaded) {
        s.loaded = true;
        QSettings settings;
        const QJsonObject ledger = QJsonDocument::fromJson(settings.value(QString::fromLatin1(kLedgerKey)).toByteArray()).object();
        for (auto it = ledger.begin(); it != ledger.end(); ++it) {
            const QJsonObject e = it.value().toObject();
            s.ledger[it.key().toStdString()] =
                Entry{e.value(QStringLiteral("h")).toString().toStdString(), static_cast<std::int64_t>(e.value(QStringLiteral("t")).toDouble())};
        }
        const QJsonObject extras = QJsonDocument::fromJson(settings.value(QString::fromLatin1(kExtrasKey)).toByteArray()).object();
        for (auto it = extras.begin(); it != extras.end(); ++it) {
            s.extras[it.key().toStdString()] = it.value().toString().toStdString();
        }
        const QJsonObject tombs = QJsonDocument::fromJson(settings.value(QString::fromLatin1(kTombKey)).toByteArray()).object();
        const std::int64_t cutoff = nowMs() - kTombstoneKeepMs;
        for (auto it = tombs.begin(); it != tombs.end(); ++it) {
            const auto t = static_cast<std::int64_t>(it.value().toDouble());
            if (t > cutoff) {
                s.tombs[it.key().toStdString()] = t;
            } else {
                s.tombsDirty = true;
            }
        }
    }
    return s;
}

void flush() {
    Store& s = store();
    QSettings settings;
    if (s.ledgerDirty) {
        QJsonObject o;
        for (const auto& [id, e] : s.ledger) {
            o[QString::fromStdString(id)] = QJsonObject{{QStringLiteral("h"), QString::fromStdString(e.h)}, {QStringLiteral("t"), static_cast<double>(e.t)}};
        }
        settings.setValue(QString::fromLatin1(kLedgerKey), QJsonDocument(o).toJson(QJsonDocument::Compact));
        s.ledgerDirty = false;
    }
    if (s.tombsDirty) {
        QJsonObject o;
        for (const auto& [id, t] : s.tombs) {
            o[QString::fromStdString(id)] = static_cast<double>(t);
        }
        settings.setValue(QString::fromLatin1(kTombKey), QJsonDocument(o).toJson(QJsonDocument::Compact));
        s.tombsDirty = false;
    }
    if (s.extrasDirty) {
        QJsonObject o;
        for (const auto& [id, extra] : s.extras) {
            o[QString::fromStdString(id)] = QString::fromStdString(extra);
        }
        settings.setValue(QString::fromLatin1(kExtrasKey), QJsonDocument(o).toJson(QJsonDocument::Compact));
        s.extrasDirty = false;
    }
}

std::string hashText(const std::string& text) {
    std::uint64_t h = 1469598103934665603ULL;
    for (const char ch : text) {
        h ^= static_cast<std::uint8_t>(ch);
        h *= 1099511628211ULL;
    }
    return std::to_string(h) + ":" + std::to_string(text.size());
}

int field(const GisLayer& layer, const char* name) { return layer.data.fieldIndex(name); }

std::string text(const gis::Feature& f, int index) {
    if (index < 0 || static_cast<std::size_t>(index) >= f.values.size()) {
        return {};
    }
    return gis::toText(f.values[static_cast<std::size_t>(index)]);
}

bool validSymbol(const std::string& symbol) {
    static const QRegularExpression symbolRe(QStringLiteral("^[A-Za-z0-9_-]{1,40}$"));
    return symbolRe.match(QString::fromStdString(symbol)).hasMatch();
}

void setText(gis::Feature& f, int index, const std::string& value) {
    if (index < 0) {
        return;
    }
    if (static_cast<std::size_t>(index) >= f.values.size()) {
        f.values.resize(static_cast<std::size_t>(index) + 1);
    }
    f.values[static_cast<std::size_t>(index)] = value;
}

std::string newId() { return "zg-" + QUuid::createUuid().toString(QUuid::WithoutBraces).left(18).toStdString(); }

std::vector<GisLayer*> itemLayers(GisDocument* document) {
    std::vector<GisLayer*> out;
    for (GisLayer* layer : document->topFirst()) {
        if (layer != nullptr && isItemsLayer(*layer)) {
            out.push_back(layer);
        }
    }
    return out;
}

nlohmann::json point(const gis::Coord& c) { return {{"lat", c.lat}, {"lng", c.lon}}; }

std::optional<nlohmann::json> featureJson(const GisLayer& layer, const gis::Feature& f, int sync) {
    const std::string id = text(f, sync);
    if (id.empty()) {
        return std::nullopt;
    }
    nlohmann::json o;
    o["id"] = id;
    o["name"] = text(f, field(layer, "name"));
    const std::string d = text(f, field(layer, "description"));
    if (!d.empty()) {
        o["desc"] = d;
    }
    const std::string c = text(f, field(layer, "colour"));
    o["color"] = c.empty() ? layer.style.symbol.stroke.name(QColor::HexRgb).toStdString() : c;
    const gis::Geometry& g = f.geometry;
    if (g.type == gis::GeomType::Point && !g.paths.empty() && !g.paths.front().empty()) {
        o["type"] = "marker";
        o["latlng"] = point(g.paths.front().front());
        const std::string symbol = text(f, field(layer, kSymbolField));
        if (!symbol.empty()) {
            o["pinIcon"] = symbol;
        }
    } else if (g.type == gis::GeomType::Line && !g.paths.empty() && g.paths.front().size() >= 2) {
        o["type"] = "line";
        nlohmann::json pts = nlohmann::json::array();
        for (const gis::Coord& p : g.paths.front()) {
            pts.push_back(point(p));
        }
        o["latlngs"] = std::move(pts);
    } else if (g.type == gis::GeomType::Polygon && !g.polygons.empty() && !g.polygons.front().empty()) {
        auto ring = g.polygons.front().front();
        if (ring.size() > 1 && ring.front().lat == ring.back().lat && ring.front().lon == ring.back().lon) {
            ring.pop_back();
        }
        if (ring.size() < 3) {
            return std::nullopt;
        }
        o["type"] = "polygon";
        nlohmann::json pts = nlohmann::json::array();
        for (const gis::Coord& p : ring) {
            pts.push_back(point(p));
        }
        o["latlngs"] = std::move(pts);
    } else {
        return std::nullopt;
    }
    const Store& s = store();
    if (const auto found = s.extras.find(id); found != s.extras.end()) {
        const nlohmann::json extra = nlohmann::json::parse(found->second, nullptr, false);
        if (extra.is_object()) {
            for (const auto& [key, value] : extra.items()) {
                if (key == "type") {
                    if (!value.is_string()) continue;
                    const std::string kind = value.get<std::string>();
                    const std::string mine = o["type"].get<std::string>();
                    const bool line = kOpenTypes.count(kind) > 0;
                    const bool area = kAreaTypes.count(kind) > 0;
                    if ((mine == "line" && line) || (mine == "polygon" && area) || (mine == "marker" && !line && !area)) {
                        o["type"] = kind;
                    }
                    continue;
                }
                if (!o.contains(key)) o[key] = value;
            }
        }
    }
    std::optional<nlohmann::json> out;
    out.emplace(std::move(o));
    return out;
}

std::optional<std::pair<GisLayer*, std::size_t>> find(GisDocument* document, const std::string& id) {
    for (GisLayer* layer : itemLayers(document)) {
        const int sync = field(*layer, kSyncField);
        if (sync < 0) {
            continue;
        }
        for (std::size_t i = 0; i < layer->data.features.size(); ++i) {
            if (text(layer->data.features[i], sync) == id) {
                return std::make_pair(layer, i);
            }
        }
    }
    return std::nullopt;
}

std::optional<gis::Coord> coordOf(const nlohmann::json& p) {
    if (!p.is_object() || !p.contains("lat") || !p.contains("lng") || !p["lat"].is_number() || !p["lng"].is_number()) {
        return std::nullopt;
    }
    const double lat = p["lat"].get<double>();
    const double lon = p["lng"].get<double>();
    if (lat < -90.0 || lat > 90.0 || lon < -180.0 || lon > 180.0) {
        return std::nullopt;
    }
    gis::Coord c;
    c.lat = lat;
    c.lon = lon;
    return c;
}

std::string str(const nlohmann::json& o, const char* key, std::size_t max) {
    if (!o.contains(key) || !o[key].is_string()) {
        return {};
    }
    return o[key].get<std::string>().substr(0, max);
}

std::int64_t stampOf(const nlohmann::json& o) {
    if (o.contains("updatedAt") && o["updatedAt"].is_number()) {
        return static_cast<std::int64_t>(o["updatedAt"].get<double>());
    }
    return 0;
}

std::string idOf(const nlohmann::json& o) {
    if (!o.contains("id")) {
        return {};
    }
    return o["id"].is_string() ? o["id"].get<std::string>() : o["id"].dump();
}

QString nowIso() { return QDateTime::currentDateTimeUtc().toString(Qt::ISODate); }

std::string rounded(const nlohmann::json& p) {
    if (!p.is_object() || !p.contains("lat") || !p.contains("lng") || !p["lat"].is_number() || !p["lng"].is_number()) {
        return "?";
    }
    return std::to_string(std::llround(p["lat"].get<double>() * 1e6)) + "," + std::to_string(std::llround(p["lng"].get<double>() * 1e6));
}

}  // namespace

bool isItemsLayer(const GisLayer& layer) {
    return layer.editable && !layer.live && layer.source.isEmpty() && !layer.isRaster() &&
           layer.name.startsWith(QStringLiteral("Map Items"));
}

bool ensureIdsFor(GisLayer& layer) {
    if (!isItemsLayer(layer)) {
        return false;
    }
    const bool had = field(layer, kSyncField) >= 0;
    const int sync = layer.data.addField(kSyncField, gis::FieldType::String);
    bool touched = !had;
    int adopt = -1;
    if (layer.data.geomType == gis::GeomType::Point && field(layer, kSymbolField) < 0) {
        adopt = layer.data.addField(kSymbolField, gis::FieldType::String);
        touched = true;
    }
    Store& s = store();
    std::set<std::string> seen;
    for (gis::Feature& f : layer.data.features) {
        std::string id = text(f, sync);
        if (id.empty() || !seen.insert(id).second) {
            id = newId();
            seen.insert(id);
            setText(f, sync, id);
            touched = true;
        }
        const auto found = adopt >= 0 ? s.extras.find(id) : s.extras.end();
        if (found == s.extras.end()) {
            continue;
        }
        nlohmann::json extra = nlohmann::json::parse(found->second, nullptr, false);
        if (!extra.is_object() || !extra.contains("pinIcon")) {
            continue;
        }
        if (extra["pinIcon"].is_string() && validSymbol(extra["pinIcon"].get<std::string>())) {
            setText(f, adopt, extra["pinIcon"].get<std::string>());
        }
        extra.erase("pinIcon");
        if (extra.empty()) {
            s.extras.erase(found);
        } else {
            found->second = extra.dump();
        }
        s.extrasDirty = true;
    }
    return touched;
}

bool ensureIds(GisDocument* document) {
    bool changed = false;
    for (GisLayer* layer : itemLayers(document)) {
        if (ensureIdsFor(*layer)) {
            changed = true;
        }
    }
    return changed;
}

std::optional<std::string> syncIdOf(const GisLayer& layer, std::size_t index) {
    const int sync = field(layer, kSyncField);
    if (!isItemsLayer(layer) || sync < 0 || index >= layer.data.features.size()) {
        return std::nullopt;
    }
    std::string id = text(layer.data.features[index], sync);
    if (id.empty()) {
        return std::nullopt;
    }
    return id;
}

std::vector<MapItem> list(const GisDocument* document) {
    Store& s = store();
    std::vector<MapItem> out;
    std::set<std::string> present;
    const std::int64_t now = nowMs();
    for (const GisLayer* layer : document->topFirst()) {
        if (layer == nullptr || !isItemsLayer(*layer)) {
            continue;
        }
        const int sync = field(*layer, kSyncField);
        if (sync < 0) {
            continue;
        }
        for (const gis::Feature& f : layer->data.features) {
            auto json = featureJson(*layer, f, sync);
            if (!json) {
                continue;
            }
            const std::string id = (*json)["id"].get<std::string>();
            const std::string h = hashText(json->dump());
            Entry& e = s.ledger[id];
            if (e.h != h) {
                e.h = h;
                e.t = std::max(now, e.t + 1);
                s.ledgerDirty = true;
            }
            present.insert(id);
            s.seen[id] = layer->id;
            out.push_back(MapItem{id, layer->id, std::move(*json), e.t});
        }
    }
    for (auto it = s.seen.begin(); s.quiet == 0 && it != s.seen.end();) {
        const GisLayer* layer = document->layer(it->second);
        if (present.count(it->first) == 0 && layer != nullptr && isItemsLayer(*layer)) {
            s.tombs[it->first] = std::max(now, s.tombs[it->first]);
            s.tombsDirty = true;
            s.ledger.erase(it->first);
            s.ledgerDirty = true;
            if (s.extras.erase(it->first) > 0) {
                s.extrasDirty = true;
            }
            it = s.seen.erase(it);
        } else if (present.count(it->first) == 0) {
            it = s.seen.erase(it);
        } else {
            ++it;
        }
    }
    flush();
    return out;
}

nlohmann::json withStamp(const MapItem& item) {
    nlohmann::json o = item.json;
    o["updatedAt"] = item.updatedAt;
    return o;
}

bool apply(GisDocument* document, const nlohmann::json& object) {
    if (!object.is_object()) {
        return false;
    }
    const std::string id = idOf(object);
    static const QRegularExpression idRe(QStringLiteral("^[A-Za-z0-9:._-]{1,64}$"));
    if (!idRe.match(QString::fromStdString(id)).hasMatch()) {
        return false;
    }
    const std::int64_t incoming = stampOf(object);
    if (blocks(id, incoming)) {
        return false;
    }
    Store& s = store();
    const Quiet hush(s);
    auto at = find(document, id);
    if (at) {
        const auto known = s.ledger.find(id);
        if (incoming <= 0 || (known != s.ledger.end() && known->second.t >= incoming)) {
            return false;
        }
    }
    const std::string type = str(object, "type", 64);
    gis::Geometry geometry;
    if (object.contains("latlngs") && object["latlngs"].is_array() && object["latlngs"].size() >= 2) {
        gis::Path path;
        for (const auto& p : object["latlngs"]) {
            if (auto c = coordOf(p)) {
                path.push_back(*c);
            }
            if (path.size() >= 100000) {
                break;
            }
        }
        if (path.size() < 2) {
            return false;
        }
        if (kOpenTypes.count(type) > 0 || path.size() < 3) {
            geometry = gis::Geometry::line(std::move(path));
        } else {
            path.push_back(path.front());
            geometry = gis::Geometry::polygon(std::move(path));
        }
    } else if (object.contains("latlng")) {
        const auto c = coordOf(object["latlng"]);
        if (!c) {
            return false;
        }
        geometry = gis::Geometry::point(c->lon, c->lat);
    } else {
        return false;
    }
    const std::string name = str(object, "name", 200);
    const std::string desc = str(object, "desc", 20000);
    std::string colour = str(object, "color", 16);
    static const QRegularExpression colourRe(QStringLiteral("^#[0-9a-fA-F]{3,8}$"));
    if (!colourRe.match(QString::fromStdString(colour)).hasMatch()) {
        colour = "#EF4444";
    }
    std::uint64_t movedFrom = 0;
    if (at && at->first->data.geomType != geometry.type) {
        at->first->data.features.erase(at->first->data.features.begin() + static_cast<std::ptrdiff_t>(at->second));
        at->first->selection.clear();
        movedFrom = at->first->id;
        at.reset();
    }
    GisLayer* layer = at ? at->first : document->itemsLayer(geometry.type, true);
    if (layer == nullptr) {
        return false;
    }
    const int sync = layer->data.addField(kSyncField, gis::FieldType::String);
    gis::Feature* f = nullptr;
    if (at) {
        f = &layer->data.features[at->second];
    } else {
        gis::Feature fresh;
        fresh.id = layer->data.nextId();
        fresh.values.resize(layer->data.fields.size());
        setText(fresh, field(*layer, "created"), nowIso().toStdString());
        layer->data.features.push_back(std::move(fresh));
        f = &layer->data.features.back();
    }
    if (layer->data.geomType == gis::GeomType::Point) {
        const int symbolAt = layer->data.addField(kSymbolField, gis::FieldType::String);
        const std::string symbol = str(object, "pinIcon", 40);
        setText(*f, symbolAt, validSymbol(symbol) ? symbol : std::string());
    }
    f->geometry = std::move(geometry);
    setText(*f, field(*layer, "name"), name);
    setText(*f, field(*layer, "description"), desc);
    setText(*f, field(*layer, "colour"), colour);
    setText(*f, sync, id);
    nlohmann::json extra = nlohmann::json::object();
    for (const auto& [key, value] : object.items()) {
        if (kModelledKeys.count(key) == 0) extra[key] = value;
    }
    if (extra.empty()) {
        if (s.extras.erase(id) > 0) s.extrasDirty = true;
    } else {
        s.extras[id] = extra.dump();
        s.extrasDirty = true;
    }
    if (const auto json = featureJson(*layer, *f, sync)) {
        s.ledger[id] = Entry{hashText(json->dump()), std::max<std::int64_t>(incoming, 1)};
        s.ledgerDirty = true;
    }
    s.seen[id] = layer->id;
    if (s.tombs.erase(id) > 0) {
        s.tombsDirty = true;
    }
    flush();
    if (movedFrom != 0) {
        document->touch(movedFrom);
    }
    document->touch(layer->id);
    return true;
}

bool remove(GisDocument* document, const std::string& id, std::int64_t at) {
    Store& s = store();
    const Quiet hush(s);
    s.tombs[id] = std::max(at > 0 ? at : nowMs(), s.tombs[id]);
    s.tombsDirty = true;
    s.seen.erase(id);
    s.ledger.erase(id);
    s.ledgerDirty = true;
    if (s.extras.erase(id) > 0) s.extrasDirty = true;
    flush();
    const auto where = find(document, id);
    if (!where) {
        return false;
    }
    where->first->data.features.erase(where->first->data.features.begin() + static_cast<std::ptrdiff_t>(where->second));
    where->first->selection.clear();
    document->touch(where->first->id);
    return true;
}

int collapseDuplicates(GisDocument* document) {
    std::map<std::string, std::vector<std::string>> groups;
    for (const MapItem& item : list(document)) {
        groups[signature(item.json)].push_back(item.id);
    }
    int removed = 0;
    for (auto& [sig, ids] : groups) {
        if (ids.size() < 2) {
            continue;
        }
        std::sort(ids.begin(), ids.end());
        for (std::size_t i = 1; i < ids.size(); ++i) {
            if (remove(document, ids[i])) {
                ++removed;
            }
        }
    }
    return removed;
}

bool blocks(const std::string& id, std::int64_t updatedAt) {
    const Store& s = store();
    const auto it = s.tombs.find(id);
    return it != s.tombs.end() && updatedAt <= it->second;
}

void bury(const std::string& id, std::int64_t at) {
    Store& s = store();
    s.tombs[id] = std::max(at > 0 ? at : nowMs(), s.tombs[id]);
    s.tombsDirty = true;
    flush();
}

void unbury(const std::string& id) {
    Store& s = store();
    if (s.tombs.erase(id) > 0) {
        s.tombsDirty = true;
        flush();
    }
}

std::vector<std::pair<std::string, std::int64_t>> tombstones() {
    std::vector<std::pair<std::string, std::int64_t>> out;
    for (const auto& [id, t] : store().tombs) {
        out.emplace_back(id, t);
    }
    return out;
}

std::string copyKey(const std::string& id) {
    static const QRegularExpression re(QStringLiteral("^(?:tak:)?SA\\.[^.]+\\.obj\\.(.+)$"));
    const auto m = re.match(QString::fromStdString(id));
    return m.hasMatch() ? m.captured(1).toStdString() : std::string();
}

std::string cotSafe(const std::string& id) {
    std::string out;
    for (const char c : id) {
        out += std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '-' || c == '_' ? c : '-';
    }
    return out;
}

std::string signature(const nlohmann::json& o) {
    std::string geom;
    if (o.contains("latlng")) {
        geom = "p" + rounded(o["latlng"]);
    } else if (o.contains("latlngs") && o["latlngs"].is_array()) {
        geom = "l";
        for (const auto& p : o["latlngs"]) {
            geom += rounded(p) + ";";
        }
    }
    return str(o, "type", 64) + '\x1f' + str(o, "name", 200) + '\x1f' + str(o, "desc", 20000) + '\x1f' +
           QString::fromStdString(str(o, "color", 16)).toLower().toStdString() + '\x1f' + geom;
}

std::string detail(const nlohmann::json& object) {
    const std::string id = idOf(object);
    const QByteArray b64 = QByteArray::fromStdString(object.dump()).toBase64();
    return "<__item v=\"1\" id=\"" + QString::fromStdString(id).toHtmlEscaped().toStdString() + "\" d=\"" + b64.toStdString() + "\"/>";
}

std::string refDetail(const std::string& id) {
    return "<__item v=\"1\" ref=\"" + QString::fromStdString(id).toHtmlEscaped().toStdString() + "\"/>";
}

std::optional<Payload> parse(const QByteArray& bytes) {
    const qsizetype at = bytes.indexOf("<__item");
    if (at < 0) {
        return std::nullopt;
    }
    const qsizetype end = bytes.indexOf('>', at);
    if (end < 0) {
        return std::nullopt;
    }
    const QString tag = QString::fromUtf8(bytes.mid(at, end - at));
    const auto attr = [&tag](const char* name) -> std::optional<QString> {
        const QRegularExpression re(QStringLiteral("\\s%1=\"([^\"]*)\"").arg(QLatin1String(name)));
        const auto m = re.match(tag);
        if (!m.hasMatch()) {
            return std::nullopt;
        }
        QString v = m.captured(1);
        v.replace(QStringLiteral("&quot;"), QStringLiteral("\""))
            .replace(QStringLiteral("&apos;"), QStringLiteral("'"))
            .replace(QStringLiteral("&#39;"), QStringLiteral("'"))
            .replace(QStringLiteral("&lt;"), QStringLiteral("<"))
            .replace(QStringLiteral("&gt;"), QStringLiteral(">"))
            .replace(QStringLiteral("&amp;"), QStringLiteral("&"));
        return v;
    };
    Payload p;
    if (const auto del = attr("del"); del && !del->isEmpty()) {
        p.kind = Payload::Kind::Delete;
        p.id = del->toStdString();
        return p;
    }
    if (const auto ref = attr("ref"); ref && !ref->isEmpty()) {
        p.kind = Payload::Kind::Ref;
        p.id = ref->toStdString();
        return p;
    }
    const auto d = attr("d");
    if (!d) {
        return std::nullopt;
    }
    const QByteArray raw = QByteArray::fromBase64(d->toLatin1());
    p.data = nlohmann::json::parse(raw.toStdString(), nullptr, false);
    if (p.data.is_discarded() || !p.data.is_object() || !p.data.contains("id")) {
        return std::nullopt;
    }
    p.id = idOf(p.data);
    return p;
}

std::string senderPeer(const QByteArray& bytes) {
    static const QRegularExpression re(QStringLiteral("uid=\"SA\\.([^\".]+)"));
    const auto m = re.match(QString::fromUtf8(bytes.left(4096)));
    return m.hasMatch() ? m.captured(1).toStdString() : std::string();
}

namespace {

std::optional<nlohmann::json> featureObject(const GisLayer& layer, std::size_t index, const std::map<std::string, nlohmann::json>& items) {
    const gis::Feature& feature = layer.data.features[index];
    if (const auto sid = syncIdOf(layer, index)) {
        if (const auto hit = items.find(*sid); hit != items.end()) {
            std::optional<nlohmann::json> found;
            found.emplace(hit->second);
            return found;
        }
    }
    const int labelField = layer.data.fieldIndex(layer.style.labelField.toStdString());
    nlohmann::json object;
    object["id"] = syncIdOf(layer, index).value_or("zt:" + std::to_string(layer.id) + ":" + std::to_string(feature.id));
    object["color"] = layer.style.symbol.stroke.name(QColor::HexRgb).toStdString();
    object["name"] = labelField >= 0 && static_cast<std::size_t>(labelField) < feature.values.size()
                         ? gis::toText(feature.values[static_cast<std::size_t>(labelField)])
                         : layer.name.toStdString();
    if (feature.geometry.type == gis::GeomType::Point && !feature.geometry.paths.empty() && !feature.geometry.paths.front().empty()) {
        const gis::Coord& at = feature.geometry.paths.front().front();
        object["type"] = "marker";
        object["latlng"] = {{"lat", at.lat}, {"lng", at.lon}};
    } else if (feature.geometry.type == gis::GeomType::Line && !feature.geometry.paths.empty()) {
        nlohmann::json points = nlohmann::json::array();
        for (const gis::Coord& at : feature.geometry.paths.front()) {
            points.push_back({{"lat", at.lat}, {"lng", at.lon}});
        }
        if (points.size() < 2) {
            return std::nullopt;
        }
        object["type"] = "line";
        object["latlngs"] = std::move(points);
    } else if (feature.geometry.type == gis::GeomType::Polygon && !feature.geometry.polygons.empty() &&
               !feature.geometry.polygons.front().empty()) {
        nlohmann::json points = nlohmann::json::array();
        for (const gis::Coord& at : feature.geometry.polygons.front().front()) {
            points.push_back({{"lat", at.lat}, {"lng", at.lon}});
        }
        if (points.size() > 1 && points.front() == points.back()) {
            points.erase(points.end() - 1);
        }
        if (points.size() < 3) {
            return std::nullopt;
        }
        object["type"] = "polygon";
        object["latlngs"] = std::move(points);
    } else {
        return std::nullopt;
    }
    return std::optional<nlohmann::json>(std::in_place, std::move(object));
}

std::map<std::string, nlohmann::json> stamped(const GisDocument* document) {
    std::map<std::string, nlohmann::json> items;
    for (const MapItem& item : list(document)) {
        items[item.id] = withStamp(item);
    }
    return items;
}

}  // namespace

std::vector<nlohmann::json> shareable(const GisDocument* document) {
    std::vector<nlohmann::json> out;
    const auto items = stamped(document);
    for (const GisLayer* layer : document->topFirst()) {
        if (layer == nullptr || layer->live || layer->isRaster() || !layer->visible) {
            continue;
        }
        for (std::size_t index = 0; index < layer->data.features.size(); ++index) {
            if (auto object = featureObject(*layer, index, items)) {
                out.push_back(std::move(*object));
            }
        }
    }
    return out;
}

std::optional<nlohmann::json> objectFor(const GisDocument* document, std::uint64_t layerId, std::size_t index) {
    const GisLayer* layer = document->layer(layerId);
    if (layer == nullptr || layer->live || layer->isRaster() || index >= layer->data.features.size()) {
        return std::nullopt;
    }
    return featureObject(*layer, index, stamped(document));
}

}  // namespace sa::app::mapitems
