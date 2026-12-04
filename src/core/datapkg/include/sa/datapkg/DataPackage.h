#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "sa/datapkg/Zip.h"
#include "sa/tak/Event.h"

namespace sa::datapkg {

struct Content {
    std::string zipEntry;
    std::string uid;
    std::string name;
    std::string data;
    bool ignore = false;
    bool isCot() const;
};

struct Package {
    std::string name;
    std::string uid;
    std::string remarks;
    bool onReceiveImport = true;
    bool onReceiveDelete = false;
    std::vector<Content> contents;
};

std::string manifestXml(const Package& package);
std::string build(const Package& package);
std::optional<Package> read(std::string_view zipBytes);
std::string cotEntryName(std::string_view uid);
std::string fileEntryName(std::string_view folder, std::string_view fileName);
std::string safeName(std::string_view name);

struct FileShare {
    std::string uid;
    std::string filename;
    std::string name;
    std::string senderUrl;
    std::int64_t sizeInBytes = 0;
    std::string sha256;
    std::string senderUid;
    std::string senderCallsign;
    std::string ackUid;
    std::vector<std::string> toUids;
};

tak::Event fileShareEvent(const FileShare& share, std::int64_t nowMs);
std::optional<FileShare> fileShareFrom(const tak::Event& event);
tak::Event fileShareAck(const FileShare& share, std::string_view selfUid, std::string_view selfCallsign, bool success,
                        std::int64_t nowMs);

std::vector<std::string> hashtags(std::string_view text);
std::string normaliseTag(std::string_view tag);
std::string withTags(std::string_view text, const std::vector<std::string>& tags);

}  // namespace sa::datapkg
