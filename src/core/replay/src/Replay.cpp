#include "sa/replay/Replay.h"

#include <sqlite3.h>
#include <tinyxml2.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <map>
#include <set>
#include <variant>

#include "sa/cot/Cot.h"
#include "sa/tak/Event.h"
#include "sa/tak/Proto.h"
#include "sa/js/Number.h"

namespace sa::replay {
namespace {

struct Civil {
    std::int64_t year = 1970;
    unsigned month = 1;
    unsigned day = 1;
};

Civil civilFromDays(std::int64_t z) {
    z += 719468;
    const std::int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    const auto doe = static_cast<unsigned>(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const std::int64_t y = static_cast<std::int64_t>(yoe) + era * 400;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    const unsigned d = doy - (153 * mp + 2) / 5 + 1;
    const unsigned m = mp < 10 ? mp + 3 : mp - 9;
    return Civil{m <= 2 ? y + 1 : y, m, d};
}

struct Parts {
    Civil date;
    int hour = 0;
    int minute = 0;
    int second = 0;
    int millis = 0;
};

Parts partsOf(std::int64_t ms) {
    std::int64_t days = ms / 86400000;
    std::int64_t rest = ms % 86400000;
    if (rest < 0) {
        rest += 86400000;
        --days;
    }
    Parts p;
    p.date = civilFromDays(days);
    p.hour = static_cast<int>(rest / 3600000);
    p.minute = static_cast<int>(rest / 60000 % 60);
    p.second = static_cast<int>(rest / 1000 % 60);
    p.millis = static_cast<int>(rest % 1000);
    return p;
}

std::string isoMs(std::int64_t ms) {
    const Parts p = partsOf(ms);
    std::array<char, 40> buf{};
    std::snprintf(buf.data(), buf.size(), "%04lld-%02u-%02uT%02d:%02d:%02d.%03dZ", static_cast<long long>(p.date.year),
                  p.date.month, p.date.day, p.hour, p.minute, p.second, p.millis);
    return buf.data();
}

std::string number(double value) {
    std::array<char, 64> buf{};
    const auto result = std::to_chars(buf.data(), buf.data() + buf.size(), value);
    return std::string(buf.data(), result.ptr);
}

bool startsWith(std::string_view text, std::string_view prefix) {
    return text.size() >= prefix.size() && text.compare(0, prefix.size(), prefix) == 0;
}

struct Tag {
    std::size_t begin = std::string_view::npos;
    std::size_t end = std::string_view::npos;
};

Tag findTag(std::string_view xml, std::string_view name, std::size_t from = 0) {
    const std::string open = "<" + std::string(name);
    std::size_t at = xml.find(open, from);
    while (at != std::string_view::npos) {
        const std::size_t next = at + open.size();
        if (next < xml.size() && (xml[next] == ' ' || xml[next] == '\t' || xml[next] == '\n' || xml[next] == '\r' ||
                                  xml[next] == '>' || xml[next] == '/')) {
            break;
        }
        at = xml.find(open, next);
    }
    if (at == std::string_view::npos) {
        return {};
    }
    char quote = 0;
    for (std::size_t i = at + open.size(); i < xml.size(); ++i) {
        const char c = xml[i];
        if (quote != 0) {
            if (c == quote) {
                quote = 0;
            }
        } else if (c == '"' || c == '\'') {
            quote = c;
        } else if (c == '>') {
            return Tag{at, i + 1};
        }
    }
    return {};
}

struct AttrSpan {
    std::size_t valueBegin = 0;
    std::size_t valueEnd = 0;
};

std::optional<AttrSpan> attrIn(std::string_view xml, Tag tag, std::string_view name) {
    if (tag.begin == std::string_view::npos) {
        return std::nullopt;
    }
    std::size_t i = tag.begin + 1;
    while (i < tag.end && xml[i] != ' ' && xml[i] != '\t' && xml[i] != '\n' && xml[i] != '\r') {
        ++i;
    }
    while (i < tag.end) {
        while (i < tag.end && (xml[i] == ' ' || xml[i] == '\t' || xml[i] == '\n' || xml[i] == '\r')) {
            ++i;
        }
        const std::size_t nameBegin = i;
        while (i < tag.end && xml[i] != '=' && xml[i] != ' ' && xml[i] != '>' && xml[i] != '/') {
            ++i;
        }
        const std::string_view key = xml.substr(nameBegin, i - nameBegin);
        while (i < tag.end && xml[i] == ' ') {
            ++i;
        }
        if (i >= tag.end || xml[i] != '=') {
            ++i;
            continue;
        }
        ++i;
        while (i < tag.end && xml[i] == ' ') {
            ++i;
        }
        if (i >= tag.end || (xml[i] != '"' && xml[i] != '\'')) {
            continue;
        }
        const char quote = xml[i++];
        const std::size_t valueBegin = i;
        while (i < tag.end && xml[i] != quote) {
            ++i;
        }
        if (key == name) {
            return AttrSpan{valueBegin, i};
        }
        ++i;
    }
    return std::nullopt;
}

std::optional<std::string> attrOf(std::string_view xml, std::string_view tag, std::string_view name) {
    const Tag t = findTag(xml, tag);
    const auto span = attrIn(xml, t, name);
    if (!span) {
        return std::nullopt;
    }
    return std::string(xml.substr(span->valueBegin, span->valueEnd - span->valueBegin));
}

void appendJsonString(std::string& out, std::string_view text) {
    out.push_back('"');
    for (const char ch : text) {
        const auto c = static_cast<unsigned char>(ch);
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            case '\b': out += "\\b"; break;
            case '\f': out += "\\f"; break;
            default:
                if (c < 0x20) {
                    std::array<char, 8> buf{};
                    std::snprintf(buf.data(), buf.size(), "\\u%04x", c);
                    out += buf.data();
                } else {
                    out.push_back(ch);
                }
        }
    }
    out.push_back('"');
}

void appendUtf8(std::string& out, std::uint32_t cp) {
    if (cp < 0x80) {
        out.push_back(static_cast<char>(cp));
    } else if (cp < 0x800) {
        out.push_back(static_cast<char>(0xC0 | (cp >> 6)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else if (cp < 0x10000) {
        out.push_back(static_cast<char>(0xE0 | (cp >> 12)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    } else {
        out.push_back(static_cast<char>(0xF0 | (cp >> 18)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(static_cast<char>(0x80 | (cp & 0x3F)));
    }
}

class JsonReader {
public:
    explicit JsonReader(std::string_view text) : s_(text) {}

    bool object(std::map<std::string, std::string>& out) {
        if (s_.size() >= 3 && static_cast<unsigned char>(s_[0]) == 0xEF && static_cast<unsigned char>(s_[1]) == 0xBB &&
            static_cast<unsigned char>(s_[2]) == 0xBF) {
            i_ = 3;
        }
        skip();
        if (!eat('{')) {
            return false;
        }
        skip();
        if (eat('}')) {
            return true;
        }
        while (true) {
            skip();
            std::string key;
            if (!string(key)) {
                return false;
            }
            skip();
            if (!eat(':')) {
                return false;
            }
            skip();
            std::string value;
            if (peek() == '"') {
                if (!string(value)) {
                    return false;
                }
            } else if (!literal(value)) {
                return false;
            }
            out[key] = value;
            skip();
            if (eat(',')) {
                continue;
            }
            return eat('}');
        }
    }

private:
    char peek() const { return i_ < s_.size() ? s_[i_] : '\0'; }
    bool eat(char c) {
        if (peek() == c) {
            ++i_;
            return true;
        }
        return false;
    }
    void skip() {
        while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\n' || s_[i_] == '\r' || s_[i_] == '\t')) {
            ++i_;
        }
    }
    bool hex4(std::uint32_t& value) {
        if (i_ + 4 > s_.size()) {
            return false;
        }
        value = 0;
        for (int k = 0; k < 4; ++k) {
            const char c = s_[i_++];
            value <<= 4;
            if (c >= '0' && c <= '9') {
                value |= static_cast<std::uint32_t>(c - '0');
            } else if (c >= 'a' && c <= 'f') {
                value |= static_cast<std::uint32_t>(c - 'a' + 10);
            } else if (c >= 'A' && c <= 'F') {
                value |= static_cast<std::uint32_t>(c - 'A' + 10);
            } else {
                return false;
            }
        }
        return true;
    }
    bool string(std::string& out) {
        if (!eat('"')) {
            return false;
        }
        while (i_ < s_.size()) {
            const char c = s_[i_++];
            if (c == '"') {
                return true;
            }
            if (c != '\\') {
                out.push_back(c);
                continue;
            }
            if (i_ >= s_.size()) {
                return false;
            }
            const char e = s_[i_++];
            switch (e) {
                case '"': out.push_back('"'); break;
                case '\\': out.push_back('\\'); break;
                case '/': out.push_back('/'); break;
                case 'b': out.push_back('\b'); break;
                case 'f': out.push_back('\f'); break;
                case 'n': out.push_back('\n'); break;
                case 'r': out.push_back('\r'); break;
                case 't': out.push_back('\t'); break;
                case 'u': {
                    std::uint32_t cp = 0;
                    if (!hex4(cp)) {
                        return false;
                    }
                    if (cp >= 0xD800 && cp <= 0xDBFF && i_ + 6 <= s_.size() && s_[i_] == '\\' && s_[i_ + 1] == 'u') {
                        i_ += 2;
                        std::uint32_t low = 0;
                        if (!hex4(low)) {
                            return false;
                        }
                        cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
                    }
                    appendUtf8(out, cp);
                    break;
                }
                default: return false;
            }
        }
        return false;
    }
    bool literal(std::string& out) {
        const std::size_t begin = i_;
        while (i_ < s_.size() && s_[i_] != ',' && s_[i_] != '}' && s_[i_] != ' ' && s_[i_] != '\n' && s_[i_] != '\r') {
            ++i_;
        }
        out = std::string(s_.substr(begin, i_ - begin));
        if (out == "null") {
            out.clear();
        }
        return i_ > begin;
    }

    std::string_view s_;
    std::size_t i_ = 0;
};

std::string_view text(sqlite3_stmt* stmt, int column) {
    const auto* p = sqlite3_column_text(stmt, column);
    if (p == nullptr) {
        return {};
    }
    return std::string_view(reinterpret_cast<const char*>(p), static_cast<std::size_t>(sqlite3_column_bytes(stmt, column)));
}

std::string cotTypeOf(const Event& e) { return e.type == kCot ? rootAttribute(e.message, "type").value_or(std::string()) : std::string(); }

}  // namespace

std::string chatJson(const ChatMessage& chat) {
    std::string out = "{";
    const auto field = [&out](const char* key, std::string_view value, bool last = false) {
        appendJsonString(out, key);
        out.push_back(':');
        appendJsonString(out, value);
        if (!last) {
            out.push_back(',');
        }
    };
    field("Content", chat.content);
    field("Id", chat.id);
    field("FromId", chat.fromId);
    field("FromName", chat.fromName);
    field("ToId", chat.toId);
    field("ToName", chat.toName);
    std::string time = isoMs(chat.timeMs);
    time.insert(time.size() - 1, "0000");
    field("Time", time, true);
    out.push_back('}');
    return out;
}

std::optional<ChatMessage> parseChat(std::string_view json) {
    std::map<std::string, std::string> fields;
    JsonReader reader(json);
    if (!reader.object(fields)) {
        return std::nullopt;
    }
    ChatMessage chat;
    chat.content = fields["Content"];
    chat.id = fields["Id"];
    chat.fromId = fields["FromId"];
    chat.fromName = fields["FromName"];
    chat.toId = fields["ToId"];
    chat.toName = fields["ToName"];
    chat.timeMs = cot::msFromIso(fields["Time"]).value_or(0);
    return chat;
}

std::optional<ChatMessage> chatFromCot(std::string_view xml, std::int64_t nowMs) {
    const auto event = cot::decodeFrame(xml, nowMs);
    if (!event) {
        return std::nullopt;
    }
    const auto* chat = std::get_if<cot::Chat>(&*event);
    if (chat == nullptr) {
        return std::nullopt;
    }
    ChatMessage m;
    m.content = chat->text;
    const auto dot = chat->uid.rfind('.');
    m.id = dot == std::string::npos ? chat->uid : chat->uid.substr(dot + 1);
    m.fromName = chat->from;
    const std::string room = chat->room.empty() ? std::string(kAllChatRooms) : chat->room;
    if (room == kAllChatRooms || chat->chatId.empty() || chat->chatId == room) {
        m.fromId = room;
        m.toId = room;
        m.toName = room;
    } else {
        m.fromId = chat->senderUid;
        m.toId = chat->chatId;
        m.toName = room;
    }
    m.timeMs = chat->ts > 0 ? chat->ts : nowMs;
    return m;
}

Event chatEvent(const ChatMessage& chat, std::int64_t timeMs) {
    Event e;
    e.uid = chat.id;
    e.type = std::string(kChat);
    e.message = chatJson(chat);
    e.source = chat.fromId;
    e.time = timeMs;
    return e;
}

std::unique_ptr<Database> Database::open(const std::string& path, std::string* error) {
    sqlite3* db = nullptr;
    if (sqlite3_open_v2(path.c_str(), &db, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, nullptr) != SQLITE_OK) {
        if (error != nullptr) {
            *error = db != nullptr ? sqlite3_errmsg(db) : "cannot open";
        }
        sqlite3_close(db);
        return nullptr;
    }
    char* message = nullptr;
    if (sqlite3_exec(db,
                     "CREATE TABLE IF NOT EXISTS events (id INTEGER PRIMARY KEY AUTOINCREMENT, uid TEXT, type TEXT, "
                     "message TEXT, source TEXT, time INTEGER)",
                     nullptr, nullptr, &message) != SQLITE_OK) {
        if (error != nullptr) {
            *error = message != nullptr ? message : "cannot create the events table";
        }
        sqlite3_free(message);
        sqlite3_close(db);
        return nullptr;
    }
    return std::unique_ptr<Database>(new Database(db));
}

Database::~Database() { sqlite3_close(db_); }

bool Database::append(Event& event) {
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "INSERT INTO events (uid, type, message, source, time) VALUES (?, ?, ?, ?, ?)", -1, &stmt,
                           nullptr) != SQLITE_OK) {
        return false;
    }
    sqlite3_bind_text(stmt, 1, event.uid.c_str(), static_cast<int>(event.uid.size()), SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 2, event.type.c_str(), static_cast<int>(event.type.size()), SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 3, event.message.c_str(), static_cast<int>(event.message.size()), SQLITE_TRANSIENT);
    sqlite3_bind_text(stmt, 4, event.source.c_str(), static_cast<int>(event.source.size()), SQLITE_TRANSIENT);
    sqlite3_bind_int64(stmt, 5, event.time);
    const bool ok = sqlite3_step(stmt) == SQLITE_DONE;
    sqlite3_finalize(stmt);
    if (ok) {
        event.id = sqlite3_last_insert_rowid(db_);
    }
    return ok;
}

bool Database::appendAll(std::vector<Event>& events) {
    if (sqlite3_exec(db_, "BEGIN", nullptr, nullptr, nullptr) != SQLITE_OK) {
        return false;
    }
    for (Event& e : events) {
        if (!append(e)) {
            sqlite3_exec(db_, "ROLLBACK", nullptr, nullptr, nullptr);
            return false;
        }
    }
    return sqlite3_exec(db_, "COMMIT", nullptr, nullptr, nullptr) == SQLITE_OK;
}

std::int64_t Database::count() const {
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT count(*) FROM events", -1, &stmt, nullptr) != SQLITE_OK) {
        return 0;
    }
    std::int64_t n = 0;
    if (sqlite3_step(stmt) == SQLITE_ROW) {
        n = sqlite3_column_int64(stmt, 0);
    }
    sqlite3_finalize(stmt);
    return n;
}

std::vector<Event> Database::events() const {
    std::vector<Event> out;
    sqlite3_stmt* stmt = nullptr;
    if (sqlite3_prepare_v2(db_, "SELECT id, uid, type, message, source, time FROM events ORDER BY id", -1, &stmt, nullptr) !=
        SQLITE_OK) {
        return out;
    }
    while (sqlite3_step(stmt) == SQLITE_ROW) {
        Event e;
        e.id = sqlite3_column_int64(stmt, 0);
        e.uid = std::string(text(stmt, 1));
        e.type = std::string(text(stmt, 2));
        e.message = std::string(text(stmt, 3));
        e.source = std::string(text(stmt, 4));
        e.time = sqlite3_column_int64(stmt, 5);
        out.push_back(std::move(e));
    }
    sqlite3_finalize(stmt);
    return out;
}

Summary summarize(const std::vector<Event>& events) {
    Summary s;
    s.events = events.size();
    std::set<std::string> uids;
    bool first = true;
    for (const Event& e : events) {
        if (e.type == kChat) {
            ++s.chats;
        } else if (e.type == kCot && cotTypeOf(e) != "t-x-d-d") {
            uids.insert(e.uid);
        }
        if (first || e.time < s.start) {
            s.start = e.time;
        }
        if (first || e.time > s.end) {
            s.end = e.time;
        }
        first = false;
    }
    s.mapItems = uids.size();
    return s;
}

void sortByTime(std::vector<Event>& events) {
    std::stable_sort(events.begin(), events.end(), [](const Event& a, const Event& b) { return a.time < b.time; });
}

std::optional<std::string> eventXml(std::string_view bytes, std::int64_t nowMs) {
    if (bytes.empty()) {
        return std::nullopt;
    }
    if (static_cast<unsigned char>(bytes.front()) == tak::kMagic) {
        if (const auto payload = tak::parseMesh(bytes)) {
            if (const auto event = tak::decodeEvent(*payload, nowMs)) {
                return event->xml();
            }
        }
        if (const auto length = tak::readVarint(bytes.substr(1))) {
            const std::size_t begin = 1 + length->second;
            if (begin + length->first <= bytes.size()) {
                const auto message = tak::decodeMessage(bytes.substr(begin, static_cast<std::size_t>(length->first)), nowMs);
                if (message && message->event) {
                    return message->event->xml();
                }
            }
        }
        return std::nullopt;
    }
    const std::size_t begin = bytes.find("<event");
    if (begin == std::string_view::npos) {
        return std::nullopt;
    }
    const std::size_t close = bytes.rfind("</event>");
    if (close != std::string_view::npos && close > begin) {
        return std::string(bytes.substr(begin, close + 8 - begin));
    }
    const Tag root = findTag(bytes, "event", begin);
    if (root.end != std::string_view::npos && root.end >= 2 && bytes[root.end - 2] == '/') {
        return std::string(bytes.substr(begin, root.end - begin));
    }
    return std::nullopt;
}

bool isChat(std::string_view cotType) { return startsWith(cotType, "b-t-f"); }

bool recordable(std::string_view cotType) {
    if (cotType.empty() || isChat(cotType)) {
        return false;
    }
    if (cotType == "t-x-c-t" || cotType == "t-x-c-t-r" || cotType == "b-f-t-r" || cotType == "b-f-t-a") {
        return false;
    }
    return !startsWith(cotType, "t-x-takp") && !startsWith(cotType, "t-x-m-c");
}

std::optional<std::string> rootAttribute(std::string_view xml, std::string_view name) { return attrOf(xml, "event", name); }

std::optional<LatLon> pointOf(std::string_view xml) {
    const auto lat = attrOf(xml, "point", "lat");
    const auto lon = attrOf(xml, "point", "lon");
    if (!lat || !lon) {
        return std::nullopt;
    }
    double a = 0.0;
    double b = 0.0;
    const auto ra = sa::js::decimalFromChars(lat->data(), lat->data() + lat->size(), a);
    const auto rb = sa::js::decimalFromChars(lon->data(), lon->data() + lon->size(), b);
    if (ra.ec != std::errc() || rb.ec != std::errc() || !std::isfinite(a) || !std::isfinite(b)) {
        return std::nullopt;
    }
    return LatLon{a, b};
}

std::string deletedUid(std::string_view xml) { return attrOf(xml, "link", "uid").value_or(std::string()); }

std::string shiftTimes(std::string_view xml, std::int64_t offsetMs) {
    std::string out(xml);
    const Tag root = findTag(out, "event");
    if (root.begin == std::string::npos) {
        return out;
    }
    std::vector<std::pair<AttrSpan, std::string>> edits;
    for (const std::string_view name : {std::string_view("time"), std::string_view("start"), std::string_view("stale")}) {
        const auto span = attrIn(out, root, name);
        if (!span) {
            continue;
        }
        const auto ms = cot::msFromIso(std::string_view(out).substr(span->valueBegin, span->valueEnd - span->valueBegin));
        if (ms) {
            edits.emplace_back(*span, isoMs(*ms + offsetMs));
        }
    }
    std::sort(edits.begin(), edits.end(), [](const auto& a, const auto& b) { return a.first.valueBegin > b.first.valueBegin; });
    for (const auto& [span, value] : edits) {
        out.replace(span.valueBegin, span.valueEnd - span.valueBegin, value);
    }
    return out;
}

bool inside(const std::vector<LatLon>& polygon, double lat, double lon) {
    if (polygon.size() < 3) {
        return true;
    }
    bool in = false;
    for (std::size_t i = 0, j = polygon.size() - 1; i < polygon.size(); j = i++) {
        const auto [yi, xi] = polygon[i];
        const auto [yj, xj] = polygon[j];
        if ((yi > lat) != (yj > lat) && lon < (xj - xi) * (lat - yi) / (yj - yi) + xi) {
            in = !in;
        }
    }
    return in;
}

std::optional<Event> cotEvent(std::string_view xml, std::string_view source, std::int64_t timeMs) {
    const auto uid = rootAttribute(xml, "uid");
    if (!uid || uid->empty()) {
        return std::nullopt;
    }
    Event e;
    e.uid = *uid;
    e.type = std::string(kCot);
    e.message = std::string(xml);
    e.source = std::string(source);
    e.time = timeMs;
    return e;
}

std::vector<std::size_t> stateAt(const std::vector<Event>& events, std::int64_t time) {
    std::map<std::string, std::size_t> latest;
    for (std::size_t i = 0; i < events.size(); ++i) {
        const Event& e = events[i];
        if (e.time > time) {
            break;
        }
        if (e.type != kCot) {
            continue;
        }
        if (cotTypeOf(e) == "t-x-d-d") {
            latest.erase(deletedUid(e.message));
            continue;
        }
        latest[e.uid] = i;
    }
    std::vector<std::size_t> out;
    out.reserve(latest.size());
    for (const auto& [uid, i] : latest) {
        const auto stale = rootAttribute(events[i].message, "stale");
        const auto staleMs = stale ? cot::msFromIso(*stale) : std::nullopt;
        const auto eventTime = rootAttribute(events[i].message, "time");
        const auto eventMs = eventTime ? cot::msFromIso(*eventTime) : std::nullopt;
        if (staleMs && eventMs && *staleMs - *eventMs < time - events[i].time) {
            continue;
        }
        out.push_back(i);
    }
    std::sort(out.begin(), out.end());
    return out;
}

std::vector<std::size_t> chatsUntil(const std::vector<Event>& events, std::int64_t time) {
    std::vector<std::size_t> out;
    for (std::size_t i = 0; i < events.size() && events[i].time <= time; ++i) {
        if (events[i].type == kChat) {
            out.push_back(i);
        }
    }
    return out;
}

std::size_t firstAfter(const std::vector<Event>& events, std::int64_t time) {
    const auto it = std::upper_bound(events.begin(), events.end(), time, [](std::int64_t t, const Event& e) { return t < e.time; });
    return static_cast<std::size_t>(it - events.begin());
}

std::vector<int> histogram(const std::vector<Event>& events, std::int64_t start, std::int64_t end, int bins) {
    std::vector<int> out(static_cast<std::size_t>(std::max(1, bins)), 0);
    const double span = static_cast<double>(std::max<std::int64_t>(1, end - start));
    for (const Event& e : events) {
        const double f = static_cast<double>(e.time - start) / span;
        const auto bin = static_cast<std::size_t>(std::clamp(f * static_cast<double>(out.size()), 0.0, static_cast<double>(out.size() - 1)));
        ++out[bin];
    }
    return out;
}

double faster(double speed) {
    if (speed <= -2.0) {
        return speed / 2.0;
    }
    if (speed < 0.0) {
        return 1.0;
    }
    return std::min(kMaxSpeed, speed * 2.0);
}

double slower(double speed) {
    if (speed >= 2.0) {
        return speed / 2.0;
    }
    if (speed > 0.0) {
        return -1.0;
    }
    return std::max(-kMaxSpeed, speed * 2.0);
}

std::string utcStamp(std::int64_t ms) {
    const Parts p = partsOf(ms);
    std::array<char, 40> buf{};
    std::snprintf(buf.data(), buf.size(), "%04lld-%02u-%02u_%02d-%02d-%02d", static_cast<long long>(p.date.year), p.date.month,
                  p.date.day, p.hour, p.minute, p.second);
    return buf.data();
}

std::string defaultTitle(std::int64_t nowMs) { return "replay_" + utcStamp(nowMs); }

bool validTitle(std::string_view title) {
    const auto first = title.find_first_not_of(" \t");
    if (first == std::string_view::npos) {
        return false;
    }
    return title.find_first_of("<>:\"/\\|?*") == std::string_view::npos;
}

std::string fileName(std::string_view title) {
    std::string out;
    for (const char c : title) {
        out.push_back(std::string_view("<>:\"/\\|?*").find(c) == std::string_view::npos && static_cast<unsigned char>(c) >= 0x20 ? c : '_');
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) {
        out.pop_back();
    }
    while (!out.empty() && out.front() == ' ') {
        out.erase(out.begin());
    }
    if (out.empty()) {
        out = "replay";
    }
    if (out.size() < kExtension.size() || out.compare(out.size() - kExtension.size(), kExtension.size(), kExtension) != 0) {
        out += kExtension;
    }
    return out;
}

Box bounds(const std::vector<LatLon>& polygon) {
    Box b;
    bool first = true;
    for (const auto& [lat, lon] : polygon) {
        if (first) {
            b = Box{lon, lat, lon, lat};
            first = false;
            continue;
        }
        b.west = std::min(b.west, lon);
        b.east = std::max(b.east, lon);
        b.south = std::min(b.south, lat);
        b.north = std::max(b.north, lat);
    }
    return b;
}

std::string historyTime(std::int64_t ms) {
    const Parts p = partsOf(ms);
    std::array<char, 40> buf{};
    std::snprintf(buf.data(), buf.size(), "%04lld-%02u-%02uT%02d:%02d:%02d", static_cast<long long>(p.date.year), p.date.month,
                  p.date.day, p.hour, p.minute, p.second);
    std::string out = buf.data();
    if (p.millis != 0) {
        std::snprintf(buf.data(), buf.size(), ".%03d", p.millis);
        std::string fraction = buf.data();
        while (fraction.back() == '0') {
            fraction.pop_back();
        }
        out += fraction;
    }
    return out + "Z";
}

std::string historyQuery(std::int64_t startMs, std::int64_t endMs, const std::optional<Box>& box) {
    std::string out = "start=" + historyTime(startMs) + "&end=" + historyTime(endMs);
    if (box) {
        out += "&left=" + number(box->west) + "&bottom=" + number(box->south) + "&right=" + number(box->east) +
               "&top=" + number(box->north);
    }
    return out;
}

std::optional<std::string> rangeError(std::int64_t startMs, std::int64_t endMs, std::int64_t nowMs) {
    if (startMs >= endMs) {
        return std::string("Download Start Time must be before End Time");
    }
    if (endMs - startMs > kMaxDownloadMs) {
        return std::string("Can only download TAK Server history over a range of 24 hours or less");
    }
    if (startMs < nowMs - kHistoryWindowMs) {
        return std::string("Can only download TAK Server history over the last 30 days");
    }
    return std::nullopt;
}

std::vector<Event> parseHistory(std::string_view xml, std::string_view source, std::int64_t nowMs) {
    std::vector<Event> out;
    tinyxml2::XMLDocument doc;
    if (doc.Parse(xml.data(), xml.size()) != tinyxml2::XML_SUCCESS) {
        return out;
    }
    const tinyxml2::XMLElement* root = doc.RootElement();
    if (root == nullptr) {
        return out;
    }
    std::vector<const tinyxml2::XMLElement*> nodes;
    if (std::string_view(root->Name()) == "event") {
        nodes.push_back(root);
    } else {
        for (const auto* e = root->FirstChildElement("event"); e != nullptr; e = e->NextSiblingElement("event")) {
            nodes.push_back(e);
        }
    }
    for (const tinyxml2::XMLElement* node : nodes) {
        tinyxml2::XMLPrinter printer(nullptr, true);
        node->Accept(&printer);
        const std::string event(printer.CStr());
        const char* type = node->Attribute("type");
        const char* time = node->Attribute("time");
        const std::int64_t at = time != nullptr ? cot::msFromIso(time).value_or(nowMs) : nowMs;
        if (type != nullptr && isChat(type)) {
            if (const auto chat = chatFromCot(event, at)) {
                out.push_back(chatEvent(*chat, at));
            }
            continue;
        }
        if (type == nullptr || !recordable(type)) {
            continue;
        }
        if (auto e = cotEvent(event, source, at)) {
            out.push_back(std::move(*e));
        }
    }
    sortByTime(out);
    return out;
}

}  // namespace sa::replay
