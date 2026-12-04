#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace sa::datapkg {

struct ZipEntry {
    std::string name;
    std::string data;
};

std::string writeZip(const std::vector<ZipEntry>& entries);
std::optional<std::vector<ZipEntry>> readZip(std::string_view bytes, std::size_t maxTotal = 512u << 20);
std::uint32_t crc32(std::string_view data);

}  // namespace sa::datapkg
