#ifndef FORCE_CONCENTRATION_POLICY_H
#define FORCE_CONCENTRATION_POLICY_H

/*
    How a QuantBot army concentrates force on attack and defence (docs/formations.md,
    "Concentrating force"): focus fire, converging on a fight, pooling defenders by strength,
    recalling the raiding army to a real base attack, and staging a wave near the enemy.

    Everything here is pure integer arithmetic on values the caller observes from the
    simulation, so two peers deciding on the same cycle reach the same answer. No container
    iteration order, no clock, no random source.
*/

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <vector>

namespace ForceConcentrationPolicy {

/// Vulture levels are discrete: the weaker rival must be strictly below this share
/// of the deployable strike force. No history, floating point or simulation RNG.
inline bool vultureStrike(int level, int64_t strikeForce, int64_t rivalArmy) {
    const int percent = level == 1 ? 60 : level == 2 ? 90 : 0;
    return percent > 0 && strikeForce > 0 && rivalArmy * 100 < strikeForce * percent;
}

// ---- Focus fire --------------------------------------------------------------------------------

/// What a target is, best first: an enemy fighter shoots back, a turret shoots back but cannot
/// move, a worker or transport does not shoot, a plain building neither, a wall last.
enum TargetClass : int { Wall = -1, Building = 0, Unarmed = 1, ArmedBuilding = 2, ArmedUnit = 3 };

struct TargetKey {
    int cls = Wall;
    int64_t health = 0;     ///< hit points left
    uint32_t id = 0;
};

/// Is \a a the better target? The highest class, then the fewest hit points left (the one
/// that dies first, which removes a gun soonest - Lanchester), then the lowest object id.
inline bool betterTarget(const TargetKey& a, const TargetKey& b) {
    if (a.cls != b.cls) return a.cls > b.cls;
    if (a.health != b.health) return a.health < b.health;
    return a.id < b.id;
}

/// A unit only gives up a target it can shoot for one with this share of its hit points or
/// fewer (or of a better class), so units do not swing their turrets back and forth.
constexpr int kSwitchHealthBps = 7500;

/// Should a unit firing at \a current switch to \a best (both in its weapon range unless
/// \a currentInRange is false)?
inline bool shouldSwitch(bool currentInRange, const TargetKey& current, const TargetKey& best) {
    if (best.id == current.id) return false;
    if (!currentInRange) return true;
    if (best.cls != current.cls) return best.cls > current.cls;
    return best.health * 10000 <= current.health * kSwitchHealthBps;
}

/// Experimental rankings share the native deterministic HP/id comparator.
/// Focus removes native class bias; priority overlays only the named classes.
inline int tunedTargetClass(int nativeClass, int focusLevel, int priorityLevel,
                            bool artillery, bool harvester) {
    if (nativeClass == Wall) return Wall;
    if (priorityLevel >= 2 && harvester) return 6;
    if (priorityLevel >= 1 && artillery) return 5;
    return focusLevel > 0 ? 0 : nativeClass;
}

inline bool tunedShouldSwitch(bool inRange, const TargetKey& current, const TargetKey& best, int level) {
    return level >= 2 ? (best.id != current.id && (!inRange || betterTarget(best, current)))
                      : shouldSwitch(inRange, current, best);
}

/// Attack-value focus fire without overkill (Churchill, Saffidine & Buro 2012, "NOK-AV"): the
/// target in reach that removes the most enemy damage per hit point dealt.
struct ValueKey {
    int cls = Wall;
    int64_t dpf = 0;        ///< the target's damage per frame x1000 (0 for the unarmed)
    int64_t health = 0;     ///< hit points left (at least 1)
    uint32_t id = 0;
};

/// Is \a a the better target? The highest class, then the highest damage per hit point
/// (compared exactly by cross-multiplication), then the fewest hit points, then the lowest id.
inline bool betterValue(const ValueKey& a, const ValueKey& b) {
    if (a.cls != b.cls) return a.cls > b.cls;
    const int64_t left = a.dpf * std::max<int64_t>(1, b.health), right = b.dpf * std::max<int64_t>(1, a.health);
    if (left != right) return left > right;
    if (a.health != b.health) return a.health < b.health;
    return a.id < b.id;
}

/// Has a target already been assigned lethal damage (\a assigned, one volley of every unit
/// shooting at it) so that another shooter would be overkill?
inline bool overkilled(int64_t assigned, int64_t health) { return assigned >= std::max<int64_t>(1, health); }

/// Should a unit firing at \a current switch to \a best? Only if it cannot shoot the current
/// one, the others already kill it, or the best is a better class or at least a third better.
inline bool shouldSwitchValue(bool currentInRange, bool currentOverkilled, const ValueKey& current, const ValueKey& best) {
    if (best.id == current.id) return false;
    if (!currentInRange || currentOverkilled) return true;
    if (best.cls != current.cls) return best.cls > current.cls;
    // best.dpf / best.health >= 4/3 * current.dpf / current.health
    return best.dpf * std::max<int64_t>(1, current.health) * 3 >= current.dpf * std::max<int64_t>(1, best.health) * 4
        && best.dpf > 0;
}

// ---- Converging on a fight ---------------------------------------------------------------------

/// A wave member that is not fighting joins a fight of its own army this close (tiles) ...
constexpr int kConvergeTiles = 24;
/// ... unless the target it is already walking to is no further than the fight plus this.
constexpr int kConvergeSlackTiles = 4;
/// A member already hunting towards a point this close to the fight keeps its walk.
constexpr int kConvergeSameGoalTiles = 4;

/// Does a member \a fightDistance tiles from a fight leave its own walk (\a targetDistance
/// tiles to its current target, negative for none) for it?
inline bool converge(int fightDistance, int targetDistance) {
    if (fightDistance < 0 || fightDistance > kConvergeTiles) return false;
    return targetDistance < 0 || targetDistance > fightDistance + kConvergeSlackTiles;
}

// ---- Pooling defenders -------------------------------------------------------------------------

/// The enemy counted against an attacked building: visible enemy fighters this close to it
/// (the scramble's own count uses 8), so attackers still walking in are counted too.
constexpr int kPoolThreatTiles = 12;
/// The defence sends this share of that threat (the scramble's own answer is 125%):
/// overwhelming the attackers locally is what keeps the defenders' losses down (Lanchester).
constexpr int kPoolResponseBps = 20000;

inline int64_t poolRequired(int64_t threat) { return std::max<int64_t>(0, threat) * kPoolResponseBps / 10000; }

struct Responder {
    uint32_t id = 0;
    int64_t value = 0;
    int distance = 0;       ///< tiles to the attacked building
};

/// The defenders to send: nearest first (ties by id) within \a band tiles until, with the
/// \a committed value already there, they reach \a required. With \a recall, when the
/// troops within the band cannot reach it, the nearest troops beyond the band (the raiding
/// army) are added until they do - a real attack on the base brings the army home, a raid
/// the local troops can answer does not.
inline std::vector<uint32_t> pool(int64_t required, int64_t committed, std::vector<Responder> candidates,
                                  int band, bool recall) {
    std::stable_sort(candidates.begin(), candidates.end(), [](const Responder& a, const Responder& b) {
        return a.distance != b.distance ? a.distance < b.distance : a.id < b.id;
    });
    std::vector<uint32_t> selected;
    int64_t value = std::max<int64_t>(0, committed);
    for (const auto& candidate : candidates) {
        if (value >= required) break;
        if (candidate.value <= 0) continue;
        if (candidate.distance > band && !recall) break;
        selected.push_back(candidate.id);
        value += candidate.value;
    }
    return selected;
}

// ---- Mustering defenders -----------------------------------------------------------------------

/// Defenders further than this from the attacked building muster first ...
constexpr int kMusterFromTiles = 14;
/// ... at a point this far from the building on their side of it, outside enemy reach ...
constexpr int kMusterStandoffTiles = 8;
/// ... and engage together when this share stands there, or after this long at most.
constexpr int kMusterQuorumBps = 7500;
constexpr int kMusterMaxMs = 15000;

// ---- Staging an attack near the enemy ----------------------------------------------------------

/// A staged wave waits this far from its objective (outside turret reach) for the rest ...
constexpr int kStageStandoffTiles = 12;
/// ... at most this long for the slowest member ...
constexpr int kStageMaxMs = 120000;
/// ... and, with the local-superiority rule, attacks only when its strength is this share of
/// the enemy's around the objective, holding at most kStageHoldMs longer for reinforcements.
constexpr int kStageSuperiorityBps = 15000;
constexpr int kStageHoldMs = 60000;
/// The enemy counted around the objective: visible fighters and turrets this close to it.
constexpr int kStageEnemyTiles = 12;

/// Is the party strong enough to attack (\a own and \a enemy in CombatPowerPolicy units)?
inline bool superior(int64_t own, int64_t enemy) {
    return enemy <= 0 || own * 10000 >= enemy * kStageSuperiorityBps;
}

// ---- Wave size ---------------------------------------------------------------------------------

/// Readiness value for a wave, scaled by \a percent (100 = unchanged).
inline int64_t scaledReadiness(int64_t required, int percent) {
    return std::max<int64_t>(0, required) * std::max(0, percent) / 100;
}

/// A house is outnumbered (kForceStrengthReadiness) when the observed enemy army is worth this
/// share of its own or more; its waves then wait for full readiness.
constexpr int kOutnumberedReadinessBps = 12500;
inline bool outnumbered(int64_t own, int64_t hostile) {
    return hostile > 0 && hostile * 10000 >= std::max<int64_t>(0, own) * kOutnumberedReadinessBps;
}

/// Opening readiness (kForceOpeningReadiness): the readiness a house's waves use. Before its first
/// ground wave (\a launched false), a house whose starting army (\a initialArmy) could not launch
/// a wave at \a percent of \a required - a Construction Yard start rather than a Fortress with an
/// army - waits for full readiness (100); otherwise, and from the first wave on, \a percent.
inline int openingReadiness(int percent, bool launched, int64_t initialArmy, int64_t required) {
    if (percent >= 100 || launched) return percent;
    return initialArmy < scaledReadiness(required, percent) ? 100 : percent;
}

// ---- Defence while outnumbered (round 5) -------------------------------------------------------

/// The remembered enemy army forgets a fighter not seen for this long.
constexpr int kSightingMemoryMs = 300000;

/// Does a wave worth \a wave launch against an estimated enemy army of \a enemy, needing
/// \a ratioBps of it (kForceStrengthWaves)? Nothing known is no reason to wait.
inline bool strongEnough(int64_t wave, int64_t enemy, int ratioBps) {
    return enemy <= 0 || std::max<int64_t>(0, wave) * 10000 >= enemy * std::max(0, ratioBps);
}

/// The most of an available wave a house keeps home (kForceReserve) ...
constexpr int kReserveMaxBps = 5000;
/// ... the share by which the enemy estimate exceeds our army, capped at kReserveMaxBps.
inline int reserveShareBps(int64_t own, int64_t enemy) {
    if (enemy <= 0 || enemy <= own) return 0;
    return int(std::min<int64_t>(kReserveMaxBps, (enemy - std::max<int64_t>(0, own)) * 10000 / enemy));
}

/// A sized defence (kForceSizedDefence) sends this share of the threat within kPoolThreatTiles
/// from up to this far ...
constexpr int kSizedResponseBps = 15000;
constexpr int kSizedBandTiles = 40;
inline int64_t sizedRequired(int64_t threat) { return std::max<int64_t>(0, threat) * kSizedResponseBps / 10000; }

struct SizedResponder {
    uint32_t id = 0;
    int64_t value = 0;
    int distance = 0;       ///< tiles to the defended object
    bool bundled = false;   ///< standing in the bundle (the reserve kept for this)
};

/// ... the bundle first, then the nearest (ties by id), until with \a committed they reach
/// \a required; nobody beyond \a band unless bundled.
inline std::vector<uint32_t> sizedPool(int64_t required, int64_t committed, std::vector<SizedResponder> candidates,
                                       int band) {
    std::stable_sort(candidates.begin(), candidates.end(), [](const SizedResponder& a, const SizedResponder& b) {
        if (a.bundled != b.bundled) return a.bundled;
        return a.distance != b.distance ? a.distance < b.distance : a.id < b.id;
    });
    std::vector<uint32_t> selected;
    int64_t value = std::max<int64_t>(0, committed);
    for (const auto& candidate : candidates) {
        if (value >= required) break;
        if (candidate.value <= 0 || (candidate.distance > band && !candidate.bundled)) continue;
        selected.push_back(candidate.id);
        value += candidate.value;
    }
    return selected;
}

/// A worker under attack is answered only when \a committed plus everything in reach
/// (\a reachable) at least matches the \a threat: a smaller answer is fed to the enemy piecemeal.
inline bool answerable(int64_t threat, int64_t committed, int64_t reachable) {
    return std::max<int64_t>(0, committed) + std::max<int64_t>(0, reachable) >= std::max<int64_t>(0, threat);
}

// ---- Defending at the base perimeter (round 5) ---------------------------------------------------

/// The base whose perimeter is held: own buildings this close to the base centre ...
constexpr int kPerimeterBaseTiles = 24;
/// ... the army holds this far beyond the outermost one on the enemy side (V) ...
constexpr int kPerimeterStandoffTiles = 3;
/// ... or, where that point still lies among its own buildings or roads (a city spreading beyond
/// kPerimeterBaseTiles), the first standable point at most kPerimeterMaxExtraTiles further out
/// with none within kPerimeterClearTiles (the standoff: a compact base's point is already clear) ...
constexpr int kPerimeterMaxExtraTiles = 24;
constexpr int kPerimeterClearTiles = kPerimeterStandoffTiles;
/// ... and threat turrets (U) stand in the band from kPerimeterInnerTiles inside that outermost
/// building to kPerimeterOuterTiles beyond it, at most kPerimeterHalfWidth tiles to either side of
/// the front line through the base centre.
constexpr int kPerimeterInnerTiles = 4;
constexpr int kPerimeterOuterTiles = 2;
constexpr int kPerimeterHalfWidth = 12;
/// One threat turret per this many credits by which the enemy estimate exceeds our army, at
/// most kPerimeterTurretsMax on the perimeter; credits for units are kept above the price.
constexpr int kPerimeterCreditsPerTurret = 1000;
constexpr int kPerimeterTurretsMax = 8;
constexpr int kPerimeterUnitReserve = 500;

/// Perimeter turrets wanted while the estimate (\a enemy) outnumbers \a own.
inline int perimeterTurretGoal(int64_t own, int64_t enemy) {
    if (!outnumbered(own, enemy)) return 0;
    return int(std::min<int64_t>(kPerimeterTurretsMax, (enemy - std::max<int64_t>(0, own)) / kPerimeterCreditsPerTurret));
}

// ---- Turret clusters and the held mass (TurretClusters / MassHold, default off) -------------
//
// Stefan, 2026-11-21 (save nobuildup): a house that is losing should defend with rocket turret
// clusters and build its army up, not feed one unit at a time into a defence it cannot win.

/// TurretClusters: while outnumbered, every core building (yard, factories, refinery, port,
/// repair yard) is filled up to kClusterPerCore rocket turrets within kClusterReachTiles, at most
/// kClusterTurretsMax in all, funded ahead of units (Stefan, 2026-11-21: "for defence the AI
/// should just build more rocket turret clusters and then build up").
/// v1 (one per 1,000 credits of the enemy lead, 4 per core within 4 tiles, max 16) and v2 (one
/// per 1,000 credits of the enemy estimate, 8 per core within 5 tiles, max 40) never placed a
/// turret in 24 games of Stefan's lobby: a Fortress start already rings every core with more
/// turrets than either goal (docs/formations.md, "Turret clusters and the held mass").
constexpr int kClusterTurretsMax = 40;
constexpr int kClusterPerCore = 8;
constexpr int kClusterReachTiles = 5;
inline int clusterTurretGoal(int64_t own, int64_t enemy) {
    return outnumbered(own, enemy) ? kClusterTurretsMax : 0;
}
/// PalaceTurrets (default off; Stefan, 2026-11-22: "the ai isn't defending palaces with rocket
/// turrets", save notdefendpalace; then "you want to protect from ornithopts, so one or more is
/// fine"): every own Palace keeps kPalaceGuardTurrets Rocket Turrets within kClusterReachTiles -
/// anti-air, so Gun Turrets neither count nor stand in - bought whenever cash covers the price plus
/// the city working reserve and any Palace or reactor savings, never saved for (the TurretClusters
/// lesson: turrets funded ahead of units lose games; a guard bought from Palace savings cost 0.4
/// Palaces a game in the 2026-11-22 screen). Spare cash only (2,000 above the price) bought 2
/// turrets in 36 minutes of notdefendpalace: the houses hold ~400 credits, a Rocket Turret costs 250.
constexpr int kPalaceGuardTurrets = 1;
// ---- Directed waves (CounterPunch / LeaderRaid / GangUpLeader, default off) ---------------------
//
// Stefan, 2026-11-21: the held mass should hit back with momentum. A weak house cannot beat the
// leader's army head-on, so these pick the moment (a broken attack, the leader's army away) or the
// target (a runaway leader) instead.

/// CounterPunch: a ground defence at home within kCounterWindowMs, nothing hostile within
/// kCounterClearTiles of our buildings, then the house that has the most visible ground value
/// within kCounterAttackerTiles of our base centre is the target.
constexpr int kCounterWindowMs = 90000;
constexpr int kCounterClearTiles = 14;
constexpr int kCounterAttackerTiles = 48;
/// At most one directed launch per this long after the last wave left, and none while it hunts.
constexpr int kDirectedRepeatMs = 180000;
/// LeaderRaid: at least kRaidAwayBps of the leader's visible ground value stands beyond
/// kRaidAwayTiles of its base centre, and our ground army is kRaidStrengthBps of its guard (ground
/// units and turrets within kRaidHomeTiles of that centre).
constexpr int kRaidAwayTiles = 32;
constexpr int kRaidAwayBps = 6000;
constexpr int kRaidHomeTiles = 24;
constexpr int kRaidStrengthBps = 15000;
/// GangUpLeader: a runaway leader has at least every other enemy's visible ground value combined
/// and kGangUpOwnBps of ours.
constexpr int kGangUpOwnBps = 15000;

// ---- City economy (NuclearConsolidation / PalaceDistricts, default off) -------------------------
//
// Stefan, 2026-11-21: "palaces are an effective way to boost value. you can delete buildings to make
// room to add them into residential / commercial areas. furthermore you can delete windtraps and have
// nuclear to free up space." A Nuclear Plant (3x3, 2,000 power) replaces 20 Wind Traps (2x2 each);
// a Palace pays R+C tax and adds +40 land value within 8 tiles (tax scales with land value).

/// NuclearConsolidation: from this many Wind Traps a Nuclear Plant is funded ahead of units while
/// the Wind Traps cannot yet be retired, and Wind Traps are demolished (nearest the city first)
/// while produced power minus their output still covers demand plus the city power reserve.
constexpr int kConsolidateWindTraps = 10;   // 3 (tried 2026-11-21): -1.03 in Brutal v Hard duels, an early 2,000-credit reactor before any army
/// ... and always keeps this many: a Wind Trap is the prerequisite of the Nuclear Plant (and of the
/// refinery, radar and factories), so retiring the last one makes the next reactor unbuildable.
constexpr int kKeepWindTraps = 2;
/// ... and only when the base is low on building room (Stefan, 2026-11-27: "windtraps being destroyed
/// should only be when the ai is low on free building space. if it has space it should keep the
/// windtraps, not blow them up"). Low on room is what the rock survey already measures: the base is
/// built out (fewer than QuantBotColonisationPolicy::kCrampedFootprints free 2x2 footprints, or no
/// site for a production building), or fewer than this many free rock tiles in its build range.
constexpr int kWindTrapRetireFreeRock = 48;
inline bool windTrapRetirementRoomLow(bool builtOut, int freeRock) {
    return builtOut || freeRock < kWindTrapRetireFreeRock;
}
/// PalaceDistricts: every R+C district gets a Palace (R+C tax and +40 land value within
/// kPalaceReachTiles) where one can be built; a house that cannot build one yet gets one Stadium
/// (the same +40, tech 4; only one: "palaces are more efficient otherwise") -
/// wherever at least kPalaceDistrictMinLots R+C lots that no Palace or Stadium reaches yet stand
/// within kPalaceReachTiles of its centre; no other cap (Stefan, 2026-11-21: "we want the ai to
/// increase its land value to get more tax. why would we limit"). Own lots of at most
/// kPalaceClearDensity in its footprint are demolished (at most 4), nothing else.
/// v1 (Palaces only, one per 30 R+C lots, at most 4, 12 lots per site) is recorded in
/// docs/formations.md, "Economy: nuclear consolidation and palace districts".
constexpr int kPalaceDistrictMinLots = 8;
/// v5: core projects - a reactor from kConsolidateWindTraps Wind Traps and one Palace per
/// kPalaceLotsPerPalace R+C lots (at most kPalaceOutnumberedMax, kPalaceOutnumberedMinLots lots per
/// site, the v1 limits) - are funded ahead of units. Everything beyond them (more Palaces down to
/// kPalaceDistrictMinLots lots, Stadiums, a reactor from kKeepWindTraps + 1 Wind Traps) is bought only
/// from cash kSpareCashReserve above its price, never saved for (v2-v4 spent ahead of units and cost a
/// weaker house its opening).
constexpr int kSpareCashReserve = 2000;
/// LandmarkAnchoring (default off; a human builder's 1v1, 2026-11-21: a Stadium went down at minute 6
/// before any lot near it, 37 R/C lots then filled its reach, no industry within 8 tiles of any
/// landmark, 72% of all lots in reach): a new R/C lot in reach of an own Palace or Stadium scores
/// kLandmarkLotBonus more, an industrial lot that much less; a landmark site counts free buildable
/// tiles in its reach as room, one lot per kLandmarkRoomTilesPerLot tiles (a lot plus its road), and
/// the first landmark is planned once the house has kLandmarkFirstLots R+C lots.
constexpr int kLandmarkLotBonus = 60;
constexpr int kLandmarkRoomTilesPerLot = 6;
constexpr int kLandmarkFirstLots = 4;
constexpr int kPalaceLotsPerPalace = 30;
constexpr int kPalaceOutnumberedMax = 4;
constexpr int kPalaceOutnumberedMinLots = 12;
inline int outnumberedPalaceCap(int residentialAndCommercialLots) {
    return std::clamp(residentialAndCommercialLots / kPalaceLotsPerPalace, 1, kPalaceOutnumberedMax);
}
constexpr int kPalaceReachTiles = 8;
constexpr int kPalaceClearDensity = 1;
/// A landmark site scores 10 per R+C lot it reaches (a lot gaining the landmark's +40 land value)
/// and pays kPalaceClearLotCost per own lot it demolishes. PalaceDenseClearing (on since 2026-11-22; Stefan,
/// 2026-11-22, a mature city in his nobuildup save had no lot at density 1 or below, so no Palace
/// site): denser lots may go too, each costing its whole tax in the same unit - density times land
/// value over the landmark's +40 - and a site that clears one must still net kPalaceDistrictMinLots.
constexpr int kPalaceClearLotCost = 30;
constexpr int kLandmarkLandValueBonus = 40;
inline int landmarkClearCost(int density, int landValue) {
    if (density <= kPalaceClearDensity) return kPalaceClearLotCost;
    return kPalaceClearLotCost + 10 * density * std::max(0, landValue) / kLandmarkLandValueBonus;
}

/// MassHold: our live turrets within this many tiles of an attacked building fight for it.
constexpr int kMassTurretSupportTiles = 10;

/// Is an offset (\a along, \a across: tiles along and across the front from the base centre) on
/// the perimeter band of a base \a depth tiles deep?
inline bool onPerimeterBand(int along, int across, int depth) {
    return along >= depth - kPerimeterInnerTiles && along <= depth + kPerimeterOuterTiles
        && std::abs(across) <= kPerimeterHalfWidth;
}

// ---- Late game: finishing the game (docs/formations.md, "Free-for-all: finishing the game") ------

/// H weighs each known enemy turret as this many credits of army ...
constexpr int kKnownTurretValue = 250;
/// ... and its objective counts production and economy (yard, factories, refinery) this much nearer.
constexpr int kFinishPriorityTiles = 20;

/// What H knows of an enemy team: its remembered army, known turrets and known structures.
struct TeamStrength {
    int team = -1;
    int64_t army = 0;
    int turrets = 0;
    int structures = 0;
    int distance = 0;      ///< nearest known structure from home; used only by the nearby FFA candidate
};

/// Is \a a the weaker team to finish (army + kKnownTurretValue per turret; ties: fewer known
/// structures, then the lower team id)?
inline bool weakerTeam(const TeamStrength& a, const TeamStrength& b) {
    const int64_t sa = a.army + int64_t(kKnownTurretValue) * a.turrets;
    const int64_t sb = b.army + int64_t(kKnownTurretValue) * b.turrets;
    if (sa != sb) return sa < sb;
    if (a.structures != b.structures) return a.structures < b.structures;
    return a.team < b.team;
}

/// A local opportunity prices a tile of travel as one light vehicle (200 credits), avoiding
/// a cross-map march to a slightly weaker rival. Existing weakness/id ordering breaks ties.
inline bool nearerOpportunity(const TeamStrength& a, const TeamStrength& b) {
    const int64_t sa = a.army + int64_t(kKnownTurretValue) * a.turrets + int64_t(200) * a.distance;
    const int64_t sb = b.army + int64_t(kKnownTurretValue) * b.turrets + int64_t(200) * b.distance;
    return sa != sb ? sa < sb : weakerTeam(a, b);
}

/// K: an objective with at least kFortifiedTurrets known turrets within kFortifiedRadiusTiles is
/// fortified; a wave against it needs kFortifiedLimitPercent of the military limit (or the normal
/// readiness if more), unless the last wave left kFortifiedMaxHoldMs ago.
constexpr int kFortifiedRadiusTiles = 12;
constexpr int kFortifiedTurrets = 8;
constexpr int kFortifiedLimitPercent = 60;
constexpr int kFortifiedMaxHoldMs = 240000;

/// The value a ready wave needs against an objective with \a turrets known turrets nearby.
inline int64_t fortifiedReady(int64_t required, int64_t militaryLimit, int turrets) {
    if (turrets < kFortifiedTurrets) return required;
    return std::max(required, militaryLimit * kFortifiedLimitPercent / 100);
}

/// S: a sonic tank's wave runs on past its target for its whole travel (45 frames at 12 pixels,
/// about 8.4 tiles) and hurts everything within its 3/4-tile radius of the line, friends included
/// (only sonic tanks are immune) - so far, in tiles from the shooter.
constexpr int kSonicReachTiles = 9;

/// Does a sonic wave fired at offset (\a tx, \a ty) from the shooter pass over offset (\a ox, \a oy):
/// ahead of the shooter along the line to the target, at most kSonicReachTiles along it and at
/// most one tile beside it? Integer: both bounds compare squares scaled by the target distance.
inline bool inSonicPath(int tx, int ty, int ox, int oy) {
    const int64_t length2 = int64_t(tx) * tx + int64_t(ty) * ty;
    if (length2 == 0) return false;
    const int64_t along = int64_t(ox) * tx + int64_t(oy) * ty;       // progress x |target|
    if (along <= 0 || along * along > int64_t(kSonicReachTiles) * kSonicReachTiles * length2) return false;
    const int64_t beside = int64_t(ox) * ty - int64_t(oy) * tx;      // lateral offset x |target|
    return beside * beside <= length2;
}

/// M (SpendAtCap): banked credits above QuantBotBuildPolicy::kSurplusMilitaryReserve raise the
/// production budget above the military limit (QuantBotBuildPolicy::surplusMilitaryBudget), by at
/// most kSurplusMaxPercent of the limit. Above the limit only the heavy factory's siege tanks,
/// launchers and specials are bought (no tanks, light vehicles, infantry or aircraft), so the
/// surplus buys what kills a fortified city.
constexpr int kSurplusMaxPercent = 100;

/// Z (MassAssault): against a fortified objective (K's kFortifiedTurrets within
/// kFortifiedRadiusTiles) of the weakest known house, a ready wave waits for kAssaultLimitPercent
/// of the military limit, at most kAssaultMaxHoldMs after the last wave left; then every member
/// hunts towards that one objective.
constexpr int kAssaultLimitPercent = 70;
constexpr int kAssaultMaxHoldMs = 240000;
inline int64_t assaultReady(int64_t required, int64_t militaryLimit, int turrets) {
    if (turrets < kFortifiedTurrets) return required;
    return std::max(required, militaryLimit * kAssaultLimitPercent / 100);
}

/// O (SiegeStandoff): wave launchers (reach 9) look for known enemy turrets (rocket reach 8) up to
/// kSiegeReachTiles beyond their own reach; a wave member closer than a turret's reach plus
/// kSiegeHoldMarginTiles, with at least kSiegeMinLaunchers sieging launchers within
/// kSiegeEscortTiles, guards a point that far from the turret, for at most kSiegeMaxHoldMs.
constexpr int kSiegeReachTiles = 4;
constexpr int kSiegeHoldMarginTiles = 2;
constexpr int kSiegeEscortTiles = 12;
constexpr int kSiegeMinLaunchers = 4;
constexpr int kSiegeMaxHoldMs = 90000;

// ---- Bundling the idle reserve -----------------------------------------------------------------

/// The reserve gathers this share of the way from its home assembly point to the observed enemy
/// base (the pre-1.0.602 rally was 75% own base + 25% enemy base) ...
constexpr int kBundleForwardPercent = 25;
/// ... out of the house's own base: where that point lies among its own buildings or roads (a
/// city base), it moves on towards the enemy, at most to kBundleMaxForwardPercent of the way, to
/// the first standable point with none within the bundle's clearance - the reserve's radius
/// (bundleRadius), kept between kBundleClearMinTiles and kBundleClearMaxTiles ...
constexpr int kBundleMaxForwardPercent = 50;
constexpr int kBundleClearMinTiles = 4;
constexpr int kBundleClearMaxTiles = 8;
inline int bundleClearance(int radius) { return std::clamp(radius, kBundleClearMinTiles, kBundleClearMaxTiles); }
/// ... with at most this many move orders per unit pass ...
constexpr int kBundleOrdersPerPass = 12;
/// ... and, with the launch gate, a ready wave waits until this share of its value stands in
/// the bundle, at most kBundleGateMaxMs, re-checking every kBundleRecheckMs.
constexpr int kBundleGateBps = 7000;
constexpr int kBundleGateMaxMs = 60000;
constexpr int kBundleRecheckMs = 5000;

/// The smallest radius (at least 3 tiles) that holds \a members at two per squared tile.
inline int bundleRadius(int members) {
    int radius = 3;
    while (radius * radius * 2 < members && radius < 64) ++radius;
    return radius;
}

/// A point \a percent of the way from \a from towards \a to (integer, truncating towards from).
inline int along(int from, int to, int percent) { return from + (to - from) * percent / 100; }

/// Is enough of the wave in the bundle (\a bundled of \a total value) to launch?
inline bool bundled(int64_t bundledValue, int64_t total) {
    return total <= 0 || bundledValue * 10000 >= total * kBundleGateBps;
}

/// Which of two reserve units gets one of the pass's bundle orders first: the one farther from
/// the bundle (it has the longest walk), then the lower object id. A strict order on (distance,
/// id), so the chosen units never depend on the order of the unit list.
inline bool bundleOrderFirst(int distanceA, uint32_t idA, int distanceB, uint32_t idB) {
    return distanceA != distanceB ? distanceA > distanceB : idA < idB;
}

// ---- Strike staging ------------------------------------------------------------------------------

/// StrikeStaging (docs/formations.md "Strike staging"; Stefan, 2026-11-29: "the ai needs to monitor
/// the success of its assaults. if it is unsuccessful at a certain assault size it needs to use a
/// larger assault force next time, up until it gets to a large percentage of total mlimit. it needs
/// to pool existing units as well as newly built units into this attack squad."): the house's free
/// ground army pools at a staging point at home and leaves as one strike once what can leave is worth
/// the strike size, wherever it stands. The size starts at the house's wave readiness (the value an
/// ordinary wave leaves with); after every failed strike the next one is StrikeStagingGrowth times
/// the failed one's size, at most StrikeStagingMaxPercent of the military value limit (the cap), and
/// the kStrikeDecayStreak-th success in a row takes kStrikeDecayPercent of the size, never below the
/// readiness. A house whose whole army is within kStrikeCapSlackPercent of the limit (crowded: it
/// cannot grow its pool) leaves at once with what can leave, and while a strike is out what can
/// leave joins it; after the configured longest gather (QuantBotConfig StrikeStagingHoldMinutes) the
/// pool leaves with whatever it has. Stefan's save notattacking (2026-11-30: "big buildups of units
/// and not doing anything with them"): every scored strike had failed and set the next size to the
/// cap, and only units standing at the point counted - 7,850 of 172,700 reached it through the
/// city - so armies of two to four times the limit waited at home for the 15-minute hold.
constexpr int kStrikeCapSlackPercent = 5;
constexpr int kStrikeDecayPercent = 90;
constexpr int kStrikeDecayStreak = 2;

/// Why a staged strike leaves (kStrikeHold: it does not leave yet). kStrikeJoin: a crowded house's
/// pool joins the strike that is out.
enum StrikeRelease : int { kStrikeHold = 1, kStrikeThreshold, kStrikeCap, kStrikeTimeout, kStrikeJoin };

inline const char* strikeReleaseName(int release) {
    return release == kStrikeThreshold ? "threshold" : release == kStrikeCap ? "cap"
        : release == kStrikeTimeout ? "timeout" : release == kStrikeHold ? "hold"
        : release == kStrikeJoin ? "join" : "none";
}

/// Is the house's whole military value \a army within kStrikeCapSlackPercent of \a militaryLimit?
inline bool strikeCrowded(int64_t army, int64_t militaryLimit) {
    return army * 100 >= std::max<int64_t>(0, militaryLimit) * (100 - kStrikeCapSlackPercent);
}

/// The largest strike: \a maxPercent (0..100) of \a militaryLimit, never below \a start.
inline int64_t strikeCap(int64_t start, int64_t militaryLimit, int maxPercent) {
    return std::max(start, std::max<int64_t>(0, militaryLimit) * std::clamp(maxPercent, 0, 100) / 100);
}

/// The size the next strike gathers: the remembered \a size (0: no strike scored yet) within
/// \a start (the readiness) and \a cap.
inline int64_t strikeSize(int64_t size, int64_t start, int64_t cap) {
    return std::clamp(size, start, std::max(start, cap));
}

/// The size and the success streak once a strike is scored: it gathered for \a size (0: no strike
/// scored yet, so \a start), with \a successes successes in a row before it. A failure makes the next
/// size \a growthPercent / 100 (truncating, at least 100) times the failed strike's size, at most
/// \a cap, and ends the streak: the size grows a step at a time, whatever value left with the strike
/// (a crowded pool or a timeout can leave above its size). A success keeps the size and extends the
/// streak; the kStrikeDecayStreak-th in a row takes kStrikeDecayPercent of the size (truncating,
/// never below \a start) and starts the streak again.
struct StrikeSizing { int64_t size; int successes; };
inline StrikeSizing nextStrikeSize(int64_t size, int successes, bool succeeded, int64_t start, int64_t cap,
                                   int growthPercent) {
    const int64_t current = strikeSize(size, start, cap);
    if (!succeeded)
        return {std::min(std::max(start, cap), current * std::max(100, growthPercent) / 100), 0};
    const int streak = std::max(0, successes) + 1;
    if (streak < kStrikeDecayStreak) return {current, streak};
    return {std::max(start, current * kStrikeDecayPercent / 100), 0};
}

/// Does the staged strike leave now, and why? \a available is the ground value that can leave,
/// wherever it stands: units still walking to the staging point, or held up in the streets on the
/// way, count. \a size is the strike size, \a army the house's whole military value against
/// \a militaryLimit, \a overdue: the pool has gathered for the longest gather.
inline StrikeRelease strikeRelease(int64_t available, int64_t size, int64_t army, int64_t militaryLimit,
                                   bool overdue) {
    if (available >= size) return kStrikeThreshold;
    if (strikeCrowded(army, militaryLimit)) return kStrikeCap;
    return overdue ? kStrikeTimeout : kStrikeHold;
}

/// A strike is scored once the house recalls its army, once what still attacks (its members still
/// in the tracked wave) is worth less than kStrikeSpentPercent of what left - it died or went idle -
/// or kStrikeMaxMs after it left, whichever comes first.
constexpr int kStrikeSpentPercent = 25;
constexpr int kStrikeMaxMs = 360000;
/// A member this close (tiles, Chebyshev) to where the strike's objective stood at the launch has
/// reached it.
constexpr int kStrikeReachTiles = 10;

/// Why a strike is scored now (kStrikeGoing: not yet).
enum StrikeEnd : int { kStrikeGoing = 0, kStrikeRetreated, kStrikeSpent, kStrikeExpired };

inline const char* strikeEndName(int end) {
    return end == kStrikeRetreated ? "retreated" : end == kStrikeSpent ? "spent"
        : end == kStrikeExpired ? "expired" : "going";
}

/// \a attacking: the value of the strike's members still attacking; \a launched: its value when it
/// left; \a elapsed of \a maxElapsed since it left (any unit, the same for both).
inline StrikeEnd strikeEnd(bool retreating, int64_t attacking, int64_t launched, uint32_t elapsed,
                           uint32_t maxElapsed) {
    if (retreating) return kStrikeRetreated;
    if (attacking * 100 < launched * kStrikeSpentPercent) return kStrikeSpent;
    return elapsed >= maxElapsed ? kStrikeExpired : kStrikeGoing;
}

/// A strike succeeded when the enemy structures its members destroyed are worth at least what it
/// lost (\a losses: its launch value less its members alive and still ours when it is scored) and
/// it reached its target: a member came within kStrikeReachTiles of the objective (\a reached), or
/// it destroyed an enemy structure. Anything else is a failure, a strike that lost nothing but
/// reached nothing included.
inline bool strikeSucceeded(int64_t destroyed, int64_t losses, bool reached) {
    return destroyed >= losses && (reached || destroyed > 0);
}

// ---- Splitting a wave: two angles ----------------------------------------------------------------

/// A split wave's groups wait this far from the objective (outside turret reach) ...
constexpr int kSplitStandoffTiles = 14;
/// ... only when the wave stands at least this far from it and has this many members ...
constexpr int kSplitMinTiles = 24;
constexpr int kSplitMinMembers = 8;
/// ... and attack together once this share of each group has arrived, after at most
/// kSplitMaxMs, or as soon as this share of one group is already fighting.
constexpr int kSplitQuorumBps = 7500;
constexpr int kSplitMaxMs = 120000;
constexpr int kSplitFightBps = 2500;
/// The flanking group's share of the wave value (kForceFlank; the halves of kForceSplit: 5000).
constexpr int kFlankShareBps = 3000;
constexpr int kSplitOrdersPerPass = 16;

/// Integer square root (floor).
inline int64_t isqrt(int64_t value) {
    if (value <= 0) return 0;
    int64_t root = 0, bit = int64_t(1) << 62;
    while (bit > value) bit >>= 2;
    while (bit != 0) {
        if (value >= root + bit) { value -= root + bit; root = (root >> 1) + bit; }
        else root >>= 1;
        bit >>= 2;
    }
    return root;
}

struct Point { int x = 0, y = 0; };

/// The release point \a standoff tiles from \a objective in the direction of \a from (where the
/// wave comes from) rotated by \a degrees (0, +-45 or +-90; +d and -d are mirror images across
/// the approach line). \a from == \a objective gives \a objective.
inline Point releasePoint(Point objective, Point from, int standoff, int degrees) {
    const int64_t vx = from.x - objective.x, vy = from.y - objective.y;
    const int64_t length = isqrt(vx * vx + vy * vy);
    if (length == 0) return objective;
    // cos/sin x1000 of the supported angles.
    int64_t c = 1000, s = 0;
    if (degrees == 45) { c = 707; s = 707; }
    else if (degrees == -45) { c = 707; s = -707; }
    else if (degrees == 90) { c = 0; s = 1000; }
    else if (degrees == -90) { c = 0; s = -1000; }
    const int64_t rx = vx * c - vy * s, ry = vx * s + vy * c;    // x1000
    return {objective.x + int(rx * standoff / (length * 1000)), objective.y + int(ry * standoff / (length * 1000))};
}

struct SplitMember {
    uint32_t id = 0;
    int64_t value = 0;
    int64_t lean = 0;       ///< distance to group 0's point minus distance to group 1's
};

/// Which group (0 or 1) each member joins, in input order: the members leaning most towards
/// group 0's point (ties by id) fill group 0 until it holds \a shareBps of the value, the rest
/// go to group 1. Both groups get at least one member when there are two or more.
inline std::vector<int> splitGroups(const std::vector<SplitMember>& members, int shareBps) {
    std::vector<size_t> order(members.size());
    for (size_t i = 0; i < order.size(); ++i) order[i] = i;
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return members[a].lean != members[b].lean ? members[a].lean < members[b].lean : members[a].id < members[b].id;
    });
    int64_t total = 0;
    for (const auto& member : members) total += std::max<int64_t>(0, member.value);
    std::vector<int> group(members.size(), 1);
    int64_t value = 0;
    size_t taken = 0;
    for (const size_t index : order) {
        if (taken > 0 && value * 10000 >= total * shareBps) break;
        if (taken + 1 >= members.size()) break;
        group[index] = 0;
        value += std::max<int64_t>(0, members[index].value);
        ++taken;
    }
    return group;
}

/// Have both groups arrived (\a arrived of \a alive each, kSplitQuorumBps)?
inline bool splitReady(const int arrived[2], const int alive[2]) {
    for (int g = 0; g < 2; ++g)
        if (alive[g] > 0 && int64_t(arrived[g]) * 10000 < int64_t(alive[g]) * kSplitQuorumBps) return false;
    return true;
}

/// Is a group (\a fighting of \a alive) in a real fight, so the other must come now?
inline bool splitFighting(int fighting, int alive) {
    return alive > 0 && fighting > 0 && int64_t(fighting) * 10000 >= int64_t(alive) * kSplitFightBps;
}

} // namespace ForceConcentrationPolicy

#endif // FORCE_CONCENTRATION_POLICY_H
