#ifndef QUANTBOT_BUILD_POLICY_H
#define QUANTBOT_BUILD_POLICY_H

#include <data.h>
#include <SDL_stdinc.h>
#include <Definitions.h>
#include <players/QuantBotSpendingPolicy.h>
#include <algorithm>
#include <array>
#include <limits>

namespace QuantBotBuildPolicy {

// Compare rates without division: level 1 needs income per minute of at least
// the cost, level 2 at least twice the cost. The earlier cost-per-5-minutes
// rule never bound in Vanilla (median realised income 885/min, screen24).
// No cash balance masquerades as continuing income.
inline bool incomeTechnologyAdmitted(int level, int incomePerMinute, int cost) {
    return level == 0 || (cost > 0 && incomePerMinute > 0
        && int64_t(incomePerMinute) >= int64_t(cost) * (level == 2 ? 2 : 1));
}
inline bool incomeTechnologySafe(int64_t ownArmy, int64_t largestRival, bool localThreat) {
    return !localThreat && ownArmy >= largestRival;
}
inline bool incomeTechnologyProject(Uint32 item, bool upgrade, int owned) {
    if (upgrade) return item == Structure_HeavyFactory || item == Structure_HighTechFactory
        || item == Structure_ResearchLab;
    return owned == 0 && (item == Structure_RepairYard || item == Structure_HighTechFactory
        || item == Structure_IX || item == Structure_Palace || item == Structure_ResearchLab);
}

// Batch3 City economy levels (docs/ai-scenario-matrix.md, "Batch3 City economy
// experiments"). CityTechRefineries/CityYardRefineries hold optional capital
// until 3 (level 1) or 5 (level 2) refinery bays stand, but never ask for more
// bays than the house's own spice plan (one bay per three planned workers), so a
// spice-poor base is not starved of technology or yards. 0 = no gate.
inline int cityRefineryGateBays(int level, int plannedWorkers) {
    if (level <= 0) return 0;
    return std::min(level == 1 ? 3 : 5, std::max(1, (std::max(0, plannedWorkers) + 2) / 3));
}
// CityFleetRatios: EconomicFleetRatios with a fixed treatment. Level 1 is the
// EconRatios City survivor h3-cq1-r1, level 2 its tied-best generated DuneCity
// efficiency partner h4-cq1-r1 (workers per bay, carryalls per four workers,
// repair-yard ceiling).
struct FleetRatioLevel { int harvestersPerBay, carryallQuarters, repairYards; };
inline FleetRatioLevel cityFleetRatioLevel(int level) {
    return level == 2 ? FleetRatioLevel{4, 1, 1} : FleetRatioLevel{3, 1, 1};
}
// CityWorkerReplacement: the City FFA replacement floor's payback horizon.
inline int cityWorkerReplacementMinutes(int level) { return level == 2 ? 15 : 10; }

// Zero disables the reservation; otherwise one service order per N orders.
// An outbreak only needs one dangerous district and a six-minute buildup, so
// waiting for a quarter of the developed city to reach the dangerous band
// reserves the service after the gangs have already formed. Any populated
// building in that band now reserves one order in four, and a city that is
// mostly in the moderate band reserves one in six before it gets there.
// Widespread danger keeps the established every-other-order response.
inline unsigned crimeServiceOrderInterval(int developed, int dangerous, int moderate = 0) {
    if (developed <= 0) return 0;
    if (int64_t(dangerous) * 2 > developed) return 2;
    if (dangerous > 0) return 4;
    return int64_t(moderate) * 4 >= developed ? 6 : 0;
}
inline bool crimeServiceOrderDue(unsigned interval, unsigned nonServiceOrders) {
    return interval > 0 && nonServiceOrders >= interval - 1;
}

inline bool viableMainWave(int units, int value) { return units >= 6 && value >= 3000; }
inline bool replaceHarvestAnchor(bool safe, int currentWorkers, int bestWorkers,
                                 Uint32 elapsed, Uint32 dwell) {
    return !safe || currentWorkers == 0
        || (elapsed >= dwell && bestWorkers >= currentWorkers + std::max(1, (currentWorkers + 3) / 4));
}
struct AllocationCandidate { int price, committedValue, targetBps; bool available; };
inline bool militaryItem(Uint32 item) {
    return isUnit(item) && item != Unit_Carryall && item != Unit_Harvester
        && item != Unit_CapacityHarvester && item != Unit_FastHarvester
        && item != Unit_MCV && item != Unit_Sandworm;
}
/// CampaignHelperStarportArmy/FactoryLast: the heavy ground combat imports (Heavy Factory
/// tanks and the house specials); trikes, quads, infantry and aircraft are excluded.
inline bool campaignHelperHeavyImport(Uint32 item) {
    return item == Unit_Tank || item == Unit_SiegeTank || item == Unit_Launcher
        || item == Unit_Devastator || item == Unit_SonicTank || item == Unit_Deviator;
}
inline QuantBotSpendingPolicy::Bucket spendingBucket(Uint32 item) {
    using Bucket = QuantBotSpendingPolicy::Bucket;
    if (militaryItem(item) || item == Structure_GunTurret || item == Structure_RocketTurret
        || item == Structure_Scoutpost || item == Structure_Slowpost
        || item == Structure_Flamepost || item == Structure_Chemipost) return Bucket::Military;
    switch (item) {
    case Structure_LightFactory: case Structure_HeavyFactory: case Structure_HighTechFactory:
    case Structure_ChaosFactory: case Structure_Barracks: case Structure_WOR:
    case Structure_Radar: case Structure_IX: case Structure_StarPort: case Structure_Palace:
    case Structure_RepairYard: case Structure_ResearchLab:
        return Bucket::Production;
    default:
        return Bucket::Economy;
    }
}
inline int fundedArmyTarget(int committed, int limit, int spendable) {
    return int(std::min<int64_t>(limit, int64_t(committed) + std::max(0, spendable)));
}

inline bool rocketInfantry(Uint32 item) {
    return item == Unit_Trooper || item == Unit_Troopers || item == Unit_Troopers5;
}
inline int rocketInfantrySize(Uint32 item) {
    return item == Unit_Troopers5 ? 5 : item == Unit_Troopers ? 3 : item == Unit_Trooper ? 1 : 0;
}
// A paid standing squad must not depend on already owning a large vehicle army.
// Extra anti-armour troops retain the infantry share; the bounded anti-air floor
// can answer a visible wing even when that current-army share is already full.
inline constexpr int kStandingTroopers = 6;
inline int trooperSupportFloor(int hostileAircraft) {
    return std::max(kStandingTroopers, std::min(18, std::clamp(hostileAircraft, 0, 4) * 5));
}
inline int trooperSupportTarget(int hostileAircraft, int hostileArmourValue) {
    const int armour = int(std::min<int64_t>(9, (int64_t(std::max(0, hostileArmourValue)) + 599) / 600));
    return std::max(trooperSupportFloor(hostileAircraft), armour);
}
// Banked credits buy army past the configured cap (docs/ai-scenario-matrix.md, "Difficulty
// ladder"): what lies above `reserve` raises the planning budget, by at most `maxPercent` of the
// cap. Medium takes half the cap (kSurplusMilitaryMediumPercent), so a Medium never reaches Hard's
// cap (Medium x 1.5 < Hard on every map class). A Custom Medium on Habbanya-Penny sat at its
// 25,000 cap with 117,000-158,000 credits unspent while Easy's turret base held, and 15 of 18
// games timed out; at +100% the reverse All against Atreides Medium (100,000+ banked) held off
// four Hard houses for 60 minutes. The test-only Hard/Brutal SpendAtCap rule (M,
// ForceConcentrationPolicy::kSurplusMaxPercent) takes the whole cap again.
inline constexpr int kSurplusMilitaryReserve = 10000;
inline constexpr int kSurplusMilitaryMediumPercent = 50;
inline int surplusMilitaryBudget(int limit, int credits, int maxPercent = kSurplusMilitaryMediumPercent,
                                 int reserve = kSurplusMilitaryReserve) {
    const int64_t cap = std::max(0, limit);
    const int64_t surplus = std::clamp<int64_t>(int64_t(credits) - std::max(0, reserve), 0,
                                                cap * std::max(0, maxPercent) / 100);
    return int(std::min<int64_t>(cap + surplus, std::numeric_limits<int>::max()));
}
// Only reached when the player asked for an explicit unit-count override on Brutal.
// The configured value cap is replaced by rolling headroom above what is already
// committed, so the planning target advances with the army instead of stopping at a
// fixed number, and the engine's ground/infantry/air count limits remain the only
// ceiling. The headroom is at least the configured target, the cash that can
// actually be spent, and one of the most expensive military units, so a Starport
// bargain stays affordable even when credits are below its nominal value.
// Saturate only at the integer representation boundary, with widened arithmetic in
// the allocation helpers. No smaller fixed army-value ceiling replaces the override.
inline constexpr int militaryBudgetSaturation() { return std::numeric_limits<int>::max(); }
inline int rollingMilitaryBudget(int committedValue, int configuredTarget,
                                 int productionCash, int largestUnitValue) {
    const int64_t headroom = std::max<int64_t>({int64_t(configuredTarget), int64_t(productionCash),
                                                int64_t(largestUnitValue), int64_t(1)});
    const int64_t budget = int64_t(std::max(0, committedValue)) + headroom;
    return int(std::min<int64_t>(budget, militaryBudgetSaturation()));
}
template<size_t N>
int fundedDeficit(const std::array<AllocationCandidate,N>& candidates, int committed,
                  int money, int limit, int target) {
    int selected = -1;
    int64_t best = 0;
    for (size_t i=0;i<N;++i) {
        const auto& c=candidates[i];
        if (!c.available || c.price<=0 || c.price>money || int64_t(committed)+c.price>limit) continue;
        const int64_t deficit=int64_t(target)*c.targetBps-int64_t(c.committedValue)*10000;
        if (deficit>best) { best=deficit; selected=static_cast<int>(i); }
    }
    return selected;
}
// Shares guide composition; they must not strand funded army capacity when
// another factory family cannot keep up. Choose the least overrepresented
// available type relative to its learned share, including this next unit.
template<size_t N>
int capacityFill(const std::array<AllocationCandidate,N>& candidates, int committed,
                 int money, int limit) {
    int selected=-1;
    for (size_t i=0;i<N;++i) {
        const auto& c=candidates[i];
        if (!c.available || c.targetBps<=0 || c.price<=0 || c.price>money || int64_t(committed)+c.price>limit) continue;
        if (selected<0 || (int64_t(c.committedValue)+c.price)*candidates[selected].targetBps
                < (int64_t(candidates[selected].committedValue)+candidates[selected].price)*c.targetBps)
            selected=static_cast<int>(i);
    }
    return selected;
}

template<size_t N>
int allocationHorizon(const std::array<AllocationCandidate, N>& candidates,
                      int armyValue, int money, int armyLimit) {
    // Plan one funded unit ahead, allowing an empty army to start growing.
    int increment = 0;
    for (const auto& c : candidates)
        if (c.available && c.price > 0 && c.price <= money && int64_t(armyValue) + c.price <= armyLimit)
            increment = std::max(increment, c.price);
    return int(std::min<int64_t>(armyLimit, int64_t(armyValue) + increment));
}
template<size_t N>
int largestAffordableDeficit(const std::array<AllocationCandidate, N>& candidates,
                             int armyValue, int money, int armyLimit, int minimumHorizon = 0) {
    const int horizon = std::max(allocationHorizon(candidates,armyValue,money,armyLimit),
                                 std::clamp(minimumHorizon, 0, armyLimit));
    int selected = -1;
    int64_t best = 0;
    for (size_t i = 0; i < N; ++i) {
        const auto& c = candidates[i];
        if (!c.available || c.price <= 0 || c.price > money || int64_t(armyValue) + c.price > armyLimit) continue;
        const int64_t deficit = int64_t(horizon) * c.targetBps - int64_t(c.committedValue) * 10000;
        if (deficit > best) { best = deficit; selected = static_cast<int>(i); }
    }
    return selected;
}

// When a small army already matches its percentages, the one-unit horizon above
// has no deficit and leaves every factory idle.  Grow the target in measured
// stages instead of treating a proportionally balanced 8k army as an 80k army.
inline int expansionAllocationHorizon(int armyValue, int armyLimit) {
    return int(std::min<int64_t>(std::max(0, armyLimit),
        std::max(int64_t(armyValue) + 1, int64_t(armyValue) * 2)));
}


// Stateless decision randomness: identical inputs on every lockstep peer and after load.
inline int attackCommitmentPercent(Uint32 seed, Uint32 cycle, Uint32 house, Uint32 player) {
    Uint32 value = seed ^ (cycle * 0x9e3779b9u) ^ (house * 0x85ebca6bu) ^ (player * 0xc2b2ae35u);
    value ^= value >> 16;
    value *= 0x7feb352du;
    value ^= value >> 15;
    value *= 0x846ca68bu;
    value ^= value >> 16;
    return 20 + static_cast<int>(value % 81u);
}

// Retain the 20..100 range, but harder vanilla bots favour committed waves.
// Extra stateless samples do not consume the simulation RNG stream.
inline int difficultyAttackCommitment(Uint32 seed, Uint32 cycle, Uint32 house, Uint32 player, int difficulty) {
    int percent = attackCommitmentPercent(seed, cycle, house, player);
    if (difficulty >= 2) percent = std::max(percent, attackCommitmentPercent(seed ^ 0xa511e9b3u, cycle, house, player));
    if (difficulty >= 3) percent = std::max(percent, attackCommitmentPercent(seed ^ 0x63d83595u, cycle, house, player));
    return percent;
}

// A harvester strike is a deliberate alternative to a normal hunt wave.  This
// remains stateless so it has the same result on every multiplayer peer and
// after loading a saved game.  The 20..45 part of the 20..100 sample gives an
// exposed harvester field roughly one third of eligible attack windows.
inline bool shouldUseMainHarvesterStrike(Uint32 seed, Uint32 cycle, Uint32 house, Uint32 player) {
    return attackCommitmentPercent(seed ^ 0x4f1bbcdcu, cycle, house, player) <= 45;
}

inline int attackForceBudget(int availableValue, int commitmentPercent, bool mainHarvesterStrike) {
    return mainHarvesterStrike ? availableValue
        : static_cast<int>(static_cast<Sint64>(availableValue) * commitmentPercent / 100);
}

inline bool easyReactorStrike(int nearbyAircraft, int readyAircraft, int antiAir) {
    return readyAircraft > 0 && nearbyAircraft * 2 >= readyAircraft && antiAir == 0;
}

inline int palaceTarget(bool onlyOnePalace, bool citySim, int displayedPopulation) {
    return onlyOnePalace || !citySim ? 1 : 1 + std::max(0, displayedPopulation) / 30000;
}

// Per-difficulty ceiling on how many palaces a bot may own or have queued.
// Easy and Medium bots stay below the city-population target; Hard, Brutal and
// the defensive difficulty keep whatever the scenario already allows. The value
// is only ever an extra ceiling: callers take the minimum of this and the
// existing target, so the single-palace option, scenario and campaign build
// restrictions stay in force and human players are unaffected.
inline int difficultyPalaceCap(int difficulty) {
    if (difficulty == 0) return 1; // Easy
    if (difficulty == 1) return 3; // Medium
    return std::numeric_limits<int>::max();
}

inline int palaceTarget(bool onlyOnePalace, bool citySim, int displayedPopulation, int difficulty) {
    return std::min(palaceTarget(onlyOnePalace, citySim, displayedPopulation),
                    difficultyPalaceCap(difficulty));
}

inline int spendableCredits(int credits, int strategicCost) {
    return std::max(0, credits - std::max(0, strategicCost));
}

// Research is optional capital: neither expected income nor cash already
// committed to another queue is permission to spend the working reserve.
struct TechInvestment {
    bool enabled = false, economyReady = false, powerReady = false, emergency = false;
    int cash = 0, cost = 0;
    int64_t projectedCash = 0, orderedCost = 0, reserve = 0;
};
inline bool canFundTechInvestment(const TechInvestment& state) {
    return state.enabled && state.economyReady && state.powerReady && !state.emergency
        && state.cost > 0 && int64_t(state.cash) - state.cost >= state.reserve
        && state.projectedCash - state.orderedCost - state.cost >= state.reserve;
}

// This gates new commitments, never cancels an already paid/active study.
inline bool cityResearchOrderAdmits(int level, int tech, int planTech, int netIncome, int productionBurn) {
    return level == 0 || (tech < planTech
        && (level < 2 || netIncome >= std::max(1000, productionBurn + 500)));
}

// A tech-1 lane start cannot field factory workers yet. Two Refinery gifts
// fund research; growing the whole map-share fleet first delays technology
// behind dozens of bays. Expand again after heavy production and the first wave.
inline int civWarsWorkerTarget(int sustainable, int tech, bool firstWave, int difficulty) {
    const int target = tech < 4 ? 2
        : !firstWave ? (difficulty >= 3 ? 10 : difficulty >= 2 ? 8 : 6)
        : difficulty >= 3 ? 16 : difficulty >= 2 ? 12 : 8;
    return std::clamp(sustainable, 0, target);
}

inline int civWarsResearchSaving(int cost, int workingReserve, int forecastFunding) {
    const int64_t needed = int64_t(cost) + std::max(300,workingReserve);
    // A tiny tax-only start must be able to compound its city instead of
    // reserving every receipt for a payment outside the normal forecast.
    return cost > 0 && needed <= forecastFunding ? static_cast<int>(needed) : 0;
}

inline bool civWarsResearchPacing(int tech, bool firstWave, int groundValue, int minimumGround) {
    return tech < 4 || (firstWave && groundValue >= minimumGround);
}

inline int civWarsZoneTarget(bool firstWave, int difficulty) {
    return !firstWave ? 24 : difficulty >= 3 ? 60 : difficulty >= 2 ? 48 : 36;
}

// Starting cash is deliberately absent: only earned credits occupy storage.
// Confirmed production burn and orders made earlier in this pass get their
// spending first; theoretical factory capacity is not a promise to spend.
inline bool storageCapacityNeeded(int earned, int capacity, int receipts,
                                  int productionSpend, int orderedSpend) {
    const int64_t surplus = int64_t(receipts) - std::max(0,productionSpend);
    return capacity > 0 && surplus > 0
        && std::max<int64_t>(0,int64_t(earned)-std::max(0,orderedSpend)) + surplus >= capacity;
}

// Keep city construction first; then fund air before ground factories can
// repeatedly consume its allocation. Light factories still precede heavy ones.
inline int productionPlanningPriority(bool city, Uint32 item, bool waitingToPlace, bool firstTransport = false) {
    if (firstTransport && item == Structure_HighTechFactory) return 4;
    if ((city || firstTransport) && item == Structure_ConstructionYard) return waitingToPlace ? 3 : 2;
    if (item == Structure_HighTechFactory) return 1;
    if (item == Structure_LightFactory) return 0;
    return -1;
}

inline int carryallTarget(int workers, int combatVehicles, int repairYards) {
    // Harvest transport plus repair transport. Infantry, air and the price of a
    // vehicle do not increase the number of trips. No repair bays, no repair lifts.
    return (std::max(0,workers)+4)/5
        + std::min((std::max(0,combatVehicles)+19)/20,2*std::max(0,repairYards));
}
inline int supportQueueTarget(int baseline, int actual, int committed, int busy, int waiting) {
    // Expand a saturated service one delivery at a time. A pending supplier or
    // idle existing supplier must get a chance to clear the queue first.
    if (actual>0 && committed==actual && busy>=actual && waiting>=2)
        return std::max(baseline,actual+1);
    return baseline;
}

// Only a useful first bay is speculative. Repeat capacity must serve a
// persistent, reachable queue; army size and completed return flights are not
// service demand. One incoming bay gets its chance before another is ordered.
inline int firstRepairYardTarget(int combatVehicles, int workers) {
    return combatVehicles > 0 || workers > 0 ? 1 : 0;
}
inline int repairCapacityTarget(bool firstUseful, int actual, int committed,
                                int usable, int busy, int waiting, Uint32 pressureCycles) {
    const int target = std::max(actual, firstUseful ? 1 : 0);
    return actual > 0 && committed == actual && usable > 0 && busy == usable
        && waiting >= 2 && pressureCycles >= MILLI2CYCLES(30000) ? actual + 1 : target;
}
inline bool repairCapacityAdmitted(bool permitted, int actual, int committed, int target) {
    return permitted && (committed == 0 || (committed == actual && committed < target));
}
// The anchor prevents pressure at unrelated bases from sharing one wait.
// Both values are simulation state and are carried through disk/network saves.
inline Uint32 observeRepairPressure(Uint32 demandYard, Uint32 now, Uint32& yard, Uint32& since) {
    if (demandYard == NONE_ID) {
        yard = NONE_ID;
        since = std::numeric_limits<Uint32>::max();
        return 0;
    }
    if (yard != demandYard || since == std::numeric_limits<Uint32>::max() || since > now) {
        yard = demandYard;
        since = now;
    }
    return now - since;
}

// Bounded ground-access proof around a repair footprint. Ignore mobile traffic,
// never terrain or buildings: a transport/access failure is not another bay's
// work. Flood once per yard, not once per unit, with no heap allocation.
struct RepairServiceAccess {
    static constexpr int radius = MIN_CARRYALL_LIFT_DISTANCE;
    static constexpr int side = 2 * radius + 1;
    std::array<Uint16, side * side> component{};
    std::array<int, side * side + 1> jobs{};
    std::array<int, side * side> jobsAt{};
    int left = 0, top = 0;

