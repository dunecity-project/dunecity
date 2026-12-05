/*
 *  This file is part of Dune Legacy.
 *
 *  Dune Legacy is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 2 of the License, or
 *  (at your option) any later version.
 */

// QuantBot Zone Garrisons (docs/zone-garrisons.md): the city's Garrisoning and Capturing rule
// grants zone permission and enables all six tactics below; config preferences never bypass OFF.
//  - ZoneGarrison: Soldiers and Troopers into own zones enemies close on, out when quiet, and into
//    empty enemy zones they pass;
//  - ZoneCaptureRaid: free soldiers take empty enemy zones nobody guards;
//  - ZoneCaptureLevy: the Barracks train cheap Soldiers that walk into the nearest enemy zones;
//  - ZoneGarrisonReinforce: Troopers reinforce garrisons enemies close on;
//  - ZoneFrontGarrison: our zones nearest the enemy (the front, however far) get a garrison first;
//  - ZoneCaptureChain: soldiers take the empty enemy zones nearest a zone we hold, block by block.
// A captured zone returns to its owner once its garrison is gone, so soldiers in a captured zone stay.
// A soldier on its way in belongs to this controller alone (Player's garrisonBound refuses every
// other controller's order); this pass ends an order whose zone is gone, held by someone else, or
// that made no progress for kNoProgressSeconds. Every order and its end is a ZONE_GARRISON line of the
// match log (house=<engine house>), which tests/ai/activation-events.json counts per play style.

#include "QuantBotInternal.h"
#include <players/HumanPlayer.h>
#include <structures/ZoneStructure.h>
#include <units/InfantryBase.h>
#include <structures/BuilderBase.h>
#include <dunecity/ZoneGarrisonPolicy.h>
#include <dunecity/InfantrySquadPolicy.h>
#include <dunecity/ZoneFrontPolicy.h>

#include <algorithm>
#include <array>
#include <climits>
#include <map>
#include <vector>

namespace {

/// A visible enemy within this many tiles of a zone of ours threatens it.
constexpr int kThreatRadius = 7;
/// A garrison comes out when no visible enemy is within this many tiles (hysteresis over the threat).
constexpr int kReleaseRadius = 11;
/// Own soldiers this close to a threatened zone answer it.
constexpr int kResponderRadius = 12;
/// A nearby free Trooper answers a threatened shelter before ordinary rally/idle duties.
constexpr int kRushResponderRadius = 25;
constexpr Uint32 kAttackedShelterHold = MILLI2CYCLES(30000);
/// An empty enemy zone this close to one of our soldiers is taken.
constexpr int kOffenceRadius = 5;
/// Capture orders a house gives in one pass, all behaviours together.
constexpr int kMaxOrdersPerPass = 6;
/// ZoneCaptureRaid: a free soldier this close to an unguarded enemy zone goes to take it.
constexpr int kRaidRadius = 24;
/// ZoneCaptureRaid: an enemy zone is unguarded with no enemy unit that can fight or capture
/// within this many tiles, and no enemy turret within kRaidTurretRadius.
constexpr int kRaidGuardRadius = 6;
constexpr int kRaidTurretRadius = 9;
/// ZoneCaptureLevy: Soldiers a house keeps, the credits it keeps after paying one, and how far
/// its levy walks to an enemy zone.
constexpr int kLevySoldiers = 16;
constexpr int kLevyCashReserve = 300;
constexpr int kLevyRadius = 48;
/// ZoneGarrisonReinforce: Troopers this close to a threatened garrison of ours reinforce it.
constexpr int kReinforceRadius = 16;
/// The front follows neighbouring city blocks towards the enemy, not a top-N or base-radius cap.
/// Buy missing Troopers without spending the city's last working cash.
constexpr int kFrontCashReserve = 300;
/// ZoneCaptureChain: the kChainFrontier empty enemy zones nearest a zone we hold (own or captured),
/// however far, are the next blocks; soldiers within kChainResponderRadius take them. Each zone
/// taken is a zone we hold, so the chain moves on from it.
constexpr int kChainFrontier = 2;
constexpr int kChainResponderRadius = 40;
/// Reserve up to one squad for captures: a fifth of healthy Troopers, with one minimum to make progress.
constexpr int kCaptureTrooperReserve = 3;
/// A soldier on its way in that has not got closer for this long gives up (Stefan: exempt "until it
/// is inside ... or it has made no progress for a set time").
constexpr int kNoProgressSeconds = 45;
/// GarrisonGrowRelease (Stefan, 2026-11-29: "the ai evacuates a garrison if the enemy isn't near
/// within 12 tiles and it isn't a level 3 density building they are in so it can grow"): a visible
/// hostile unit or building this close to a lot of ours is contact, and so is a confirmed attack.
constexpr int kGrowContactRadius = 12;
/// A garrison leaves only after this much uninterrupted quiet; contact counts at once.
constexpr int kGrowQuietMs = 10000;
/// A lot at this native density cannot grow further and keeps its garrison.
constexpr int kGrowTopDensity = 3;
/// GarrisonHold (Stefan, 2026-11-29: "dont give up a level 3 density garrison. others u can give up"):
/// with the raw switch on, the AI orders nobody out of an occupied lot at exactly this native density
/// while it is near the enemy (GarrisonHoldRadius; Main, after Stefan's "you will notice many r/i/c far
/// behind enemy lines do not get evacuated still"). Lower lots follow the ordinary quiet release,
/// reassignment, replacement and relief rules.
constexpr int kHoldDensity = 3;
/// GarrisonHoldRadius hysteresis: an empty lot released for being far is manned again only once the
/// enemy is this many tiles nearer than the radius (Main: release beyond 30, refill within 25).
constexpr int kHoldRefillMargin = 5;

ZoneStructure* zoneOnTile(const Map& map, int x, int y) {
    if (!map.tileExists(x, y)) return nullptr;
    return dynamic_cast<ZoneStructure*>(map.getTile(x, y)->getGroundObject());
}

/// A soldier can only enter from a tile beside the zone (diagonals too): one in a city block
/// packed on every side never gets there and was ordered at it again every pass.
bool hasOpenSide(const Map& map, const ZoneStructure* zone, const QuantBot* occupancy = nullptr) {
    const Coord at = zone->getLocation();
    const Coord size = zone->getStructureSize();
    for (int y = at.y - 1; y <= at.y + size.y; ++y) {
        for (int x = at.x - 1; x <= at.x + size.x; ++x) {
            if (x >= at.x && x < at.x + size.x && y >= at.y && y < at.y + size.y) continue;
            if (!map.tileExists(x, y)) continue;
            const Tile* tile = map.getTile(x, y);
            if (occupancy) {
                // Known buildings and own/freshly seen vehicles block; hidden infantry stays uncertain.
                if (!occupancy->planningHasStructure(tile) && !occupancy->planningNonInfantryGroundObject(tile)) return true;
                continue;
            }
            if (!tile->hasANonInfantryGroundObject() && tile->infantryNotFull()) return true;
        }
    }
    return false;
}

bool garrisonSoldier(const UnitBase* unit) {
    return unit->getItemID() == Unit_Soldier || unit->getItemID() == Unit_Trooper;
}

int tenths(FixPoint distance) { return (distance * 10).lround(); }

// The axis-aligned bound cannot reject anything within the exact block-distance radius.
// Most visible enemies are on the other side of the map, not near this particular zone.
bool withinZoneBounds(const ZoneStructure* zone, const Coord& at, int radius) {
    const Coord origin = zone->getLocation();
    const Coord size = zone->getStructureSize();
    return at.x >= origin.x - radius && at.y >= origin.y - radius
        && at.x < origin.x + size.x + radius && at.y < origin.y + size.y + radius;
}

bool withinZoneRadius(const ZoneStructure* zone, const Coord& at, int radius) {
    return withinZoneBounds(zone, at, radius) && blockDistance(at, zone->getClosestPoint(at)) <= radius;
}

/// The larger axis gap from AT to ZONE's footprint. getClosestPoint() clamps AT onto the footprint,
/// so blockDistance(AT, zone->getClosestPoint(AT)) is never less than this.
int footprintGap(const ZoneStructure* zone, const Coord& at) {
    const Coord origin = zone->getLocation();
    const Coord size = zone->getStructureSize();
    const int dx = at.x < origin.x ? origin.x - at.x : std::max(0, at.x - (origin.x + size.x - 1));
    const int dy = at.y < origin.y ? origin.y - at.y : std::max(0, at.y - (origin.y + size.y - 1));
    return std::max(dx, dy);
}

/// The native development level CitySimulation::runZoneGrowth reads: the zone's top-left tile.
int zoneDensity(const Map& map, const ZoneStructure* zone) {
    const Coord at = zone->getLocation();
    return map.tileExists(at.x, at.y) ? map.getTile(at.x, at.y)->getCityZoneDensity() : 0;
}

/// GarrisonHold applies to this lot now: the switch is on, the lot is at exactly density 3 and it is
/// near the enemy (or captured, which Hold keeps wherever it is).
bool holdKeeps(bool hold, const Map& map, const ZoneStructure* zone, bool near) {
    return hold && near && zoneDensity(map, zone) == kHoldDensity;
}

/// Footprint to footprint: the tile gap between the zone and the building on each axis.
bool structureWithinZoneRadius(const ZoneStructure* zone, const StructureBase* structure, int radius) {
    const auto gap = [](int from, int size, int otherFrom, int otherSize) {
        return otherFrom >= from + size ? otherFrom - (from + size - 1)
            : from >= otherFrom + otherSize ? from - (otherFrom + otherSize - 1) : 0;
    };
    const Coord a = zone->getLocation(), aSize = zone->getStructureSize();
    const Coord b = structure->getLocation(), bSize = structure->getStructureSize();
    const int dx = gap(a.x, aSize.x, b.x, bSize.x), dy = gap(a.y, aSize.y, b.y, bSize.y);
    return dx <= radius && dy <= radius && blockDistance(Coord(0, 0), Coord(dx, dy)) <= radius;
}

/// A legal order destination: a garrison place, or (Main's rule) an empty enemy house whose capturer
/// takes it and stands outside. The second test is enemy-only, so own houses stay excluded.
bool mayEnterOrCapture(const ZoneStructure* zone, const UnitBase* unit) {
    return zone->getCivicOverlay() != ZoneStructure::CivicOverlay::Hospital
        && (zone->mayEnterGarrison(unit) || zone->mayCaptureWithoutGarrison(unit));
}

} // namespace

