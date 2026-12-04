#pragma once

#include <QColor>
#include <QIcon>
#include <QImage>
#include <QString>

#include <vector>

namespace sa::app::markersymbols {

struct Symbol {
    QString id;
    QString label;
};

struct Category {
    QString label;
    std::vector<Symbol> symbols;
};

inline constexpr const char* kDefault = "pt_dot";
inline constexpr double kArtWidth = 72.0;
inline constexpr double kArtHeight = 88.0;
inline constexpr double kPinTipY = 84.0;

const std::vector<Category>& categories();
bool known(const QString& id);
bool isPointSymbol(const QString& id);
QString labelOf(const QString& id);

QImage render(const QString& id, const QColor& colour, double scale);
QIcon icon(const QString& id, const QColor& colour, int px = 28);
double anchorY(const QString& id);

}  // namespace sa::app::markersymbols
