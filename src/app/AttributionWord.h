#pragma once

#include <QRegularExpression>
#include <QString>
#include <QTextDocumentFragment>

#include <array>
#include <utility>

namespace sa::app {

inline QString attributionWord(const QString& text) {
    const QString plain =
        QTextDocumentFragment::fromHtml(text).toPlainText().simplified();
    if (plain.isEmpty()) {
        return {};
    }
    static const std::array<std::pair<const char*, const char*>, 13> kWords{{
        {"Google", "google"},
        {"Esri", "esri"},
        {"OpenStreetMap", "openstreetmap"},
        {"USGS", "usgs"},
        {"USDA", "usda"},
        {"FAA", "federal aviation"},
        {"NOAA", "noaa"},
        {"EOX", "\\beox\\b"},
        {"EMODnet", "emodnet"},
        {"BLM", "\\bblm\\b"},
        {"OpenSeaMap", "openseamap"},
        {"OpenTopoMap", "opentopomap"},
        {"VersaTiles", "versatiles"},
    }};
    for (const auto& [word, pattern] : kWords) {
        if (QRegularExpression(QString::fromLatin1(pattern), QRegularExpression::CaseInsensitiveOption).match(plain).hasMatch()) {
            return QString::fromLatin1(word);
        }
    }
    QString rest = plain;
    rest.remove(QRegularExpression(QStringLiteral("^(powered by|map data|tiles)\\s*"), QRegularExpression::CaseInsensitiveOption));
    const QRegularExpressionMatch m = QRegularExpression(QStringLiteral("[A-Za-z][\\w-]*")).match(rest);
    return m.hasMatch() ? m.captured(0) : QString();
}

}  // namespace sa::app
