#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

struct sqlite3;

namespace sa::replay {

inline constexpr std::string_view kCot = "cot";
inline constexpr std::string_view kChat = "chat";
inline constexpr std::string_view kInternal = "internal";
inline constexpr std::string_view kExtension = ".cpr";
inline constexpr std::string_view kAllChatRooms = "All Chat Rooms";
inline constexpr std::int64_t kMaxDownloadMs = 24LL * 3600 * 1000;
inline constexpr std::int64_t kHistoryWindowMs = 30LL * 24 * 3600 * 1000;
inline constexpr double kMaxSpeed = 64.0;

using LatLon = std::pair<double, double>;

struct Event {
    std::int64_t id = 0;
    std::string uid;
    std::string type;
    std::string message;
    std::string source;
    std::int64_t time = 0;
};

struct ChatMessage {
    std::string content;
    std::string id;
    std::string fromId;
    std::string fromName;
    std::string toId;
    std::string toName;
    std::int64_t timeMs = 0;
};

std::string chatJson(const ChatMessage& chat);
std::optional<ChatMessage> parseChat(std::string_view json);
std::optional<ChatMessage> chatFromCot(std::string_view xml, std::int64_t nowMs);
Event chatEvent(const ChatMessage& chat, std::int64_t timeMs);

class Database {
public:
    static std::unique_ptr<Database> open(const std::string& path, std::string* error = nullptr);
    ~Database();
    Database(const Database&) = delete;
    Database& operator=(const Database&) = delete;

    bool append(Event& event);
    bool appendAll(std::vector<Event>& events);
    std::int64_t count() const;
    std::vector<Event> events() const;

private:
    explicit Database(sqlite3* db) : db_(db) {}
    sqlite3* db_ = nullptr;
};

struct Summary {
    std::size_t events = 0;
    std::size_t mapItems = 0;
    std::size_t chats = 0;
    std::int64_t start = 0;
    std::int64_t end = 0;
};

Summary summarize(const std::vector<Event>& events);
void sortByTime(std::vector<Event>& events);

std::optional<std::string> eventXml(std::string_view bytes, std::int64_t nowMs);
bool recordable(std::string_view cotType);
bool isChat(std::string_view cotType);
std::optional<std::string> rootAttribute(std::string_view xml, std::string_view name);
std::optional<LatLon> pointOf(std::string_view xml);
std::string deletedUid(std::string_view xml);
std::string shiftTimes(std::string_view xml, std::int64_t offsetMs);
bool inside(const std::vector<LatLon>& polygon, double lat, double lon);
std::optional<Event> cotEvent(std::string_view xml, std::string_view source, std::int64_t timeMs);

std::vector<std::size_t> stateAt(const std::vector<Event>& events, std::int64_t time);
std::vector<std::size_t> chatsUntil(const std::vector<Event>& events, std::int64_t time);
std::size_t firstAfter(const std::vector<Event>& events, std::int64_t time);
std::vector<int> histogram(const std::vector<Event>& events, std::int64_t start, std::int64_t end, int bins);

double faster(double speed);
double slower(double speed);

std::string utcStamp(std::int64_t ms);
std::string defaultTitle(std::int64_t nowMs);
std::string fileName(std::string_view title);
bool validTitle(std::string_view title);

struct Box {
    double west = 0.0;
    double south = 0.0;
    double east = 0.0;
    double north = 0.0;
};

Box bounds(const std::vector<LatLon>& polygon);
std::string historyTime(std::int64_t ms);
std::string historyQuery(std::int64_t startMs, std::int64_t endMs, const std::optional<Box>& box);
std::optional<std::string> rangeError(std::int64_t startMs, std::int64_t endMs, std::int64_t nowMs);
std::vector<Event> parseHistory(std::string_view xml, std::string_view source, std::int64_t nowMs);

}  // namespace sa::replay
