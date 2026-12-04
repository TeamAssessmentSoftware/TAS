#include "ArchiveTiles.h"

#include <QByteArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace sa::app {
namespace {

constexpr std::size_t kTileMemory = 120;

}  // namespace

bool ArchiveTiles::open(const QString& path) {
    file_.setFileName(path);
    if (!file_.open(QIODevice::ReadOnly)) {
        return false;
    }
    const auto head = readRange(0, 16384);
    if (!head) {
        return false;
    }
    header_ = offline::parseHeader(*head);
    if (!header_) {
        return false;
    }
    if (const auto root = offline::parseDirectory(
            std::string_view(*head).substr(header_->rootOffset, header_->rootLength), header_->internalCompression)) {
        root_ = *root;
    } else {
        header_.reset();
        return false;
    }
    if (const auto meta = readRange(header_->metadataOffset, header_->metadataLength)) {
        if (const auto text = offline::decompress(*meta, header_->internalCompression)) {
            attribution_ = QJsonDocument::fromJson(QByteArray::fromStdString(*text))
                               .object()
                               .value(QStringLiteral("attribution"))
                               .toString();
        }
    }
    return true;
}

std::optional<std::string> ArchiveTiles::readRange(std::uint64_t offset, std::uint64_t length) {
    if (!file_.isOpen() || !file_.seek(static_cast<qint64>(offset))) {
        return std::nullopt;
    }
    const QByteArray bytes = file_.read(static_cast<qint64>(length));
    if (static_cast<std::uint64_t>(bytes.size()) != length) {
        return std::nullopt;
    }
    return std::string(bytes.constData(), static_cast<std::size_t>(bytes.size()));
}

const offline::MvtLayers* ArchiveTiles::tile(const Key& key) {
    if (const auto it = tiles_.find(key); it != tiles_.end()) {
        return &it->second;
    }
    if (missing_.count(key) > 0) {
        return nullptr;
    }
    const std::uint64_t id = offline::tileId(key.z, key.x, key.y);
    const std::vector<offline::DirectoryEntry>* dir = &root_;
    for (int depth = 0; depth < 4; ++depth) {
        const auto entry = offline::findEntry(*dir, id);
        if (!entry) {
            break;
        }
        if (entry->runLength > 0) {
            const auto gz = readRange(header_->tileDataOffset + entry->offset, entry->length);
            const auto raw = gz ? offline::decompress(*gz, header_->tileCompression) : std::nullopt;
            auto layers = raw ? offline::decodeMvt(*raw, key.z, key.x, key.y) : std::nullopt;
            if (!layers) {
                break;
            }
            if (tiles_.size() > kTileMemory) {
                tiles_.clear();
            }
            return &(tiles_[key] = std::move(*layers));
        }
        const auto known = leaves_.find(entry->offset);
        if (known != leaves_.end()) {
            dir = &known->second;
            continue;
        }
        const auto bytes = readRange(header_->leafOffset + entry->offset, entry->length);
        const auto leaf = bytes ? offline::parseDirectory(*bytes, header_->internalCompression) : std::nullopt;
        if (!leaf) {
            break;
        }
        dir = &(leaves_[entry->offset] = std::move(*leaf));
    }
    missing_.insert(key);
    return nullptr;
}

}  // namespace sa::app
