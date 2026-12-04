#include "sa/plugin/Manifest.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <charconv>

namespace sa::plugin {

namespace {

std::string lower(std::string_view s) {
    std::string out(s);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

std::string text(const nlohmann::json& j, const char* key) {
    const auto it = j.find(key);
    if (it == j.end() || !it->is_string()) {
        return {};
    }
    return it->get<std::string>();
}

bool validHost(std::string_view h) {
    if (h.empty() || h.size() > 253) {
        return false;
    }
    std::string_view rest = h;
    if (rest.substr(0, 2) == "*.") {
        rest.remove_prefix(2);
    }
    if (rest.empty() || rest.front() == '.' || rest.back() == '.') {
        return false;
    }
    return std::all_of(rest.begin(), rest.end(),
                       [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '.' || c == '-'; });
}

}

std::optional<Permission> permissionFromName(std::string_view name) {
    const std::string n = lower(name);
    if (n == "network") {
        return Permission::Network;
    }
    if (n == "cot") {
        return Permission::Cot;
    }
    if (n == "location") {
        return Permission::Location;
    }
    if (n == "files") {
        return Permission::Files;
    }
    if (n == "items") {
        return Permission::Items;
    }
    if (n == "devices") {
        return Permission::Devices;
    }
    return std::nullopt;
}

std::string permissionName(Permission p) {
    switch (p) {
        case Permission::Network: return "network";
        case Permission::Cot: return "cot";
        case Permission::Location: return "location";
        case Permission::Files: return "files";
        case Permission::Items: return "items";
        case Permission::Devices: return "devices";
    }
    return {};
}

std::string permissionDescription(Permission p) {
    switch (p) {
        case Permission::Network: return "Reach the internet and other computers";
        case Permission::Cot: return "Send and read TAK (CoT) messages with ATAK, WinTAK, iTAK and your TAK server";
        case Permission::Location: return "Read this device's position";
        case Permission::Files: return "Open and save files you choose";
        case Permission::Items: return "Read, add, change and delete your map items (markers, lines and areas)";
        case Permission::Devices: return "Connect to radios and other devices over USB, the network or Bluetooth";
    }
    return {};
}

bool validId(std::string_view id) {
    if (id.size() < 2 || id.size() > 64) {
        return false;
    }
    const auto ok = [](char c) {
        return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '.' || c == '-' || c == '_';
    };
    if (!((id.front() >= 'a' && id.front() <= 'z') || (id.front() >= '0' && id.front() <= '9'))) {
        return false;
    }
    return std::all_of(id.begin(), id.end(), ok) && id.find("..") == std::string_view::npos;
}

bool safeRelativePath(std::string_view path) {
    if (path.empty() || path.front() == '/' || path.front() == '\\' || path.find(':') != std::string_view::npos) {
        return false;
    }
    std::size_t start = 0;
    while (start <= path.size()) {
        std::size_t end = path.find_first_of("/\\", start);
        if (end == std::string_view::npos) {
            end = path.size();
        }
        const std::string_view part = path.substr(start, end - start);
        if (part == ".." || (part.empty() && end != path.size())) {
            return false;
        }
        start = end + 1;
    }
    return true;
}

ParseResult parseManifest(std::string_view json) {
    ParseResult r;
    nlohmann::json j;
    try {
        j = nlohmann::json::parse(json);
    } catch (const std::exception& e) {
        r.errors.push_back(std::string("plugin.json is not valid JSON: ") + e.what());
        return r;
    }
    if (!j.is_object()) {
        r.errors.push_back("plugin.json must be a JSON object");
        return r;
    }
    Manifest m;
    m.id = text(j, "id");
    m.name = text(j, "name");
    m.version = text(j, "version");
    m.author = text(j, "author");
    m.description = text(j, "description");
    m.homepage = text(j, "homepage");
    m.icon = text(j, "icon");
    if (const std::string main = text(j, "main"); !main.empty()) {
        m.main = main;
    }
    if (!validId(m.id)) {
        r.errors.push_back("\"id\" must be 2 to 64 characters of a-z, 0-9, '.', '-' or '_', starting with a letter or digit, "
                           "for example \"com.example.weather\"");
    }
    if (m.name.empty()) {
        r.errors.push_back("\"name\" is required");
    }
    if (m.version.empty()) {
        m.version = "0.0.0";
        r.warnings.push_back("\"version\" is missing; treated as 0.0.0");
    }
    if (!safeRelativePath(m.main)) {
        r.errors.push_back("\"main\" must be a file inside the plugin's folder");
    }
    if (!m.icon.empty() && !safeRelativePath(m.icon)) {
        r.errors.push_back("\"icon\" must be a file inside the plugin's folder, or one of the app's icon names");
    }
    if (const auto it = j.find("apiLevel"); it != j.end()) {
        if (!it->is_number_integer() || it->get<int>() < 1) {
            r.errors.push_back("\"apiLevel\" must be a whole number of 1 or more");
        } else {
            m.apiLevel = it->get<int>();
        }
    }
    if (m.apiLevel > kApiLevel) {
        r.errors.push_back("This plugin needs plugin API level " + std::to_string(m.apiLevel) + "; this app has level " +
                           std::to_string(kApiLevel) + ". Update the app to use it.");
    }
    if (const auto it = j.find("permissions"); it != j.end()) {
        if (!it->is_array()) {
            r.errors.push_back("\"permissions\" must be a list");
        } else {
            for (const auto& p : *it) {
                if (!p.is_string()) {
                    r.errors.push_back("each permission must be a name in quotes");
                    continue;
                }
                if (const auto perm = permissionFromName(p.get<std::string>())) {
                    m.permissions.insert(*perm);
                } else {
                    r.warnings.push_back("unknown permission \"" + p.get<std::string>() + "\" ignored");
                }
            }
        }
    }
    if (const auto it = j.find("hosts"); it != j.end()) {
        if (!it->is_array()) {
            r.errors.push_back("\"hosts\" must be a list of host names");
        } else {
            for (const auto& h : *it) {
                if (h.is_string() && validHost(h.get<std::string>())) {
                    m.hosts.push_back(lower(h.get<std::string>()));
                } else {
                    r.errors.push_back("\"hosts\" entries must be host names such as \"api.example.com\" or \"*.example.com\"");
                }
            }
            if (!m.hosts.empty() && m.permissions.count(Permission::Network) == 0) {
                m.permissions.insert(Permission::Network);
            }
        }
    }
    r.manifest = std::move(m);
    return r;
}

bool hostAllowed(const Manifest& m, std::string_view host) {
    if (m.permissions.count(Permission::Network) == 0) {
        return false;
    }
    if (m.hosts.empty()) {
        return true;
    }
    const std::string h = lower(host);
    for (const std::string& allowed : m.hosts) {
        if (allowed.rfind("*.", 0) == 0) {
            const std::string base = allowed.substr(2);
            if (h == base || (h.size() > base.size() && h.compare(h.size() - base.size(), base.size(), base) == 0 &&
                              h[h.size() - base.size() - 1] == '.')) {
                return true;
            }
        } else if (h == allowed) {
            return true;
        }
    }
    return false;
}

std::string consentKey(const Manifest& m) {
    std::string key = m.id + "|";
    for (const Permission p : m.permissions) {
        key += permissionName(p) + ",";
    }
    std::vector<std::string> hosts = m.hosts;
    std::sort(hosts.begin(), hosts.end());
    key += "|";
    for (const std::string& h : hosts) {
        key += h + ",";
    }
    return key;
}

int compareVersions(std::string_view a, std::string_view b) {
    const auto next = [](std::string_view& s) {
        long long v = 0;
        std::size_t i = 0;
        while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i])) == 0) {
            ++i;
        }
        std::size_t j = i;
        while (j < s.size() && std::isdigit(static_cast<unsigned char>(s[j])) != 0) {
            ++j;
        }
        if (j > i) {
            std::from_chars(s.data() + i, s.data() + j, v);
        }
        s.remove_prefix(j);
        return v;
    };
    for (int k = 0; k < 4; ++k) {
        const long long x = next(a);
        const long long y = next(b);
        if (x != y) {
            return x < y ? -1 : 1;
        }
    }
    return 0;
}

}
