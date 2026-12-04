#include "sa/datapkg/ConnectionPackage.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <map>

#include "sa/datapkg/Zip.h"
#include "sa/tak/Event.h"

namespace sa::datapkg {
namespace {

// Connection packages are a few kilobytes, so anything far larger is not one.
constexpr std::size_t kMaxPackageBytes = 16u << 20;
constexpr int kMaxServers = 32;

std::string lower(std::string_view text) {
    std::string out(text);
    std::transform(out.begin(), out.end(), out.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return out;
}

bool endsWith(std::string_view text, std::string_view tail) {
    return text.size() >= tail.size() && lower(text.substr(text.size() - tail.size())) == tail;
}

std::string baseName(std::string_view path) {
    const auto slash = path.find_last_of("/\\");
    return lower(slash == std::string_view::npos ? path : path.substr(slash + 1));
}

std::string trimmed(std::string_view text) {
    const auto first = text.find_first_not_of(" \t\r\n");
    if (first == std::string_view::npos) {
        return {};
    }
    const auto last = text.find_last_not_of(" \t\r\n");
    return std::string(text.substr(first, last - first + 1));
}

using Values = std::map<std::string, std::string>;

// Reads the entries of each named preference group in a preference file.
std::map<std::string, Values> preferenceGroups(std::string_view xml) {
    std::map<std::string, Values> groups;
    const auto root = tak::parseXml(xml);
    if (!root || root->name != "preferences") {
        return groups;
    }
    for (const tak::Node* group : root->all("preference")) {
        Values& values = groups[group->attrOr("name")];
        for (const tak::Node* entry : group->all("entry")) {
            values[entry->attrOr("key")] = trimmed(entry->text);
        }
    }
    return groups;
}

std::string valueOr(const Values& values, const std::string& key, const std::string& fallback = {}) {
    const auto it = values.find(key);
    return it == values.end() || it->second.empty() ? fallback : it->second;
}

}  // namespace

std::optional<ConnectString> parseConnectString(std::string_view text) {
    const std::string s = trimmed(text);
    const auto protoColon = s.rfind(':');
    if (protoColon == std::string::npos || protoColon == 0) {
        return std::nullopt;
    }
    const auto portColon = s.rfind(':', protoColon - 1);
    if (portColon == std::string::npos || portColon == 0) {
        return std::nullopt;
    }
    ConnectString out;
    out.protocol = lower(s.substr(protoColon + 1));
    const std::string port = s.substr(portColon + 1, protoColon - portColon - 1);
    unsigned value = 0;
    const auto [end, error] = std::from_chars(port.data(), port.data() + port.size(), value);
    if (error != std::errc() || end != port.data() + port.size() || value == 0 || value > 65535) {
        return std::nullopt;
    }
    out.port = static_cast<std::uint16_t>(value);
    out.host = s.substr(0, portColon);
    if (out.host.size() > 2 && out.host.front() == '[' && out.host.back() == ']') {
        out.host = out.host.substr(1, out.host.size() - 2);
    }
    if (out.host.empty() || out.protocol.empty()) {
        return std::nullopt;
    }
    return out;
}

std::vector<ServerConnection> readConnectionPackage(std::string_view zipBytes) {
    std::vector<ServerConnection> servers;
    if (zipBytes.size() > kMaxPackageBytes) {
        return servers;
    }
    auto entries = readZip(zipBytes, kMaxPackageBytes);
    if (!entries) {
        return servers;
    }
    // Some packages hold the real package in an inner zip.
    std::vector<ZipEntry> all;
    for (ZipEntry& e : *entries) {
        if (endsWith(e.name, ".zip")) {
            if (auto inner = readZip(e.data, kMaxPackageBytes)) {
                for (ZipEntry& i : *inner) {
                    all.push_back(std::move(i));
                }
            }
            continue;
        }
        all.push_back(std::move(e));
    }
    std::map<std::string, const ZipEntry*> certificates;
    for (const ZipEntry& e : all) {
        if (endsWith(e.name, ".p12") || endsWith(e.name, ".pfx")) {
            certificates.emplace(baseName(e.name), &e);
        }
    }
    const auto attach = [&](const std::string& location, std::string& name, std::string& data) {
        if (location.empty()) {
            return;
        }
        if (const auto it = certificates.find(baseName(location)); it != certificates.end()) {
            name = baseName(it->second->name);
            data = it->second->data;
        }
    };
    for (const ZipEntry& e : all) {
        if (!endsWith(e.name, ".pref")) {
            continue;
        }
        const auto groups = preferenceGroups(e.data);
        const auto streams = groups.find("cot_streams");
        if (streams == groups.end()) {
            continue;
        }
        static const Values kNone;
        const auto app = groups.find("com.atakmap.app_preferences");
        const Values& defaults = app == groups.end() ? kNone : app->second;
        const Values& s = streams->second;
        int count = 0;
        const std::string countText = valueOr(s, "count", "0");
        std::from_chars(countText.data(), countText.data() + countText.size(), count);
        count = std::clamp(count, 0, kMaxServers);
        for (int i = 0; i < count && static_cast<int>(servers.size()) < kMaxServers; ++i) {
            const std::string n = std::to_string(i);
            const auto connect = parseConnectString(valueOr(s, "connectString" + n));
            if (!connect) {
                continue;
            }
            const bool seen = std::any_of(servers.begin(), servers.end(), [&](const ServerConnection& c) {
                return c.host == connect->host && c.port == connect->port && c.protocol == connect->protocol;
            });
            if (seen) {
                continue;
            }
            ServerConnection c;
            c.host = connect->host;
            c.port = connect->port;
            c.protocol = connect->protocol;
            c.description = valueOr(s, "description" + n, c.host);
            c.trustStorePassword = valueOr(s, "caPassword" + n, valueOr(defaults, "caPassword"));
            c.clientCertPassword = valueOr(s, "clientPassword" + n, valueOr(defaults, "clientPassword"));
            attach(valueOr(s, "caLocation" + n, valueOr(defaults, "caLocation")), c.trustStoreName, c.trustStore);
            attach(valueOr(s, "certificateLocation" + n, valueOr(defaults, "certificateLocation")), c.clientCertName,
                   c.clientCert);
            c.enroll = valueOr(s, "enrollForCertificateWithTrust" + n) == "true" ||
                       valueOr(s, "enrollForCertificate" + n) == "true";
            c.useAuth = valueOr(s, "useAuth" + n) == "true";
            servers.push_back(std::move(c));
        }
    }
    return servers;
}

}  // namespace sa::datapkg
