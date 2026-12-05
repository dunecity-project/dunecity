// QuantBot's Fremen Palace worm (match rule Fremen Palace Worm; include/units/PalaceWormRules.h).
//
// Stefan, 2026-11-27: "it has full control over the worm and can eat enemy units with it via hunt,
// or can explode to create spice where the ai wants near its base".
//
// Each AI pass, for the house's own worm that is neither eating nor already on its way to burst:
//  1. Prey (PalaceWorm >= 1): the enemy ground units it can eat (on sand in its sand region, see
//     Sandworm::canAttack). Each one is valued at its price plus the prices of the other prey
//     within kPreyCluster tiles, divided by (1 + distance / 16). The best is hunted when it is
//     worth kMinPreyValue credits and the worm can get there before it has to leave; the worm is
//     set to Hunt, so after each meal it takes the next unit of its own accord.
//  2. Spice (PalaceWorm <= 1): with no prey worth having, with one meal left before it would
//     leave sated, or when the way to the bloom site would use up the rest of its life, it is
//     ordered to burst at the bloom site: the sand tile near one of our refineries (or the base
//     centre) whose spice field would cover the most plain sand, away from enemy units.
// With FogHonestSightings, enemies and prey come from the team's sightings ledger and terrain only
// from current sight; a remembered meal is walked to, never hunted through a hidden pointer.
// Stateless: every decision is read from the world, so a loaded game decides as the original.

#include "QuantBotInternal.h"

#include <players/QuantBot.h>

#include <Game.h>
#include <House.h>
#include <Map.h>
#include <mmath.h>
#include <structures/StructureBase.h>
#include <units/SandWorm.h>
#include <units/PalaceWormRules.h>

#include <algorithm>
#include <limits>

namespace {

constexpr int kPreyCluster = 3;          ///< Tiles around a prey unit whose other prey adds to its value
constexpr int kMinPreyValue = 250;       ///< Credits: below this the worm is worth more as spice
constexpr int kBloomSearch = 14;         ///< Tiles around a refinery searched for a bloom site
constexpr int kBloomSearchFar = 30;      ///< ... and, with no site that near, this far (every third tile)
constexpr int kBloomEnemyClearance = 8;  ///< No bloom site this near an enemy ground unit
constexpr int kBloomMarginMs = 20000;    ///< Life kept in hand for the trip to the bloom site
constexpr int kLateBloomMs = 90000;      ///< From here on a hunting worm checks its way back to spice
constexpr int kPathFactor = 2;           ///< Sand paths wind: the trip home takes up to twice the straight line

/// Game cycles the worm needs to cover DISTANCE tiles on sand (Sandworm::getTerrainDifficulty).
Sint32 travelCycles(const Sandworm& worm, int distance) {
    const FixPoint speed = worm.getMaxSpeed();
    if(speed <= 0) return std::numeric_limits<Sint32>::max();
    return (FixPoint(distance * TILESIZE) * 5 / (speed * 4)).lround();
}

/// Plain sand tiles a bloom at SPOT would turn into spice (Map::createSpiceField).
int bloomGain(const Coord& spot, int team = -1) {
    int gain = 0;
    for(int dy = -PalaceWorm::kBloomRadius; dy <= PalaceWorm::kBloomRadius; ++dy) {
        for(int dx = -PalaceWorm::kBloomRadius; dx <= PalaceWorm::kBloomRadius; ++dx) {
            const Coord tile(spot.x + dx, spot.y + dy);
            if(!currentGameMap->tileExists(tile) || distanceFrom(spot, tile) > PalaceWorm::kBloomRadius) continue;
            const auto* ground = currentGameMap->getTile(tile);
            if(team >= 0 && (!ground->isExploredByTeam(team) || ground->isFoggedByTeam(team))) continue;
            if(ground->isSand()) ++gain;
        }
    }
    return gain;
}

} // namespace

