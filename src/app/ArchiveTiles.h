#pragma once

#include <QFile>
#include <QString>

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <tuple>
#include <vector>

#include "sa/offline/Mvt.h"
#include "sa/offline/PmTilesReader.h"

namespace sa::app {

class ArchiveTiles {
public:
    struct Key {
        int z = 0;
        int x = 0;
        int y = 0;
        bool operator<(const Key& o) const { return std::tie(z, x, y) < std::tie(o.z, o.x, o.y); }
    };

    bool open(const QString& path);
    bool available() const { return header_.has_value(); }
    QString path() const { return file_.fileName(); }
    QString attribution() const { return attribution_; }
    int minZoom() const { return header_ ? header_->minZoom : 0; }
    int maxZoom() const { return header_ ? header_->maxZoom : 0; }

    const offline::MvtLayers* tile(const Key& key);

private:
    std::optional<std::string> readRange(std::uint64_t offset, std::uint64_t length);

    QFile file_;
    std::optional<offline::ArchiveHeader> header_;
    std::vector<offline::DirectoryEntry> root_;
    std::map<std::uint64_t, std::vector<offline::DirectoryEntry>> leaves_;
    std::map<Key, offline::MvtLayers> tiles_;
    std::set<Key> missing_;
    QString attribution_;
};

}  // namespace sa::app
