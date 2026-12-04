#pragma once

#include <QColor>
#include <QFont>
#include <QString>

class QStyle;

namespace sa::app::theme {

inline const QColor kBgDark{0x1B, 0x1B, 0x1C};
inline const QColor kBgTitle{0x2D, 0x2D, 0x30};
inline const QColor kBgChrome{0x25, 0x25, 0x26};
inline const QColor kBgPanel{0x25, 0x25, 0x26};
inline const QColor kBgRow{0x33, 0x33, 0x37};
inline const QColor kBgMenu{0x1B, 0x1B, 0x1C};

inline const QColor kHover{0x3E, 0x3E, 0x40};
inline const QColor kPressed{0x00, 0x7A, 0xCC};
inline const QColor kSelected{0x3F, 0x3F, 0x46};

inline const QColor kBorder{0x3F, 0x3F, 0x46};
inline const QColor kBorderStrong{0x55, 0x55, 0x5A};

inline const QColor kText{0xF1, 0xF1, 0xF1};
inline const QColor kTextDim{0xD0, 0xD0, 0xD0};
inline const QColor kTextMuted{0x9E, 0x9E, 0x9E};
inline const QColor kTextDisabled{0x65, 0x65, 0x68};
inline const QColor kIconInk{0xFF, 0xFF, 0xFF};

inline const QColor kAccent{0x00, 0x7A, 0xCC};
inline const QColor kAccent2{0x1C, 0x97, 0xEA};
inline const QColor kAccentInk{0xFF, 0xFF, 0xFF};
inline const QColor kAccentWash{0x1E, 0x3A, 0x52};
inline const QColor kTabActive{0x00, 0x97, 0xFB};
inline const QColor kTabLine{0x2D, 0xDA, 0xFF};

inline const QColor kOk{0x00, 0xB0, 0x50};
inline const QColor kWarn{0xF2, 0xC8, 0x11};
inline const QColor kDanger{0xFF, 0x2D, 0x2D};
inline const QColor kInfo{0x00, 0x97, 0xFB};

inline const QColor kGridLine{0x3E, 0x43, 0x4A};
inline const QColor kGridMajor{0x6B, 0x71, 0x7B};

inline const QColor kMapControl{0x2B, 0x2B, 0x2D};
inline const QColor kSelf{0x00, 0xFF, 0xFF};

inline constexpr int kRadius = 0;
inline constexpr int kRadiusPanel = 0;
inline constexpr int kControlH = 24;
inline constexpr int kControlHSmall = 20;
inline constexpr int kIconSm = 14;
inline constexpr int kIcon = 16;
inline constexpr int kIconLg = 20;
inline constexpr int kIconRibbon = 34;
inline constexpr int kIconMenu = 28;

inline constexpr int kFontUi = 12;
inline constexpr int kFontSmall = 12;
inline constexpr int kFontTiny = 11;

inline QFont ui(int px = kFontUi, QFont::Weight weight = QFont::Normal) {
    QFont f(QStringLiteral("Segoe UI"));
    f.setStyleHint(QFont::SansSerif);
    f.setFamilies({QStringLiteral("Segoe UI"), QStringLiteral("Atkinson Hyperlegible"), QStringLiteral("Noto Sans"),
                   QStringLiteral("SF Pro Text"), QStringLiteral("Inter"), QStringLiteral("DejaVu Sans")});
    f.setPixelSize(px);
    f.setWeight(weight);
    return f;
}

inline QFont mono(int px = kFontUi, QFont::Weight weight = QFont::Normal) {
    QFont f(QStringLiteral("Cascadia Mono"));
    f.setStyleHint(QFont::Monospace);
    f.setFamilies({QStringLiteral("Cascadia Mono"), QStringLiteral("Consolas"),
                   QStringLiteral("JetBrains Mono"), QStringLiteral("SF Mono"),
                   QStringLiteral("DejaVu Sans Mono")});
    f.setPixelSize(px);
    f.setWeight(weight);
    f.setStyleStrategy(QFont::PreferAntialias);
    return f;
}

QString styleSheet();
QStyle* makeStyle();

}  // namespace sa::app::theme
