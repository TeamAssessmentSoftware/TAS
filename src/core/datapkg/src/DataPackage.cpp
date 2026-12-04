#include "sa/datapkg/DataPackage.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <set>

namespace sa::datapkg {
namespace {

std::string escape(std::string_view text) {
    std::string out;
    tak::escapeXml(out, text, true);
    return out;
}

bool endsWith(std::string_view s, std::string_view suffix) {
    if (s.size() < suffix.size()) {
        return false;
    }
    for (std::size_t i = 0; i < suffix.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(s[s.size() - suffix.size() + i])) != std::tolower(static_cast<unsigned char>(suffix[i]))) {
            return false;
        }
    }
    return true;
}

const tak::Node* parameter(const tak::Node& parent, std::string_view name) {
    for (const tak::Node* p : parent.all("Parameter")) {
        if (p->attrOr("name") == name) {
            return p;
        }
    }
    return nullptr;
}

std::string parameterValue(const tak::Node& parent, std::string_view name, std::string_view fallback = {}) {
    const tak::Node* p = parameter(parent, name);
    return p != nullptr ? p->attrOr("value", fallback) : std::string(fallback);
}

std::string baseName(std::string_view path) {
    const auto slash = path.find_last_of('/');
    return std::string(slash == std::string_view::npos ? path : path.substr(slash + 1));
}

bool tagChar(char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0 || c == '_' || c == '-'; }

}  // namespace

bool Content::isCot() const { return endsWith(zipEntry, ".cot"); }

std::string safeName(std::string_view name) {
    std::string out;
    for (const char c : name) {
        const auto u = static_cast<unsigned char>(c);
        out += (std::isalnum(u) != 0 || c == '-' || c == '_' || c == '.' || c == ' ' || u >= 0x80) ? c : '_';
    }
    while (!out.empty() && (out.back() == ' ' || out.back() == '.')) {
        out.pop_back();
    }
    return out.empty() ? std::string("package") : out;
}

std::string cotEntryName(std::string_view uid) {
    const std::string safe = safeName(uid);
    return safe + "/" + safe + ".cot";
}

std::string fileEntryName(std::string_view folder, std::string_view fileName) {
    return safeName(folder) + "/" + safeName(fileName);
}

std::string manifestXml(const Package& p) {
    std::string out = "<MissionPackageManifest version=\"2\">\n  <Configuration>\n";
    out += "    <Parameter name=\"uid\" value=\"" + escape(p.uid) + "\" />\n";
    out += "    <Parameter name=\"name\" value=\"" + escape(p.name) + "\" />\n";
    if (!p.remarks.empty()) {
        out += "    <Parameter name=\"remarks\" value=\"" + escape(p.remarks) + "\" />\n";
    }
    out += std::string("    <Parameter name=\"onReceiveImport\" value=\"") + (p.onReceiveImport ? "true" : "false") + "\" />\n";
    out += std::string("    <Parameter name=\"onReceiveDelete\" value=\"") + (p.onReceiveDelete ? "true" : "false") + "\" />\n";
    out += "  </Configuration>\n  <Contents>\n";
    for (const Content& c : p.contents) {
        out += "    <Content zipEntry=\"" + escape(c.zipEntry) + "\" ignore=\"" + (c.ignore ? "true" : "false") + "\"";
        if (c.uid.empty() && c.name.empty()) {
            out += " />\n";
            continue;
        }
        out += ">\n";
        if (!c.uid.empty()) {
            out += "      <Parameter name=\"uid\" value=\"" + escape(c.uid) + "\" />\n";
        }
        if (!c.name.empty() && !c.isCot()) {
            out += "      <Parameter name=\"name\" value=\"" + escape(c.name) + "\" />\n";
        }
        out += "    </Content>\n";
    }
    out += "  </Contents>\n</MissionPackageManifest>\n";
    return out;
}

std::string build(const Package& p) {
    std::vector<ZipEntry> entries;
    entries.push_back(ZipEntry{"MANIFEST/manifest.xml", manifestXml(p)});
    for (const Content& c : p.contents) {
        entries.push_back(ZipEntry{c.zipEntry, c.data});
    }
    return writeZip(entries);
}