Coord QuantBot::palaceWormBloomSite(const Sandworm* worm) const {
    if(!currentGameMap->tileExists(worm->getLocation())) return Coord::Invalid();
    const Uint32 region = currentGameMap->getTile(worm->getLocation())->getSandRegion();
    const int team = getHouse()->getTeamID();
    const bool honest = honestEnemyKnowledgeActive();

    std::vector<Coord> anchors;
    for(const auto* structure : getStructureList())
        if(structure->getOwner() == getHouse() && structure->getItemID() == Structure_Refinery && structure->getHealth() > 0)
            anchors.push_back(structure->getCenterPoint() / TILESIZE);
    if(anchors.empty()) {
        const Coord centre = findBaseCentre(getHouse()->getHouseID());
        if(centre.isValid()) anchors.push_back(centre);
    }

    std::vector<Coord> enemies;
    if(honest) {
        for(const auto& [id, c] : knownEnemyKnowledge().contacts)
            if(c.groundFighter && QuantBotKnowledge::recent(c, getGameCycleCount())
               && QuantBotKnowledge::hostile(c, *currentGame, team)) enemies.push_back(c.location);
    } else {
        for(const auto* unit : getUnitList())
            if(unit->getOwner() && unit->getOwner()->getTeamID() != team && !unit->getOwner()->isNatives()
               && unit->isActive() && unit->isAGroundUnit() && unit->canAttack())
                enemies.push_back(unit->getLocation());
    }

    Coord best = Coord::Invalid();
    int bestScore = 0;
    // Near the refineries first (every second tile); only with nothing there, further out (every
    // third), which keeps the search to a few hundred sites a refinery.
    for(const auto& [reach, step] : {std::pair<int, int>{kBloomSearch, 2}, std::pair<int, int>{kBloomSearchFar, 3}}) {
    if(best.isValid()) break;
    for(const Coord& anchor : anchors) {
        for(int dy = -reach; dy <= reach; dy += step) {
            for(int dx = -reach; dx <= reach; dx += step) {
                const Coord spot(anchor.x + dx, anchor.y + dy);
                if(honest) {
                    // Terrain is known; underground occupancy is not a planning oracle.
                    if(!currentGameMap->tileExists(spot)) continue;
                    const auto* tile = currentGameMap->getTile(spot);
                    if(!tile->isExploredByTeam(team) || tile->isFoggedByTeam(team) || tile->isRock()
                       || tile->getSandRegion() != region) continue;
                } else if(!worm->canPass(spot.x, spot.y)
                          || currentGameMap->getTile(spot)->getSandRegion() != region) continue;
                if(std::any_of(enemies.begin(), enemies.end(), [&](const Coord& enemy) {
                       return blockDistance(spot, enemy).lround() <= kBloomEnemyClearance; })) continue;
                const int gain = bloomGain(spot, honest ? team : -1);
                if(gain == 0) continue;
                // Near the refinery counts: a tile's worth of sand for every two tiles closer.
                const int score = gain * 4 - std::max(std::abs(dx), std::abs(dy)) * 2;
                if(score > bestScore) {
                    bestScore = score;
                    best = spot;
                }
            }
        }
    }
    }
    return best;
}

