#ifndef DUNECITY_ZONE_FRONT_POLICY_H
#define DUNECITY_ZONE_FRONT_POLICY_H

#include <cstdint>

// The enemy-facing edge of the actual city, not the four nearest lots or a circle about its yard.
// All coordinates are zone/building top-left tiles (R/C/I share the same 2x2 footprint).
namespace DuneCity::ZoneFront {
struct Point { int x, y; };

inline int64_t distanceSquared(Point a, Point b) {
    const int64_t x = int64_t(a.x) - b.x, y = int64_t(a.y) - b.y;
    return x * x + y * y;
}

// A zone behind another zone in its enemy-facing street is not a front zone. Twelve tiles forward
// spans neighbouring blocks without making a remote colony screen this city; two tiles sideways
// is one zone footprint. Squared dot/cross products keep diagonal streets deterministic.
inline bool screened(Point zone, Point enemy, Point blocker) {
    const int64_t dx = int64_t(enemy.x) - zone.x, dy = int64_t(enemy.y) - zone.y;
    const int64_t bx = int64_t(blocker.x) - zone.x, by = int64_t(blocker.y) - zone.y;
    const int64_t lengthSquared = dx * dx + dy * dy;
    const int64_t forward = bx * dx + by * dy;
    const int64_t sideways = bx * dy - by * dx;
    return lengthSquared > 0 && forward > 0 && forward < lengthSquared
        && forward * forward <= 144 * lengthSquared
        && sideways * sideways <= 4 * lengthSquared;
}
} // namespace DuneCity::ZoneFront

#endif