    bool contains(int x, int y) const {
        return x >= left && x < left + side && y >= top && y < top + side;
    }
    Uint16 componentAt(int x, int y) const {
        return contains(x, y) ? component[(y - top) * side + x - left] : 0;
    }
    bool reaches(int x, int y) const { return componentAt(x, y) != 0; }
    void addWaiting(int x, int y) {
        if (const Uint16 id = componentAt(x, y)) {
            ++jobs[id];
            ++jobsAt[(y - top) * side + x - left];
        }
    }
    // Cached component counts prove that this footprint can serve the waiting
    // jobs. Inserting the new bay cannot break their route to its own perimeter.
    // Jobs standing on its footprint must move first and do not justify it.
    int waitingFor(int x, int y, int width, int height) const {
        if (x + width < left || x - 1 >= left + side || y + height < top || y - 1 >= top + side) return 0;
        std::array<bool, side * side + 1> seen{};
        int waiting = 0;
        auto touch = [&](int px, int py) {
            const Uint16 id = componentAt(px, py);
            if (id && !seen[id]) { seen[id] = true; waiting += jobs[id]; }
        };
        for (int px = x - 1; px <= x + width; ++px) {
            touch(px, y - 1); touch(px, y + height);
        }
        for (int py = y; py < y + height; ++py) {
            touch(x - 1, py); touch(x + width, py);
        }
        for (int py = std::max(y, top); py < std::min(y + height, top + side); ++py)
            for (int px = std::max(x, left); px < std::min(x + width, left + side); ++px) {
                const int index = (py - top) * side + px - left;
                if (seen[component[index]]) waiting -= jobsAt[index];
            }
        return waiting;
    }
    bool touches(int x, int y, int width, int height) const {
        for (int px = x - 1; px <= x + width; ++px)
            if (reaches(px, y - 1) || reaches(px, y + height)) return true;
        for (int py = y; py < y + height; ++py)
            if (reaches(x - 1, py) || reaches(x + width, py)) return true;
        return false;
    }
    template<class Walkable>
    void survey(int x, int y, int width, int height, Walkable walkable) {
        component.fill(0); jobs.fill(0); jobsAt.fill(0);
        left = x + width / 2 - radius;
        top = y + height / 2 - radius;
        std::array<Uint16, side * side> queue;
        Uint16 nextComponent = 0;
        auto seed = [&](int sx, int sy) {
            if (!contains(sx, sy) || componentAt(sx, sy) || !walkable(sx, sy)) return;
            const Uint16 id = ++nextComponent;
            size_t count = 0;
            auto visit = [&](int px, int py) {
                if (!contains(px, py)) return;
                const int index = (py - top) * side + px - left;
                if (component[index] || !walkable(px, py)) return;
                component[index] = id;
                queue[count++] = static_cast<Uint16>(index);
            };
            visit(sx, sy);
            for (size_t cursor = 0; cursor < count; ++cursor) {
                const int px = left + queue[cursor] % side, py = top + queue[cursor] / side;
                visit(px - 1, py); visit(px + 1, py);
                visit(px, py - 1); visit(px, py + 1);
            }
        };
        for (int px = x - 1; px <= x + width; ++px) {
            seed(px, y - 1); seed(px, y + height);
        }
        for (int py = y; py < y + height; ++py) {
            seed(x - 1, py); seed(x + width, py);
        }
    }
};
inline bool firstTransportNeeded(bool available, int heavyFactories, int workers, int carryalls) {
    return available && heavyFactories > 0 && workers > 0 && carryalls == 0;
}

struct AirProductionState {
    bool busy = false, upgrading = false, airLimit = false;
    bool ornithopterAvailable = false, carryallAvailable = false, canUpgrade = false;
    int spendable = 0, ornithopterPrice = 0, carryallPrice = 0;
    int carryalls = 0, carryallTarget = 0;
    int armyValue = 0, armyLimit = 0, vehiclePlanValue = 0;
    int airCommittedValue = 0, airTargetBps = 0;
    /// An Air mix strategy (docs/ai-play-styles.md, "Strategies"): unlock ornithopters by the
    /// factory upgrade before anything else this factory would do, out of the house's credits
    /// (the economy reserve would otherwise hold the upgrade back all game).
    bool airStrategy = false;
    int credits = 0;
};
enum class AirOrder { None, Ornithopter, Carryall, Upgrade };
struct AirDecision { AirOrder order; const char* reason; };
inline AirDecision chooseAirProduction(const AirProductionState& s) {
    if (s.upgrading) return {AirOrder::None, "factory_upgrading"};
    if (s.busy) return {AirOrder::None, "factory_busy"};
    if (s.airLimit) return {AirOrder::None, "air_unit_limit"};
    if (s.airStrategy && !s.ornithopterAvailable && s.canUpgrade && s.credits > 500)
        return {AirOrder::Upgrade, "air_strategy_upgrade"};
    const bool carryallDue = s.carryallAvailable && s.carryalls < s.carryallTarget
        && s.carryallPrice > 0 && s.spendable >= s.carryallPrice;
    // Bootstrap transport, but a growing carryall target must not starve combat air.
    if (s.carryalls == 0 && s.carryallTarget > 0 && s.carryallAvailable && s.carryallPrice > 0)
        return carryallDue ? AirDecision{AirOrder::Carryall, "first_carryall"}
            : AirDecision{AirOrder::None, "save_first_carryall"};
    const bool airDue = int64_t(s.vehiclePlanValue) * s.airTargetBps
        > int64_t(s.airCommittedValue) * 10000;
    const bool fitsArmy = int64_t(s.armyValue) + s.ornithopterPrice <= s.armyLimit;
    if (s.ornithopterAvailable && airDue && fitsArmy && s.ornithopterPrice > 0
        && s.spendable >= s.ornithopterPrice)
        return {AirOrder::Ornithopter, "ornithopter_order_due"};
    if (s.canUpgrade && s.spendable > 500) return {AirOrder::Upgrade, "upgrade_or_repair_priority"};
    if (carryallDue) return {AirOrder::Carryall, "carryall_target"};
    if (!s.ornithopterAvailable) return {AirOrder::None, "ornithopter_unavailable"};
    if (!airDue) return {AirOrder::None, "air_target_met"};
    if (!fitsArmy) return {AirOrder::None, "military_value_limit"};
    return {AirOrder::None, "spendable_below_air_price"};
}

inline int cityConstructionYardTarget(int credits, int residentialDemand,
                                      int commercialDemand, int industrialDemand) {
    const int activeDemand = (residentialDemand > 0) + (commercialDemand > 0) + (industrialDemand > 0);
    int target = 1 + activeDemand; // One builder per live R/C/I demand, plus the original yard.
    // Wealth funds parallel military, power and civic construction even when
    // the zone demand valves are zero or negative.
    if (credits >= 20000) target = std::max(target, 5);
    if (credits >= 50000) target = std::max(target, 6);
    if (credits >= 100000) target = 8;
    return std::clamp(target, 1, 8);
}

// City build capacity is funded from spare cash. Queued MCVs
// count toward the target, so parallel heavy factories can bootstrap a city
// quickly without continuously ordering MCVs after capacity is reached.
inline bool canFundCityYard(int credits, int mcvPrice, int constructionCapacity,
                            int targetCapacity, int workingReserve) {
    return constructionCapacity < targetCapacity && mcvPrice > 0
        && credits >= mcvPrice && credits - mcvPrice >= std::max(1000, workingReserve);
}
inline int baseDefenderTarget(int combatUnits) {
    return combatUnits > 0 ? std::max(1, combatUnits / 10) : 0;
}

// Demand valves have different maxima: R=2000, C/I=1500. Compare
// fractions of maximum. Among similarly urgent needs, committed plot counts
// prevent a small persistent demand difference starving an entire sector.
inline int normalizedZoneDemand(Uint32 item, int demand) {
    return std::clamp(demand, 0, item == Structure_ZoneResidential ? 2000 : 1500)
        * (item == Structure_ZoneResidential ? 3 : 4);
}

inline std::array<Uint32, 3> rankZones(int residential, int commercial, int industrial,
                                      int resDemand, int comDemand, int indDemand,
                                      bool bootstrap, bool housingBeforeJobs = false) {
    struct Candidate { Uint32 item; int count; int demand; int weight; };
    // Jobs without residents earn nothing: housing first while job plots outnumber it.
    const bool housingFirst = housingBeforeJobs && resDemand > 0 && commercial + industrial > residential;
    std::array<Candidate, 3> candidates{{
        {Structure_ZoneResidential, residential, resDemand, 3},
        {Structure_ZoneIndustrial, industrial, indDemand, 1},
        {Structure_ZoneCommercial, commercial, comDemand, 1}
    }};
    int strongestDemand = 0;
    for (const auto& c : candidates)
        strongestDemand = std::max(strongestDemand, normalizedZoneDemand(c.item,c.demand));
    // Within 20% of the strongest normalized demand, use the established 3:1:1
    // plot balance. Includes queued plots so multiple yards do not repeat the
    // same order. Weaker demands remain fallbacks if stronger types lack sites.
    // A shared strongest-demand reference keeps the sort ordering transitive.
    std::stable_sort(candidates.begin(), candidates.end(), [bootstrap,strongestDemand,housingFirst](const auto& a, const auto& b) {
        const bool hedgeA = bootstrap && a.item == Structure_ZoneResidential && a.count == 0 && a.demand > 0;
        const bool hedgeB = bootstrap && b.item == Structure_ZoneResidential && b.count == 0 && b.demand > 0;
        if (hedgeA != hedgeB) return hedgeA;
        if (housingFirst && (a.item == Structure_ZoneResidential) != (b.item == Structure_ZoneResidential))
            return a.item == Structure_ZoneResidential;
        const int demandA = normalizedZoneDemand(a.item,a.demand);
        const int demandB = normalizedZoneDemand(b.item,b.demand);
        const bool urgentA = demandA > 0 && demandA*5 >= strongestDemand*4;
        const bool urgentB = demandB > 0 && demandB*5 >= strongestDemand*4;
        if (urgentA != urgentB) return urgentA;
        if (urgentA && a.count*b.weight != b.count*a.weight)
            return a.count*b.weight < b.count*a.weight;
        if (demandA != demandB) return demandA > demandB;
        return a.count*b.weight < b.count*a.weight;
    });
    std::array<Uint32, 3> result{{NONE_ID, NONE_ID, NONE_ID}};
    int index = 0;
    for (const auto& candidate : candidates)
        if (candidate.demand > 0) result[index++] = candidate.item;
    return result;
}

// ---------------------------------------------------------------------------
// Concrete foundations and structure condition
//
// A building placed on unprepared ground loses half its health on placement and
// then decays back to that floor whenever it is repaired. Health is not
// cosmetic: windtraps convert it straight into power, refineries unload more
// slowly, every builder builds more slowly, and in city mode a damaged
// footprint scales down the land value under itself. Every ordinary building
// is therefore fully founded before it is ordered — there is no rich, urgent or
// otherwise selective exception. QuantBotFoundationPolicy lays out the slabs;
// the predicates below say which buildings the condition rules apply to, and
// price what the engine charges to repair them.
// ---------------------------------------------------------------------------

// Tile states and the one structure the engine excludes from degradation. They
// never carry a foundation of their own, and a construction yard an MCV
// deploys is never queued, so it cannot be prepared in advance either.
inline bool foundationExemptItem(Uint32 item) {
    return item == NONE_ID || item == Structure_Wall || item == Structure_Slab1
        || item == Structure_Slab4 || item == Structure_Road || item == Structure_PowerLine
        || item == Structure_Park;
}

// BuilderBase::updateProductionProgress() multiplies build speed by the
// builder's health fraction. The Starport is deliberately absent: it delivers
// imports on a timer its own condition does not touch.
inline bool healthScaledProduction(Uint32 item) {
    return item == Structure_ConstructionYard || item == Structure_Barracks
        || item == Structure_WOR || item == Structure_LightFactory
        || item == Structure_HeavyFactory || item == Structure_HighTechFactory
        || item == Structure_Worfinery || item == Structure_ChaosFactory;
}

// Output that follows health directly: windtrapOutput() for every windtrap
// family, the Refinery/Worfinery extraction scale, and generatorOutput() for
// the reactor, which only scales in city mode.
inline bool healthScaledOutput(Uint32 item, bool citySim) {
    if (item == Structure_NuclearPlant) return citySim;
    return item == Structure_WindTrap || item == Structure_AdvancedWindTrap
        || item == Structure_AdvancedWindTrapMK2 || item == Structure_AdvancedWindTrapMK3
        || item == Structure_Refinery || item == Structure_Worfinery || item == Structure_Doublefinery;
}

// Emplacements spend health as armour, and a one-tile footprint is the
// cheapest ground on the map to prepare.
inline bool defensiveEmplacement(Uint32 item) {
    return item == Structure_GunTurret || item == Structure_RocketTurret
        || item == Structure_Scoutpost || item == Structure_Flamepost
        || item == Structure_Chemipost || item == Structure_Slowpost;
}

// Whenever concrete is in play, everything that is not a tile state is founded
// in full before it is placed. In city mode that reading is also the strictest
// one: CityEffects scales each footprint's land value by the building's health,
// so a half-health building halves the value of the ground it stands on.
inline bool foundationRequiredForItem(Uint32 item) {
    return !foundationExemptItem(item);
}

// Credits the engine charges per hitpoint of repair, in thousandths.
// StructureBase::update() restores 5/30 hp per tick for
// ((2*256)/maxHealth)*price/256/30 credits, so a hitpoint costs
// fraction*price/1280. That integer fraction is zero above 512 maximum health,
// which is why the largest buildings currently repair for nothing.
inline int repairCreditsPerHitpointMilli(int maxHealth, int price) {
    if (maxHealth <= 0 || price <= 0) return 0;
    return int(int64_t((2 * 256) / maxHealth) * price * 1000 / 1280);
}

// What repairing the bare-ground placement penalty costs. Placement removes
// maxHealth/2, and foundation decay only ever returns a repaired building to
// that same floor, so this is the recurring bill a foundation avoids.
inline int placementRepairCost(int maxHealth, int price) {
    return maxHealth <= 0 ? 0
        : int(int64_t(maxHealth / 2) * repairCreditsPerHitpointMilli(maxHealth, price) / 1000);
}

// The engine repairs the largest buildings for nothing, because its integer
// hitpoint fraction collapses to zero above 512 maximum health. Those are kept
// at full health unconditionally: it costs the treasury nothing at all.
// This is the engine's exact fraction, not the rounded milli-credit figure: a
// one-credit building at 512 maximum health still charges 1/1280 per hitpoint,
// which rounds to zero thousandths without being free.
inline bool repairsForFree(int maxHealth, int price) {
    return maxHealth <= 0 || price <= 0 || (2 * 256) / maxHealth == 0;
}

// Condition is worth real credits on these buildings, so they are repaired
// whenever the engine can be paid at all. In city mode every footprint scales
// its own land value by its health, so that is the whole colony, walls
// included. Turrets and outposts spend health as armour: one left damaged
// after a raid starts the next one weaker, and its repair costs a fraction of
// a credit per hitpoint. Everything else waits for a comfortable treasury.
inline bool repairMaintainsValue(Uint32 item, bool citySim, int maxHealth, int price) {
    return citySim || healthScaledProduction(item) || healthScaledOutput(item, citySim)
        || defensiveEmplacement(item) || repairsForFree(maxHealth, price);
}

// The engine charges per repair tick, so it must have something to charge.
inline bool canAffordRepairTick(int credits) { return credits >= 5; }
inline bool repairWhenWealthy(int availableMoney) { return availableMoney > 5000; }

// Campaign upgrades and diagnostic power purchases leave working cash intact.
inline bool campaignYardUpgradeFunded(bool powered, bool earningIncome, bool workersNeeded,
                                      int spendable, int upgradeCost, int economyReserve) {
    return powered && earningIncome && !workersNeeded && upgradeCost > 0
        && int64_t(spendable) >= int64_t(upgradeCost) + std::max(2000, economyReserve);
}

// The 2x2 slab is one order and one placement where Slab1 needs four, and
// every ordinary building now waits for its full foundation. The yard
// therefore unlocks bulk concrete as soon as the technology allows it, ahead
// of any optional construction: no income, reserve, power or defence
// precondition, because those all depend on buildings this upgrade makes
// cheaper to found. Only the cost of the upgrade itself gates it.
//
// `anotherYardUpgrading` keeps parallel yards from all stopping at once. It is
// transient by construction — an upgrade finishes — so every yard reaches the
// level in turn and none is locked out permanently.
inline bool upgradeYardForBulkSlab(bool concreteRequired, bool bulkSlabAvailable,
                                   int currentUpgradeLevel, int requiredUpgradeLevel,
                                   int maxUpgradeLevel, int credits, int upgradeCost,
                                   bool anotherYardUpgrading) {
    return concreteRequired && bulkSlabAvailable && !anotherYardUpgrading
        && requiredUpgradeLevel > 0 && currentUpgradeLevel < requiredUpgradeLevel
        && maxUpgradeLevel >= requiredUpgradeLevel && upgradeCost > 0
        && credits >= upgradeCost;
}

// A yard that still owes this upgrade must not spend the pass on optional
// construction instead; a damaged yard repairs first so it can accept it.
inline bool bulkSlabUpgradePending(bool concreteRequired, bool bulkSlabAvailable,
                                   int currentUpgradeLevel, int requiredUpgradeLevel,
                                   int maxUpgradeLevel) {
    return concreteRequired && bulkSlabAvailable && requiredUpgradeLevel > 0
        && currentUpgradeLevel < requiredUpgradeLevel && maxUpgradeLevel >= requiredUpgradeLevel;
}

// Divide the remaining map spice between active houses before investing.
// City economies keep a larger runway than vanilla: 2,250 spice per worker.
inline int desiredSpiceHarvesters(int spice, int competitors, int limit) {
    return std::clamp(std::max(0, spice) / std::max(1, competitors) / 2250, 0, std::max(0, limit));
}
// A refinery without workers is sunk capital. Once a player has a meaningful
// share of the field, maintain enough harvesters to keep each refinery busy
// while preserving the map-share cap above.
inline int refineryThroughputHarvesterTarget(int spiceShare, int spiceTarget,
                                             int refineries, int limit) {
    if (spiceShare < 3000) return std::clamp(spiceTarget, 0, std::max(0, limit));
    const int throughputTarget = (std::max(0, refineries) * 3 + 1) / 2;
    return std::clamp(std::max(spiceTarget, throughputTarget), 0, std::max(0, limit));
}
inline int desiredSpiceRefineries(int harvesterTarget, int harvestersIncludingQueued) {
    return std::max(1, (std::min(harvesterTarget, harvestersIncludingQueued + 3) + 2) / 3);
}
// Refineries supply their own initial worker, unlike later throughput expansion.
// Establish up to three income lanes before spending on vehicle prerequisites.
inline int openingSpiceRefineries(int sustainableHarvesters) {
    return std::clamp(sustainableHarvesters, 1, 3);
}
// The opening ladders build this many refineries before they unlock the
// worker supplier (starport or heavy factory).
inline constexpr int kOpeningSupplierRefineries = 4;
// A fixed fleet ratio refuses refineries beyond its target, so a ladder that
// holds the yard for one must stop at that target instead of waiting forever.
inline int supplierRefineryGoal(int goal, bool fleetRatios, int fleetRefineryTarget) {
    return fleetRatios ? std::min(goal, std::max(0, fleetRefineryTarget)) : goal;
}
inline int fundedSpiceHarvesters(int sustainable, int refineries) {
    return std::max(0, std::min(sustainable, std::max(0, refineries) * 3));
}
struct FleetTargets {
    int sustainable = 0;
    int workers = 0;
    int refineries = 0;
    int carryalls = 0;
    int repairYards = 0;
};
// Fixed factorial levels, not an optimiser. Capacity advances one bay at a time,
// only after the fleet fills its current ratio. Remaining shared spice must cover
// the normal-price worker, its bay share and its requested transport share.
// Without a harvester-capable heavy factory a refinery is the only source of a
// worker, and the opening ladders hold every other structure until they own
// kOpeningSupplierRefineries; the ratio cap must not refuse those refineries.
inline FleetTargets economicFleetTargets(int spiceShare, int limit, int bays, int workers,
        int perBay, int carryallQuarters, int repairYards,
        int workerPrice, int bayPrice, int carryallPrice, bool workerFactory) {
    FleetTargets result;
    perBay = std::clamp(perBay, 2, 4);
    carryallQuarters = std::clamp(carryallQuarters, 0, 2);
    const int capitalPerWorker = std::max(2000, std::max(0, workerPrice)
        + (std::max(0, bayPrice) + perBay - 1) / perBay
        + (std::max(0, carryallPrice) * carryallQuarters + 3) / 4);
    result.sustainable = std::min(std::max(0, limit), std::max(0, spiceShare) / capitalPerWorker);
    result.workers = std::min(result.sustainable, std::max(1, bays) * perBay);
    result.refineries = std::min((result.sustainable + perBay - 1) / perBay,
        1 + std::max(0, workers) / perBay);
    if (!workerFactory && result.sustainable > 0)
        result.refineries = std::max(result.refineries, kOpeningSupplierRefineries);
    result.carryalls = (std::min(result.sustainable, std::max(0, workers)) * carryallQuarters + 3) / 4;
    result.repairYards = result.sustainable > 0 ? std::clamp(repairYards, 0, 1) : 0;
    return result;
}
// Compare useful capacity, available space and the ability to fund a larger
// reserve. Small starts keep cheap wind; rich cities and blackout recovery
// prefer nuclear. Cash already committed to other work stays protected.
inline bool preferNuclearPower(int need, int windOutput, int windPrice, int nuclearPrice,
                              int availableWindSites, int cash, int protectedCash, bool powerShortage = false) {
    if (need <= 0 || windOutput <= 0 || cash < nuclearPrice + std::max(0,protectedCash)) return false;
    const int windCount = (need + windOutput - 1) / windOutput;
    // A rich city can afford useful spare capacity. During a blackout,
    // restore enough capacity for zones to recover instead of topping up wind.
    return powerShortage || int64_t(cash) >= int64_t(nuclearPrice) * 5 + std::max(0,protectedCash)
        || availableWindSites < windCount || int64_t(windCount) * windPrice >= nuclearPrice;
}
// Start saving while the city still has power, once three windtraps' worth
// of load needs another increment. This buys one compact growth reserve.
inline bool planNuclearInvestment(int required, int produced, int growthReserve, int windOutput) {
    return windOutput > 0 && required >= 3 * windOutput
        && int64_t(produced) < int64_t(required) + growthReserve + windOutput;
}

// Emergency funding targets half the income left after power, with a 25%
// coverage floor. Cut only after major losses with poor cash/operating margin;
// restore in steps once full service is affordable again.
inline int recoveryPoliceFunding(int current, int tax, int powerCost, int nominalCost,
                                  int cash, bool majorLosses) {
    current = std::clamp(current,0,100);
    if (nominalCost <= 0) return 100;
    const int available = std::max(0,tax-powerCost);
    const int bill = int(int64_t(nominalCost)*current/100);
    if (majorLosses && cash < 2000 && int64_t(bill)*4 > int64_t(available)*3) {
        const int target = std::clamp(int(int64_t(available)*50/nominalCost),25,100);
        return std::min(current,std::max(target,current-25));
    }
    if (current < 100 && (cash >= 5000 || int64_t(available) >= int64_t(nominalCost)*2))
        return std::min(100,current+25);
    return current;
}

// Reserve the latent load of existing lots even after blackout shrinkage.
// Observed growth and latent growth overlap, so use the larger, not their sum.
inline int cityGrowthPowerHeadroom(int zonePower, int matureZonePower, int observedGrowth,
                                   int committedDemand) {
    return std::max(0, committedDemand)
        + std::max(std::max(0, observedGrowth), std::max(0, matureZonePower-zonePower));
}
inline int projectedPowerGrowth(int previous, int current, unsigned elapsed, unsigned horizon) {
    if (!elapsed || current <= previous) return 0;
    return int(std::min<int64_t>(std::max(0,current), int64_t(current-previous)*horizon/elapsed));
}
// Scale reserve with demand and cover one generator loss where practical.
// Limit the single-generator allowance to half of demand for small bases.
inline int cityPowerReserve(int required, int largestGenerator) {
    required = std::max(0, required);
    const int growthReserve = required / 4 + (required % 4 != 0);
    return std::max(growthReserve, std::min(std::max(0, largestGenerator), required / 2));
}

inline int desiredHeavyFactories(bool citySim, int creditsPerSecond, int credits,
                                 int actual = 0, int busy = 0, int recentLosses = 0) {
    // Income sustains normal expansion; a large unspent treasury can fund
    // additional capacity. Bound expansion so a busy queue cannot grow it forever.
    const int incomeTarget = 1 + std::max(0, creditsPerSecond) / 50;
    // Keep working capital for units/power, then add a city production lane
    // per 2500 surplus credits; leave 2000 available for units and power.
    const int cashTarget = 1 + (citySim ? spendableCredits(credits, 2000) / 2500
                                      : std::max(0, credits) / 4000);
    int target = citySim ? std::max(incomeTarget, cashTarget) : cashTarget;
    // With working capital, replace recent losses and add two production lanes
    // when at least 75% of existing factories are busy. Queued factories are
    // compared against this target by the caller; they do not raise it again.
    if (credits >= 8000 && (recentLosses > 0 || (actual > 0 && busy * 4 >= actual * 3)))
        target = std::max(target, actual + std::clamp(recentLosses + 2, 2, 4));
    return std::clamp(target, 1, 24);
}

// Expand production for a funded backlog, counting queued factories as spare
// capacity. Busy queues alone say nothing about demand for that factory's units.
inline bool needsProductionLane(int actual, int committed, int busy, int deficit,
                                int credits, int reserve, int factoryPrice) {
    return actual > 0 && committed == actual && busy * 4 >= actual * 3
        && deficit >= factoryPrice && credits >= reserve + factoryPrice + 1000;
}

// A carryall sharing the production line must not hide combat-air demand.
// Count incoming factories and aircraft, and fund both the lane and its next unit.
inline bool needsAirProductionLane(int actual, int committed, int busy, int capable,
    int deficit, int credits, int reserve, int factoryPrice, int aircraftPrice,
    int armyRoom, bool airLimit) {
    return !airLimit && capable > 0 && aircraftPrice > 0 && armyRoom >= aircraftPrice
        && actual > 0 && committed == actual && busy * 4 >= actual * 3
        && deficit >= aircraftPrice
        && credits >= reserve + factoryPrice + aircraftPrice + 1000;
}

inline bool needsKiting(int distance, int weaponRange, bool easy, bool groundTarget) {
    return !easy && groundTarget && weaponRange > 2 && distance <= weaponRange - 2;
}

inline bool isLightRaider(Uint32 item) {
    return item == Unit_Trike || item == Unit_RaiderTrike || item == Unit_Quad
        || item == Unit_RocketTrike || item == Unit_SonicTrike
        || item == Unit_FlameQuad || item == Unit_RaiderQuad;
}

inline bool isArmoredTank(Uint32 item) {
    return item == Unit_Tank || item == Unit_SiegeTank || item == Unit_Devastator
        || item == Unit_SonicTank || item == Unit_FlameTank || item == Unit_EliteSiegeTank
        || item == Unit_ChemicalSiegeTank || item == Unit_RangedTank || item == Unit_SlowTank;
}

inline bool isLightRaiderPreferredTarget(Uint32 item) {
    return item == Unit_Launcher || item == Unit_EliteLauncher
        || item == Unit_Harvester || item == Unit_RebelHarvester
        || item == Unit_CapacityHarvester || item == Unit_FastHarvester
        || item == Unit_Trike || item == Unit_RaiderTrike || item == Unit_Quad
        || item == Unit_RocketTrike || item == Unit_SonicTrike
        || item == Unit_Infantry || item == Unit_Soldier || item == Unit_Trooper
        || item == Unit_Troopers || item == Unit_Troopers5 || item == Unit_Infantry5
        || item == Unit_GasInfantry || item == Unit_FlameTrooper
        || item == Unit_FlameQuad || item == Unit_RaiderQuad;
}

inline int baselineRepairYards(int combatVehicles, int workers) {
    // A Starport army needs repairs even without multiple heavy factories.
    return std::max(workers>0 ? 1 : 0,(std::max(0,combatVehicles)+24)/25);
}

} // namespace QuantBotBuildPolicy
#endif
