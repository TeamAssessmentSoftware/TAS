#pragma once

#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace sa::plugin {

inline constexpr int kApiLevel = 4;
inline constexpr std::string_view kManifestFile = "plugin.json";
inline constexpr std::string_view kPackageSuffix = ".plugin";

enum class Permission { Network, Cot, Location, Files, Items, Devices };

std::optional<Permission> permissionFromName(std::string_view name);
std::string permissionName(Permission p);
std::string permissionDescription(Permission p);

struct Manifest {
    std::string id;
    std::string name;
    std::string version;
    std::string author;
    std::string description;
    std::string homepage;
    std::string main = "main.js";
    std::string icon;
    int apiLevel = 1;
    std::set<Permission> permissions;
    std::vector<std::string> hosts;
};

struct ParseResult {
    std::optional<Manifest> manifest;
    std::vector<std::string> errors;
    std::vector<std::string> warnings;
    bool ok() const { return manifest.has_value() && errors.empty(); }
};

ParseResult parseManifest(std::string_view json);

bool validId(std::string_view id);
bool safeRelativePath(std::string_view path);
bool hostAllowed(const Manifest& m, std::string_view host);
std::string consentKey(const Manifest& m);
int compareVersions(std::string_view a, std::string_view b);

}
