// Read-only mission activation sampling for fog-promotion.py; one ordinary game per process.
#include <players/QuantBotMissionAuthority.h>
#include <algorithm>
#include <array>
#include <cstdlib>

namespace FogPromotionObserver {
inline void observe(Game& game, bool final = false) {
    static const bool enabled = std::getenv("BALANCE_FOG_PROMOTION_OBSERVER") != nullptr;
    if (!enabled) return;
    static int samples = 0;
    static std::array<int, NUM_HOUSES> peakMissions{}, peakLocks{};
    ++samples;
    std::array<int, NUM_HOUSES> missions{}, locks{};
    for (const auto& [id, mission] : game.getQuantBotMissionAuthority().missions) {
        const auto* actor = game.getObjectManager().getObject(id);
        if (!actor || !actor->isAUnit() || actor->getOwner()->getHouseID() != mission.owner) continue;
        ++missions[mission.owner];
        locks[mission.owner] += actor->target.getObjectID() != NONE_ID;
    }
    for (int h = 0; h < NUM_HOUSES; ++h) {
        const auto* house = game.getHouse(h);
        if (!house || house->getPlayerList().empty()) continue;
        peakMissions[h] = std::max(peakMissions[h], missions[h]);
        peakLocks[h] = std::max(peakLocks[h], locks[h]);
        if (final)
            SDL_Log("FOG_PROMOTION_END: house=%d mission_samples=%d mission_peak=%d mission_held_peak=%d",
                    h, samples, peakMissions[h], peakLocks[h]);
    }
}
} // namespace FogPromotionObserver
