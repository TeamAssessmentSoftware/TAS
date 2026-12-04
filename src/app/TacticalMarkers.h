#pragma once

#include <QColor>
#include <QDateTime>
#include <QIcon>
#include <QImage>
#include <QString>

#include <array>
#include <optional>

namespace sa::app::tactical {

enum class Affiliation { Unknown, Neutral, Hostile, Friend };

inline constexpr std::array<Affiliation, 4> kAll{Affiliation::Unknown, Affiliation::Neutral, Affiliation::Hostile,
                                                 Affiliation::Friend};

QString label(Affiliation affiliation);
QString cotType(Affiliation affiliation);
QColor colour(Affiliation affiliation);
QString symbolId(Affiliation affiliation);
QString letter(Affiliation affiliation);

bool isSymbol(const QString& id);
std::optional<QString> cotTypeOf(const QString& symbolId);
std::optional<Affiliation> affiliationOf(const QString& cotTypeOrSymbol);

QString markerName(Affiliation affiliation, const QDateTime& when);
QString markerName(const QString& prefix, int index);

QImage frame(Affiliation affiliation, double px, double devicePixelRatio);
QImage symbolImage(const QString& symbolId, double px, double devicePixelRatio);
QIcon icon(Affiliation affiliation, int px = 24);

double magneticBearing(double fromLat, double fromLon, double toLat, double toLon);
QString rangeBearing(double fromLat, double fromLon, double toLat, double toLon, bool metric);

}  // namespace sa::app::tactical
