#ifndef CITY_EXPANSION_POLICY_H
#define CITY_EXPANSION_POLICY_H
#include <algorithm>
#include <cstdint>
#include <limits>
#include <vector>

// Stefan's winning city (Alkozeltser 4 Cities, six Brutal QuantBots, Air build 209, 2026-11-29) grew on
// city tax, not spice: four extra MCVs deployed at home and 18 Construction Yards by minute 20 against the
// AIs' 4-6, then about 2,300 placements on other rock formations. Tax a minute: 25.8k against the best AI's
// 21.2k at minute 40, 59.4k against 18.1k at minute 80; the AIs' zones stopped at about 300-330 from
// minute 40 and they never settled other rock. Two QuantBot switches (default off, docs/handover/
// 2026-11-29-ai-city-expansion.md):
//  - AiParallelYards: Construction Yards scale with income and build backlog, up to a cap, bought and
//    deployed as MCVs on the home rock.
//  - AiRockExpansion: a city with nowhere left to zone, or whose zones stopped growing, settles the
//    nearest free rock formation (RockExpansionPolicy) and grows zones and turrets there.
namespace CityExpansionPolicy {

/// One yard for each 1,500 credits a minute of net income: his 18 yards against 25.8k a minute of tax is
/// 1,430 each.
inline constexpr int kIncomePerYard = 1500;
/// A further yard while every yard is busy and the soonest of them finishes more than this far away: a new
/// order waits longer than this for a yard.
inline constexpr int kBacklogSeconds = 20;
/// AiParallelYardsCap's default and range (his 18 yards; the lobby yard limit still applies on top).
inline constexpr int kDefaultYardCap = 16;
inline constexpr int kMinYardCap = 1;
inline constexpr int kMaxYardCap = 32;
/// Zone growth that stood still this long while the city wants zones is a stall.
inline constexpr int kZoneStallMinutes = 5;
/// AiRockExpansion on a formation the city already holds: a colony site at least this many tiles (chessboard) from
/// every tile in the current build range, so the new yard's range and the room around it are new ground. Alkozeltser
/// 4 Cities' formations are large and shared; in the gate surveys that found no site, the city's own buildings on a
/// formation were the only reason ground was refused (2026-11-29).
inline constexpr int kOwnFormationGap = 6;

/// Yards the income pays for: ceil(income / kIncomePerYard), 0 for none.
inline int incomeYards(int incomePerMinute) {
    if(incomePerMinute <= 0) return 0;
    return int((int64_t(incomePerMinute) + kIncomePerYard - 1) / kIncomePerYard);
}

/// The yard count AiParallelYards wants: what the income pays for, or one more than the standing yards
/// while the build queue is backlogged; at least one, at most \a cap.
inline int yardTarget(int incomePerMinute, int standingYards, bool backlog, int cap) {
    const int byBacklog = backlog ? standingYards + 1 : 0;
    return std::clamp(std::max(incomeYards(incomePerMinute), byBacklog), 1, std::clamp(cap, kMinYardCap, kMaxYardCap));
}

/// Cycles each yard still needs for what it is doing; kIdle for an idle yard (nothing queued, held, or a
/// finished building waiting to be placed, which frees it now).
inline constexpr int64_t kIdle = -1;

/// Backlogged: every yard busy and the soonest to finish still more than \a waitCycles away.
inline bool backlogged(const std::vector<int64_t>& remainingCycles, int64_t waitCycles) {
    if(remainingCycles.empty()) return false;
    int64_t soonest = std::numeric_limits<int64_t>::max();
    for(const int64_t remaining : remainingCycles) {
        if(remaining <= kIdle) return false;
        soonest = std::min(soonest, remaining);
    }
    return soonest > waitCycles;
}

/// Cycles a yard still needs: the unpaid share of its item's \a totalCycles (buildtime * 15 game cycles,
/// the rate BuilderBase pays at full health), plus every item queued behind it.
inline int64_t remainingBuildCycles(int64_t price, int64_t paid, int64_t totalCycles, int64_t queuedCycles) {
    const int64_t total = std::max<int64_t>(1, totalCycles);
    const int64_t left = price <= 0 ? 0 : std::clamp<int64_t>(price - paid, 0, price) * total / price;
    return left + std::max<int64_t>(0, queuedCycles);
}

/// AiRockExpansion trigger: the city wants zones and either no wanted zone type has a legal site anywhere
/// in build range, or the zone count has not grown for kZoneStallMinutes.
inline bool zoneStalled(uint32_t now, uint32_t lastGrowth, uint32_t minuteCycles) {
    return now >= lastGrowth && now - lastGrowth >= uint32_t(kZoneStallMinutes) * minuteCycles;
}
inline bool zoneRoomExhausted(bool zonesWanted, bool noZoneSite, bool stalled) {
    return zonesWanted && (noZoneSite || stalled);
}

}
#endif
