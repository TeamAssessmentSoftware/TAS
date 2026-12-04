// Which responses may be stored on disk.

#pragma once

#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace sa::net {

// Whether a response from `url` may be written to and served from disk.
bool isCacheable(std::string_view url);

// Matches a host or its subdomains.
bool hostMatches(std::string_view hostname, std::string_view listed);

// The host in lower case, or empty.
std::optional<std::string> hostOf(std::string_view url);

// The two host lists.
std::span<const std::string_view> tileHosts();
std::span<const std::string_view> apiNoCacheHosts();

std::span<const std::string_view> streamOnlyHosts();

}  // namespace sa::net