void QuantBot::managePalaceWorm(const Sandworm* worm) {
    if(!worm->isPalaceWorm() || !worm->isActive() || worm->isEating() || worm->hasBloomOrder()) return;
    const bool honest = honestEnemyKnowledgeActive();
    if(honest && (humanControls(worm) || (!defenceOrdersAllowed(worm)
        && (worm->wasForced() || worm->isMoving() || worm->hasATarget() || !worm->getOrderQueue().empty())))) return;
    const int team = getHouse()->getTeamID();
    const int level = botConfig().force.palaceWorm;
    const Sint32 cyclesLeft = worm->getPalaceWormCyclesLeft();
    const bool lastMeal = worm->getKills() >= PalaceWorm::kMeals - 1;

    // Near the end of its life a hunting worm (level 1) turns back for the bloom site while it can.
    if(level == 1 && cyclesLeft < MILLI2CYCLES(kLateBloomMs)) {
        const Coord site = palaceWormBloomSite(worm);
        if(site.isValid() && kPathFactor * travelCycles(*worm, blockDistance(worm->getLocation(), site).lround())
                                 + MILLI2CYCLES(kBloomMarginMs) >= cyclesLeft) {
            traceDecision("palace_worm_bloom", AITelemetry::Record().set("worm", worm->getObjectID())
                .set("x", site.x).set("y", site.y).set("gain", bloomGain(site, honest ? team : -1)).set("kills", worm->getKills())
                .set("cycles_left", cyclesLeft).set("hurry", 1).set("level", level));
            doSpiceBloom(worm, site.x, site.y);
            return;
        }
    }

    if(honest) {
        // FogHonestSightings: prey is what the team ledger remembers on the worm's sand, valued by its
        // public price; a freshly seen meal gets the native hunt order, a remembered one a walk to
        // where it was last seen (Hunt then takes it natively once seen again).
        const QuantBotKnowledge::Contact* prey = nullptr;
        int64_t preyValue = 0;
        if(level >= 1 && !(lastMeal && level == 1) && currentGameMap->tileExists(worm->getLocation())) {
            const auto& contacts = knownEnemyKnowledge().contacts;
            const Uint32 region = currentGameMap->getTile(worm->getLocation())->getSandRegion();
            const auto edible = [&](const auto& c) {
                return !c.structure && !isFlyingUnit(c.item) && !isSandwormUnit(c.item)
                    && QuantBotKnowledge::recent(c, getGameCycleCount())
                    && QuantBotKnowledge::hostile(c, *currentGame, team) && !currentGame->getHouse(c.owner)->isNatives()
                    && currentGameMap->tileExists(c.location) && !currentGameMap->getTile(c.location)->isRock()
                    && currentGameMap->getTile(c.location)->getSandRegion() == region;
            };
            int64_t bestScore = 0;
            for(const auto& [id, c] : contacts) {
                if(!edible(c)) continue;
                int64_t value = 0;
                for(const auto& [otherID, other] : contacts)
                    if(edible(other) && blockDistance(c.location, other.location).lround() <= kPreyCluster)
                        value += currentGame->objectData.data[other.item][other.owner].price;
                const int distance = blockDistance(worm->getLocation(), c.location).lround();
                if(value < kMinPreyValue || travelCycles(*worm, distance) >= cyclesLeft) continue;
                const int64_t score = value * 16 / (16 + distance);
                if(score > bestScore) { bestScore = score; prey = &c; preyValue = value; }
            }
        }
        if(prey) {
            const auto* live = getObject(prey->id);
            const bool seen = live && currentlyObserves(live, team) && worm->canAttack(live);
            bool ordered = false;
            if(seen) {
                if(worm->getAttackMode() != HUNT) {
                    doSetAttackMode(worm, HUNT);
                    ordered = true;
                }
                const auto* current = worm->getTarget();
                if(current == nullptr || !currentlyObserves(current, team) || !worm->canAttack(current)) {
                    doAttackObject(worm, live, false);
                    ordered = true;
                }
            } else if(worm->getDestination() != prey->location) {
                doMove2Pos(worm, prey->location.x, prey->location.y, false);
                ordered = true;
            }
            if(ordered) {
                // Read by tests/ai/palace-worm-report.py; price is the public item price of the prey.
                SDL_Log("PALACE_WORM: event=hunt house=%d object=%u x=%d y=%d prey=%u item=%d price=%d kills=%d cycles_left=%d known_goal=%d cycle=%u",
                        getHouse()->getHouseID(), worm->getObjectID(), prey->location.x, prey->location.y, prey->id,
                        int(prey->item), currentGame->objectData.data[prey->item][prey->owner].price,
                        worm->getKills(), cyclesLeft, int(!seen), currentGame->getGameCycleCount());
                traceDecision("palace_worm_hunt", AITelemetry::Record().set("worm", worm->getObjectID())
                    .set("prey", prey->id).set("item", prey->item).set("x", prey->location.x)
                    .set("y", prey->location.y).set("kills", worm->getKills()).set("estimated_value", preyValue)
                    .set("known_goal", seen ? 0 : 1));
            }
            return;
        }
        // A worm already chewing through freshly seen prey the score no longer lists keeps at it.
        const auto* target = worm->getTarget();
        if(level >= 1 && !lastMeal && target && currentlyObserves(target, team) && worm->canAttack(target)) return;
    } else {
    // 1. Prey on the worm's sand.
    const UnitBase* prey = nullptr;
    if(level >= 1 && !(lastMeal && level == 1)) {
        std::vector<const UnitBase*> edible;
        for(const auto* unit : getUnitList())
            if(unit->getOwner() && unit->getOwner()->getTeamID() != getHouse()->getTeamID()
               && !unit->getOwner()->isNatives() && unit->isActive() && worm->canAttack(unit))
                edible.push_back(unit);
        int64_t bestScore = 0;
        for(const auto* candidate : edible) {
            int value = 0;
            for(const auto* other : edible)
                if(blockDistance(candidate->getLocation(), other->getLocation()).lround() <= kPreyCluster)
                    value += currentGame->objectData.data[other->getItemID()][other->getProductionHouseID()].price;
            if(value < kMinPreyValue) continue;
            const int distance = blockDistance(worm->getLocation(), candidate->getLocation()).lround();
            if(travelCycles(*worm, distance) >= cyclesLeft) continue;
            const int64_t score = int64_t(value) * 16 / (16 + distance);
            if(score > bestScore || (score == bestScore && prey && candidate->getObjectID() < prey->getObjectID())) {
                bestScore = score;
                prey = candidate;
            }
        }
    }
    if(prey != nullptr) {
        // Each tick that QuantBot gives a hunt order (Hunt mode, or a new target) logs one line. A worm
        // already chewing on something it found in Guard only gets the mode: that is a hunt order too.
        bool ordered = false;
        if(worm->getAttackMode() != HUNT) {
            doSetAttackMode(worm, HUNT);
            ordered = true;
        }
        const auto* current = worm->getTarget();
        if(current == nullptr || !worm->canAttack(current)) {
            doAttackObject(worm, prey, false);
            ordered = true;
        }
        if(ordered) {
            // Read by tests/ai/palace-worm-report.py: hunts per house-game, and whether they led to a meal.
            SDL_Log("PALACE_WORM: event=hunt house=%d object=%u x=%d y=%d prey=%u item=%d price=%d kills=%d cycles_left=%d cycle=%u",
                    getHouse()->getHouseID(), worm->getObjectID(), prey->getLocation().x, prey->getLocation().y,
                    prey->getObjectID(), prey->getItemID(),
                    currentGame->objectData.data[prey->getItemID()][prey->getProductionHouseID()].price,
                    worm->getKills(), cyclesLeft, currentGame->getGameCycleCount());
            traceDecision("palace_worm_hunt", AITelemetry::Record().set("worm", worm->getObjectID())
                .set("prey", prey->getObjectID()).set("item", prey->getItemID())
                .set("x", prey->getX()).set("y", prey->getY()).set("kills", worm->getKills()));
        }
        return;
    }
    // A worm already chewing through prey the score no longer lists keeps at it.
    if(level >= 1 && worm->getTarget() != nullptr && worm->canAttack(worm->getTarget()) && !lastMeal) return;
    }
    if(level == 2) {
        if(worm->getAttackMode() != HUNT) doSetAttackMode(worm, HUNT);
        return;
    }

    // 2. Spice near the base.
    const Coord site = palaceWormBloomSite(worm);
    if(site.isInvalid()) {
        // No sand near the base it can reach: it may as well eat whatever it finds.
        if(worm->getAttackMode() != HUNT) doSetAttackMode(worm, HUNT);
        return;
    }
    const int distance = blockDistance(worm->getLocation(), site).lround();
    const bool hurry = kPathFactor * travelCycles(*worm, distance) + MILLI2CYCLES(kBloomMarginMs) >= cyclesLeft;
    traceDecision("palace_worm_bloom", AITelemetry::Record().set("worm", worm->getObjectID())
        .set("x", site.x).set("y", site.y).set("gain", bloomGain(site, honest ? team : -1)).set("kills", worm->getKills())
        .set("cycles_left", cyclesLeft).set("hurry", hurry ? 1 : 0).set("level", level));
    doSpiceBloom(worm, site.x, site.y);
}