std::optional<Package> read(std::string_view zipBytes) {
    const auto entries = readZip(zipBytes);
    if (!entries) {
        return std::nullopt;
    }
    Package p;
    const ZipEntry* manifest = nullptr;
    for (const ZipEntry& e : *entries) {
        std::string lower = e.name;
        std::transform(lower.begin(), lower.end(), lower.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (lower == "manifest/manifest.xml") {
            manifest = &e;
        }
    }
    std::set<std::string> listed;
    if (manifest != nullptr) {
        if (const auto root = tak::parseXml(manifest->data); root && root->name == "MissionPackageManifest") {
            if (const tak::Node* config = root->child("Configuration")) {
                p.uid = parameterValue(*config, "uid");
                p.name = parameterValue(*config, "name");
                p.remarks = parameterValue(*config, "remarks");
                p.onReceiveImport = parameterValue(*config, "onReceiveImport", "true") != "false";
                p.onReceiveDelete = parameterValue(*config, "onReceiveDelete", "false") == "true";
            }
            if (const tak::Node* contents = root->child("Contents")) {
                for (const tak::Node* node : contents->all("Content")) {
                    Content c;
                    c.zipEntry = node->attrOr("zipEntry");
                    c.ignore = node->attrOr("ignore", "false") == "true";
                    c.uid = parameterValue(*node, "uid");
                    c.name = parameterValue(*node, "name");
                    for (const ZipEntry& e : *entries) {
                        if (e.name == c.zipEntry) {
                            c.data = e.data;
                        }
                    }
                    listed.insert(c.zipEntry);
                    p.contents.push_back(std::move(c));
                }
            }
        }
    }
    for (const ZipEntry& e : *entries) {
        if (&e == manifest || listed.count(e.name) != 0) {
            continue;
        }
        Content c;
        c.zipEntry = e.name;
        c.data = e.data;
        p.contents.push_back(std::move(c));
    }
    for (Content& c : p.contents) {
        if (c.isCot()) {
            if (const auto event = tak::parseEvent(c.data, 0)) {
                if (c.uid.empty()) {
                    c.uid = event->uid;
                }
                c.name = event->callsign().empty() ? c.uid : event->callsign();
            }
        } else if (c.name.empty()) {
            c.name = baseName(c.zipEntry);
        }
    }
    return p;
}

tak::Event fileShareEvent(const FileShare& s, std::int64_t nowMs) {
    tak::Event e = tak::makeEvent(s.uid.empty() ? tak::newUid() : s.uid, "b-f-t-r", "h-e", nowMs, 10LL * 60 * 1000);
    e.point.lat = 0.0;
    e.point.lon = 0.0;
    e.detail.addNew("fileshare", {{"filename", s.filename},
                                  {"senderUrl", s.senderUrl},
                                  {"sizeInBytes", std::to_string(s.sizeInBytes)},
                                  {"sha256", s.sha256},
                                  {"senderUid", s.senderUid},
                                  {"senderCallsign", s.senderCallsign},
                                  {"name", s.name}});
    e.detail.addNew("ackrequest", {{"uid", s.ackUid.empty() ? tak::newUid() : s.ackUid}, {"ackrequested", "true"}, {"tag", s.name}});
    if (!s.toUids.empty()) {
        tak::Node marti("marti");
        for (const std::string& uid : s.toUids) {
            marti.addNew("dest", {{"uid", uid}});
        }
        e.detail.add(std::move(marti));
    }
    return e;
}

std::optional<FileShare> fileShareFrom(const tak::Event& event) {
    if (event.type != "b-f-t-r") {
        return std::nullopt;
    }
    const tak::Node* f = event.detail.child("fileshare");
    if (f == nullptr) {
        return std::nullopt;
    }
    FileShare s;
    s.uid = event.uid;
    s.filename = f->attrOr("filename");
    s.name = f->attrOr("name");
    s.senderUrl = f->attrOr("senderUrl");
    s.sha256 = f->attrOr("sha256");
    s.senderUid = f->attrOr("senderUid");
    s.senderCallsign = f->attrOr("senderCallsign");
    const std::string size = f->attrOr("sizeInBytes");
    std::from_chars(size.data(), size.data() + size.size(), s.sizeInBytes);
    if (const tak::Node* ack = event.detail.child("ackrequest")) {
        s.ackUid = ack->attrOr("uid");
    }
    if (const tak::Node* marti = event.detail.child("marti")) {
        for (const tak::Node* dest : marti->all("dest")) {
            if (!dest->attrOr("uid").empty()) {
                s.toUids.push_back(dest->attrOr("uid"));
            }
        }
    }
    if (s.name.empty()) {
        s.name = s.filename;
    }
    if (s.senderUrl.empty()) {
        return std::nullopt;
    }
    return s;
}

tak::Event fileShareAck(const FileShare& s, std::string_view selfUid, std::string_view selfCallsign, bool success, std::int64_t nowMs) {
    tak::Event e = tak::makeEvent(tak::newUid(), "b-f-t-a", "m-g", nowMs, 60000);
    e.detail.addNew("fileshare", {{"filename", s.filename},
                                  {"senderUrl", s.senderUrl},
                                  {"sizeInBytes", std::to_string(s.sizeInBytes)},
                                  {"sha256", s.sha256},
                                  {"senderUid", selfUid},
                                  {"senderCallsign", selfCallsign},
                                  {"name", s.name}});
    e.detail.addNew("ackresponse", {{"uid", s.ackUid}, {"ack", success ? "true" : "false"}, {"tag", s.name}});
    if (!s.senderUid.empty()) {
        tak::Node marti("marti");
        marti.addNew("dest", {{"uid", s.senderUid}});
        e.detail.add(std::move(marti));
    }
    return e;
}

std::string normaliseTag(std::string_view tag) {
    std::string out;
    for (const char c : tag) {
        if (tagChar(c)) {
            out += c;
        }
    }
    return out.empty() ? std::string() : "#" + out;
}

std::vector<std::string> hashtags(std::string_view text) {
    std::vector<std::string> out;
    std::set<std::string> seen;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '#' || (i > 0 && tagChar(text[i - 1]))) {
            continue;
        }
        std::size_t j = i + 1;
        while (j < text.size() && tagChar(text[j])) {
            ++j;
        }
        if (j > i + 1) {
            std::string tag(text.substr(i, j - i));
            std::string key = tag;
            std::transform(key.begin(), key.end(), key.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (seen.insert(key).second) {
                out.push_back(std::move(tag));
            }
        }
        i = j - 1;
    }
    return out;
}

std::string withTags(std::string_view text, const std::vector<std::string>& tags) {
    std::string out(text);
    const std::vector<std::string> present = hashtags(text);
    for (const std::string& raw : tags) {
        const std::string tag = normaliseTag(raw);
        if (tag.empty()) {
            continue;
        }
        const bool has = std::any_of(present.begin(), present.end(), [&](const std::string& p) {
            return p.size() == tag.size() && std::equal(p.begin(), p.end(), tag.begin(), [](char a, char b) {
                       return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
                   });
        });
        if (!has) {
            out += " " + tag;
        }
    }
    return out;
}

}  // namespace sa::datapkg
