// What a line climbs.

#pragma once

#include <optional>
#include <span>
#include <vector>

namespace sa::terrain {

// One point on a profile.
struct ProfilePoint {
    double distanceM = 0.0;
    double elevationM = 0.0;
};

struct ProfileSummary {
    // The last sampled distance.
    double totalDistanceM = 0.0;
    double gainM = 0.0;
    // Never negative.
    double lossM = 0.0;
    double minM = 0.0;
    double maxM = 0.0;
    // The readings that survived, each at the distance it was sampled at.
    std::vector<ProfilePoint> points;
};

// 97 points fit in one elevation request.
inline constexpr int kDefaultProfileSamples = 96;

// Non-finite elevations are holes and are dropped.
std::optional<ProfileSummary> summariseProfile(std::span<const ProfilePoint> samples);

}  // namespace sa::terrain
