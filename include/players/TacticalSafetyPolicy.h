#ifndef TACTICAL_SAFETY_POLICY_H
#define TACTICAL_SAFETY_POLICY_H
#include <algorithm>
#include <vector>
#include <tuple>
#include <utility>
#include <data.h>
#include <players/CityPlacementPolicy.h>
#include <dunecity/SpatialFields.h>

namespace TacticalSafetyPolicy {
inline bool needsRefineryRefuge(bool returning,bool full,bool hasCargo,bool safeField) {
    return hasCargo && (returning || full || !safeField);
}

// A worker job must be nearer its own base than a hostile base. The stronger
// level leaves an inward buffer; equality is deterministic and remains legal.
inline bool homeFieldAllowed(int homeDistance, int enemyDistance, int level) {
    return level <= 0 || homeDistance + (level >= 2 ? 4 : 0) <= enemyDistance;
}

// Inventory is deliberately absent: losing a legal Heavy Factory cannot turn
// the low-tech opening restriction back on. Unknown initial maps stay outside.
inline bool homeFieldOpeningScope(int initialSpicePermille, bool heavyEnabled,
                                  int heavyRequiredTech, int matchTech) {
    return initialSpicePermille > 0 && (!heavyEnabled || heavyRequiredTech > matchTech);
}

inline int campaignWorkerRescueCoverage(int level) {
    return level == 1 ? 100 : level == 2 ? 150 : 0;
}

// Inactive worms have no usable map position. Keep visibility ahead of the
// location read, so neither sleeping nor hidden enemies contribute observations.
template<class Object>
bool observedThreat(const Object* object, int team, bool active) {
    return active && object && object->getOwner() && object->getHealth() > 0
        && object->getOwner()->getTeamID() != team && object->isVisible(team)
        && !object->getLocation().isInvalid();
}

// Only callers that have observed an active, visible enemy use these radii.
// Civ Wars worms need enough warning for the two-second harvester check.
inline int tacticalThreatRadius(int item, int range, bool civWars = false) {
    return civWars && isSandwormUnit(item) ? 8 : std::max(1,range)+2;
}

inline int harvesterThreatRadius(int item, int range, bool civWars = false) {
    if (civWars && isSandwormUnit(item)) return 8;
    if (isInfantryUnit(item)) return -1; // Harvesters can crush foot troops.
    return std::max(1,range)+(item==Unit_Launcher ? 3 : 0);
}

// Tile::isRock() includes concrete and mountains. Other threats still reach it.
inline bool threatReachesRock(int item, bool civWars = false) {
    return !civWars || !isSandwormUnit(item);
}

inline bool productionFactory(int type) {
    return type == Structure_HeavyFactory || type == Structure_LightFactory
        || type == Structure_HighTechFactory || type == Structure_Barracks || type == Structure_WOR;
}
// Distance beyond known weapon reach (including the construction safety buffer).
// Two deterministic passes cost O(map area), shared by every candidate. Beyond
// twelve clear tiles, normal placement preferences decide rather than map edges.
// `result` is reused (every element is written).
inline void enemyClearanceInto(const std::vector<int>& danger, int w, int h, std::vector<int>& result) {
    constexpr int sufficient = 12;
    result.resize(static_cast<size_t>(w)*h);
    for (size_t i=0; i<result.size(); ++i) result[i] = danger[i] > 0 ? 0 : sufficient;
    DuneCity::chessboardPasses(result, w, h);
}
inline std::vector<int> enemyClearance(const std::vector<int>& danger, int w, int h) {
    std::vector<int> result;
    enemyClearanceInto(danger, w, h, result);
    return result;
}
inline int footprintClearance(const std::vector<int>& clearance, int w, int h,
                              int x, int y, int sx, int sy) {
    if (x<0 || y<0 || x+sx>w || y+sy>h || clearance.size()!=static_cast<size_t>(w*h)) return 0;
    int result=12;
    for (int py=y; py<y+sy; ++py) for (int px=x; px<x+sx; ++px)
        result=std::min(result,clearance[py*w+px]);
    return result;
}
// Avoid known loss sites first, then prefer distance from live threats. This
// ranks legal alternatives; it never bans the only available factory site.
inline auto factorySiteRank(int lossRisk, int clearance, int tier, int score) {
    return std::make_tuple(lossRisk==0,clearance,tier,score);
}
inline bool protectedReactorNeighbour(int type) {
    return type == Structure_NuclearPlant || type == Structure_HeavyFactory
        || type == Structure_ConstructionYard || type == Structure_RepairYard
        || type == Structure_HighTechFactory || type == Structure_IX
        || type == Structure_Palace || type == Structure_StarPort || type == Structure_Refinery;
}
// Four clear tiles between footprints, exceeding the reactor's 3.66-tile radius.
inline bool blastClearance(int x, int y, int w, int h, int bx, int by, int bw, int bh) {
    return CityPlacementPolicy::footprintDistance(x,y,w,h,bx,by,bw,bh) >= 5;
}
// Live fire is never worth trading for blast spacing or a better packing score.
// Among unexposed sites prefer no recent losses, distance beyond weapon reach,
// blast spacing, then the rear of the base. Packing only breaks safety ties.
inline auto reactorSiteRank(int threat, int loss, int enemyClearance, bool blastSpacing, int rear, int score) {
    return std::make_tuple(threat == 0, -threat, loss == 0, enemyClearance, blastSpacing, rear, -loss, score);
}
inline bool reactorPlacementAllowed(int item, bool clearance) {
    return item == Structure_NuclearPlant || clearance;
}
// Building up to the enemy (protocol 141; Stefan, 2026-11-27: "also allow ai to build buildings
// right up to enemy buildings"). The engine lets a player put a building against an enemy one;
// QuantBot now may too.
//  - An enemy building on a site's border no longer costs the site anything (it was -10 a tile,
//    the mirror of the +10 an own building gives), so a base can grow right up to the enemy's.
//  - Tactical danger counts 100 for each observed enemy weapon whose reach (range + 2) covers the
//    footprint. Light fire, one weapon, no longer refuses a site: such a site is taken after every
//    safe site, least threatened first. Heavy fire, two weapons or more, is still refused until a
//    finished building has been held QuantBot::kHeldThreatGrace (placementToleratesThreat).
// oldSpacing (QuantBot Config.ini BuildUpToEnemy=false, play style @old-enemy-spacing; experiment
// arms only) restores the rules before 141.
constexpr int kLightFire = 100;
constexpr int kOldEnemyBorderTileScore = -10;
inline int enemyBorderTileScore(bool oldSpacing) {
    return oldSpacing ? kOldEnemyBorderTileScore : 0;
}
// Whether an ordinary (not held) search may take a site under this much tactical danger.
// Reactors keep their own fire rule (reactorSiteRank) and never take a threatened site here.
inline bool ordinarySiteUnderFireAllowed(int danger, int item, bool oldSpacing) {
    if (danger <= 0) return true;
    return !oldSpacing && item != Structure_NuclearPlant && danger <= kLightFire;
}
// Stefan, 2026-11-29: "penalise a little like pollution for building near enemy buildings. but you can build
// next to enemy buildings see the save noman. they dont build near each other but turrets cant target buildings
// anyway so they should be fine to".
// Rocket Turret range, every AI, game rule with no switch (Stefan, 2026-11-29, replacing the 245 rule that no
// enemy turret made a site dangerous: "ok so don't build buildings in range of enemy rocket turrets. apart from
// rocket turrets. you can build rocket turrets offensively - our creeping maginot line"):
//  - No AI building (zones included; roads and concrete are not buildings) is placed with any footprint tile
//    within an observed enemy Rocket Turret's weapon range (QuantBot::rocketTurretRangeBans), even when a held
//    building accepts threatened ground. A Rocket Turret may be placed there, but only where at most one enemy
//    Rocket Turret reaches it (Stefan: "but place rocket turrets only where you can only be hit by one enemy
//    rocket turret, not more than one"), front and drill turrets included.
//  - Outside that range a Rocket Turret leaves the site threat of every building but turrets, walls and
//    Nuclear Plants (QuantBot::siteDangerAt): its range is the rule. Enemy Gun Turrets, units and every other
//    attacker keep their danger as before 245.
//  - EnemyProximitySoftPenalty (QuantBot switch, default off): the site pays enemyProximityPenalty for its
//    distance to the nearest enemy building: about the pollution penalty of a lot beside industry
//    (residentialCommercialEnvironmentScore, 3 a point of pollution), falling to nothing beyond
//    kEnemyProximityTiles.
constexpr int kEnemyProximityTiles = 5;
constexpr int kEnemyProximityStep = 20;
// gap: Chebyshev tiles from the footprint to the nearest enemy building (walls excluded), 1 = touching it.
inline int enemyProximityPenalty(int gap) {
    return gap <= kEnemyProximityTiles ? kEnemyProximityStep * (kEnemyProximityTiles + 1 - std::max(1, gap)) : 0;
}
inline bool siteIgnoresAttacker(int item) {
    return item == Structure_RocketTurret;
}
// cover: how many observed enemy Rocket Turrets have the footprint in range.
inline bool rocketTurretRangeBans(int item, int cover) {
    if (item == Structure_Road || item == Structure_Slab1 || item == Structure_Slab4) return false;
    return cover >= (item == Structure_RocketTurret ? 2 : 1);
}
inline bool enemyProximityScored(int item) {
    return item != Structure_GunTurret && item != Structure_RocketTurret && item != Structure_Wall;
}
inline int lossStrength(unsigned age, unsigned lifetime) {
    if (!lifetime || age >= lifetime) return 0;
    return 1 + 100 * (lifetime-age) / lifetime;
}
// Skip the first tile when escaping a firing zone. For outbound spice journeys,
// the caller separately checks the vehicle's current tile before using this.
template<class Danger>
int corridorDanger(int x, int y, int tx, int ty, Danger danger) {
    const int steps = std::max(std::abs(tx-x),std::abs(ty-y));
    int result = 0;
    for (int i = 2; i <= steps; ++i)
        result = std::max(result, danger(x+(tx-x)*i/steps,y+(ty-y)*i/steps));
    return result;
}
// Escape an existing firing zone without entering stronger danger or re-entering
// danger after reaching safety. This is a corridor estimate, not a path proof.
template<class Danger>
bool escapeCorridor(int x, int y, int tx, int ty, Danger danger) {
    const int steps = std::max(std::abs(tx-x),std::abs(ty-y));
    int previous = danger(x,y);
    for (int i=1; i<=steps; ++i) {
        const int next = danger(x+(tx-x)*i/steps,y+(ty-y)*i/steps);
        if (next > previous) return false;
        previous = next;
    }
    return previous == 0;
}

// Generated lane maps can put nearby spice across an impassable mountain ridge.
// Supercover the straight corridor, including corner-touching cells, with at most
// dx+dy integer steps and no path search. Refinery returns must not use this
// conservative spice-only filter: their path can detour around the ridge's end.
template<class Mountain>
bool spiceCorridor(int x, int y, int tx, int ty, Mountain mountain, bool generatedCivWars = false) {
    if (!generatedCivWars) return true;
    const int dx = std::abs(tx-x), dy = std::abs(ty-y);
    const int sx = (tx>x)-(tx<x), sy = (ty>y)-(ty<y);
    int ix = 0, iy = 0;
    if (mountain(x,y)) return false;
    while (ix < dx || iy < dy) {
        const int nextX = (1+2*ix)*dy, nextY = (1+2*iy)*dx;
        if (nextX == nextY) {
            if (mountain(x+sx,y) || mountain(x,y+sy)) return false;
            x += sx; y += sy;
            ++ix; ++iy;
        } else if (nextX < nextY) {
            x += sx; ++ix;
        } else {
            y += sy; ++iy;
        }
        if (mountain(x,y)) return false;
    }
    return true;
}

/// The candidate this sequential sweep picks, with far fewer route tests:
///
///     best = INT_MAX; pick = -1;
///     for (k = 0; k < scores.size(); ++k) {
///         if (scores[k] >= best) continue;
///         if (!safe(k)) continue;
///         best = scores[k]; pick = k;
///     }
///
/// That loop keeps the first safe candidate of the lowest score: the lowest
/// (score, position) among the candidates safe() accepts. It tests every
/// candidate that improves on the running best, which, scanned in map order
/// from a far corner, is thousands of failing long corridors before the
/// nearby winner. Here candidates are tested in ascending (score, position)
/// order, in score bands that double in width, until the first safe one, so
/// only candidates at least as good as the winner are tested. safe() must be a
/// pure function of k. Scores are non-negative. \a rejected counts the tests
/// that failed. Returns the position, or -1 when no candidate is safe.
template<class Safe>
int lowestSafeCandidate(const std::vector<int>& scores, Safe safe, int& rejected) {
    rejected = 0;
    if (scores.empty()) return -1;
    const auto [minIt, maxIt] = std::minmax_element(scores.begin(), scores.end());
    const long long highest = *maxIt;
    long long low = static_cast<long long>(*minIt) - 1, width = 16;
    std::vector<std::pair<int,int>> band;
    for (;;) {
        const long long high = std::min(highest, low + width);
        band.clear();
        for (size_t k = 0; k < scores.size(); ++k)
            if (scores[k] > low && scores[k] <= high) band.emplace_back(scores[k], static_cast<int>(k));
        std::sort(band.begin(), band.end());
        for (const auto& [score, k] : band) {
            (void)score;
            if (safe(k)) return k;
            ++rejected;
        }
        if (high >= highest) return -1;
        low = high;
        width *= 2;
    }
}

}
#endif