bool QuantBot::spareForZoneGarrison(const UnitBase* unit) const {
    if (honestEnemyKnowledgeActive() && !defenceOrdersAllowed(unit)) return false;
    if (unit->getOwner() != getHouse() || !unit->isActive() || !unit->isRespondable()
        || unit->getHealth() * 2 < unit->getMaxHealth() || unit->getAttackMode() == CAPTURE
        || unit->isAttackMoving() || unit->getAttackPos().isValid()
        || unit->getGarrisonRelocationTarget() != NONE_ID
        || unitRole(unit, {UnitRole::Human, UnitRole::Repair, UnitRole::Escort, UnitRole::ColonyGuard,
                           UnitRole::Defence, UnitRole::Wave}) != UnitRole::Free) return false;
    if (honestEnemyKnowledgeActive()) {
        const auto* mission = currentGame->getQuantBotMissionAuthority().find(unit->getObjectID());
        return !defenceContact(mission->target);
    }
    const auto* target = unit->getTarget();
    return target == nullptr || target->getOwner()->getTeamID() == getHouse()->getTeamID();
}

void QuantBot::recordZoneGarrisonHoldBlocked(const ZoneStructure* zone, bool replacement) {
    const size_t reason = replacement ? 1u : 0u;
    const Uint64 blocked = ++zoneGarrisonHoldBlocked_[reason];
    const Uint32 now = getGameCycleCount();
    Uint32& lastLog = zoneGarrisonHoldLastLog_[reason];
    if (lastLog != std::numeric_limits<Uint32>::max()
        && now - lastLog < Uint32(MILLI2CYCLES(60000))) return;
    lastLog = now;
    SDL_Log("ZONE_GARRISON: event=hold_blocked house=%d zone=%u why=%s density=%d occupants=%d blocked_total=%llu cycle=%u",
        getHouse()->getHouseID(), zone->getObjectID(), replacement ? "soldier_replacement" : "quiet_release",
        zoneDensity(getMap(), zone), zone->getGarrisonSize(), static_cast<unsigned long long>(blocked), now);
}

const UnitBase* QuantBot::rushZoneGarrison(const ZoneStructure* zone) {
    const auto& force = botConfig().force;
    if (builderOnly() || !ZoneStructure::garrisonsEnabled()
        || (!wantsGarrisonTactic(force.zoneGarrison) && !wantsGarrisonTactic(force.zoneGarrisonReinforce))
        || zone->getOwner() != getHouse() || zone->getHealth() <= 0
        || zone->getGarrisonCapacity() <= 0 || !hasOpenSide(getMap(), zone, planningOccupancy())) return nullptr;
    for (const Uint32 id : zone->getGarrison()) {
        const auto* unit = dynamic_cast<const UnitBase*>(getObject(id));
        if (unit && unit->getHealth() > 0 && unit->getItemID() == Unit_Trooper) return nullptr;
    }
    const UnitBase* best = nullptr;
    FixPoint bestDistance = FixPoint(kRushResponderRadius + 1);
    int incoming = 0;
    for (const auto* unit : getUnitList()) {
        if (unit->getOwner() != getHouse() || !unit->isActive() || unit->getHealth() <= 0
            || !garrisonSoldier(unit)) continue;
        if (unit->getAttackMode() == CAPTURE && unit->getTarget() == zone) {
            if (unit->getItemID() == Unit_Trooper) return nullptr;
            ++incoming;
            continue;
        }
        if (unit->getItemID() != Unit_Trooper || !unit->canCaptureStructures() || !spareForZoneGarrison(unit)) continue;
        const FixPoint distance = blockDistance(unit->getLocation(), zone->getClosestPoint(unit->getLocation()));
        if (distance <= kRushResponderRadius && distance < bestDistance) { best = unit; bestDistance = distance; }
    }
    if (!best) return nullptr;
    const Uint32 id = best->getObjectID();
    // Stefan: "density 3 = 5, density 2 = 3, density 1 = 1, density 0 (houses) = 0".
    const int capacity = zone->getGarrisonCapacity();
    if (zone->getGarrisonSize() + incoming >= capacity) {
        // Replace one Soldier, never empty a shelter (a captured one would go back to its owner)
        // or release a human/allied guest. A one-place shelter therefore keeps its Soldier.
        if (incoming || capacity < 2 || zone->getGarrisonSize() != capacity
            || std::any_of(getHouse()->getPlayerList().begin(), getHouse()->getPlayerList().end(),
                [](const auto& player) { return dynamic_cast<const HumanPlayer*>(player.get()) != nullptr; })
            || std::any_of(zone->getGarrison().begin(), zone->getGarrison().end(), [&](Uint32 occupant) {
                const auto* unit = dynamic_cast<const UnitBase*>(getObject(occupant));
                return !unit || unit->getOwner() != getHouse()
                    || (honestEnemyKnowledgeActive() && !defenceOrdersAllowed(unit));
            })) return nullptr;
        // GarrisonHold (Stefan: "dont give up a level 3 density garrison. others u can give up").
        // A shelter rushed here is threatened within kThreatRadius, well inside GarrisonHoldRadius.
        if (holdKeeps(force.garrisonHold, getMap(), zone, true)) {
            recordZoneGarrisonHoldBlocked(zone, true);
            return nullptr;
        }
        auto* shelter = const_cast<ZoneStructure*>(zone);
        const int out = shelter->evacuateGarrison(false, capacity - 1);
        SDL_Log("ZONE_GARRISON: event=rush_replace house=%d zone=%u deployed=%d retained=%d ai_only=1 cycle=%u",
            getHouse()->getHouseID(), zone->getObjectID(), out, zone->getGarrisonSize(), getGameCycleCount());
        best = dynamic_cast<const UnitBase*>(getObject(id));
        if (!best || !spareForZoneGarrison(best)) return nullptr;
    }
    if (!zone->mayEnterGarrison(best)) return nullptr;
    SDL_Log("ZONE_GARRISON: event=order house=%d why=defend unit=%u item=%d zone=%u zone_house=%d"
            " occupants=%d rush=1 responder_distance10=%d cycle=%u",
        getHouse()->getHouseID(), id, best->getItemID(), zone->getObjectID(), zone->getOwner()->getHouseID(),
        zone->getGarrisonSize(), tenths(bestDistance), getGameCycleCount());
    doCaptureStructure(static_cast<const InfantryBase*>(best), zone);
    if (best->isActive() && best->getAttackMode() != CAPTURE) return nullptr;
    if (best->isActive()) zoneGarrisonProgress_[id] = {getGameCycleCount(), tenths(bestDistance)};
    return best;
}

void QuantBot::updateZoneGarrisons() {
    const auto& force = botConfig().force;
    zoneFrontTrooperDemand_ = 0;
    if ((!wantsGarrisonTactic(force.zoneGarrison) && !wantsGarrisonTactic(force.zoneCaptureRaid)
         && !wantsGarrisonTactic(force.zoneCaptureLevy) && !wantsGarrisonTactic(force.zoneGarrisonReinforce)
         && !wantsGarrisonTactic(force.zoneFrontGarrison) && !wantsGarrisonTactic(force.zoneCaptureChain))
        || !ZoneStructure::garrisonsEnabled() || builderOnly()
        || currentGame == nullptr || !currentGame->isCitySimEnabled()) return;
    AITelemetry::PerformanceScope perfScope("ai.zoneGarrisons", getGameCycleCount(), getHouse()->getHouseID());
    const House* house = getHouse();
    const int houseID = house->getHouseID();
    const int team = house->getTeamID();
    const Map& map = getMap();
    const Uint32 now = getGameCycleCount();
    const bool honest = honestEnemyKnowledgeActive();
    const auto* knowledge = honest ? &knownEnemyKnowledge() : nullptr;
    std::vector<const QuantBotKnowledge::Contact*> knownFighters, knownHostileUnits, knownHostileBuildings, rememberedTargets;
    // UnitBase::canCaptureStructures by public item type.
    const auto capturer = [](Uint32 item) {
        return item == Unit_Soldier || item == Unit_Trooper
            || (ModManager::instance().isTornieFamilyContentActive() && item == Unit_FlameTrooper);
    };
    if (knowledge)
        for (const auto& [id, c] : knowledge->contacts) {
            if (!QuantBotKnowledge::retained(c, now) || !QuantBotKnowledge::hostile(c, *currentGame, team)) continue;
            if (c.structure) knownHostileBuildings.push_back(&c);
            else if (!isSandwormUnit(c.item)) {
                knownHostileUnits.push_back(&c);
                if (c.armed || capturer(c.item)) knownFighters.push_back(&c);
            }
        }
    const bool frontEnabled = wantsGarrisonTactic(force.zoneFrontGarrison);
    // GarrisonGrowRelease never acts for a house shared with a human player, who owns its orders.
    const bool growActive = force.garrisonGrowRelease
        && std::none_of(house->getPlayerList().begin(), house->getPlayerList().end(), [](const auto& player) {
               return dynamic_cast<const HumanPlayer*>(player.get()) != nullptr;
           });
    std::vector<std::pair<int, ZoneStructure*>> front;
    int emptyFront = 0;
    bool frontKnown = false;

    auto logLine = [&](const char* event, const UnitBase* soldier, const ZoneStructure* zone, const char* why) {
        const bool zoneFront = std::any_of(front.begin(), front.end(), [&](const auto& item) { return item.second == zone; });
        SDL_Log("ZONE_GARRISON: event=%s house=%d why=%s unit=%u item=%d zone=%u zone_house=%d"
                " occupants=%d front_empty=%d zone_front=%d front_known=%d cycle=%u",
                event, houseID, why, soldier->getObjectID(), soldier->getItemID(),
                zone != nullptr ? zone->getObjectID() : 0, zone != nullptr ? zone->getOwner()->getHouseID() : -1,
                zone != nullptr ? zone->getGarrisonSize() : 0, emptyFront, int(zoneFront), int(frontKnown), now);
    };

    // Our soldiers free to act and the enemies we can see, in unit-list order. A soldier on its way
    // into a zone keeps its order unless the zone is gone or held by another house, or it has not got
    // closer for kNoProgressSeconds; then it goes back to the army.
    std::vector<const UnitBase*> soldiers;
    std::vector<const UnitBase*> enemies;
    std::vector<Coord> enemyTurrets;
    // GarrisonGrowRelease contact and GarrisonHold nearness: every visible live hostile unit.
    const bool hostilesNeeded = growActive || force.garrisonHold;
    std::vector<const UnitBase*> hostileUnits;
    std::map<Uint32, int> pending;   // zone -> own soldiers already ordered into it
    std::vector<Uint32> onTheirWay;
    int healthyTroopers = 0, captureTroopers = 0;
    std::array<Uint32, kCaptureTrooperReserve> captureDestinations{};
    for (const UnitBase* unit : getUnitList()) {
        if (honest && unit->getOwner() != house) continue;
        if (unit->getOwner() == house && unit->getItemID() == Unit_Trooper
            && unit->getHealth() * 2 >= unit->getMaxHealth()) ++healthyTroopers;
        if (honest && unit->getOwner()->getTeamID() != team) continue;
        if (!unit->isActive() || unit->getHealth() <= 0) continue;
        if (unit->getOwner() == house) {
            if (!garrisonSoldier(unit) || !unit->isRespondable()) continue;
            if (honest && humanControls(unit)) continue;
            if (unit->getGarrisonRelocationTarget() != NONE_ID) {
                ++pending[unit->getGarrisonRelocationTarget()];
                continue; // Building-owned physical relocation must not be retargeted by the front.
            }
            const bool capture = unit->getAttackMode() == CAPTURE;
            if (honest) {
                // Only an actual bot-issued mission belongs to this controller: a capture of a
                // remembered zone (read by ID, so native revalidation cannot hide it) or a walk to a
                // remembered zone's origin tile (InfantryBeachhead and the recon below). A walk whose
                // zone is seen again is free for the capture flows; human/Unknown orders are not ours.
                const bool ours = defenceOrdersAllowed(unit);
                if (capture && !ours) continue;
                const auto* mission = ours ? currentGame->getQuantBotMissionAuthority().find(unit->getObjectID()) : nullptr;
                const QuantBotKnowledge::Contact* c = nullptr;
                if (mission && capture) {
                    const auto found = knowledge->contacts.find(mission->target);
                    if (found != knowledge->contacts.end() && QuantBotKnowledge::hostile(found->second, *currentGame, team))
                        c = &found->second;
                } else if (mission && mission->target == NONE_ID) {
                    for (const auto* known : knownHostileBuildings)
                        if (isZoneStructure(known->item) && known->location == mission->goal) c = known;
                }
                const auto* live = c ? getObject(c->id) : nullptr;
                const auto* seen = live && currentlyObserves(live, team) ? dynamic_cast<const ZoneStructure*>(live) : nullptr;
                if (c && (capture || !seen)) {
                    // Sandbags show the holder only in fresh sight (ZoneStructure::blitToScreen).
                    const House* holder = seen ? seen->getGarrisonHouse() : nullptr;
                    const Coord from = unit->getLocation();
                    const Coord goal(std::clamp(from.x, c->location.x, c->location.x + c->size.x - 1),
                                     std::clamp(from.y, c->location.y, c->location.y + c->size.y - 1));
                    const int distance = tenths(blockDistance(from, goal));
                    auto [it, fresh] = zoneGarrisonProgress_.try_emplace(unit->getObjectID(), now, distance);
                    if (fresh || distance < it->second.second) it->second = {now, distance};
                    const char* end = holder != nullptr && holder->getTeamID() != team ? "held_by_other"
                        : now - it->second.first >= Uint32(MILLI2CYCLES(kNoProgressSeconds * 1000)) ? "no_progress" : nullptr;
                    if (end == nullptr) {
                        ++pending[c->id];
                        onTheirWay.push_back(unit->getObjectID());
                        if (unit->getItemID() == Unit_Trooper) {
                            if (captureTroopers < kCaptureTrooperReserve) captureDestinations[captureTroopers] = c->id;
                            ++captureTroopers;
                        }
                        continue;
                    }
                    logLine("order_ended", unit, seen, end);
                    noteBeachheadCrewEnded(unit->getObjectID(), end);
                    zoneGarrisonProgress_.erase(unit->getObjectID());
                    if (capture) doSetAttackMode(unit, AREAGUARD);
                    else doMove2Pos(unit, unit->getX(), unit->getY(), false);
                    continue;
                }
            }
            if (capture) {
                const auto* zone = dynamic_cast<const ZoneStructure*>(unit->getTarget());
                // A forgotten or unseen enemy target is not read through the live pointer.
                if (honest && zone && zone->getOwner()->getTeamID() != team && !currentlyObserves(zone, team)) zone = nullptr;
                const House* holder = zone != nullptr ? zone->getGarrisonHouse() : nullptr;
                const char* end = zone == nullptr ? "no_zone"
                    : holder != nullptr && holder->getTeamID() != team ? "held_by_other" : nullptr;
                if (end == nullptr) {
                    const int distance = tenths(blockDistance(unit->getLocation(), zone->getClosestPoint(unit->getLocation())));
                    auto [it, fresh] = zoneGarrisonProgress_.try_emplace(unit->getObjectID(), now, distance);
                    if (fresh || distance < it->second.second) it->second = {now, distance};
                    else if (now - it->second.first >= Uint32(MILLI2CYCLES(kNoProgressSeconds * 1000))) end = "no_progress";
                }
                if (end == nullptr) {
                    ++pending[zone->getObjectID()];
                    onTheirWay.push_back(unit->getObjectID());
                    if (unit->getItemID() == Unit_Trooper && zone->getOwner()->getTeamID() != team) {
                        if (captureTroopers < kCaptureTrooperReserve)
                            captureDestinations[captureTroopers] = zone->getObjectID();
                        ++captureTroopers;
                    }
                    continue;
                }
                logLine("order_ended", unit, zone, end);
                noteBeachheadCrewEnded(unit->getObjectID(), end);
                zoneGarrisonProgress_.erase(unit->getObjectID());
                doSetAttackMode(unit, AREAGUARD);
                continue;
            }
            soldiers.push_back(unit);
        } else if (unit->getOwner()->getTeamID() != team
                   && unit->getItemID() != Unit_Sandworm && unit->isVisible(team)) {
            if (hostilesNeeded) hostileUnits.push_back(unit);
            if (unit->canAttack() || unit->canCaptureStructures()) enemies.push_back(unit);
        }
    }
    // Clocks of soldiers no longer on their way (inside, dead, or re-ordered) are dropped.
    for (auto it = zoneGarrisonProgress_.begin(); it != zoneGarrisonProgress_.end();) {
        if (std::find(onTheirWay.begin(), onTheirWay.end(), it->first) == onTheirWay.end()) it = zoneGarrisonProgress_.erase(it);
        else ++it;
    }
    const auto enemyNear = [&](const ZoneStructure* zone, int radius) {
        if (honest)
            return std::any_of(knownFighters.begin(), knownFighters.end(), [&](const auto* c) {
                return withinZoneRadius(zone, c->location, radius);
            });
        return std::any_of(enemies.begin(), enemies.end(), [&](const UnitBase* enemy) {
            return withinZoneRadius(zone, enemy->getLocation(), radius);
        });
    };
    const auto mayTake = [&](const ZoneStructure* zone, const UnitBase* unit) {
        if (honest && zone->getOwner()->getTeamID() != team) {
            // Every hostile candidate is freshly observed: sandbags/helmets and the civic portrait
            // are public; relocation bookings and occupant orders/power are not. The submitted
            // native capture decides actual admission.
            return unit->canCaptureStructures() && zone->getGarrisonSize() == 0
                && zone->getCivicOverlay() != ZoneStructure::CivicOverlay::Hospital;
        }
        return mayEnterOrCapture(zone, unit);
    };

    // Later front transfers retain first claim on their released crews, not capture duty.
    const size_t fieldPoolSize = soldiers.size();
    int orders = 0;
    std::vector<Uint32> used;
    auto order = [&](const UnitBase* soldier, const ZoneStructure* zone, const char* why) {
        // Every caller already selected free infantry with permission and an open, visible lot.
        // Observe the original Raid conditions before the shared Capture command changes ownership.
        const int targetHouse = zone->getOwner()->getHouseID();
        const bool hostile = zone->getOwner()->getTeamID() != team;
        const FixPoint distance = hostile
            ? blockDistance(soldier->getLocation(), zone->getClosestPoint(soldier->getLocation())) : FixPoint(0);
        const bool inRaidRange = hostile && distance <= kRaidRadius;
        const auto incoming = pending.find(zone->getObjectID());
        int unitGuarded = -1, turretGuarded = -1;
        if (inRaidRange && (incoming == pending.end() || incoming->second == 0)) {
            unitGuarded = int(enemyNear(zone, kRaidGuardRadius));
            if (!unitGuarded)
                turretGuarded = int(std::any_of(enemyTurrets.begin(), enemyTurrets.end(), [&](Coord turret) {
                    return withinZoneRadius(zone, turret, kRaidTurretRadius);
                }));
        }
        const bool raidEligible = inRaidRange && unitGuarded == 0 && turretGuarded == 0;
        logLine("order", soldier, zone, why);
        doCaptureStructure(static_cast<const InfantryBase*>(soldier), zone);
        if (hostile) {
            bool dispatched = soldier->getAttackMode() == CAPTURE && soldier->getTarget() == zone;
            if (!dispatched && zone->getOwner() == house) {
                const auto& occupants = zone->getGarrison();
                dispatched = std::find(occupants.begin(), occupants.end(), soldier->getObjectID()) != occupants.end()
                    || (zone->getGarrisonCapacity() == 0 && soldier->isActive()
                        && distance <= DuneCity::ZoneGarrison::kEntryDistance);
            }
            if (dispatched)
                SDL_Log("ZONE_GARRISON: event=capture_dispatched house=%d why=%s unit=%u item=%d zone=%u"
                        " zone_house=%d raid_eligible=%d raid_in_range=%d raid_distance10=%d"
                        " raid_unit_guarded=%d raid_turret_guarded=%d cycle=%u",
                    houseID, why, soldier->getObjectID(), soldier->getItemID(), zone->getObjectID(), targetHouse,
                    int(raidEligible), int(inRaidRange), tenths(distance), unitGuarded, turretGuarded, now);
        }
        used.push_back(soldier->getObjectID());
        if (zone->getGarrisonSize() + pending[zone->getObjectID()] == 0
            && std::any_of(front.begin(), front.end(), [&](const auto& item) { return item.second == zone; }))
            --emptyFront;
        ++pending[zone->getObjectID()];
        ++orders;
        traceDecision("zone_garrison_order", AITelemetry::Record().set("why", std::string(why))
            .set("unit", soldier->getObjectID()).set("zone", zone->getObjectID())
            .set("zone_house", zone->getOwner()->getHouseID()).set("occupants", zone->getGarrisonSize()));
    };
    auto available = [&](const UnitBase* soldier) {
        return std::find(used.begin(), used.end(), soldier->getObjectID()) == used.end()
            && spareForZoneGarrison(soldier);
    };
    // The nearest available soldier (Troopers only with TROOPERS) within RADIUS that may enter or
    // capture ZONE.
    auto nearest = [&](const ZoneStructure* zone, int radius, bool troopers,
                       size_t limit = std::numeric_limits<size_t>::max()) -> const UnitBase* {
        const UnitBase* best = nullptr;
        FixPoint bestDistance = FixPt_MAX;
        const size_t end = std::min(limit, soldiers.size());
        for (size_t i = 0; i < end; ++i) {
            const UnitBase* soldier = soldiers[i];
            if (troopers && soldier->getItemID() != Unit_Trooper) continue;
            // Distance before the pure role and garrison tests: a soldier outside RADIUS, or no
            // nearer than the best so far, cannot be chosen whatever they answer.
            const Coord at = soldier->getLocation();
            if (!withinZoneBounds(zone, at, radius)) continue;
            const FixPoint distance = blockDistance(at, zone->getClosestPoint(at));
            if (distance > radius || distance >= bestDistance) continue;
            if (!available(soldier) || !mayTake(zone, soldier)) continue;
            best = soldier;
            bestDistance = distance;
        }
        return best;
    };

    // Threat on each zone we hold (own or captured): one point an enemy, three a soldier that can capture.
    std::map<Uint32, int> threat;
    std::map<Uint32, ZoneStructure*> zones;
    if (wantsGarrisonTactic(force.zoneGarrison) || wantsGarrisonTactic(force.zoneGarrisonReinforce)) {
        // Count each enemy once per mapped own zone, rather than searching 225 tiles around every
        // visible enemy and deduplicating each zone's four tiles. Integer sums and ID ranking agree.
        for (const StructureBase* structure : getStructureList()) {
            if (structure->getOwner() != house) continue;
            auto* zone = dynamic_cast<ZoneStructure*>(const_cast<StructureBase*>(structure));
            if (zone == nullptr) continue;
            const Coord origin = zone->getLocation(), size = zone->getStructureSize();
            int points = 0;
            for (const UnitBase* enemy : enemies) {
                const Coord at = enemy->getLocation();
                if (!withinZoneRadius(zone, at, kThreatRadius)) continue;
                // Retain the old tile-query visibility even for a partially registered footprint.
                // An unplaced zone contributes nothing; a normal zone matches on the first tile.
                bool mapped = false;
                for (int y = std::max(origin.y, at.y - kThreatRadius);
                     y < std::min(origin.y + size.y, at.y + kThreatRadius + 1) && !mapped; ++y) {
                    for (int x = std::max(origin.x, at.x - kThreatRadius);
                         x < std::min(origin.x + size.x, at.x + kThreatRadius + 1); ++x) {
                        if (map.tileExists(x, y) && map.getTile(x, y)->getGroundObject() == zone) {
                            mapped = true;
                            break;
                        }
                    }
                }
                if (mapped) points += enemy->isInfantry() && enemy->canCaptureStructures() ? 3 : 1;
            }
            if (honest)
                for (const auto* c : knownFighters)
                    if (withinZoneRadius(zone, c->location, kThreatRadius))
                        points += capturer(c->item) ? 3 : 1;
            if (points == 0) continue;
            threat[zone->getObjectID()] = points;
            zones[zone->getObjectID()] = zone;
        }
    }
    for (auto it = zoneGarrisonAttacks_.begin(); it != zoneGarrisonAttacks_.end();) {
        const auto* zone = dynamic_cast<const ZoneStructure*>(getObject(it->first));
        if (!zone || zone->getOwner() != house || zone->getHealth() <= 0
            || now - it->second >= kAttackedShelterHold) it = zoneGarrisonAttacks_.erase(it);
        else {
            threat[it->first] = std::max(threat[it->first], 1);
            zones[it->first] = const_cast<ZoneStructure*>(zone);
            ++it;
        }
    }
    std::vector<std::pair<int, Uint32>> ranked;
    for (const auto& [id, points] : threat) ranked.emplace_back(-points, id);
    std::sort(ranked.begin(), ranked.end());

    // Enemy buildings we can see: the front, the turrets a raid keeps clear of, and the empty enemy
    // zones a soldier could take now.
    std::vector<Coord> enemyBuildings;
    std::vector<const ZoneStructure*> targets;
    std::vector<const StructureBase*> hostileBuildings; // GarrisonGrowRelease contact, GarrisonHold nearness
    for (const StructureBase* structure : getStructureList()) {
        if (honest) continue;
        if (structure->getOwner()->getTeamID() == team || !structure->isVisible(team)) continue;
        if (hostilesNeeded) hostileBuildings.push_back(structure);
        enemyBuildings.push_back(structure->getLocation());
        if (structure->getItemID() == Structure_GunTurret || structure->getItemID() == Structure_RocketTurret) {
            enemyTurrets.push_back(structure->getLocation());
            continue;
        }
        // Stefan: "density 3 = 5, density 2 = 3, density 1 = 1, density 0 (houses) = 0". An enemy house
        // holds nobody but is still captured: its capturer takes it and stands outside (Main's rule).
        const auto* zone = dynamic_cast<const ZoneStructure*>(structure);
        if (zone == nullptr || zone->isGarrisoned() || zone->getHealth() <= 0
            || zone->getCivicOverlay() == ZoneStructure::CivicOverlay::Hospital || !hasOpenSide(map, zone)) continue;
        targets.push_back(zone);
    }
    if (honest)
        for (const auto* c : knownHostileBuildings) {
            enemyBuildings.push_back(c->location);
            if (c->item == Structure_GunTurret || c->item == Structure_RocketTurret) {
                enemyTurrets.push_back(c->location);
                continue;
            }
            if (!isZoneStructure(c->item)) continue;
            const auto* live = getObject(c->id);
            if (!live || !currentlyObserves(live, team)) {
                // No fresh crew/capacity knowledge is kept in the ledger: this is one uncertain
                // public-type capture opportunity, reached by recon rather than a hidden lock.
                rememberedTargets.push_back(c);
                continue;
            }
            const auto* zone = dynamic_cast<const ZoneStructure*>(live);
            if (zone && zone->getHealth() > 0 && zone->getGarrisonSize() == 0
                && zone->getCivicOverlay() != ZoneStructure::CivicOverlay::Hospital
                && hasOpenSide(map, zone, planningOccupancy())) targets.push_back(zone);
        }
    const auto knownHostileNear = [&](const ZoneStructure* zone, int radius) {
        if (std::any_of(knownHostileUnits.begin(), knownHostileUnits.end(), [&](const auto* c) {
                return withinZoneRadius(zone, c->location, radius);
            })) return true;
        const Coord a = zone->getLocation(), size = zone->getStructureSize();
        return std::any_of(knownHostileBuildings.begin(), knownHostileBuildings.end(), [&](const auto* c) {
            const int dx = std::max({0, c->location.x - (a.x + size.x - 1), a.x - (c->location.x + c->size.x - 1)});
            const int dy = std::max({0, c->location.y - (a.y + size.y - 1), a.y - (c->location.y + c->size.y - 1)});
            return dx <= radius && dy <= radius && blockDistance(Coord(0, 0), Coord(dx, dy)) <= radius;
        });
    };

    // GarrisonGrowRelease: every lot the house built itself that it holds or rests keeps an
    // uninterrupted quiet clock; contact stops it. Any visible hostile unit counts, harmless ones too
    // (a Harvester or Carryall is the enemy near). A captured lot is never tracked.
    auto growContact = [&](const ZoneStructure* zone) {
        if (honest) return zoneGarrisonAttacks_.count(zone->getObjectID()) != 0 || knownHostileNear(zone, kGrowContactRadius);
        return zoneGarrisonAttacks_.count(zone->getObjectID()) != 0
            || std::any_of(hostileUnits.begin(), hostileUnits.end(), [&](const UnitBase* unit) {
                   return withinZoneRadius(zone, unit->getLocation(), kGrowContactRadius);
               })
            || std::any_of(hostileBuildings.begin(), hostileBuildings.end(), [&](const StructureBase* building) {
                   return structureWithinZoneRadius(zone, building, kGrowContactRadius);
               });
    };
    // GarrisonHold holds a lot only near the enemy: a visible hostile unit or building within RADIUS
    // of the lot's footprint.
    auto holdNear = [&](const ZoneStructure* zone, int radius) {
        if (honest) return knownHostileNear(zone, radius);
        return std::any_of(hostileUnits.begin(), hostileUnits.end(), [&](const UnitBase* unit) {
                   return withinZoneRadius(zone, unit->getLocation(), radius);
               })
            || std::any_of(hostileBuildings.begin(), hostileBuildings.end(), [&](const StructureBase* building) {
                   return structureWithinZoneRadius(zone, building, radius);
               });
    };
    // Main, after Stefan's "you will notice many r/i/c far behind enemy lines do not get evacuated
    // still": with GarrisonHold on, a lot the house built itself and nobody hostile near is neither a
    // front lot nor held at density 3. Captured lots are exempt. Each lot is measured once per pass.
    const auto holdApplies = [&](const ZoneStructure* zone) {
        return force.garrisonHold && zone->getGarrisonOriginalOwner() < 0 && !QuantBotInternal::capturedZone(zone);
    };
    std::map<Uint32, bool> farLots;
    auto farFromEnemy = [&](const ZoneStructure* zone) {
        if (!holdApplies(zone)) return false;
        const auto [it, fresh] = farLots.try_emplace(zone->getObjectID(), false);
        if (fresh) it->second = !holdNear(zone, force.garrisonHoldRadius);
        return it->second;
    };
    // Distance hysteresis without saved state (Main: stop the flip-flop of a lot on the radius line):
    // an empty lot nobody is walking into is manned again only once the enemy is within
    // GarrisonHoldRadius - kHoldRefillMargin. Until then it is no front lot; a manned one stays.
    auto refillWaits = [&](const ZoneStructure* zone) {
        if (!holdApplies(zone) || zone->getGarrisonSize() != 0) return false;
        const auto walking = pending.find(zone->getObjectID());
        return (walking == pending.end() || walking->second == 0)
            && !holdNear(zone, std::max(0, force.garrisonHoldRadius - kHoldRefillMargin));
    };
    auto growQuiet = [&](const ZoneStructure* zone) {
        const auto clock = zoneGrowQuietSince_.find(zone->getObjectID());
        return clock != zoneGrowQuietSince_.end() && now - clock->second >= Uint32(MILLI2CYCLES(kGrowQuietMs));
    };
    // A lot resting to grow with no contact now: nobody refills it or buys its places.
    auto growRests = [&](const ZoneStructure* zone) {
        return growActive && zoneGrowResting_.count(zone->getObjectID()) != 0 && !growContact(zone);
    };
    auto noteGrowKept = [&](size_t kind, const ZoneStructure* zone) {
        static constexpr const char* kWhy[] = {"density3", "refill_suppressed", "demand_suppressed"};
        const Uint64 total = ++zoneGrowStats_.kept[kind];
        Uint32& last = zoneGrowStats_.lastLog[kind];
        if (last != std::numeric_limits<Uint32>::max() && now - last < Uint32(MILLI2CYCLES(60000))) return;
        last = now;
        SDL_Log("ZONE_GARRISON: event=grow_kept house=%d zone=%u why=%s density=%d occupants=%d total=%llu cycle=%u",
            houseID, zone->getObjectID(), kWhy[kind], zoneDensity(map, zone), zone->getGarrisonSize(),
            static_cast<unsigned long long>(total), now);
    };
    if (growActive) {
        for (auto it = zoneGrowResting_.begin(); it != zoneGrowResting_.end();) {
            const auto* zone = dynamic_cast<const ZoneStructure*>(getObject(it->first));
            const bool ours = zone && zone->getOwner() == house && zone->getHealth() > 0
                && zone->getGarrisonOriginalOwner() < 0 && !QuantBotInternal::capturedZone(zone);
            if (ours && zoneDensity(map, zone) < kGrowTopDensity) { ++it; continue; }
            if (ours) {
                ++zoneGrowStats_.complete;
                SDL_Log("ZONE_GARRISON: event=grow_complete house=%d zone=%u density=%d occupants=%d cycle=%u",
                    houseID, zone->getObjectID(), zoneDensity(map, zone), zone->getGarrisonSize(), now);
            }
            it = zoneGrowResting_.erase(it);
        }
        auto tracked = [&](const ZoneStructure* zone) {
            return zone && zone->getOwner() == house && zone->getGarrisonOriginalOwner() < 0
                && !QuantBotInternal::capturedZone(zone)
                && (zoneGrowResting_.count(zone->getObjectID()) != 0
                    || (zone->isGarrisoned() && zone->getGarrisonHouse() == house));
        };
        for (auto it = zoneGrowQuietSince_.begin(); it != zoneGrowQuietSince_.end();) {
            if (tracked(dynamic_cast<const ZoneStructure*>(getObject(it->first)))) ++it;
            else it = zoneGrowQuietSince_.erase(it);
        }
        for (const StructureBase* structure : getStructureList()) {
            const auto* zone = structure->getOwner() == house ? dynamic_cast<const ZoneStructure*>(structure) : nullptr;
            if (!tracked(zone)) continue;
            if (growContact(zone)) zoneGrowQuietSince_.erase(zone->getObjectID());
            else zoneGrowQuietSince_.try_emplace(zone->getObjectID(), now);
        }
    }

    // Every exposed lot along an enemy-facing street, including newly captured territory. Houses
    // (no garrison places) are neither front lots nor a screen for the lots behind them.
    // The map already indexes zones spatially: bounded local scans avoid a quadratic all-lots pass.
    if (frontEnabled && !enemyBuildings.empty()) {
        for (const StructureBase* structure : getStructureList()) {
            if (structure->getOwner() != house) continue;
            auto* zone = dynamic_cast<ZoneStructure*>(const_cast<StructureBase*>(structure));
            if (zone == nullptr || zone->getHealth() <= 0 || zone->getGarrisonCapacity() <= 0) continue;
            if (farFromEnemy(zone)) continue; // Not the front: nobody fills it, its crew is released.
            if (refillWaits(zone)) continue;
            const Coord at = zone->getLocation();
            const DuneCity::ZoneFront::Point point{at.x, at.y};
            Coord enemy = enemyBuildings.front();
            int64_t closest = DuneCity::ZoneFront::distanceSquared(point, {enemy.x, enemy.y});
            for (size_t i = 1; i < enemyBuildings.size(); ++i) {
                const Coord candidate = enemyBuildings[i];
                const int64_t distance = DuneCity::ZoneFront::distanceSquared(point, {candidate.x, candidate.y});
                if (distance < closest) { closest = distance; enemy = candidate; }
            }
            bool screened = false;
            for (int y = at.y - 12; y <= at.y + 12 && !screened; ++y) {
                for (int x = at.x - 12; x <= at.x + 12; ++x) {
                    if (!DuneCity::ZoneFront::screened(point, {enemy.x, enemy.y}, {x, y})) continue;
                    const auto* other = zoneOnTile(map, x, y);
                    if (other && other != zone && other->getOwner() == house && other->getGarrisonCapacity() > 0
                        && other->getLocation() == Coord(x, y)) { screened = true; break; }
                }
            }
            if (!screened) front.emplace_back(tenths(blockDistance(at, enemy)), zone);
        }
        std::sort(front.begin(), front.end(), [](const auto& a, const auto& b) {
            return a.first != b.first ? a.first < b.first : a.second->getObjectID() < b.second->getObjectID();
        });
    }
    auto atTheFront = [&](const ZoneStructure* zone) {
        return std::any_of(front.begin(), front.end(), [&](const auto& item) { return item.second == zone; });
    };
    frontKnown = frontEnabled && !enemyBuildings.empty();
    for (const auto& [distance, zone] : front)
        if (zone->getHealth() > 0 && hasOpenSide(map, zone, planningOccupancy())
            && zone->getGarrisonSize() + pending[zone->getObjectID()] == 0) ++emptyFront;

    // An own-zone order follows a moved front too. Existing occupants preserve captured
    // ownership; live defence keeps its assignment, and human orders are never redirected.
    if (frontEnabled && !front.empty()) {
        for (const Uint32 id : onTheirWay) {
            const auto* soldier = dynamic_cast<const UnitBase*>(getObject(id));
            const auto* zone = soldier ? dynamic_cast<const ZoneStructure*>(soldier->getTarget()) : nullptr;
            if (!zone || zone->getOwner() != house || atTheFront(zone) || humanControls(soldier)
                || zoneGarrisonAttacks_.count(zone->getObjectID())
                || (growActive && zoneGrowResting_.count(zone->getObjectID()) && growContact(zone))) continue;
            if (soldier->getItemID() == Unit_Soldier && zone->getGarrisonOriginalOwner() >= 0
                && zone->isGarrisoned() && std::none_of(zone->getGarrison().begin(), zone->getGarrison().end(),
                    [&](Uint32 occupant) {
                        const auto* unit = dynamic_cast<const UnitBase*>(getObject(occupant));
                        return unit && unit->getOwner() == house && unit->getItemID() == Unit_Soldier;
                    })) continue; // A Soldier relieving a captured rear Trooper preserves that ownership.
            const bool threatened = enemyNear(zone, kReleaseRadius);
            if (threatened) continue;
            logLine("order_ended", soldier, zone, "front_moved");
            --pending[zone->getObjectID()];
            zoneGarrisonProgress_.erase(id);
            doSetAttackMode(soldier, AREAGUARD);
            soldiers.push_back(soldier);
        }
    }

    // GarrisonGrowRelease: soldiers still on their way into a lot resting to grow go back to the
    // army; building-owned relocation and human orders are not ours to end. The lambda is still
    // this controller, which Player's garrisonBound admits by name.
    auto endGrowIngress = [&](const ZoneStructure* zone, const char* why) {
        int ended = 0;
        for (const Uint32 id : onTheirWay) {
            const auto* soldier = dynamic_cast<const UnitBase*>(getObject(id));
            if (!soldier || soldier->getAttackMode() != CAPTURE || soldier->getTarget() != zone
                || humanControls(soldier)) continue;
            logLine("order_ended", soldier, zone, why);
            --pending[zone->getObjectID()];
            zoneGarrisonProgress_.erase(id);
            doSetAttackMode(soldier, AREAGUARD, "updateZoneGarrisons");
            soldiers.push_back(soldier);
            ++ended;
        }
        zoneGrowStats_.ingressEnded += ended;
        return ended;
    };
    // Out after the full quiet window: every occupant, as a free soldier. Only lots below density 3
    // come here, where GarrisonHold does not apply.
    auto growRelease = [&](ZoneStructure* zone) {
        const Uint32 id = zone->getObjectID();
        const int density = zoneDensity(map, zone), crew = zone->getGarrisonSize();
        const size_t first = soldiers.size();
        for (const Uint32 occupant : zone->getGarrison())
            if (const auto* unit = dynamic_cast<const UnitBase*>(getObject(occupant))) soldiers.push_back(unit);
        const int out = zone->evacuateGarrison(false, 0);
        soldiers.erase(std::remove_if(soldiers.begin() + first, soldiers.end(), [](const UnitBase* unit) {
            return !unit->isActive() || !unit->isRespondable() || unit->getHealth() <= 0;
        }), soldiers.end());
        const int ended = endGrowIngress(zone, "grow_release");
        zoneGrowResting_[id] = static_cast<Uint32>(crew);
        ++zoneGrowStats_.releases;
        zoneGrowStats_.releasedMen += out;
        SDL_Log("ZONE_GARRISON: event=grow_release house=%d zone=%u density=%d crew=%d deployed=%d remaining=%d"
                " ingress_ended=%d quiet_cycles=%u cycle=%u",
            houseID, id, density, crew, out, zone->getGarrisonSize(), ended,
            now - zoneGrowQuietSince_.at(id), now);
        traceDecision("zone_garrison_grow_release", AITelemetry::Record().set("zone", id)
            .set("density", density).set("deployed", out));
    };
    // Later ingress into a lot resting quietly for the full window ends too (not on jitter).
    if (growActive) {
        for (const auto& resting : zoneGrowResting_) {
            const auto walking = pending.find(resting.first);
            if (walking == pending.end() || walking->second <= 0) continue;
            const auto* zone = dynamic_cast<const ZoneStructure*>(getObject(resting.first));
            if (zone && growQuiet(zone)) endGrowIngress(zone, "grow_resting");
        }
    }

    // Reuse quiet rear Troopers before buying more; keep one Soldier in captured lots.
    // Legacy Soldier-filled fronts also keep one fallback while Troopers take their other places.
    auto releaseQuietRear = [&] {
        if (!(wantsGarrisonTactic(force.zoneGarrison) || frontEnabled)
            || std::any_of(house->getPlayerList().begin(), house->getPlayerList().end(), [](const auto& player) {
                return dynamic_cast<const HumanPlayer*>(player.get()) != nullptr;
            })) return;
        const bool frontNeedsMen = std::any_of(front.begin(), front.end(), [&](const auto& entry) {
            return entry.second->getHealth() > 0
                && entry.second->getGarrisonSize() + pending[entry.second->getObjectID()] < entry.second->getGarrisonCapacity();
        });
        for (const StructureBase* structure : getStructureList()) {
            if (structure->getOwner() != house) continue;
            auto* zone = dynamic_cast<ZoneStructure*>(const_cast<StructureBase*>(structure));
            if (!zone || !zone->isGarrisoned() || zone->getGarrisonHouse() != house
                || zone->getHealth() <= 0 || zoneGarrisonAttacks_.count(zone->getObjectID())) continue;
            const bool captured = zone->getGarrisonOriginalOwner() >= 0;
            if (captured && !frontEnabled) continue;
            int soldiersInside = 0;
            bool foreign = false;
            for (Uint32 id : zone->getGarrison()) {
                const auto* unit = dynamic_cast<const UnitBase*>(getObject(id));
                if (!unit) continue;
                foreign |= unit->getOwner() != house;
                soldiersInside += int(unit->getItemID() == Unit_Soldier);
            }
            // GarrisonGrowRelease owns every release of a lot the house built itself below density 3:
            // out after the full quiet window, otherwise in. GarrisonHold never applies there; it keeps
            // only density 3. A captured lot keeps the rules below: emptying it would hand it back.
            // A lot captured empty from outside is permanent but still not built here.
            const bool builtHere = !captured && !QuantBotInternal::capturedZone(zone);
            const int density = zoneDensity(map, zone);
            if (growActive && builtHere && !foreign && density < kGrowTopDensity) {
                if (growQuiet(zone)) growRelease(zone);
                continue;
            }
            const bool isFront = atTheFront(zone);
            // GarrisonHold far from the enemy: a density-3 lot the house built, with nobody hostile
            // within GarrisonHoldRadius (so not a front lot either), gives its crew back.
            const bool holdFar = !foreign && density == kHoldDensity && farFromEnemy(zone);
            const bool growKeeps = growActive && builtHere && !foreign && density >= kGrowTopDensity && !holdFar;
            const bool upgrade = frontEnabled && isFront && soldiersInside > 1;
            if (foreign || (isFront && !upgrade)) continue;
            const bool threatened = enemyNear(zone, kReleaseRadius);
            if (threatened) continue;
            const int keep = captured || upgrade ? 1 : 0;
            if (zone->getGarrisonSize() <= keep) {
                if (frontEnabled && frontNeedsMen && captured && !isFront && soldiersInside == 0
                    && !holdKeeps(force.garrisonHold, map, zone, true) && orders < kMaxOrdersPerPass
                    && pending[zone->getObjectID()] == 0) {
                    const UnitBase* relief = nullptr;
                    FixPoint distance = FixPt_MAX;
                    for (const auto* man : soldiers) {
                        if (man->getItemID() != Unit_Soldier) continue;
                        const FixPoint candidate = blockDistance(man->getLocation(), zone->getClosestPoint(man->getLocation()));
                        if (candidate >= distance || !available(man) || !zone->mayEnterGarrison(man)) continue;
                        relief = man;
                        distance = candidate;
                    }
                    if (relief) order(relief, zone, "front_relief");
                }
                continue;
            }
            if (growKeeps && keep == 0) {
                noteGrowKept(0, zone);
                continue;
            }
            // GarrisonHold (Stefan: "dont give up a level 3 density garrison. others u can give up").
            if (holdKeeps(force.garrisonHold, map, zone, !holdFar)) {
                recordZoneGarrisonHoldBlocked(zone, upgrade);
                continue;
            }
            std::array<Uint32, DuneCity::ZoneGarrison::kMaxCapacity> occupants{};
            int count = 0;
            if (frontEnabled)
                for (Uint32 id : zone->getGarrison()) occupants[count++] = id;
            const int out = zone->evacuateGarrison(false, keep);
            for (int i = 0; i < count; ++i) {
                const auto* unit = dynamic_cast<const UnitBase*>(getObject(occupants[i]));
                if (unit && unit->isActive() && unit->isRespondable() && unit->getHealth() > 0) {
                    soldiers.push_back(unit);
                    SDL_Log("ZONE_GARRISON: event=front_relocate house=%d unit=%u item=%d zone=%u cycle=%u",
                        houseID, unit->getObjectID(), unit->getItemID(), zone->getObjectID(), now);
                }
            }
            if (holdFar) {
                SDL_Log("ZONE_GARRISON: event=hold_far_release house=%d zone=%u density=%d deployed=%d"
                        " remaining=%d radius=%d cycle=%u",
                    houseID, zone->getObjectID(), density, out, zone->getGarrisonSize(), force.garrisonHoldRadius, now);
            }
            SDL_Log("ZONE_GARRISON: event=release house=%d zone=%u deployed=%d ai_only=1 cycle=%u",
                houseID, zone->getObjectID(), out, now);
            traceDecision("zone_garrison_release", AITelemetry::Record().set("zone", zone->getObjectID())
                .set("deployed", out));
        }
    };
    if (frontEnabled) releaseQuietRear();

    // One Trooper in every threatened shelter before anyone receives a second responder.
    if (wantsGarrisonTactic(force.zoneGarrison) || wantsGarrisonTactic(force.zoneGarrisonReinforce)) {
        for (const auto& [negPoints, id] : ranked) {
            if (orders >= kMaxOrdersPerPass) break;
            if (const auto* responder = rushZoneGarrison(zones[id])) {
                used.push_back(responder->getObjectID());
                if (responder->isActive()) ++pending[id];
                ++orders;
            }
        }
    }

    if (wantsGarrisonTactic(force.zoneGarrison)) {
        // Defence: the most threatened zones first, the nearest free soldiers into them.
        for (const auto& [negPoints, id] : ranked) {
            if (orders >= kMaxOrdersPerPass) break;
            ZoneStructure* zone = zones[id];
            if (!hasOpenSide(map, zone, planningOccupancy())) continue;
            const int want = std::min(zone->getGarrisonCapacity(), (-negPoints + 1) / 2);
            int have = zone->getGarrisonSize() + pending[id];
            while (have < want && orders < kMaxOrdersPerPass) {
                const UnitBase* best = nearest(zone, kResponderRadius, false);
                if (best == nullptr) break;
                order(best, zone, "defend");
                ++have;
            }
        }
    }

    // GarrisonGrowRelease: contact within 12 tiles of a resting lot sends its crew back at once.
    if (growActive) {
        for (const auto& [id, crew] : zoneGrowResting_) {
            if (orders >= kMaxOrdersPerPass) break;
            const auto* zone = dynamic_cast<const ZoneStructure*>(getObject(id));
            if (!zone || zone->getHealth() <= 0 || !hasOpenSide(map, zone, planningOccupancy()) || !growContact(zone)) continue;
            // Stefan: "density 3 = 5, density 2 = 3, density 1 = 1, density 0 (houses) = 0": the crew
            // comes back only to the places the resting lot has now.
            const int want = std::min(static_cast<int>(crew), zone->getGarrisonCapacity());
            int have = zone->getGarrisonSize() + pending[id];
            while (have < want && orders < kMaxOrdersPerPass) {
                const UnitBase* best = nearest(zone, kRushResponderRadius, false);
                if (best == nullptr) break;
                order(best, zone, "grow_return");
                ++zoneGrowStats_.returnOrders;
                ++have;
            }
        }
    }

    // Reinforce: Troopers fill garrisons of ours enemies close on, up to the zone's live capacity.
    if (wantsGarrisonTactic(force.zoneGarrisonReinforce)) {
        for (const auto& [negPoints, id] : ranked) {
            if (orders >= kMaxOrdersPerPass) break;
            ZoneStructure* zone = zones[id];
            if (!zone->isGarrisoned() || zone->getGarrisonHouse() != house || !hasOpenSide(map, zone, planningOccupancy())) continue;
            int have = zone->getGarrisonSize() + pending[id];
            while (have < zone->getGarrisonCapacity() && orders < kMaxOrdersPerPass) {
                const UnitBase* best = nearest(zone, kReinforceRadius, true);
                if (best == nullptr) break;
                order(best, zone, "reinforce");
                ++have;
            }
        }
    }

    // Front-line defence must not consume the only infantry capable of reaching enemy lots.
    // Give a bounded number real capture missions before filling every additional front slot;
    // existing defence/wave/human/repair claims remain protected by nearest()/available().
    const bool captureTake = wantsGarrisonTactic(force.zoneGarrison);
    const bool captureRaid = wantsGarrisonTactic(force.zoneCaptureRaid);
    const bool captureChain = wantsGarrisonTactic(force.zoneCaptureChain);
    const bool captureEnabled = captureTake || captureRaid || captureChain;
    const int captureTarget = frontEnabled && captureEnabled
        ? std::min({kCaptureTrooperReserve, std::max(1, healthyTroopers / 5),
            static_cast<int>(targets.size() + rememberedTargets.size())}) : 0;
    const int captureReach = captureChain ? kChainResponderRadius : captureRaid ? kRaidRadius : kOffenceRadius;
    while (captureTroopers < captureTarget && orders < kMaxOrdersPerPass) {
        const UnitBase* best = nullptr;
        const ZoneStructure* destination = nullptr;
        FixPoint closest = FixPt_MAX;
        const char* mission = nullptr;
        const auto reservedEnd = captureDestinations.begin() + std::min(captureTroopers, kCaptureTrooperReserve);
        for (const auto* target : targets) {
            // A house offers no garrison place, yet one capturer may take it: this offence
            // reservation books max(1, places) and is never counted as garrison room.
            if (target->getOwner()->getTeamID() == team || target->isGarrisoned()
                || pending[target->getObjectID()] >= std::max(1, target->getGarrisonCapacity())
                || std::find(captureDestinations.begin(), reservedEnd, target->getObjectID()) != reservedEnd) continue;
            // One Trooper can support an already travelling Soldier, without overbooking the lot.
            const auto* man = nearest(target, captureReach, true, fieldPoolSize);
            if (!man) continue;
            const FixPoint distance = blockDistance(man->getLocation(), target->getClosestPoint(man->getLocation()));
            if (distance >= closest) continue;
            const char* why = nullptr;
            if (captureTake && distance <= kOffenceRadius) {
                why = "take";
            } else if (captureRaid && distance <= kRaidRadius) {
                const bool guarded = enemyNear(target, kRaidGuardRadius)
                    || std::any_of(enemyTurrets.begin(), enemyTurrets.end(), [&](Coord turret) {
                    return withinZoneRadius(target, turret, kRaidTurretRadius);
                });
                if (!guarded) why = "raid";
            }
            if (!why && captureChain) why = "chain";
            if (!why) continue;
            best = man; destination = target; closest = distance; mission = why;
        }
        if (!best) break;
        order(best, destination, mission);
        if (best->getAttackMode() == CAPTURE && best->getTarget() == destination) {
            logLine("capture_reserved", best, destination, mission);
            captureDestinations[captureTroopers] = destination->getObjectID();
            ++captureTroopers;
        }
    }
    if (honest && !rememberedTargets.empty()
        && (captureEnabled || wantsGarrisonTactic(force.zoneCaptureLevy))) {
        // One uncertain place per retained public zone type. Recon reserves its crew before the
        // front fills other places; native capture is submitted only after fresh reacquisition.
        const int reach = wantsGarrisonTactic(force.zoneCaptureLevy) ? kLevyRadius : captureReach;
        for (const auto* c : rememberedTargets) {
            if (orders >= kMaxOrdersPerPass) break;
            if (pending[c->id] > 0) continue;
            const UnitBase* best = nullptr;
            FixPoint distance = FixPt_MAX;
            if (!captureTake && !captureChain && !wantsGarrisonTactic(force.zoneCaptureLevy)) {
                const auto near = [&](Coord at, int radius) {
                    const Coord p(std::clamp(at.x, c->location.x, c->location.x + c->size.x - 1),
                                  std::clamp(at.y, c->location.y, c->location.y + c->size.y - 1));
                    return blockDistance(at, p) <= radius;
                };
                if (std::any_of(knownFighters.begin(), knownFighters.end(), [&](const auto* enemy) {
                        return near(enemy->location, kRaidGuardRadius);
                    }) || std::any_of(enemyTurrets.begin(), enemyTurrets.end(), [&](Coord at) {
                        return near(at, kRaidTurretRadius);
                    })) continue;
            }
            for (const auto* unit : soldiers) {
                // With the front on, a Trooper walks only as part of the capture reserve.
                if (!available(unit) || !unit->canCaptureStructures()
                    || (frontEnabled && unit->getItemID() == Unit_Trooper && captureTroopers >= captureTarget)) continue;
                const Coord from = unit->getLocation();
                const Coord at(std::clamp(from.x, c->location.x, c->location.x + c->size.x - 1),
                               std::clamp(from.y, c->location.y, c->location.y + c->size.y - 1));
                const auto d = blockDistance(from, at);
                if (d <= reach && (d < distance || (d == distance && unit->getObjectID() < best->getObjectID()))) {
                    best = unit; distance = d;
                }
            }
            if (!best) continue;
            // The remembered origin tile names the walk, so later passes keep it as on its way.
            doMove2Pos(best, c->location.x, c->location.y, true);
            used.push_back(best->getObjectID()); ++pending[c->id]; ++orders;
            if (best->getItemID() == Unit_Trooper) ++captureTroopers;
            traceDecision("zone_garrison_recon", AITelemetry::Record().set("unit", best->getObjectID())
                .set("zone", c->id).set("x", c->location.x).set("y", c->location.y).set("uncertain_capacity", 1));
        }
    }

    // Cover every empty front lot before filling a second place anywhere. Troopers have first
    // claim; one Soldier is the fallback, leaving the remaining places for newly trained Troopers.
    // Each lot offers only its live density's places, never pending orders beyond them.
    const int frontReach = map.getSizeX() + map.getSizeY();
    for (int level = 1; level <= DuneCity::ZoneGarrison::kMaxCapacity && orders < kMaxOrdersPerPass; ++level) {
        for (const auto& [distance, zone] : front) {
            if (orders >= kMaxOrdersPerPass) break;
            if (zone->getHealth() <= 0 || !hasOpenSide(map, zone, planningOccupancy()) || level > zone->getGarrisonCapacity()) continue;
            const int have = zone->getGarrisonSize() + pending[zone->getObjectID()];
            if (have >= level) continue;
            if (growRests(zone)) {
                if (have == level - 1) noteGrowKept(1, zone);
                continue;
            }
            const UnitBase* best = nearest(zone, frontReach, true);
            if (!best && level == 1) best = nearest(zone, frontReach, false);
            if (best) order(best, zone, "front");
        }
    }

    // Fund missing front places and the capture reserve, even when InfantryInMix's ordinary
    // quota is satisfied. A full front still needs a field capturer; count queued deliveries
    // and unassigned Troopers once so neither requirement is bought twice.
    if (frontEnabled && !front.empty() && !house->isGroundUnitLimitReached()) {
        int frontVacancies = 0, availableTroopers = 0, queuedTroopers = 0;
        for (const auto& [distance, zone] : front) {
            if (zone->getHealth() <= 0 || !hasOpenSide(map, zone, planningOccupancy())) continue;
            if (growRests(zone)) {
                noteGrowKept(2, zone);
                continue;
            }
            frontVacancies += std::max(0, zone->getGarrisonCapacity()
                - zone->getGarrisonSize() - pending[zone->getObjectID()]);
        }
        for (const auto* soldier : soldiers)
            if (soldier->getItemID() == Unit_Trooper && available(soldier)) ++availableTroopers;
        for (const auto* structure : getStructureList()) {
            if (structure->getOwner() != house || structure->getItemID() != Structure_WOR) continue;
            for (const auto& item : static_cast<const BuilderBase*>(structure)->getProductionQueue())
                if (item.itemID == Unit_Trooper || item.itemID == Unit_Troopers)
                    queuedTroopers += DuneCity::InfantrySquad::orderSize(item.itemID);
        }
        const int captureDeficit = std::max(0, captureTarget - captureTroopers);
        int deficit = std::max(0, frontVacancies + captureDeficit - availableTroopers - queuedTroopers);
        zoneFrontTrooperDemand_ = deficit;
        int spendable = std::max(0, house->getCredits() - kFrontCashReserve);
        for (const auto* structure : getStructureList()) {
            if (deficit <= 0) break;
            if (structure->getOwner() != house || structure->getItemID() != Structure_WOR) continue;
            const auto* wor = static_cast<const BuilderBase*>(structure);
            if (wor->getProductionQueueSize() || wor->isUpgrading() || !campaignAvailableToBuild(wor, Unit_Trooper)) continue;
            const Uint32 item = infantryOrderFor(wor, Unit_Trooper);
            const int price = purchasePrice(wor, item);
            if (price <= 0 || price > spendable || wor->isUnitLimitReached(item)) continue;
            const int before = wor->getProductionQueueSize();
            doProduceItem(wor, item);
            if (wor->getProductionQueueSize() <= before) continue;
            const int men = DuneCity::InfantrySquad::orderSize(item);
            SDL_Log("ZONE_GARRISON: event=front_train house=%d wor=%u item=%u men=%d deficit=%d"
                    " capture_need=%d price=%d credits=%d cycle=%u",
                houseID, wor->getObjectID(), item, men, deficit, captureDeficit, price, house->getCredits(), now);
            deficit -= men;
            spendable -= price;
        }
    }

    // Preserve the original ZoneGarrison-only ordering when the front tactic is off.
    if (!frontEnabled) releaseQuietRear();

    // Bounded diagnostic census of the real state, including blockers and troops not available to
    // this controller. This distinguishes a quiet persistent front from orders that never arrive.
    if (zoneFrontLastLogCycle_ == std::numeric_limits<Uint32>::max()
        || now - zoneFrontLastLogCycle_ >= Uint32(MILLI2CYCLES(60000))) {
        zoneFrontLastLogCycle_ = now;
        int ownZones = 0, occupied = 0, accessible = 0, damaged = 0, blocked = 0, capacity = 0;
        int troopersFront = 0, troopersRear = 0, troopersFree = 0, troopersCombat = 0;
        int totalTroopers = 0, troopersPending = 0, pendingFront = 0;
        for (const auto* structure : getStructureList()) {
            if (structure->getOwner() != house) continue;
            const auto* zone = dynamic_cast<const ZoneStructure*>(structure);
            if (!zone) continue;
            ++ownZones;
            const bool isFront = atTheFront(zone);
            if (isFront) {
                occupied += int(zone->isGarrisoned());
                pendingFront += pending[zone->getObjectID()];
                if (zone->getHealth() < zone->getMaxHealth()) ++damaged;
                if (!hasOpenSide(map, zone, planningOccupancy())) ++blocked;
                else { ++accessible; capacity += zone->getGarrisonCapacity(); }
            }
            for (const Uint32 id : zone->getGarrison()) {
                const auto* unit = dynamic_cast<const UnitBase*>(getObject(id));
                if (unit && unit->getOwner() == house && unit->getItemID() == Unit_Trooper)
                    ++(isFront ? troopersFront : troopersRear);
            }
        }
        for (const auto* unit : getUnitList()) {
            if (unit->getOwner() != house || unit->getItemID() != Unit_Trooper || unit->getHealth() <= 0) continue;
            ++totalTroopers;
            if (!unit->isActive()) continue;
            if (unit->getAttackMode() == CAPTURE) {
                const auto* zone = dynamic_cast<const ZoneStructure*>(unit->getTarget());
                if (zone && atTheFront(zone)) ++troopersPending;
            } else if (unit->isAttackMoving() || unit->getAttackPos().isValid()
                || unitRole(unit, {UnitRole::Defence, UnitRole::Wave}) != UnitRole::Free
                || (unit->getTarget() && unit->getTarget()->getOwner()->getTeamID() != team)) ++troopersCombat;
            else if (unit->isRespondable() && available(unit)) ++troopersFree;
        }
        const int reserved = std::max(0, totalTroopers - troopersFront - troopersRear
            - troopersFree - troopersCombat - troopersPending);
        SDL_Log("ZONE_FRONT_STATUS: house=%d enabled=%d zones=%d front=%zu occupied=%d accessible=%d"
                " damaged=%d blocked=%d troopers_front=%d troopers_rear=%d troopers_free=%d"
                " troopers_combat=%d troopers_reserved=%d troopers_pending=%d pending=%d capacity=%d"
                " capture_active=%d capture_target=%d enemy_unseen=%d cycle=%u",
            houseID, int(frontEnabled), ownZones, front.size(), occupied, accessible, damaged, blocked,
            troopersFront, troopersRear, troopersFree, troopersCombat, reserved, troopersPending,
            pendingFront, capacity, captureTroopers, captureTarget, int(enemyBuildings.empty()), now);
        if (force.garrisonGrowRelease)
            SDL_Log("ZONE_GROW_STATUS: house=%d active=%d hold=%d tracked=%zu resting=%zu releases=%llu"
                    " released_men=%llu ingress_ended=%llu returns=%llu density3_holds=%llu"
                    " refill_suppressed=%llu demand_suppressed=%llu complete=%llu cycle=%u",
                houseID, int(growActive), int(force.garrisonHold), zoneGrowQuietSince_.size(), zoneGrowResting_.size(),
                static_cast<unsigned long long>(zoneGrowStats_.releases),
                static_cast<unsigned long long>(zoneGrowStats_.releasedMen),
                static_cast<unsigned long long>(zoneGrowStats_.ingressEnded),
                static_cast<unsigned long long>(zoneGrowStats_.returnOrders),
                static_cast<unsigned long long>(zoneGrowStats_.kept[0]),
                static_cast<unsigned long long>(zoneGrowStats_.kept[1]),
                static_cast<unsigned long long>(zoneGrowStats_.kept[2]),
                static_cast<unsigned long long>(zoneGrowStats_.complete), now);
    }

    // Offence on the way: a soldier passing an empty enemy zone takes it (one soldier a zone a pass).
    if (wantsGarrisonTactic(force.zoneGarrison)) {
        for (const UnitBase* soldier : soldiers) {
            if (orders >= kMaxOrdersPerPass) break;
            if (!available(soldier) || (frontEnabled && soldier->getItemID() == Unit_Trooper)) continue;
            const Coord at = soldier->getLocation();
            const ZoneStructure* best = nullptr;
            FixPoint bestDistance = FixPt_MAX;
            if (honest) {
                for (const auto* zone : targets) {
                    if (pending[zone->getObjectID()] > 0 || !mayTake(zone, soldier)) continue;
                    const auto distance = blockDistance(at, zone->getClosestPoint(at));
                    if (distance <= kOffenceRadius && (distance < bestDistance
                        || (distance == bestDistance && zone->getObjectID() < best->getObjectID()))) {
                        best = zone; bestDistance = distance;
                    }
                }
                if (best) order(soldier, best, "take");
                continue;
            }
            for (int y = at.y - kOffenceRadius; y <= at.y + kOffenceRadius; ++y) {
                for (int x = at.x - kOffenceRadius; x <= at.x + kOffenceRadius; ++x) {
                    const ZoneStructure* zone = zoneOnTile(map, x, y);
                    if (zone == nullptr || zone->getOwner()->getTeamID() == team || zone->isGarrisoned()
                        || pending[zone->getObjectID()] > 0 || !zone->isVisible(team)
                        || !mayEnterOrCapture(zone, soldier) || !hasOpenSide(map, zone)) continue;
                    const FixPoint distance = blockDistance(at, zone->getClosestPoint(at));
                    if (distance > kOffenceRadius) continue;
                    if (distance < bestDistance || (distance == bestDistance && zone->getObjectID() < best->getObjectID())) {
                        best = zone;
                        bestDistance = distance;
                    }
                }
            }
            if (best != nullptr) order(soldier, best, "take");
        }
    }

    // Each target's nearest free soldier within RADIUS (lower ids on ties), nearest pairs first,
    // one soldier a zone. SOLDIERONLY keeps Troopers in the army (the levy is Soldiers).
    auto dispatch = [&](const std::vector<const ZoneStructure*>& candidates, int radius, bool soldierOnly,
                        const char* why) {
        struct Pair { FixPoint distance; Uint32 zone; Uint32 unit; const ZoneStructure* z; const UnitBase* u; };
        std::vector<Pair> pairs;
        for (const ZoneStructure* zone : candidates) {
            if (pending[zone->getObjectID()] > 0) continue;
            for (const UnitBase* soldier : soldiers) {
                if (soldierOnly && soldier->getItemID() != Unit_Soldier) continue;
                const Coord at = soldier->getLocation();
                if (!withinZoneBounds(zone, at, radius)) continue;
                const FixPoint distance = blockDistance(at, zone->getClosestPoint(at));
                if (distance > radius || !available(soldier) || !mayTake(zone, soldier)) continue;
                pairs.push_back({distance, zone->getObjectID(), soldier->getObjectID(), zone, soldier});
            }
        }
        std::sort(pairs.begin(), pairs.end(), [](const Pair& a, const Pair& b) {
            if (a.distance != b.distance) return a.distance < b.distance;
            if (a.zone != b.zone) return a.zone < b.zone;
            return a.unit < b.unit;
        });
        for (const Pair& pair : pairs) {
            if (orders >= kMaxOrdersPerPass) break;
            if (pending[pair.zone] > 0 || !available(pair.u)) continue;
            order(pair.u, pair.z, why);
        }
    };

    // Chain: the next empty enemy zone across the street from a zone we hold (own or captured),
    // block by block: each zone taken becomes the next starting point.
    if (wantsGarrisonTactic(force.zoneCaptureChain) && !targets.empty()) {
        std::vector<const ZoneStructure*> held;
        for (const StructureBase* structure : getStructureList()) {
            if (structure->getOwner() != house) continue;
            if (const auto* zone = dynamic_cast<const ZoneStructure*>(structure)) held.push_back(zone);
        }
        std::vector<std::pair<int, const ZoneStructure*>> frontier;
        for (const ZoneStructure* zone : targets) {
            if (pending[zone->getObjectID()] > 0) continue;
            const Coord at = zone->getLocation();
            int closest = INT_MAX;
            for (const ZoneStructure* own : held) {
                // tenths() of a distance of at least the gap is at least ten gaps: a lot that far
                // away cannot lower CLOSEST, so only nearer lots need the exact distance.
                if (closest != INT_MAX && 10 * footprintGap(own, at) >= closest) continue;
                closest = std::min(closest, tenths(blockDistance(at, own->getClosestPoint(at))));
            }
            if (closest != INT_MAX) frontier.emplace_back(closest, zone);
        }
        std::sort(frontier.begin(), frontier.end(), [](const auto& a, const auto& b) {
            return a.first != b.first ? a.first < b.first : a.second->getObjectID() < b.second->getObjectID();
        });
        std::vector<const ZoneStructure*> next;
        for (const auto& item : frontier) {
            if (next.size() >= size_t(kChainFrontier)) break;
            next.push_back(item.second);
        }
        dispatch(next, kChainResponderRadius, frontEnabled, "chain");
    }

    // Raid: empty enemy zones with no enemy that can fight or capture near, and no turret.
    if (wantsGarrisonTactic(force.zoneCaptureRaid)) {
        std::vector<const ZoneStructure*> unguarded;
        for (const ZoneStructure* zone : targets) {
            bool guarded = enemyNear(zone, kRaidGuardRadius);
            for (const Coord& turret : enemyTurrets) {
                if (guarded) break;
                guarded = withinZoneRadius(zone, turret, kRaidTurretRadius);
            }
            if (!guarded) unguarded.push_back(zone);
        }
        dispatch(unguarded, kRaidRadius, frontEnabled, "raid");
    }

    // Levy: keep kLevySoldiers Soldiers in training at the Barracks while enemy zones are there
    // to take, and walk every free Soldier into the nearest one.
    if (wantsGarrisonTactic(force.zoneCaptureLevy) && (!targets.empty() || !rememberedTargets.empty())) {
        int levy = 0;
        for (const UnitBase* unit : getUnitList()) {
            if (unit->getOwner() == house && unit->getItemID() == Unit_Soldier && unit->getHealth() > 0) ++levy;
        }
        for (const StructureBase* structure : getStructureList()) {
            if (levy >= kLevySoldiers) break;
            if (structure->getOwner() != house || structure->getItemID() != Structure_Barracks) continue;
            const auto* barracks = static_cast<const BuilderBase*>(structure);
            if (barracks->getProductionQueueSize() > 0 || barracks->isUpgrading()
                || !barracks->isAvailableToBuild(Unit_Soldier)) continue;
            // The same strict policy includes the effective city option, even when the Config bit is off.
            const Uint32 item = infantryOrderFor(barracks, Unit_Soldier);
            const int price = purchasePrice(barracks, item);
            if (house->getCredits() < price + kLevyCashReserve || !infantryCapAdmits(barracks, item)) continue;
            doProduceItem(barracks, item);
            const int men = DuneCity::InfantrySquad::orderSize(item);
            levy += men;
            SDL_Log("ZONE_GARRISON: event=levy_train house=%d barracks=%u soldiers=%d price=%d item=%u men=%d credits=%d cycle=%u",
                    houseID, barracks->getObjectID(), levy, price, item, men, house->getCredits(), now);
            traceDecision("zone_capture_levy_train", AITelemetry::Record().set("barracks", barracks->getObjectID())
                .set("soldiers", levy).set("credits", house->getCredits()));
        }
        dispatch(targets, kLevyRadius, true, "levy");
    }
}
