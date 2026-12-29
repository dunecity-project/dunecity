/*
 *  This file is part of Dune Legacy.
 *
 *  Dune Legacy is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 2 of the License, or
 *  (at your option) any later version.
 *
 *  Dune Legacy is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 *  GNU General Public License for more details.
 *
 *  You should have received a copy of the GNU General Public License
 *  along with Dune Legacy.  If not, see <http://www.gnu.org/licenses/>.
 */

// QuantBot ground army: base defence, waves and hunts, posture, assembly and regrouping, colony
// guards, squads and the per-unit controller pass.

#include "QuantBotInternal.h"

#include <FormationOrders.h>
#include <players/AgentSeat.h>
#include <units/SandWorm.h>

#include <tuple>

using QuantBotInternal::mobileCombatItem;

namespace QuantBotInternal {
/// Mobile combat units only. Transports, workers, builders, saboteurs, worms and
/// ambient traffic are excluded from every strength, loss and kill figure used by
/// the army posture machine, so a lost harvester or a downed carryall is economic
/// news rather than a reason for the whole house to change posture.
bool mobileCombatItem(Uint32 item) {
    if (!isUnit(item) || isAmbientUnit(item) || isCarryallUnit(item)) return false;
    if (isHarvesterLikeUnit(item)) return false;
    return item != Unit_MCV && item != Unit_Sandworm && item != Unit_Saboteur
        && item != Unit_Frigate;
}
} // namespace QuantBotInternal

namespace {
/// The real production/economy cores VanillaCoreDefence protects: refineries and combat factories.
bool vanillaDefenceCore(Uint32 item) {
    return item == Structure_Refinery || item == Structure_LightFactory || item == Structure_HeavyFactory
        || item == Structure_HighTechFactory || item == Structure_Barracks || item == Structure_WOR;
}
/// Live value: purchase price times remaining health share, never below one credit.
int liveValue(const ObjectBase* object) {
    const int price = currentGame->objectData.data[object->getItemID()][object->getProductionHouseID()].price;
    return std::max(1, (FixPoint(std::max(0, price)) * object->getHealth() / object->getMaxHealth()).lround());
}
/// A held zone threatens with the live value of its crew, not its own price (a 100-credit lot can
/// hold five Troopers); 0 for any other contact.
int garrisonCrewValue(const ObjectBase* contact) {
    const auto* zone = contact && contact->isAStructure() ? dynamic_cast<const ZoneStructure*>(contact) : nullptr;
    if (!zone) return 0;
    int crew = 0;
    for (const Uint32 id : zone->getGarrison())
        if (const auto* unit = currentGame->getObjectManager().getObject(id); unit && unit->getHealth() > 0)
            crew += liveValue(unit);
    return crew;
}

bool knownTerrainAttackReachable(const QuantBotKnowledge::Contact& seeker, const ObjectBase& target, const Map& map) {
    if (isFlyingUnit(seeker.item) || isInfantryUnit(seeker.item) || seeker.item == Unit_Sandworm) return true;
    const Coord from = seeker.location, goal = target.getClosestPoint(from);
    if (!map.tileExists(from) || !map.tileExists(goal)) return false;
    if (blockDistance(from, goal) <= seeker.range) return true;
    const int region = map.vehicleStartRegion(from);
    if (!region) return false;
    if (map.vehicleTerrainRegion(goal) == region) return true;
    const Coord origin = target.getLocation();
    const Coord size = target.isAStructure() ? static_cast<const StructureBase&>(target).getStructureSize() : Coord(1, 1);
    for (int y = std::max(0, origin.y - seeker.range); y < std::min(map.getSizeY(), origin.y + size.y + seeker.range); ++y)
        for (int x = std::max(0, origin.x - seeker.range); x < std::min(map.getSizeX(), origin.x + size.x + seeker.range); ++x)
            if (map.vehicleTerrainRegion(Coord(x, y)) == region
                && blockDistance(Coord(x, y), target.getClosestPoint(Coord(x, y))) <= seeker.range) return true;
    return false;
}
} // namespace

Coord QuantBot::knownObjectivePoint(const QuantBotKnowledge::Contact& contact, Coord from) {
    return Coord(std::clamp(from.x, contact.location.x, contact.location.x + contact.size.x - 1),
                 std::clamp(from.y, contact.location.y, contact.location.y + contact.size.y - 1));
}

bool QuantBot::knownObjectiveReachable(const UnitBase* unit, const QuantBotKnowledge::Contact& contact) const {
    if (!unit || !unit->isAGroundUnit() || unit->crossesMountains()) return true;
    const Coord from = unit->getLocation(), goal = knownObjectivePoint(contact, from);
    if (!getMap().tileExists(from) || !getMap().tileExists(goal)) return false;
    const int range = unit->getWeaponRange();
    if (blockDistance(from, goal) <= range) return true;
    const int region = getMap().vehicleStartRegion(from);
    if (!region) return false;
    if (getMap().vehicleTerrainRegion(goal) == region) return true;
    for (int y = std::max(0, contact.location.y - range);
         y < std::min(getMap().getSizeY(), contact.location.y + contact.size.y + range); ++y)
        for (int x = std::max(0, contact.location.x - range);
             x < std::min(getMap().getSizeX(), contact.location.x + contact.size.x + range); ++x)
            if (getMap().vehicleTerrainRegion(Coord(x, y)) == region
                && blockDistance(Coord(x, y), knownObjectivePoint(contact, Coord(x, y))) <= range) return true;
    return false;
}

bool QuantBot::armyPlanningPassable(const UnitBase* unit, Coord at) const {
    if (!honestEnemyKnowledgeActive()) return unit->canPass(at.x, at.y);
    if (!getMap().tileExists(at)) return false;
    const auto* tile = getMap().getTile(at);
    return unit->isAFlyingUnit() || ((!tile->isMountain() || unit->crossesMountains())
        && !planningHasStructure(tile) && (at == unit->getLocation() || !planningHasGroundObject(tile)));
}
bool QuantBot::planningSpiceBloom(Coord at) const {
    if (!honestEnemyKnowledgeActive()) return getMap().getTile(at)->isSpiceBloom();
    const auto& blooms=knownEnemyKnowledge().observedBlooms();
    const auto found=blooms.find({at.y,at.x});
    return found!=blooms.end() && !found->second;
}

bool QuantBot::armyPlanningRoad(Coord at) const {
    const auto* tile=getMap().getTile(at);
    if (!honestEnemyKnowledgeActive()) return tile->isRoad();
    const int owner=tile->getOwner();
    const bool allied=owner>=0 && owner<NUM_HOUSES && getHouse(owner)
        && getHouse(owner)->getTeamID()==getHouse()->getTeamID();
    return (allied || (tile->isExploredByTeam(getHouse()->getTeamID())
        && !tile->isFoggedByTeam(getHouse()->getTeamID()))) && tile->isRoad();
}


const ObjectBase* QuantBot::observedArmyTarget(const UnitBase* unit) const {
    const auto* target = unit ? unit->getTarget() : nullptr;
    return target && currentlyObserves(target, getHouse()->getTeamID()) ? target : nullptr;
}

const QuantBotKnowledge::Contact* QuantBot::knownOffensiveObjective(const UnitBase* unit, int team,
                                                                   int house, int group) const {
    const QuantBotKnowledge::Contact* chosen = nullptr;
    int64_t best = std::numeric_limits<int64_t>::max();
    for (const auto& [id, contact] : knownEnemyKnowledge().contacts) {
        if (!QuantBotKnowledge::retained(contact, getGameCycleCount())
            || !QuantBotKnowledge::hostile(contact, *currentGame, getHouse()->getTeamID())) continue;
        const auto* owner = getHouse(contact.owner);
        if (!owner || owner->isNatives() || (team >= 0 && owner->getTeamID() != team)
            || (house >= 0 && contact.owner != house)) continue;
        if (contact.structure) {
            switch (contact.item) {
                case Structure_Wall: case Structure_Slab1: case Structure_Slab4: case Structure_Road:
                case Structure_PowerLine: case Structure_Park: continue;
                default: break;
            }
        } else if (!contact.groundFighter) continue;
        int64_t score = unit ? blockDistance(unit->getLocation(), contact.location).lround() : id;
        if (group >= 0) {
            score *= 10;
            if (difficulty >= Difficulty::Hard && group > 0
                && (contact.item == Structure_Refinery || contact.item == Structure_HeavyFactory)) score -= 100;
            if (difficulty == Difficulty::Brutal && group > 0)
                score += (contact.owner + getHouse()->getHouseID() + group) % 3 * 30;
        } else if (contact.item == Structure_Refinery || contact.item == Structure_HeavyFactory
            || contact.item == Structure_ConstructionYard) score -= 20;
        if (!contact.structure) score += 1000000;
        if (score>=best || !knownObjectiveReachable(unit,contact)) continue;
        best=score; chosen=&contact;
    }
    return chosen;
}

bool QuantBot::advanceKnownObjective(const UnitBase* unit, const QuantBotKnowledge::Contact* contact, bool forced) {
    if (!defenceOrdersAllowed(unit) || !unit->isActive() || !unit->isRespondable()) return false;
    if (contact) {
        if (const auto* target = observedDefenceTarget(*contact); target && unit->canAttack(target)) {
            if (unit->getTarget() != target || unit->wasForced() != forced) doAttackObject(unit, target, forced);
            return true;
        }
    }
    // Do not restart native recon or reset its persistent cursor on every idle pass.
    if (unit->getAttackMode()==HUNT && !unit->isHuntingToward() && !unit->wasForced()) return true;
    if (contact && knownObjectiveReachable(unit,*contact)) {
        const Coord goal=contact->location;
        const auto* tile=getMap().getTile(goal);
        const auto* mission=currentGame->getQuantBotMissionAuthority().find(unit->getObjectID());
        const bool same=mission && mission->goal==goal;
        const bool failed=same && (getGameCycleCount()-mission->goalSince>=Uint32(MILLI2CYCLES(300000))
            || (!unit->isMoving() && !unit->hasPendingPathRequest() && unit->getDestination()!=goal));
        if (!failed && blockDistance(unit->getLocation(),goal)>1
            && (!tile->isExploredByTeam(getHouse()->getTeamID()) || tile->isFoggedByTeam(getHouse()->getTeamID()))) {
            if (unit->getDestination()!=goal || !unit->isHuntingToward()) doHuntToward(unit,goal.x,goal.y);
            return true;
        }
    }
    // Reached, disproved, failed or unknown: the accepted native Hunt owns bounded exploration.
    if (unit->isHuntingToward()) doSetAttackMode(unit,GUARD); // Cancel this bot's stale coordinate leg.
    if (unit->getAttackMode()!=HUNT || unit->isHuntingToward() || unit->wasForced()) doSetAttackMode(unit,HUNT);
    return true;
}

bool QuantBot::reconsiderRepairReturn(UnitBase* unit, Coord yard, bool carried) {
    if (!botConfig().force.repairReturnCheck || !getHouse()->isAI() || switchedOff()
        || !unit || unit->getOwner() != getHouse() || unit->getHealth() < unit->getMaxHealth()
        || !unit->getGuardPoint().isValid()) return false;
    if (honestEnemyKnowledgeActive() && !defenceOrdersAllowed(unit)) return false;
    constexpr int radius = 8;
    const Coord previous = unit->getGuardPoint();
    const int team = getHouse()->getTeamID();
    const auto& data = currentGame->objectData.data;
    auto power = [&](const ObjectBase* object) {
        return CombatPowerPolicy::unitPower(data[object->getItemID()][object->getProductionHouseID()].price,
            object->getHealth().lround(), object->getMaxHealth());
    };
    int64_t friendly = unit->canAttack() && mobileCombatItem(unit->getItemID()) ? power(unit) : 0;
    int64_t hostile = 0;
    const bool honest = honestEnemyKnowledgeActive();
    if (honest) for (const auto& [id, contact] : knownEnemyKnowledge().contacts) {
        if (!QuantBotKnowledge::retained(contact, getGameCycleCount()) || !contact.armed
            || !QuantBotKnowledge::hostile(contact, *currentGame, team)
            || blockDistance(previous, knownObjectivePoint(contact, previous)) > radius) continue;
        if (contact.structure && blockDistance(previous, knownObjectivePoint(contact, previous)) > contact.range) continue;
        hostile += contact.structure
            ? CombatPowerPolicy::turretPower(data[contact.item][contact.owner].price, contact.health, contact.maxHealth)
            : CombatPowerPolicy::unitPower(data[contact.item][contact.owner].price, contact.health, contact.maxHealth);
    }
    for (const auto* other : getUnitList()) {
        if (honest && other->getOwner()->getTeamID() != team) continue;
        if (other == unit || !other->isActive() || other->getHealth() <= 0 || !other->getOwner()
            || !other->canAttack() || !mobileCombatItem(other->getItemID())
            || blockDistance(previous, other->getLocation()) > radius) continue;
        if (other->getOwner()->getTeamID() == team) friendly += power(other);
        else hostile += power(other);
    }
    for (const auto* turret : getStructureList()) {
        if (honest && turret->getOwner()->getTeamID() != team) continue;
        if (!turret->isActive() || turret->getHealth() <= 0 || !turret->getOwner()
            || (turret->getItemID() != Structure_GunTurret && turret->getItemID() != Structure_RocketTurret)
            || blockDistance(previous, turret->getClosestPoint(previous)) > radius
            || blockDistance(previous, turret->getClosestPoint(previous)) > turret->getWeaponRange()) continue;
        const auto value = CombatPowerPolicy::turretPower(
            data[turret->getItemID()][turret->getProductionHouseID()].price,
            turret->getHealth().lround(), turret->getMaxHealth());
        if (turret->getOwner()->getTeamID() == team) friendly += value;
        else hostile += value;
    }
    ++repairReturnChecks;
    const bool redirect = hostile > friendly;
    Coord chosen = previous;
    if (redirect) {
        refreshTacticalDanger();
        chosen = findProtectedRallyLocation();
        if (!chosen.isValid()) chosen = yard;
        unit->setGuardPoint(chosen);
        ++repairReturnRedirects;
        if (carried) repairReturnFlights[unit->getObjectID()] = {previous, chosen};
        SDL_Log("REPAIR_RETURN: house=%d event=redirect unit=%u old_x=%d old_y=%d x=%d y=%d carried=%d",
            getHouse()->getHouseID(), unit->getObjectID(), previous.x, previous.y, chosen.x, chosen.y, int(carried));
    }
    traceDecision("repair_return_check", AITelemetry::Record().set("unit", unit->getObjectID())
        .set("redirect", redirect).set("friendly_power", friendly).set("enemy_power", hostile)
        .set("radius", radius).set("old_x", previous.x).set("old_y", previous.y)
        .set("x", chosen.x).set("y", chosen.y));
    return redirect;
}

void QuantBot::noteRepairReturnLanding(const UnitBase* unit) {
    if (!unit || unit->getOwner() != getHouse()) return;
    const auto found = repairReturnFlights.find(unit->getObjectID());
    if (found == repairReturnFlights.end()) return;
    const auto [previous, chosen] = found->second;
    const Coord landed = unit->getLocation();
    const bool met = unit->isActive() && !unit->isPickedUp()
        && blockDistance(landed, chosen) <= 3 && blockDistance(landed, previous) > 8;
    if (met) ++repairReturnLandings;
    SDL_Log("REPAIR_RETURN: house=%d event=landed unit=%u met=%d x=%d y=%d",
        getHouse()->getHouseID(), unit->getObjectID(), int(met), landed.x, landed.y);
    repairReturnFlights.erase(found);
}

QuantBot::CoreDefenceSurvey QuantBot::surveyVanillaCoreDefence() const {
    namespace Policy = QuantBotCoreDefencePolicy;
    CoreDefenceSurvey survey;
    if (!botConfig().force.vanillaCoreDefence || !vanillaFfaTuningGame()) return survey;
    survey.active = true;
    const int myTeam = getHouse()->getTeamID();
    const int house = getHouse()->getHouseID();
    const auto& data = currentGame->objectData.data;
    const bool honest = honestEnemyKnowledgeActive();
    std::vector<const QuantBotKnowledge::Contact*> knownEnemies;
    if (honest) for (const auto& [id, contact] : knownEnemyKnowledge().contacts)
        if (!contact.structure && contact.armed && mobileCombatItem(contact.item)
            && QuantBotKnowledge::retained(contact, getGameCycleCount())
            && QuantBotKnowledge::hostile(contact, *currentGame, myTeam)) knownEnemies.push_back(&contact);
    std::vector<std::pair<const UnitBase*, int>> enemies;
    for (const auto* unit : getUnitList()) {
        if (honest && unit->getOwner() != getHouse()) continue;
        if (!unit->isActive() || unit->getHealth() <= 0 || !unit->getOwner() || !unit->canAttack()
            || !mobileCombatItem(unit->getItemID())) continue;
        if (unit->getOwner() == getHouse()) {
            if (unit->isAGroundUnit()) { survey.ownValue += liveValue(unit); ++survey.ownUnits; }
        } else if (unit->getOwner()->getTeamID() != myTeam) enemies.emplace_back(unit, liveValue(unit));
    }
    if (enemies.empty() && knownEnemies.empty()) return survey;
    const bool rocketsDark = currentGame->getGameInitSettings().getGameOptions().rocketTurretsNeedPower
        && getHouse()->getProducedPower() < getHouse()->getPowerRequirement();
    for (const auto* asset : getStructureList()) {
        if (asset->getOwner() != getHouse() || asset->getHealth() <= 0 || !vanillaDefenceCore(asset->getItemID()))
            continue;
        // Aggregate per hostile team; the strongest single team is the threat.
        struct Team {
            int id{}, ground{}, air{}, groundDistance{INT32_MAX}, airDistance{INT32_MAX};
            Uint32 groundContact{NONE_ID}, airContact{NONE_ID};
        };
        std::array<Team, NUM_HOUSES> teams{};
        size_t teamCount = 0;
        const auto record = [&](int teamID, bool air, Uint32 id, int distance, int value) {
            size_t t = 0;
            while (t < teamCount && teams[t].id != teamID) ++t;
            if (t == teamCount) {
                if (teamCount == teams.size()) return;
                teams[teamCount++].id = teamID;
            }
            auto& team = teams[t];
            // Team/geometry/value were resolved from one legitimate snapshot above.
            (air ? team.air : team.ground) += value;
            int& nearest = air ? team.airDistance : team.groundDistance;
            Uint32& contact = air ? team.airContact : team.groundContact;
            if (distance < nearest || (distance == nearest && id < contact)) {
                nearest = distance;
                contact = id;
            }
        };
        if (honest) for (const auto* enemy : knownEnemies) {
            const int distance = blockDistance(enemy->location, asset->getClosestPoint(enemy->location)).lround();
            if (!Policy::inThreatBand(distance, enemy->range) || !knownTerrainAttackReachable(*enemy, *asset, getMap())) continue;
            const auto* owner = currentGame->getHouse(static_cast<HOUSETYPE>(enemy->owner));
            record(owner->getTeamID(), isFlyingUnit(enemy->item), enemy->id, distance,
                int(std::clamp<int64_t>(enemy->value, 1, std::numeric_limits<int>::max())));
        } else for (const auto& [enemy, value] : enemies) {
            const int distance = blockDistance(enemy->getLocation(), asset->getClosestPoint(enemy->getLocation())).lround();
            if (!Policy::inThreatBand(distance, enemy->getWeaponRange()) || !enemy->canAttack(asset)
                || !getMap().terrainAttackReachable(*enemy, *asset)) continue;
            record(enemy->getOwner()->getTeamID(), enemy->isAFlyingUnit(), enemy->getObjectID(), distance, value);
        }
        const Team* strongest = nullptr;
        for (size_t t = 0; t < teamCount; ++t) {
            const int64_t value = int64_t(teams[t].ground) + teams[t].air;
            const int64_t best = strongest ? int64_t(strongest->ground) + strongest->air : -1;
            if (value > best || (value == best && teams[t].id < strongest->id)) strongest = &teams[t];
        }
        if (!strongest) continue;
        CoreDefenceCore core;
        core.id = asset->getObjectID();
        core.at = asset->getLocation() + Coord(asset->getStructureSizeX()/2, asset->getStructureSizeY()/2);
        core.groundThreat = strongest->ground;
        core.airThreat = strongest->air;
        core.groundContact = strongest->groundContact;
        core.airContact = strongest->airContact;
        const Uint32 leadID = core.groundThreat >= core.airThreat ? core.groundContact : core.airContact;
        if (honest) {
            if (const auto* lead = defenceContact(leadID)) core.approach = lead->location;
        } else if (const auto* lead = getObject(leadID)) core.approach = lead->getLocation();
        // Usable cover: standing (rockets only while powered) and reserved emplacements
        // whose own reach includes the core's centre.
        const auto cover = [&](Uint32 item, Coord at) {
            if ((item != Structure_GunTurret && item != Structure_RocketTurret)
                || (item == Structure_RocketTurret && rocketsDark)
                || blockDistance(at, core.at) > std::max(1, data[item][house].weaponrange - 1)) return;
            ++core.groundCover;
            if (item == Structure_RocketTurret) ++core.airCover;
        };
        for (const auto* turret : getStructureList())
            if (turret->getOwner() == getHouse() && turret->getHealth() > 0) cover(turret->getItemID(), turret->getLocation());
        for (const auto& entry : plannedStructures()) cover(entry.second.item, entry.second.location);
        survey.cores.push_back(core);
    }
    std::sort(survey.cores.begin(), survey.cores.end(), [](const CoreDefenceCore& a, const CoreDefenceCore& b) {
        const int64_t x = int64_t(a.groundThreat) + a.airThreat, y = int64_t(b.groundThreat) + b.airThreat;
        return x != y ? x > y : a.id < b.id;
    });
    return survey;
}

bool QuantBot::vanillaCoreGuardAssignment(const UnitBase* unit) const {
    if (!botConfig().force.vanillaCoreDefence || !unit || unit->getAttackMode() != AREAGUARD
        || customWave.members.count(unit->getObjectID())) return false;
    const auto it = defenceAssignments.find(unit->getObjectID());
    if (it == defenceAssignments.end()) return false;
    if (honestEnemyKnowledgeActive() && (!defenceOrdersAllowed(unit) || defenceContact(it->second))) return false;
    const auto* core = getObject(it->second);
    return core && core->getOwner() == getHouse() && core->isAStructure() && core->getHealth() > 0
        && vanillaDefenceCore(core->getItemID()) && (!honestEnemyKnowledgeActive()
            || QuantBotInternal::footprintDistance(unit->getGuardPoint(), core->getLocation(),
                static_cast<const StructureBase*>(core)->getStructureSize()) > 0);
}

void QuantBot::holdVanillaCoreDefence(const CoreDefenceSurvey& survey) {
    namespace Policy = QuantBotCoreDefencePolicy;
    const bool honest = honestEnemyKnowledgeActive();
    const auto blocked = [&](Coord at) {
        const auto* tile = getMap().getTile(at);
        return honest ? planningHasStructure(tile) : tile->hasAStructure();
    };
    struct Candidate { const UnitBase* unit; int value; Uint32 core; };
    std::vector<Candidate> candidates;
    if (!survey.cores.empty()) for (const auto* unit : getUnitList()) {
        if (!orderableCombatUnit(unit) || !unit->isAGroundUnit() || !unit->canAttack()
            || !mobileCombatItem(unit->getItemID()) || unit->getAttackMode() == RETREAT
            || static_cast<const GroundUnit*>(unit)->isAwaitingPickup()
            || forceHeld(unit->getObjectID()) || huntPartyOf(unit->getObjectID())
            || unitRole(unit, {UnitRole::Human, UnitRole::Repair, UnitRole::Escort, UnitRole::ColonyGuard})
                != UnitRole::Free) continue;
        if (honest && !defenceOrdersAllowed(unit)) continue;
        const bool posted = vanillaCoreGuardAssignment(unit);
        // A new post never takes a live emergency or rescue, a wave member, a forced
        // transit, a fight in progress or an engine Hunt: only the idle home reserve.
        if (!posted && (unitRole(unit, {UnitRole::Defence, UnitRole::Wave}) != UnitRole::Free
            || unit->wasForced() || unit->hasATarget() || unit->getAttackMode() == HUNT)) continue;
        candidates.push_back({unit, liveValue(unit),
            posted ? defenceAssignments.at(unit->getObjectID()) : Uint32(NONE_ID)});
    }
    const int bps = botConfig().force.vanillaCoreDefenceThreatBps;
    int valueLeft = Policy::guardValueLimit(survey.ownValue);
    int unitsLeft = Policy::guardCountLimit(survey.ownUnits);
    int orders = Policy::kOrdersPerPass;
    int newPosts = 0, moved = 0;
    std::set<Uint32> kept;
    std::set<int64_t> taken;
    const auto key = [&](Coord p) { return int64_t(p.y) * getMap().getSizeX() + p.x; };
    std::vector<size_t> order(candidates.size());
    std::vector<Coord> slots;
    for (const auto& core : survey.cores) {
        const auto* asset = dynamic_cast<const StructureBase*>(getObject(core.id));
        if (!asset || unitsLeft <= 0 || candidates.empty()) continue;
        // Bounded standing tiles beside this core, shared by all of its guards.
        slots.clear();
        const Coord origin = asset->getLocation();
        for (int y = origin.y - Policy::kGuardRadius; y < origin.y + asset->getStructureSizeY() + Policy::kGuardRadius; ++y)
            for (int x = origin.x - Policy::kGuardRadius; x < origin.x + asset->getStructureSizeX() + Policy::kGuardRadius; ++x) {
                const Coord at(x, y);
                if (!getMap().tileExists(at)) continue;
                const auto* tile = getMap().getTile(at);
                if (!blocked(at) && !(honest ? planningSpiceBloom(at) : tile->isSpiceBloom()) && !onPlannedSite(at)
                    && blockDistance(at, asset->getClosestPoint(at)).lround() <= Policy::kGuardRadius)
                    slots.push_back(at);
            }
        for (const bool air : {false, true}) {
            const Uint32 contactID = air ? core.airContact : core.groundContact;
            const auto* known = honest ? defenceContact(contactID) : nullptr;
            const auto* contact = honest ? nullptr : getObject(contactID);
            int goal = Policy::guardGoal(air ? core.airThreat : core.groundThreat, bps);
            if ((honest ? !known : !contact) || goal <= 0) continue;
            // Guards already holding this core first, then the nearest; ids break ties.
            for (size_t i = 0; i < order.size(); ++i) order[i] = i;
            std::sort(order.begin(), order.end(), [&](size_t a, size_t b) {
                const auto rank = [&](const Candidate& c) {
                    return std::make_tuple(c.core != core.id,
                        blockDistance(c.unit->getLocation(), core.at).lround(), c.unit->getObjectID());
                };
                return rank(candidates[a]) < rank(candidates[b]);
            });
            for (const size_t index : order) {
                if (goal <= 0 || unitsLeft <= 0) break;
                const auto& candidate = candidates[index];
                const auto* unit = candidate.unit;
                const Uint32 id = unit->getObjectID();
                const bool here = candidate.core == core.id;
                if (kept.count(id) || candidate.value > valueLeft || (!here && orders <= 0)) continue;
                if (honest ? (air && !availableAirDefender(unit, nullptr)) : !unit->canAttack(contact)) continue;
                const int region = unit->crossesMountains() ? 0 : getMap().vehicleStartRegion(unit->getLocation());
                const auto standable = [&](Coord p) {
                    if (taken.count(key(p))) return false;
                    const bool passable = p == unit->getLocation() || (honest
                        ? !blocked(p) && (unit->crossesMountains() || !getMap().getTile(p)->isMountain()) : unit->canPass(p.x, p.y));
                    return passable && (unit->crossesMountains() || (region != 0 && getMap().vehicleTerrainRegion(p) == region));
                };
                // A guard keeps its post across passes and save/load while it stays legal;
                // a new post faces the approach, then stays close to the unit.
                Coord post = Coord::Invalid();
                if (here && std::find(slots.begin(), slots.end(), unit->getGuardPoint()) != slots.end()
                    && standable(unit->getGuardPoint())) post = unit->getGuardPoint();
                else {
                    std::pair<int, int> best{};
                    for (const Coord p : slots) {
                        if (!standable(p)) continue;
                        const std::pair<int, int> rank{
                            core.approach.isValid() ? blockDistance(p, core.approach).lround() : 0,
                            blockDistance(p, unit->getLocation()).lround()};
                        if (post.isInvalid() || rank < best) { post = p; best = rank; }
                    }
                }
                if (post.isInvalid()) continue;
                if (!here) {
                    // Area Guard first: GUARD would cancel the walk. The engine's Area Guard
                    // then engages every hostile in reach and returns to the post.
                    if (unit->getAttackMode() != AREAGUARD) doSetAttackMode(unit, AREAGUARD);
                    groundSquad.erase(id);
                    --orders;
                    ++newPosts;
                }
                const_cast<UnitBase*>(unit)->setGuardPoint(post);
                // Never interrupt a fight; walk back only when idle away from the post.
                const bool atPost = blockDistance(unit->getLocation(), post).lround() <= 1;
                const bool heading = unit->getDestination().isValid()
                    && blockDistance(unit->getDestination(), post).lround() <= 1;
                if (!unit->hasATarget() && !atPost && !heading && (!here || orders > 0)) {
                    doMove2Pos(unit, post.x, post.y, false);
                    if (here) --orders;
                    ++moved;
                }
                defenceAssignments[id] = core.id;
                kept.insert(id);
                taken.insert(key(post));
                valueLeft -= candidate.value;
                goal -= candidate.value;
                --unitsLeft;
            }
        }
    }
    // Posts no longer justified by a live threat end here; the unit returns to ordinary
    // regrouping where it stands. Other owners' entries are never touched.
    int released = 0;
    for (auto it = defenceAssignments.begin(); it != defenceAssignments.end();) {
        if (!kept.count(it->first)
            && vanillaCoreGuardAssignment(dynamic_cast<const UnitBase*>(getObject(it->first)))) {
            it = defenceAssignments.erase(it);
            ++released;
        } else ++it;
    }
    if (newPosts || moved || released) traceDecision("vanilla_core_guard", AITelemetry::Record()
        .set("threatened_cores", int(survey.cores.size()))
        .set("top_ground_threat", survey.cores.empty() ? 0 : survey.cores.front().groundThreat)
        .set("top_air_threat", survey.cores.empty() ? 0 : survey.cores.front().airThreat)
        .set("guards", int(kept.size())).set("posted", newPosts).set("moved", moved).set("released", released)
        .set("threat_bps", Policy::level(bps)).set("own_value", survey.ownValue));
}


bool QuantBot::defenceOrdersAllowed(const UnitBase* unit) const {
    if (!unit || unit->getOwner() != getHouse() || humanControls(unit) || !unit->getOrderQueue().empty()) return false;
    const auto* mission = currentGame->getQuantBotMissionAuthority().find(unit->getObjectID());
    return mission && mission->issuer == getPlayerID() && mission->owner == getHouse()->getHouseID();
}

const QuantBotKnowledge::Contact* QuantBot::defenceContact(Uint32 id) const {
    const auto& contacts = knownEnemyKnowledge().contacts;
    const auto found = contacts.find(id);
    return found != contacts.end() && QuantBotKnowledge::retained(found->second, getGameCycleCount())
        && QuantBotKnowledge::hostile(found->second, *currentGame, getHouse()->getTeamID()) ? &found->second : nullptr;
}

const ObjectBase* QuantBot::observedDefenceTarget(const QuantBotKnowledge::Contact& contact) const {
    const auto* object = getObject(contact.id);
    return object && QuantBotKnowledge::currentlyObserves(*object, getMap(), getHouse()->getTeamID())
        ? object : nullptr;
}

const ObjectBase* QuantBot::threatenedDefenceAsset(const QuantBotKnowledge::Contact& contact, bool allied) const {
    if (!contact.armed || contact.item == Unit_Sandworm || contact.item == Structure_Palace) return nullptr;
    const ObjectBase* nearest = nullptr;
    FixPoint distance = contact.range + 2;
    const auto consider = [&](const ObjectBase* asset) {
        if (allied ? !alliedDefenceBuilding(asset) : asset->getOwner() != getHouse()) return;
        if (asset->getHealth() <= 0 || !asset->isActive()) return;
        const auto tiles = blockDistance(contact.location, asset->getClosestPoint(contact.location));
        if (tiles > distance || (nearest && tiles == distance && asset->getObjectID() > nearest->getObjectID())) return;
        nearest = asset; distance = tiles;
    };
    for (const auto* asset : getStructureList()) consider(asset);
    if (!allied) for (const auto* worker : getUnitList())
        if (worker->getOwner() == getHouse() && (QuantBotInternal::harvesterItem(worker->getItemID())
            || worker->getItemID() == Unit_RebelHarvester)) consider(worker);
    return nearest;
}

bool QuantBot::localDefenceRequestActive(const UnitBase* unit) const {
    if (!unit || !unit->getGuardPoint().isValid()) return false;
    const auto assigned = defenceAssignments.find(unit->getObjectID());
    if (assigned == defenceAssignments.end() || defenceContact(assigned->second)) return false;
    // Public roster first: only an own/allied asset's lifetime is read, never a hostile pointer's.
    const auto* asset = getObject(assigned->second);
    const auto* owner = asset ? asset->getOwner() : nullptr;
    if (!owner || (owner != getHouse() && (owner->getTeamID() != getHouse()->getTeamID() || !alliedDefenceBuilding(asset)))
        || asset->getHealth() <= 0) return false;
    const Coord anchor = unit->getGuardPoint();
    const Uint32 key = ((anchor.y / 8) * ((getMap().getSizeX() + 7) / 8) + anchor.x / 8) * 2;
    const auto request = defenceResponseCycles.find(key);
    return request != defenceResponseCycles.end()
        && getGameCycleCount() - request->second <= Uint32(MILLI2CYCLES(kLocalDamageResponseMs));
}

void QuantBot::scrambleKnownContact(Uint32 id, bool clearingSpice, const ObjectBase* protectedAsset) {
    if (builderOnly()) return;
    const auto* contact = defenceContact(id);
    if (contact && (contact->item == Structure_Palace || contact->item == Unit_Sandworm)) return;
    const auto* asset = protectedAsset;
    if (asset && (asset->getOwner() != getHouse() && !alliedDefenceBuilding(asset))) asset = nullptr;
    if (asset && asset->getHealth() <= 0) asset = nullptr;
    if (!asset && contact && !clearingSpice) asset = threatenedDefenceAsset(*contact);
    // A hit does not relocate an old contact to the victim or authorize a remote chase.
    if (asset && contact && blockDistance(contact->location, asset->getClosestPoint(contact->location))
        > std::max(kBaseScrambleContactTiles, contact->range + 3)) contact = nullptr;
    if ((!contact && !asset) || (isCampaignEnemy() && !asset && !campaignLocalContact(id))) return;
    const bool air = contact && isFlyingUnit(contact->item);
    const bool allied = asset && alliedDefenceBuilding(asset);
    const bool whole = contact && asset && asset->isAStructure() && (wholeArmyBaseDefence() || allied
        || (asset->getItemID() == Structure_Refinery && botConfig().force.campaignRefineryDefence
            && campaignEconomySupport()));
    const Coord anchor = !contact || whole ? asset->getLocation() : contact->location;
    if (!getMap().tileExists(anchor)) return;
    const Uint32 now = getGameCycleCount();
    const Uint32 key = ((anchor.y / 8) * ((getMap().getSizeX() + 7) / 8) + anchor.x / 8) * 2 + (air ? 1 : 0);
    const auto previous = defenceResponseCycles.find(key);
    const bool debounced = previous != defenceResponseCycles.end()
        && now - previous->second < Uint32(MILLI2CYCLES(clearingSpice ? 5000 : 2000));
    if (debounced && contact) return;
    defenceResponseCycles[key] = now;
    if (debounced) return;
    if (asset && asset->getOwner() == getHouse() && !clearingSpice
        && (asset->isAStructure() || QuantBotInternal::harvesterItem(asset->getItemID())
            || asset->getItemID() == Unit_RebelHarvester) && !QuantBotInternal::capturedZone(asset) && contact) {
        const auto& config = botConfig();
        tryLaunchOrnithopterStrike(config.getSettings(int(difficulty)), config,
            observedDefenceTarget(*contact), asset->isAStructure());
    }
    if (air && asset && asset->isAStructure()) {
        if (!allied) defendStructuresFromAircraft();
        return;
    }
    int64_t observedThreat = 0;
    int committed = 0;
    const bool worker = asset && (QuantBotInternal::harvesterItem(asset->getItemID()) || asset->getItemID() == Unit_RebelHarvester);
    const int workerCoverage = worker && !air && campaignEconomySupport()
        ? TacticalSafetyPolicy::campaignWorkerRescueCoverage(botConfig().force.campaignSizedWorkerRescue) : 0;
    const bool sized = contact && !air && (whole ? forceVariant(kForceSizedDefence)
        : worker && (forceVariant(kForceSizedDefence) || workerCoverage > 0));
    const bool pool = contact && whole && !allied && forceVariant(kForcePool);
    const bool recall = contact && whole && !allied && forceVariant(kForceRecall);
    const bool muster = contact && whole && !allied && (forceVariant(kForceMuster) || sized);
    const int threatTiles = sized || pool ? ForceConcentrationPolicy::kPoolThreatTiles : 8;
    if (contact) for (const auto& [enemyID, enemy] : knownEnemyKnowledge().contacts)
        if (enemy.armed && isFlyingUnit(enemy.item) == air
            && QuantBotKnowledge::retained(enemy, now)
            && QuantBotKnowledge::hostile(enemy, *currentGame, getHouse()->getTeamID())
            && (!enemy.structure || enemyID == contact->id || clearingSpice)
            && (whole ? blockDistance(enemy.location, asset->getClosestPoint(enemy.location))
                : blockDistance(contact->location, enemy.location)) <= threatTiles)
            observedThreat = std::min<int64_t>(std::numeric_limits<int>::max(), observedThreat + std::max<int64_t>(1, enemy.value));
    const int threat = contact ? int(std::max<int64_t>(1, observedThreat)) : 0;
    const int band = !contact ? kEmergencyBandMin : clearingSpice ? 18
        : sized || pool ? kEmergencyBandMax : emergencyResponseRadius(threat);
    const int64_t allyCap = allied ? ownGroundArmyValue() * botConfig().force.teamDefenceSharePercent / 100 : 0;
    int64_t allyCommitted = 0;
    std::vector<SimpleArmyPolicy::Responder> candidates;
    for (const auto* unit : getUnitList()) {
        if (unit->getOwner() != getHouse() || !unit->isActive() || unit->getHealth() <= 0
            || !unit->isAGroundUnit() || !mobileCombatItem(unit->getItemID()) || !unit->canAttack()
            || !unit->isRespondable() || !defenceOrdersAllowed(unit) || unit->getAttackMode() == RETREAT
            || static_cast<const GroundUnit*>(unit)->isAwaitingPickup()
            || unitRole(unit, {UnitRole::Repair}) != UnitRole::Free) continue;
        if (air && !availableAirDefender(unit, nullptr)) continue;
        if (!musters.empty()) if (const auto* own = musterOf(unit->getObjectID())) {
            if (asset && own->building == asset->getObjectID()) committed += liveValue(unit);
            continue;
        }
        const int distance = blockDistance(unit->getLocation(), anchor).lround();
        const auto assigned = defenceAssignments.find(unit->getObjectID());
        if (allied && assigned != defenceAssignments.end() && alliedDefenceBuilding(getObject(assigned->second)))
            allyCommitted += liveValue(unit);
        if (activeDefenceAssignment(unit)) {
            if (blockDistance(unit->getGuardPoint(), anchor) <= 8) committed += liveValue(unit);
            continue;
        }
        if ((distance > band && !recall) || (whole && unit->wasForced())) continue;
        if (contact && !air && campaignEconomySupport() && botConfig().force.campaignHelperDefenceLeash > 0) {
            const int tiles = campaignHelperStructureDistance(contact->location);
            if (tiles != std::numeric_limits<int>::max() && tiles > botConfig().force.campaignHelperDefenceLeash
                && unit->getAttackMode() != HUNT) continue;
        }
        const auto* mission = currentGame->getQuantBotMissionAuthority().find(unit->getObjectID());
        const auto* fighting = mission ? defenceContact(mission->target) : nullptr;
        if (fighting && contact && isFlyingUnit(fighting->item) == air
            && blockDistance(fighting->location, contact->location) <= 8) {
            committed += liveValue(unit); continue;
        }
        if (!asset && fighting
            && blockDistance(unit->getLocation(), fighting->location) <= unit->getWeaponRange()) continue;
        candidates.push_back({unit->getObjectID(), liveValue(unit), distance});
    }
    int64_t support = 0;
    if (contact && asset && !allied && !air && massHoldActive() && (whole || (!sized && workerCoverage == 0))) {
        int64_t reachable = 0;
        std::vector<Uint32> inReach;
        for (const auto& candidate : candidates)
            if (candidate.distance <= ForceConcentrationPolicy::kSizedBandTiles) {
                reachable += candidate.value;
                inReach.push_back(candidate.id);
            }
        support = asset->isAStructure() ? turretSupportNear(asset) : 0;
        if (int64_t(committed) + support >= ForceConcentrationPolicy::sizedRequired(threat)
            || !ForceConcentrationPolicy::answerable(threat, int64_t(committed) + support, reachable)) {
            if (whole && int64_t(committed) + support < ForceConcentrationPolicy::sizedRequired(threat))
                gatherHeldMass(inReach);
            ++forceStats.massHolds;
            return;
        }
    }
    std::vector<Uint32> response;
    if (allied) {
        std::stable_sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
            return std::tie(a.distance, a.id) < std::tie(b.distance, b.id);
        });
        for (const auto& candidate : candidates) response.push_back(candidate.id);
    } else if (!contact) {
        // An unidentified hit buys one local responder, not an invented army estimate.
        if (committed == 0 && !candidates.empty()) {
            const auto nearest = std::min_element(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
                return std::tie(a.distance, a.id) < std::tie(b.distance, b.id);
            });
            response.push_back(nearest->id);
        }
    } else if (sized) {
        std::vector<ForceConcentrationPolicy::SizedResponder> responders;
        int64_t reachable = 0;
        for (const auto& candidate : candidates) {
            const bool bundled = standsInBundle(static_cast<const UnitBase*>(getObject(candidate.id)));
            responders.push_back({candidate.id, candidate.value, candidate.distance, bundled});
            if (bundled || candidate.distance <= ForceConcentrationPolicy::kSizedBandTiles) reachable += candidate.value;
        }
        const int64_t required = workerCoverage > 0
            ? ForceConcentrationPolicy::scaledReadiness(threat, workerCoverage) : ForceConcentrationPolicy::sizedRequired(threat);
        if (!whole && !ForceConcentrationPolicy::answerable(workerCoverage > 0 ? required : threat, committed, reachable)) {
            ++forceStats.declinedResponses;
            return;
        }
        response = ForceConcentrationPolicy::sizedPool(required, committed + (whole ? support : 0),
            std::move(responders), ForceConcentrationPolicy::kSizedBandTiles);
        forceStats.sizedResponses += int(response.size());
    } else if (pool || recall || muster) {
        std::vector<ForceConcentrationPolicy::Responder> responders;
        for (const auto& candidate : candidates) responders.push_back({candidate.id, candidate.value, candidate.distance});
        response = ForceConcentrationPolicy::pool(pool ? ForceConcentrationPolicy::poolRequired(threat)
            : SimpleArmyPolicy::responseValue(threat), committed + support, std::move(responders), band, recall);
        forceStats.pooled += int(response.size());
        for (const auto& candidate : candidates)
            if (candidate.distance > band && std::find(response.begin(), response.end(), candidate.id) != response.end())
                ++forceStats.recalled;
    } else {
        response = clearingSpice ? SimpleArmyPolicy::clearingForce(threat, committed, candidates, band)
            : SimpleArmyPolicy::reinforcements(threat, int(committed + (whole ? support : 0)), candidates);
        if (asset && !whole) for (const auto& candidate : candidates)
            if (std::find(response.begin(), response.end(), candidate.id) == response.end()) response.push_back(candidate.id);
    }
    std::vector<Uint32> musterIds;
    for (const Uint32 responder : response) {
        const auto* unit = static_cast<const UnitBase*>(getObject(responder));
        if (allied && allyCommitted + liveValue(unit) > allyCap) continue;
        if (!airliftJobs.empty() && airliftJobs.count(responder)) continue;
        if (allied) allyCommitted += liveValue(unit);
        if (muster && blockDistance(unit->getLocation(), asset->getClosestPoint(unit->getLocation()))
            > ForceConcentrationPolicy::kMusterFromTiles) {
            musterIds.push_back(responder);
            continue;
        }
        groundSquad.erase(responder);
        const auto* aim = contact;
        const auto* target = aim ? observedDefenceTarget(*aim) : nullptr;
        if (contact && !air && botConfig().force.campaignHelperFocusFire && campaignEconomySupport())
            if (const auto* priority = campaignHelperPriorityTarget(unit, campaignHelperPriorityRank(contact->item))) {
                aim = defenceContact(priority->getObjectID());
                target = priority;
            }
        if (aim && !whole && (clearingSpice || asset)
            && airliftDefender(unit, aim->id, clearingSpice || worker)) continue;
        if (whole) {
            const Coord at = asset->getClosestPoint(unit->getLocation());
            doHuntToward(unit, at.x, at.y);
            const_cast<UnitBase*>(unit)->setGuardPoint(anchor);
            defenceAssignments[responder] = asset->getObjectID();
            continue;
        }
        doSetAttackMode(unit, AREAGUARD);
        if (target && unit->canAttack(target)) doAttackObject(unit, target, !unit->isInAttackRange(target));
        else doMove2Pos(unit, anchor.x, anchor.y, blockDistance(unit->getLocation(), anchor) > unit->getWeaponRange());
        const_cast<UnitBase*>(unit)->setGuardPoint(anchor);
        defenceAssignments[responder] = !aim || allied ? asset->getObjectID() : aim->id;
    }
    if (!musterIds.empty()) startMuster(asset, musterIds);
    if (!response.empty()) traceDecision("defence_response", AITelemetry::Record().set("target", contact ? contact->id : Uint32(NONE_ID))
        .set("x", anchor.x).set("y", anchor.y).set("threat_value", threat)
        .set("dispatched", int(response.size())).set("reason", contact ? "known_contact" : "owned_hit_local"));
}

Coord QuantBot::defenceSlot(const UnitBase* unit, Coord centre, int radius, std::set<int64_t>& reserved) const {
    if (!honestEnemyKnowledgeActive()) return huntPartySlot(unit, centre, radius, reserved);
    if (!unit || centre.isInvalid()) return Coord::Invalid();
    const int r = std::max(1, radius);
    const int region = unit->crossesMountains() ? 0 : getMap().vehicleStartRegion(unit->getLocation());
    const auto key = [&](Coord p) { return int64_t(p.y) * getMap().getSizeX() + p.x; };
    const auto usable = [&](int dx, int dy) {
        const Coord p = centre + Coord(dx, dy);
        if (!getMap().tileExists(p) || blockDistance(centre, p) > r || reserved.count(key(p)) || onPlannedSite(p)) return false;
        const auto* tile = getMap().getTile(p);
        if (planningSpiceBloom(p) || (!unit->crossesMountains() && tile->isMountain())) return false;
        if (!unit->crossesMountains() && (region == 0 || getMap().vehicleTerrainRegion(p) != region)) return false;
        return p == unit->getLocation() || !planningHasGroundObject(tile);
    };
    Coord slot = Coord::Invalid();
    if (const auto offset = SimpleArmyPolicy::rallyOffset(unit->getObjectID(), r, usable))
        slot = centre + Coord(offset->first, offset->second);
    for (int ring = 0; ring <= r && slot.isInvalid(); ++ring)
        for (int dy = -ring; dy <= ring && slot.isInvalid(); ++dy)
            for (int dx = -ring; dx <= ring && slot.isInvalid(); ++dx)
                if (std::max(std::abs(dx), std::abs(dy)) == ring && usable(dx, dy)) slot = centre + Coord(dx, dy);
    if (slot.isValid()) reserved.insert(key(slot));
    return slot;
}

void QuantBot::upkeepKnownDefence() {
    for (auto it = defenceAssignments.begin(); it != defenceAssignments.end();) {
        const auto* unit = dynamic_cast<const UnitBase*>(getObject(it->first));
        if (!unit || !defenceOrdersAllowed(unit)) { it = defenceAssignments.erase(it); continue; }
        const auto* contact = defenceContact(it->second);
        const bool air = contact && isFlyingUnit(contact->item);
        const bool local = !contact && localDefenceRequestActive(unit);
        const bool post = !contact && vanillaCoreGuardAssignment(unit);
        const bool continues = unit->isActive() && unit->getHealth() > 0 && unit->getAttackMode() != RETREAT
            && unitRole(unit, {UnitRole::Repair}) == UnitRole::Free
            && (local || post || (contact && (air ? airAttackContinues(unit, contact->id)
                : campaignDefensiveContact(unit, contact->id))));
        if (!continues) {
            if (unit->isActive() && unit->getHealth() > 0 && unit->getAttackMode() == AREAGUARD
                && unitRole(unit, {UnitRole::Repair}) == UnitRole::Free) {
                doMove2Pos(unit, unit->getX(), unit->getY(), false);
                const_cast<UnitBase*>(unit)->setGuardPoint(unit->getLocation());
                if ((unitRole(unit, {UnitRole::Wave}) == UnitRole::Wave
                        || campaignWave.members.count(unit->getObjectID()) || scriptedAssaults.count(unit->getObjectID()))
                    && !ArmyPosturePolicy::holdsReinforcementsAtHome(armyPosture) && !localSquadWithdraw)
                    doSetAttackMode(unit, HUNT);
            }
            it = defenceAssignments.erase(it);
            continue;
        }
        if (post) { ++it; continue; }
        if (local && unit->getAttackMode() == HUNT) { ++it; continue; }
        const Coord anchor = unit->getGuardPoint();
        const auto* target = contact ? observedDefenceTarget(*contact) : nullptr;
        if (target && unit->canAttack(target)) {
            if (unit->getTarget() != target || !unit->isInAttackRange(target))
                doAttackObject(unit, target, !unit->isInAttackRange(target));
            else const_cast<UnitBase*>(unit)->setForced(false);
        } else {
            Coord goal = local ? anchor : contact->location;
            if (air) {
                const auto* asset = threatenedDefenceAsset(*contact);
                goal = asset ? findAntiAirFiringPosition(unit, asset) : unit->getLocation();
            }
            const bool travelling = goal.isValid() && blockDistance(unit->getLocation(), goal) > (air ? 1 : unit->getWeaponRange());
            if (!travelling) goal = unit->getLocation();
            const auto* mission = currentGame->getQuantBotMissionAuthority().find(unit->getObjectID());
            if (goal.isValid() && (unit->getDestination() != goal || unit->wasForced() != travelling
                || (mission && mission->target != NONE_ID)))
                doMove2Pos(unit, goal.x, goal.y, travelling);
        }
        const_cast<UnitBase*>(unit)->setGuardPoint(anchor);
        ++it;
    }
}

void QuantBot::scrambleUnitsAndDefend(const ObjectBase* intruder, bool clearingSpice, const ObjectBase* protectedAsset) {
    AITelemetry::PerformanceScope perfScope("ai.scrambleUnitsAndDefend", getGameCycleCount(), getHouse()->getHouseID());
    if (honestEnemyKnowledgeActive()) {
        scrambleKnownContact(intruder ? intruder->getObjectID() : Uint32(NONE_ID), clearingSpice, protectedAsset);
        return;
    }
    if (builderOnly() || !intruder || intruder->getHealth() <= 0
        || intruder->getOwner()->getTeamID() == getHouse()->getTeamID()) return;
    // Garrison fire: the shooter is hidden inside its zone (off the map, inactive, invisible), so no
    // unit can attack it and a response aimed at it finds no responder. The zone it fires from is the
    // contact, an ordinary Attack target under the usual team and visibility rules; the engine still
    // refuses Capture of a held zone.
    if (intruder->isAUnit())
        if (const auto* host = static_cast<const UnitBase*>(intruder)->getGarrisonHost();
            host && host->getOwner() && host->getOwner()->getTeamID() != getHouse()->getTeamID())
            intruder = host;
    const Coord contact = intruder->getLocation();
    const auto* victim = intruder->isAUnit() ? static_cast<const UnitBase*>(intruder)->getTarget() : nullptr;
    const bool baseAttack = !clearingSpice && victim && victim->isAStructure()
        && victim->getOwner() == getHouse();
    if (!getMap().tileExists(contact)) return;
    if (isCampaignEnemy() && !campaignLocalContact(intruder->getObjectID())) return;
    // Debounce volleys by local district, independently for air and ground.
    // This state is saved: neither rendering speed nor telemetry affects orders.
    const Uint32 key = ((contact.y / 8) * ((getMap().getSizeX()+7)/8) + contact.x/8) * 2
        + (intruder->isAFlyingUnit() ? 1 : 0);
    const Uint32 now = getGameCycleCount();
    auto previous = defenceResponseCycles.find(key);
    if (previous != defenceResponseCycles.end() && now-previous->second < MILLI2CYCLES(clearingSpice ? 5000 : 2000)) return;
    defenceResponseCycles[key] = now;
    const auto isProtectedAsset=[&](const ObjectBase* object) {
        return object && object->getOwner()==getHouse()
            && (object->isAStructure() || QuantBotInternal::harvesterItem(object->getItemID())
                || object->getItemID()==Unit_RebelHarvester);
    };
    // Ornithopters answer only for what this house originally owns, not a captured zone
    // (QuantBotInternal::capturedZone); the ground response below is unchanged.
    const auto isAirDefendedAsset=[&](const ObjectBase* object) {
        return isProtectedAsset(object) && !QuantBotInternal::capturedZone(object);
    };
    if (!clearingSpice && (isAirDefendedAsset(protectedAsset) || isAirDefendedAsset(victim))) {
        const auto& config=botConfig();
        tryLaunchOrnithopterStrike(config.getSettings(static_cast<int>(difficulty)),config,
            isAirDefendedAsset(protectedAsset) ? intruder : nullptr,
            isAirDefendedAsset(protectedAsset) && protectedAsset->isAStructure());
    }
    // Aircraft over one of our buildings are an anti-air problem, not a
    // reinforcement problem. The proportional response below would send
    // whatever is nearest at the aircraft's current tile, which a ground unit
    // may not be able to stand on and which the engine drops as a target the
    // moment it is out of weapon range. Hand the whole contact to the rescue.
    const bool airOnBuilding = !clearingSpice && intruder->isAFlyingUnit()
        && ((isProtectedAsset(protectedAsset) && protectedAsset->isAStructure())
            || (isProtectedAsset(victim) && victim->isAStructure()));
    if (airOnBuilding) {
        defendStructuresFromAircraft();
        return;
    }
    // A building we own - the main base or an outlying colony, including an
    // R/C/I zone - is actually being attacked. In Custom Hard/Brutal the
    // nearest free troops hunt their way to that building
    // (scrambleWholeArmyToDefend), which replaces the district response
    // below. Workers and ordinary contacts keep that established local path.
    //
    // "Actually" is the damage event itself, or an attacker standing in weapon
    // range of the building it has targeted. An idle enemy across the map, an
    // attacker that has stopped, a dead contact and a worker raid are none of
    // those, and none of them scrambles the house.
    const ObjectBase* attackedBuilding = nullptr;
    if (!clearingSpice && intruder->getItemID()!=Unit_Sandworm) {
        if (protectedAsset && protectedAsset->isAStructure()
            && protectedAsset->getOwner()==getHouse() && protectedAsset->getHealth()>0)
            attackedBuilding = protectedAsset;
        else if (attackingOwnedBuilding(intruder)) attackedBuilding = intruder->getTarget();
    }
    const bool campaignRefinery = attackedBuilding && attackedBuilding->getItemID() == Structure_Refinery
        && botConfig().force.campaignRefineryDefence && campaignEconomySupport();
    if (attackedBuilding && (wholeArmyBaseDefence() || campaignRefinery)) {
        scrambleWholeArmyToDefend(intruder,attackedBuilding);
        return;
    }
    // One of our own buildings or workers is being shot at. This is the event
    // the player sees as "nobody came to help": the proportional reinforcement
    // budget below answers a 10,000-credit assault with the nearest handful of
    // troops and silently skips everything that happens to be shooting at
    // something else. For an attack on an asset we own, the nearby troops all
    // respond in this one event instead.
    const bool assetEmergency = !clearingSpice
        && (isProtectedAsset(protectedAsset) || isProtectedAsset(victim));
    int campaignWorkerCoverage = 0;
    const ObjectBase* campaignWorker = nullptr;
    const int configuredWorkerCoverage = TacticalSafetyPolicy::campaignWorkerRescueCoverage(
        botConfig().force.campaignSizedWorkerRescue);
    if (configuredWorkerCoverage > 0 && !clearingSpice && !attackedBuilding
        && !intruder->isAFlyingUnit() && campaignEconomySupport()
        && currentGame->getGameInitSettings().getInitialSpiceTilePermille() > 0) {
        const auto ownLiveWorker = [&](const ObjectBase* object) {
            return object && object->getOwner() == getHouse() && object->getHealth() > 0
                && (QuantBotInternal::harvesterItem(object->getItemID())
                    || object->getItemID() == Unit_RebelHarvester);
        };
        // A damage callback identifies the hit worker. A target alone counts
        // only while its ground attacker is actually in weapon range.
        if (ownLiveWorker(protectedAsset)) campaignWorker = protectedAsset;
        else if (ownLiveWorker(victim) && intruder->isAUnit()
            && static_cast<const UnitBase*>(intruder)->isInWeaponRange(victim))
            campaignWorker = victim;
        if (campaignWorker) campaignWorkerCoverage = configuredWorkerCoverage;
    }
    auto value = [&](const ObjectBase* object) {
        const int price = currentGame->objectData.data[object->getItemID()][object->getProductionHouseID()].price;
        return std::max(1,(FixPoint(price)*object->getHealth()/object->getMaxHealth()).lround());
    };
    const int garrisonCrew = garrisonCrewValue(intruder);
    int threatValue = garrisonCrew > 0 ? garrisonCrew : value(intruder), committed = 0;
    // Sized defence (X, on by default, docs/formations.md "Round 5"): a worker under ground attack
    // counts the enemy within 12 tiles (not 8) and gets 1.5x it, the bundle first, or nobody
    // when everything in reach cannot match the threat.
    const bool sizedWorker = assetEmergency && !baseAttack && !intruder->isAFlyingUnit()
        && (forceVariant(kForceSizedDefence) || campaignWorkerCoverage > 0);
    const int threatTiles = sizedWorker ? ForceConcentrationPolicy::kPoolThreatTiles : 8;
    const bool trueFieldThreat = clearingSpice && retreatPreserveActive();
    constexpr int clearingRadius=18;
    if (clearingSpice) for (const auto* structure:getStructureList()) {
        if (structure->getOwner()->getTeamID()!=getHouse()->getTeamID() && structure->getHealth()>0
            && structure->canAttack() && structure->getItemID()!=Structure_Palace
            && (trueFieldThreat || structure->isVisible(getHouse()->getTeamID()))
            && blockDistance(contact,structure->getLocation())<=8) threatValue+=value(structure);
    }
    // CampaignHelperDefenceLeash (default 14): a support house's home troops do not answer a
    // ground contact standing beyond the leash; its wave (Hunt) troops still may.
    // A house with no building left has nothing to measure the leash from (INT_MAX): no leash.
    const int contactTiles = botConfig().force.campaignHelperDefenceLeash > 0 && campaignEconomySupport()
        && !intruder->isAFlyingUnit() ? campaignHelperStructureDistance(contact) : 0;
    const bool leashedContact = contactTiles > botConfig().force.campaignHelperDefenceLeash
        && contactTiles != std::numeric_limits<int>::max();
    std::vector<SimpleArmyPolicy::Responder> candidates;
    for (const auto* unit : getUnitList()) {
        if (!unit->isActive() || !unit->canAttack()) continue;
        if (unit != intruder && unit->getOwner()->getTeamID() != getHouse()->getTeamID()
            && (trueFieldThreat || unit->isVisible(getHouse()->getTeamID()))
            && unit->isAFlyingUnit() == intruder->isAFlyingUnit()
            && blockDistance(contact,unit->getLocation()) <= threatTiles) threatValue += value(unit);
        if (unit->getOwner()!=getHouse() || !unit->isRespondable()
            || !unit->canAttack(intruder) || unit->getAttackMode()==RETREAT
            || unit->getItemID()==Unit_Saboteur || QuantBotInternal::harvesterItem(unit->getItemID())
            // The Fremen Palace worm takes orders only from managePalaceWorm: a defence assignment
            // here re-targeted it every pass and cancelled its bloom trips (palace_worm_real_game A6).
            || unit->getItemID()==Unit_Sandworm
            || QuantBotInternal::ornithopterItem(unit->getItemID())) continue; // Air planner owns aircraft.
        // A human order and a repair run outrank the scramble, and a worker raid
        // cannot cancel an ongoing whole-army base response.
        if (unitRole(unit, {UnitRole::Human, UnitRole::Repair, UnitRole::BaseDefence}) != UnitRole::Free) continue;
        if (clearingSpice && blockDistance(contact,unit->getLocation())>clearingRadius) continue;
        if (leashedContact && unit->getAttackMode()!=HUNT) continue;
        const auto* target=unit->getTarget();
        const auto assignment=defenceAssignments.find(unit->getObjectID());
        if (assignment!=defenceAssignments.end()) {
            const auto* assigned=getObject(assignment->second);
            if (assigned && assigned->isAFlyingUnit() && airAttackContinues(unit,assigned->getObjectID())) continue;
        }
        if (assignment!=defenceAssignments.end() && target && target->isAUnit()) {
            const auto* victim=static_cast<const UnitBase*>(target)->getTarget();
            const auto* newVictim=intruder->isAUnit() ? static_cast<const UnitBase*>(intruder)->getTarget() : nullptr;
            if (victim && victim->isAStructure() && victim->getOwner()==getHouse()
                && (!newVictim || !newVictim->isAStructure() || newVictim->getOwner()!=getHouse())) continue;
        }
        const bool hostileTarget=target && target->getHealth()>0
            && target->getOwner()->getTeamID()!=getHouse()->getTeamID();
        // Count troops already fighting or travelling to this contact. They do
        // not need a fresh command on every hit. Do not pull units out of another fight.
        if (hostileTarget && target->isAFlyingUnit()==intruder->isAFlyingUnit()
            && blockDistance(contact,target->getLocation())<=8) { committed+=value(unit); continue; }
        // Being busy elsewhere is a reason not to interrupt an ordinary
        // skirmish, but not a reason to leave our own base or worker to die.
        // Hunt troops reach here with no target of their own most of the time;
        // this is what lets the emergency recall them as well.
        if (!assetEmergency && hostileTarget
            && blockDistance(unit->getLocation(),target->getLocation())<=unit->getWeaponRange()) continue;
        candidates.push_back({unit->getObjectID(),value(unit),blockDistance(contact,unit->getLocation()).lround()});
    }
    // MassHold (default off): the emergency answer to an attack on something we own is held
    // like the base scramble's - nobody goes when everything in reach, the troops already
    // fighting it and our turrets beside it cannot match the threat.
    if (massHoldActive() && assetEmergency && !sizedWorker && !clearingSpice
        && !intruder->isAFlyingUnit() && campaignWorkerCoverage == 0) {
        int64_t reachable=0;
        for (const auto& candidate : candidates)
            if (candidate.distance<=ForceConcentrationPolicy::kSizedBandTiles) reachable+=candidate.value;
        const ObjectBase* asset=isProtectedAsset(protectedAsset) ? protectedAsset : victim;
        const int64_t support=asset && asset->isAStructure() ? turretSupportNear(asset) : 0;
        if (int64_t(committed)+support>=ForceConcentrationPolicy::sizedRequired(threatValue)) {
            ++forceStats.massHolds;
            traceDecision("defence_turret_covered",AITelemetry::Record().set("target",intruder->getObjectID())
                .set("threat_value",threatValue).set("committed_value",committed).set("turret_support",support));
            return;
        }
        if (!ForceConcentrationPolicy::answerable(threatValue,int64_t(committed)+support,reachable)) {
            ++forceStats.massHolds;
            traceDecision("defence_declined",AITelemetry::Record().set("target",intruder->getObjectID())
                .set("x",contact.x).set("y",contact.y).set("threat_value",threatValue)
                .set("committed_value",committed).set("reachable_value",reachable)
                .set("turret_support",support).set("reason","mass_hold"));
            return;
        }
    }
    auto response=campaignWorkerCoverage > 0 ? std::vector<Uint32>{} : clearingSpice
        ? SimpleArmyPolicy::clearingForce(threatValue,committed,candidates,clearingRadius)
        : SimpleArmyPolicy::reinforcements(threatValue,committed,candidates);
    if (sizedWorker) {
        std::vector<ForceConcentrationPolicy::SizedResponder> responders;
        responders.reserve(candidates.size());
        int64_t reachable = 0;
        for (const auto& candidate : candidates) {
            const bool bundled = standsInBundle(static_cast<const UnitBase*>(getObject(candidate.id)));
            responders.push_back({candidate.id,candidate.value,candidate.distance,bundled});
            if (bundled || candidate.distance <= ForceConcentrationPolicy::kSizedBandTiles) reachable += candidate.value;
        }
        const int64_t required = campaignWorkerCoverage > 0
            ? ForceConcentrationPolicy::scaledReadiness(threatValue, campaignWorkerCoverage)
            : ForceConcentrationPolicy::sizedRequired(threatValue);
        const bool admitted = ForceConcentrationPolicy::answerable(
            campaignWorkerCoverage > 0 ? required : threatValue, committed, reachable);
        if (campaignWorkerCoverage > 0)
            traceDecision("campaign_worker_rescue", AITelemetry::Record()
                .set("worker", campaignWorker->getObjectID()).set("target", intruder->getObjectID())
                .set("coverage_percent", campaignWorkerCoverage).set("threat_value", threatValue)
                .set("required_value", required).set("committed_value", committed)
                .set("reachable_value", reachable).set("admitted", admitted));
        if (!admitted) {
            ++forceStats.declinedResponses;
            traceDecision("defence_declined",AITelemetry::Record().set("target",intruder->getObjectID())
                .set("x",contact.x).set("y",contact.y).set("threat_value",threatValue)
                .set("committed_value",committed).set("reachable_value",reachable)
                .set("campaign_worker_coverage",campaignWorkerCoverage));
            return;
        }
        response=ForceConcentrationPolicy::sizedPool(required,committed,
            std::move(responders),ForceConcentrationPolicy::kSizedBandTiles);
        forceStats.sizedResponses+=int(response.size());
    }
    // Troops already beside an attacked base must fight, even if distant
    // responders satisfy the proportional reinforcement budget. An attack on
    // anything we own widens that to a band that grows with the local threat,
    // so an overwhelming assault is met by everything that can realistically
    // get there rather than by three units. Still bounded, still one event, and
    // still nearest-first: nothing here is a new squad or a standing order.
    const int emergencyBand = assetEmergency ? emergencyResponseRadius(threatValue-committed) : 12;
    if ((baseAttack || assetEmergency) && !sizedWorker) for (const auto& candidate : candidates)
        if (candidate.distance <= emergencyBand
            && std::find(response.begin(),response.end(),candidate.id)==response.end())
            response.push_back(candidate.id);
    int dispatched=0;
    // CampaignHelperFocusFire (default off): a support troop sent to this contact goes for a
    // Deviator, Sonic Tank or Launcher near it first, when that outranks the contact itself.
    const bool focusFire = botConfig().force.campaignHelperFocusFire && campaignEconomySupport()
        && !intruder->isAFlyingUnit();
    // Defence is never slowed to a formation pace (docs/formations.md).
    for (const auto id:response) {
        const auto* unit=dynamic_cast<const UnitBase*>(getObject(id));
        if (!unit) continue;
        // On a Carryall order already (a defender in flight): a new order would cancel it.
        if (!airliftJobs.empty() && airliftJobs.count(id)) continue;
        groundSquad.erase(id);
        // Distant non-forced Area Guard targets are discarded by UnitBase.
        // Force transit, then release it inside guard range in checkAllUnits.
        // Persist assignments in the former escort-map save slot (same layout).
        const_cast<UnitBase*>(unit)->setGuardPoint(contact);
        doSetAttackMode(unit,AREAGUARD);
        const ObjectBase* aim = intruder;
        if (focusFire && unit->isAGroundUnit())
            if (const auto* victim = campaignHelperPriorityTarget(unit, campaignHelperPriorityRank(intruder->getItemID()))) {
                aim = victim;
                traceDecision("helper_focus_fire",AITelemetry::Record().set("unit",id)
                    .set("target",victim->getObjectID()).set("target_item",victim->getItemID())
                    .set("replaced",intruder->getObjectID()).set("reason","defence_dispatch"));
            }
        // AirliftBaseDefence / AirliftHarvesterDefence (default off): a distant defender of an
        // attacked building or harvester is flown to the attacker; its booking starts on landing.
        const bool defendingWorker = clearingSpice || (protectedAsset && !protectedAsset->isAStructure());
        const bool defendingBase = !defendingWorker
            && (baseAttack || assetEmergency || (protectedAsset && protectedAsset->isAStructure()));
        if ((defendingWorker || defendingBase) && airliftDefender(unit, aim->getObjectID(), defendingWorker)) {
            ++dispatched;
            continue;
        }
        doAttackObject(unit,aim,!unit->isInAttackRange(aim));
        defenceAssignments[id] = aim->getObjectID();
        ++dispatched;
    }
    if (dispatched) traceDecision("defence_response",AITelemetry::Record().set("target",intruder->getObjectID())
        .set("x",contact.x).set("y",contact.y).set("threat_value",threatValue)
        .set("already_committed_value",committed).set("required_value",campaignWorkerCoverage > 0
            ? ForceConcentrationPolicy::scaledReadiness(threatValue,campaignWorkerCoverage)
            : SimpleArmyPolicy::responseValue(threatValue))
        .set("campaign_worker_coverage",campaignWorkerCoverage)
        .set("reason",clearingSpice ? "clear_spice_launcher" : "under_attack")
        .set("asset_emergency",assetEmergency)
        .set("response_band",emergencyBand)
        .set("candidates",int(candidates.size()))
        .set("dispatched",dispatched));
}

bool QuantBot::autonomousCustomArmy() const {
    // Medium joined Hard and Brutal (docs/ai-scenario-matrix.md, "Difficulty ladder"): its
    // 40% standing raid share traded evenly with Easy's home army for 60 minutes. Medium now
    // differs from Hard in its economy, limits and air raids, not in how its army attacks.
    // MediumClassic 2 (Regression807, default off) keeps Custom Medium on its 1.0.807 standing
    // raid share outside this scope, as Easy.
    return !builderOnly() && !switchedOff() && currentGame!=nullptr && gameMode==GameMode::Custom
        && !campaignPolicyApplies()
        && ((difficulty==Difficulty::Medium && botConfig().force.mediumClassic < 2)
            || difficulty==Difficulty::Hard || difficulty==Difficulty::Brutal);
}

// Stefan, 2026-11-29: "the larger and larger attack waves should not be turned on in campaign games".
// No campaign game ever stages strikes, whatever its AI's mode: the vanilla and co-op campaigns and a
// single campaign mission (scenario game types), the Dune City campaign (Custom-Game city maps, so
// autonomousCustomArmy alone would admit it) and a house under the campaign policy.
bool QuantBot::strikeStaging() const {
    if (!botConfig().force.strikeStaging || currentGame==nullptr || gameMode==GameMode::Campaign
        || isScenarioGameType(currentGame->gameType) || duneCityCampaignGame() || campaignPolicyApplies()) return false;
    return autonomousCustomArmy() && recoveryActive();
}

bool QuantBot::raidShareDifficulty() const {
    return difficulty==Difficulty::Easy
        || (difficulty==Difficulty::Medium && botConfig().force.mediumClassic >= 2);
}

bool QuantBot::playsStrategy() const {
    // 1.0.848 renamed the Hard/Brutal gate to autonomousCustomArmy() and so gave Custom Medium the
    // Tuned/Swarm strategy too: Hard v Medium +0.12 and Brutal v Medium +0.12 on the 72-game ladder,
    // both level; with Medium back on its learned mix +0.40 and +0.33 (paired +0.28 and +0.20).
    return autonomousCustomArmy() && (difficulty == Difficulty::Hard || difficulty == Difficulty::Brutal);
}

bool QuantBot::wholeArmyBaseDefence() const {
    return autonomousCustomArmy();
}

bool QuantBot::attackingOwnedBuilding(const ObjectBase* contact) const {
    if (honestEnemyKnowledgeActive()) {
        const auto* known = contact ? defenceContact(contact->getObjectID()) : nullptr;
        const auto* asset = known ? threatenedDefenceAsset(*known) : nullptr;
        return asset && asset->isAStructure();
    }
    // Is this contact, right now, shooting at a building we own? One live
    // hostile attacker, one target that is our structure, and close enough to
    // actually be hitting it. An attacker that died, that stopped, that has
    // moved on to something else or that never had a target is not an attack on
    // our base, and must never scramble the house.
    if (!contact || contact->getHealth()<=0 || !contact->isActive() || !contact->canAttack()) return false;
    if (!contact->getOwner() || contact->getOwner()->getTeamID()==getHouse()->getTeamID()) return false;
    if (contact->getItemID()==Unit_Sandworm) return false;
    const auto* victim=contact->getTarget();
    return victim && victim->isAStructure() && victim->getOwner()==getHouse()
        && victim->getHealth()>0 && (contact->isAUnit()
            ? static_cast<const UnitBase*>(contact)->isInWeaponRange(victim)
            : blockDistance(contact->getLocation(),victim->getClosestPoint(contact->getLocation()))
                <= contact->getWeaponRange());
}

bool QuantBot::baseDefenceAssignment(const UnitBase* unit) const {
    // A scramble records the building the unit was sent to; every other defence
    // assignment records a hostile contact. The upkeep in checkAllUnits() ends
    // the scramble once the unit is neither walking there nor fighting.
    if (!unit) return false;
    if (honestEnemyKnowledgeActive())
        return defenceOrdersAllowed(unit) && localDefenceRequestActive(unit);
    if (vanillaCoreGuardAssignment(unit)) return false; // Standing posts yield to real emergencies.
    const auto assignment=defenceAssignments.find(unit->getObjectID());
    if (assignment==defenceAssignments.end()) return false;
    const auto* assigned=getObject(assignment->second);
    return assigned && assigned->isAStructure()
        && (assigned->getOwner()==getHouse() || alliedDefenceBuilding(assigned))
        && (wholeArmyBaseDefence() || (assigned->getItemID() == Structure_Refinery
            && botConfig().force.campaignRefineryDefence && campaignEconomySupport()));
}

bool QuantBot::alliedDefenceBuilding(const ObjectBase* building) const {
    return botConfig().force.teamDefenceSharePercent > 0 && teamCoordinationGame()
        && building && building->isAStructure() && building->getOwner()
        && building->getOwner() != getHouse() && !building->getOwner()->isNatives()
        && building->getOwner()->getTeamID() == getHouse()->getTeamID();
}

void QuantBot::helpAttackedAlly() {
    const int share = botConfig().force.teamDefenceSharePercent;
    if (!share || !teamCoordinationGame()) return;
    if (honestEnemyKnowledgeActive()) {
        const QuantBotKnowledge::Contact* lead = nullptr;
        const ObjectBase* building = nullptr;
        std::map<Uint32, int64_t> threats;
        for (const auto& [id, contact] : knownEnemyKnowledge().contacts) {
            if (!contact.groundFighter || !contact.armed || !QuantBotKnowledge::retained(contact, getGameCycleCount())
                || !QuantBotKnowledge::hostile(contact, *currentGame, getHouse()->getTeamID())) continue;
            if (const auto* asset = threatenedDefenceAsset(contact, true)) threats[asset->getObjectID()] += contact.value;
        }
        int64_t largest = 0;
        for (const auto& [id, value] : threats)
            if (value > largest) { largest = value; building = getObject(id); }
        if (!building) return;
        for (const auto& [id, contact] : knownEnemyKnowledge().contacts)
            if (contact.groundFighter && contact.armed && QuantBotKnowledge::retained(contact, getGameCycleCount())
                && QuantBotKnowledge::hostile(contact, *currentGame, getHouse()->getTeamID())
                && threatenedDefenceAsset(contact, true) == building) { lead = &contact; break; }
        if (lead) scrambleKnownContact(lead->id, false, building);
        return;
    }
    const auto hpValue = [](const UnitBase* unit) {
        return CombatPowerPolicy::unitValue(
            currentGame->objectData.data[unit->getItemID()][unit->getProductionHouseID()].price,
            unit->getHealth().lround(), unit->getMaxHealth());
    };
    // An actual ground weapon in range of its allied building target, not mere proximity.
    std::map<Uint32, int64_t> threats;
    const UnitBase* contact = nullptr;
    const ObjectBase* building = nullptr;
    for (const auto* enemy : getUnitList()) {
        if (!enemy->getOwner() || enemy->getOwner()->getTeamID() == getHouse()->getTeamID()
            || enemy->getOwner()->isNatives() || !enemy->isActive() || enemy->getHealth() <= 0
            || !enemy->isAGroundUnit() || !mobileCombatItem(enemy->getItemID())
            || !enemy->canAttack()) continue;
        const auto* target = enemy->getTarget();
        if (!alliedDefenceBuilding(target) || target->getHealth() <= 0
            || !enemy->isInWeaponRange(target)) continue;
        threats[target->getObjectID()] += hpValue(enemy);
    }
    int64_t largest = 0;
    for (const auto& [id, threat] : threats)
        if (threat > largest) { largest = threat; building = getObject(id); }
    if (!building) return;
    for (const auto* enemy : getUnitList())
        if (enemy->getOwner() && enemy->getOwner()->getTeamID() != getHouse()->getTeamID()
            && enemy->getHealth() > 0 && enemy->isActive() && enemy->canAttack()
            && enemy->getTarget() == building && enemy->isInWeaponRange(building)) {
            contact = enemy;
            break;
        }
    if (!contact) return;
    const int64_t cap = ownGroundArmyValue() * share / 100;
    int64_t committed = 0;
    struct Helper { Uint32 id; int64_t value; int distance; };
    std::vector<Helper> candidates;
    for (const auto* unit : getUnitList()) {
        if (unit->getOwner() != getHouse() || !unit->isActive() || unit->getHealth() <= 0
            || !unit->isAGroundUnit() || !mobileCombatItem(unit->getItemID()) || !unit->canAttack()) continue;
        const auto assigned = defenceAssignments.find(unit->getObjectID());
        // The cap covers ALL ongoing ally rescues, not a new 25/50% on every pass.
        if (assigned != defenceAssignments.end() && alliedDefenceBuilding(getObject(assigned->second))) {
            committed += hpValue(unit);
            continue;
        }
        if (!unit->isRespondable() || !unit->canAttack(contact) || unit->wasForced()
            || unitRole(unit, {UnitRole::Human, UnitRole::Repair, UnitRole::Defence}) != UnitRole::Free
            || static_cast<const GroundUnit*>(unit)->isAwaitingPickup()) continue;
        const auto* target = unit->getTarget();
        if (target && unit->isInWeaponRange(target)) continue; // Never abandon a live fight.
        candidates.push_back({unit->getObjectID(), hpValue(unit),
            blockDistance(unit->getLocation(), building->getClosestPoint(unit->getLocation())).lround()});
    }
    std::stable_sort(candidates.begin(), candidates.end(), [](const auto& a, const auto& b) {
        return a.distance != b.distance ? a.distance < b.distance : a.id < b.id;
    });
    int sent = 0;
    int64_t value = 0;
    for (const auto& candidate : candidates) {
        if (committed + candidate.value > cap) continue;
        const auto* unit = static_cast<const UnitBase*>(getObject(candidate.id));
        const Coord goal = building->getClosestPoint(unit->getLocation());
        doHuntToward(unit, goal.x, goal.y);
        defenceAssignments[candidate.id] = building->getObjectID();
        groundSquad.erase(candidate.id);
        committed += candidate.value;
        value += candidate.value;
        ++sent;
    }
    if (sent) traceDecision("team_help", AITelemetry::Record().set("building", building->getObjectID())
        .set("ally", building->getOwner()->getHouseID()).set("share_percent", share)
        .set("members", sent).set("value", value).set("cap", cap)
        .set("committed", committed).set("threat", largest));
}

void QuantBot::scrambleWholeArmyToDefend(const ObjectBase* intruder, const ObjectBase* building) {
    AITelemetry::PerformanceScope perfScope("ai.scrambleWholeArmyToDefend",
        getGameCycleCount(), getHouse()->getHouseID());
    if (honestEnemyKnowledgeActive()) {
        scrambleKnownContact(intruder ? intruder->getObjectID() : Uint32(NONE_ID), false, building);
        return;
    }
    if (!intruder || intruder->getHealth()<=0 || !intruder->getOwner()
        || intruder->getOwner()->getTeamID()==getHouse()->getTeamID()
        || !building || building->getHealth()<=0) return;
    const int myTeam=getHouse()->getTeamID();
    auto distanceToBuilding=[&](Coord from) {
        return blockDistance(from,building->getClosestPoint(from)).lround();
    };
    auto atBuilding=[&](Coord from) {
        return from.isValid() && distanceToBuilding(from)<=kBaseScrambleContactTiles;
    };
    auto value=[&](const ObjectBase* object) {
        const int price=currentGame->objectData.data[object->getItemID()][object->getProductionHouseID()].price;
        return std::max(1,(FixPoint(price)*object->getHealth()/object->getMaxHealth()).lround());
    };
    // Test-only force candidates (docs/formations.md, "Concentrating force"): P counts the
    // enemy within 12 tiles and sends twice it from up to 40 tiles; H brings the raiding army
    // home when the troops nearby cannot answer; M has distant defenders muster first. X
    // (round 5) counts the enemy within 12 tiles, sends 1.5x it from the bundle first, then
    // the nearest within 40 tiles, and has the distant ones muster.
    const bool sized=forceVariant(kForceSizedDefence);
    const bool pool=forceVariant(kForcePool), recall=forceVariant(kForceRecall), muster=forceVariant(kForceMuster) || sized;
    const int threatTiles=pool || sized ? ForceConcentrationPolicy::kPoolThreatTiles : kBaseScrambleContactTiles;
    const int garrisonCrew=garrisonCrewValue(intruder);
    int threat=garrisonCrew>0 ? garrisonCrew : value(intruder), committed=0;
    int held=0, forcedKept=0, alreadyScrambled=0, retuned=0;
    std::vector<SimpleArmyPolicy::Responder> candidates;
    for (const auto* unit : getUnitList()) {
        if (unit->getHealth()<=0 || !unit->isActive() || !unit->getOwner()) continue;
        // The local threat: every visible enemy ground fighter at the building.
        if (unit->getOwner()->getTeamID()!=myTeam) {
            if (unit!=intruder && unit->canAttack() && !unit->isAFlyingUnit()
                && unit->isVisible(myTeam) && distanceToBuilding(unit->getLocation())<=threatTiles) threat+=value(unit);
            continue;
        }
        if (unit->getOwner()!=getHouse() || !unit->isRespondable()) continue;
        // Ground combat troops only. Workers, builders, transports, saboteurs,
        // worms and ambient traffic are not an army, and the aircraft answering
        // this house's air threats belong to the strike/rescue planner.
        if (!unit->isAGroundUnit() || !mobileCombatItem(unit->getItemID())
            || !unit->canAttack() || !unit->canAttack(intruder)) continue;
        // A human order, a trip to the repair yard and a booked carryall pickup
        // stay with their owner.
        if (unitRole(unit, {UnitRole::Human, UnitRole::Repair}) != UnitRole::Free
            || static_cast<const GroundUnit*>(unit)->isAwaitingPickup()) { ++held; continue; }
        const Uint32 id=unit->getObjectID();
        // Mustering for a building: committed to it, never re-ordered here.
        if (!musters.empty()) if (const auto* own=musterOf(id)) {
            if (own->building==building->getObjectID()) committed+=value(unit);
            continue;
        }
        // A scrambled unit is never scrambled again while it is on that job. If
        // that job is this building, it already counts towards the answer.
        if (unitRole(unit, {UnitRole::BaseDefence}) == UnitRole::BaseDefence) {
            ++alreadyScrambled;
            const auto* target=unit->getTarget();
            if (defenceAssignments.at(id)==building->getObjectID()
                || (target && atBuilding(target->getLocation()))) committed+=value(unit);
            continue;
        }
        // An anti-air rescue in progress is the air planner's contact.
        const auto assignment=defenceAssignments.find(id);
        if (assignment!=defenceAssignments.end()) {
            const auto* assigned=getObject(assignment->second);
            if (assigned && assigned->isAFlyingUnit() && airAttackContinues(unit,assigned->getObjectID())) {
                ++held; continue;
            }
        }
        // A unit under a forced order - a launcher's spacing step, a transit -
        // is not moved.
        if (unit->wasForced()) { ++forcedKept; continue; }
        // Already fighting at this building: it keeps its fight as a hunter and
        // counts towards the answer.
        const auto* target=unit->getTarget();
        if (target && target->getHealth()>0 && target->getOwner()
            && target->getOwner()->getTeamID()!=myTeam && !target->isAFlyingUnit()
            && atBuilding(target->getLocation())) {
            if (unit->getAttackMode()!=HUNT) { doSetAttackMode(unit,HUNT); ++retuned; }
            defenceAssignments[id]=building->getObjectID();
            groundSquad.erase(id);
            committed+=value(unit);
            continue;
        }
        candidates.push_back({id,value(unit),distanceToBuilding(unit->getLocation())});
    }
    // MassHold (default off, docs/formations.md "Turret clusters and the held mass"): a defence
    // that the troops already there, our turrets beside the building and every free troop in
    // reach together cannot match is not fed one unit at a time. Nobody new goes; the free
    // troops in reach gather at the home rally instead, in Area Guard, so the army builds up
    // until a defence can be answered or the next wave can leave.
    // Our turrets beside the building also fight it: with MassHold they count towards the
    // answer, and when they and the troops already there cover the sized answer nobody new goes.
    int64_t turretSupport=0;
    if (massHoldActive()) {
        int64_t reachable=0;
        std::vector<Uint32> inReach;
        for (const auto& candidate : candidates)
            if (candidate.distance<=ForceConcentrationPolicy::kSizedBandTiles) {
                reachable+=candidate.value;
                inReach.push_back(candidate.id);
            }
        const int64_t support=turretSupport=turretSupportNear(building);
        if (int64_t(committed)+support>=ForceConcentrationPolicy::sizedRequired(threat)) {
            ++forceStats.massHolds;
            traceDecision("defence_turret_covered",AITelemetry::Record()
                .set("target",intruder->getObjectID()).set("building",building->getObjectID())
                .set("threat_value",threat).set("committed_value",committed)
                .set("turret_support",support).set("candidates",int(candidates.size())));
            return;
        }
        if (!ForceConcentrationPolicy::answerable(threat,int64_t(committed)+support,reachable)) {
            const int gathered=gatherHeldMass(inReach);
            ++forceStats.massHolds;
            traceDecision("defence_mass_hold",AITelemetry::Record()
                .set("target",intruder->getObjectID()).set("building",building->getObjectID())
                .set("threat_value",threat).set("committed_value",committed)
                .set("turret_support",support).set("reachable_value",reachable)
                .set("candidates",int(candidates.size())).set("gathered",gathered)
                .set("already_scrambled",alreadyScrambled));
            return;
        }
    }
    // "Closest" is bounded: the same threat-scaled band (12-40 tiles) that
    // limits every other emergency response, so one raid cannot pull troops
    // from the far side of the map.
    const int band=pool ? kEmergencyBandMax : emergencyResponseRadius(threat);
    std::vector<Uint32> response;
    int recalled=0;
    if (sized) {
        std::vector<ForceConcentrationPolicy::SizedResponder> responders;
        for (const auto& candidate : candidates) {
            const auto* unit=static_cast<const UnitBase*>(getObject(candidate.id));
            responders.push_back({candidate.id,candidate.value,candidate.distance,standsInBundle(unit)});
        }
        response=ForceConcentrationPolicy::sizedPool(ForceConcentrationPolicy::sizedRequired(threat),committed+turretSupport,
            responders,ForceConcentrationPolicy::kSizedBandTiles);
        forceStats.sizedResponses+=int(response.size());
    } else if (pool || recall || muster) {
        std::vector<ForceConcentrationPolicy::Responder> responders;
        for (const auto& candidate : candidates) responders.push_back({candidate.id,candidate.value,candidate.distance});
        const int64_t required=pool ? ForceConcentrationPolicy::poolRequired(threat) : SimpleArmyPolicy::responseValue(threat);
        response=ForceConcentrationPolicy::pool(required,committed+turretSupport,responders,band,recall);
        for (const auto& candidate : candidates)
            if (candidate.distance>band && std::find(response.begin(),response.end(),candidate.id)!=response.end()) ++recalled;
        forceStats.pooled+=int(response.size());
        forceStats.recalled+=recalled;
    } else {
        candidates.erase(std::remove_if(candidates.begin(),candidates.end(),
            [&](const SimpleArmyPolicy::Responder& candidate) { return candidate.distance>band; }),
            candidates.end());
        // The nearest troops, until together with those already in the fight they
        // outweigh the threat at the building.
        response=SimpleArmyPolicy::reinforcements(threat,int(committed+turretSupport),candidates);
    }
    std::vector<Uint32> musterIds;
    // Defence is never slowed to a formation pace (docs/formations.md): each troop walks
    // to the building's point nearest to itself at its own speed.
    for (const auto id : response) {
        const auto* unit=dynamic_cast<const UnitBase*>(getObject(id));
        if (!unit) continue;
        const Coord at=building->getClosestPoint(unit->getLocation());
        if (muster && blockDistance(unit->getLocation(),at).lround()>ForceConcentrationPolicy::kMusterFromTiles) {
            musterIds.push_back(id);
            continue;
        }
        doHuntToward(unit,at.x,at.y);
        defenceAssignments[id]=building->getObjectID();
        groundSquad.erase(id);
    }
    if (!musterIds.empty()) startMuster(building,musterIds);
    const Coord contact=intruder->getLocation();
    if (!response.empty() || committed>0) traceDecision("base_scramble",AITelemetry::Record()
        .set("target",intruder->getObjectID()).set("building",building->getObjectID())
        .set("x",contact.x).set("y",contact.y)
        .set("threat_value",threat).set("required_value",SimpleArmyPolicy::responseValue(threat))
        .set("committed_value",committed).set("candidates",int(candidates.size()))
        .set("sent",int(response.size())).set("already_scrambled",alreadyScrambled)
        .set("forced_kept",forcedKept).set("mission_corrected",retuned).set("held",held)
        .set("posture",ArmyPosturePolicy::postureName(armyPosture)));
}

int QuantBot::emergencyResponseRadius(int threatValue) {
    // How far troops are pulled from to answer an attack on something we own.
    // A trike shooting a harvester pulls the district; a siege column at a
    // refinery pulls the army. Deterministic arithmetic on the observed local
    // threat value, clamped at both ends so it is always a bounded local
    // response rather than a map-wide recall.
    return std::clamp(kEmergencyBandMin + std::max(0,threatValue)/500,
                      kEmergencyBandMin, kEmergencyBandMax);
}

bool QuantBot::exhaustedArmyEconomy() const {
    if (!currentGame || !currentGameMap || gameMode != GameMode::Custom
        || campaignPolicyApplies() || builderOnly() || switchedOff()
        || difficulty == Difficulty::Defend) return false;
    const auto& config = botConfig();
    const auto& settings = config.getSettings(static_cast<int>(difficulty));
    if (!config.force.exhaustedArmyDispatch || !settings.attackEnabled
        || settings.attackForceMilitaryValueRatio <= 0) return false;
    const FixPoint cash = getHouse()->getStartingCredits() + getHouse()->getEarnedCredits();
    const Uint32 now = getGameCycleCount();
    if (exhaustedEconomyCycle == now && exhaustedEconomyCredits == cash.getRawValue())
        return exhaustedEconomyResult;
    exhaustedEconomyCycle = now;
    exhaustedEconomyCredits = cash.getRawValue();
    exhaustedEconomyResult = false;

    // No factory, yard or MCV: what is in the bank buys nothing any more, and nothing is left to guard.
    bool hasProducer = false;
    for (const StructureBase* s : getStructureList()) {
        if (s->isABuilder() && s->getOwner() == getHouse()) { hasProducer = true; break; }
    }
    if (!hasProducer) {
        for (const UnitBase* u : getUnitList()) {
            if (u->getItemID() == Unit_MCV && u->getOwner() == getHouse()) { hasProducer = true; break; }
        }
    }
    if (!hasProducer && costlyEconomy())
        return exhaustedEconomyResult = true;

    const int house = getHouse()->getHouseID();
    int cheapest = std::numeric_limits<int>::max();
    for (Uint32 item = Unit_FirstID; item < Num_ItemID; ++item) {
        if (!isUnit(item) || isAmbientUnit(item)) continue;
        const auto& spec = currentGame->objectData.data[item][house];
        if (spec.enabled && spec.price > 0 && spec.techLevel <= getHouse()->getTechLevel())
            cheapest = std::min(cheapest, spec.price);
    }
    if (cash >= cheapest) return false;
    // Include real offers, including other production-house prices and discounted imports.
    for (const auto* structure : getStructureList()) {
        if (structure->getOwner() != getHouse() || !structure->isABuilder()) continue;
        const auto* builder = static_cast<const BuilderBase*>(structure);
        const Uint32 pending = builder->getCurrentProducedItem();
        if (builder->getProductionQueueSize() > 0 && builder->getCurrentProductionPrice() > 0
            && builder->getProductionProgress() >= builder->getCurrentProductionPrice()
            && (isUnit(pending) || pending == Structure_Refinery
                || (currentGame->isCitySimEnabled() && DuneCity::isCityZoneStructure(pending)))) return false;
        for (const auto& offer : builder->getBuildList())
            if (isUnit(offer.itemID) && offer.price > 0
                && campaignAvailableToBuild(builder, offer.itemID))
                cheapest = std::min(cheapest, int(offer.price));
    }
    if (cash >= cheapest) return false;

    for (const auto* unit : getUnitList())
        if (unit->getOwner() == getHouse() && unit->getHealth() > 0
            && isHarvesterLikeObject(unit) && harvesterGetAmountOfSpice(unit) > 0) return false;

    if (const auto* sim = currentGame->getCitySimulation();
        currentGame->isCitySimEnabled() && sim && sim->getCityTax(house) > 0) {
        if (sim->getHouseState(house).taxBaseEighths > 0) return false;
        // Developing lots are future income, even before their first resident.
        for (const auto* structure : getStructureList())
            if (structure->getOwner() == getHouse()
                && DuneCity::isCityZoneStructure(structure->getItemID())) return false;
    }

    if (honestEnemyKnowledgeActive()) {
        bool collector=false,carried=false;
        std::vector<int> regions;
        for (const auto* unit : getUnitList())
            if (unit->getOwner()==getHouse() && unit->getHealth()>0 && isHarvesterLikeObject(unit)) {
                collector=true;
                carried=getHouse()->hasCarryalls();
                if (!carried) regions.push_back(getMap().vehicleTerrainRegion(unit->getLocation()));
            }
        // No collector and no affordable/ready production above: this is an own-income fact,
        // not a claim that an unobserved map is empty.
        if (!collector) { exhaustedEconomyResult=true; return true; }
        std::sort(regions.begin(),regions.end());
        size_t surveyed=0;
        for (const auto& [at, record] : knownEnemyKnowledge().terrain) {
            if (!QuantBotKnowledge::recent(record,now)) continue;
            ++surveyed;
            if (record.spice<=0) continue;
            const int region=getMap().vehicleTerrainRegion(Coord(at.second,at.first));
            if (region!=0 && (carried || std::binary_search(regions.begin(),regions.end(),region))) return false;
        }
        if (surveyed!=size_t(getMap().getSizeX())*getMap().getSizeY()) return false;
        exhaustedEconomyResult=true;
        return true;
    }
    // Reuse the resource snapshot already refreshed by update(). A zero total
    // proves no reachable field; a nonzero total also checks terrain connectivity
    // rather than treating spice on an isolated island as future income.
    if (lastCalculatedSpice > 0) {
        // Where our harvesters and drop-offs can reach is fixed for this call:
        // collect it once, never per spice tile, or a broke house with a large
        // army pays tiles x objects on every evaluation.
        bool carried = false;
        std::vector<int> regions;
        for (const auto* unit : getUnitList())
            if (unit->getOwner() == getHouse() && unit->getHealth() > 0 && isHarvesterLikeObject(unit)) {
                if (getHouse()->hasCarryalls()) { carried = true; break; }
                regions.push_back(currentGameMap->vehicleTerrainRegion(unit->getLocation()));
            }
        if (!carried)
            for (const auto* structure : getStructureList())
                if (structure->getOwner() == getHouse() && structure->acceptsHarvesterDropoff())
                    regions.push_back(currentGameMap->vehicleTerrainRegion(structure->getLocation()));
        std::sort(regions.begin(), regions.end());
        if (carried || !regions.empty())
            for (int y = 0; y < currentGameMap->getSizeY(); ++y)
                for (int x = 0; x < currentGameMap->getSizeX(); ++x) {
                    const auto* tile = currentGameMap->getTile(x, y);
                    if (!tile->hasSpice() || tile->getSpice()<=0) continue;
                    const int region = currentGameMap->vehicleTerrainRegion(Coord(x, y));
                    if (region != 0 && (carried || std::binary_search(regions.begin(), regions.end(), region)))
                        return false;
                }
    }
    exhaustedEconomyResult = true;
    return true;
}

bool QuantBot::declinesUnfundedRepair(const UnitBase* unit) const {
    if (honestEnemyKnowledgeActive() && !defenceOrdersAllowed(unit)) return false;
    if (!exhaustedArmyEconomy() || !campaignCombatUnit(unit)
        || unitRole(unit, {UnitRole::Human, UnitRole::Defence, UnitRole::BaseDefence,
            UnitRole::LiveDefence, UnitRole::Escort, UnitRole::ColonyGuard}) != UnitRole::Free) return false;
    const FixPoint cash = getHouse()->getStartingCredits() + getHouse()->getEarnedCredits();
    const int steps = (unit->getMaxHealth() - unit->getHealth()).ceil();
    // House::payCredits stops once lround(cash) is zero, even when the raw
    // balance could cover another 0.1-credit repair point. Before the final
    // point the yard must still have at least half a credit to debit it.
    return steps > 0 && cash < FixPoint(1) / 2 + (steps - 1) * UNIT_REPAIRCOST;
}

void QuantBot::releaseExhaustedArmyRepairs() {
    if (!exhaustedArmyEconomy()) return;
    for (const auto* structure : getStructureList()) {
        if (structure->getOwner() != getHouse() || structure->getItemID() != Structure_RepairYard) continue;
        auto* yard = const_cast<RepairYard*>(static_cast<const RepairYard*>(structure));
        if (auto* unit = yard->getRepairUnit(); yard->getContainedRepairUnit() && declinesUnfundedRepair(unit)) {
            unit->cancelCarryallPickup();
            yard->deployRepairUnit();
        }
    }
    for (const auto* unit : getUnitList()) {
        if (!unit->isActive() || !declinesUnfundedRepair(unit)) continue;
        const auto* target = honestEnemyKnowledgeActive() ? observedArmyTarget(unit) : unit->getTarget();
        if (target && target->getOwner() == getHouse() && target->getItemID() == Structure_RepairYard) {
            const_cast<UnitBase*>(unit)->cancelCarryallPickup();
            doSetAttackMode(unit, GUARD); // Clears the target and the yard's booking.
        }
    }
}

int QuantBot::campaignRequiredArmy(int configuredThreshold) const {
    int required = std::max(0, configuredThreshold);
    // The opening must size against a whole opposing alliance, not one of
    // its houses. OFF retains the established post-opening per-house rule.
    const bool adaptive = botConfig().force.campaignAdaptiveReadiness
        && !currentGame->isCitySimEnabled();
    if (isAlliedWithHuman() && !isCampaignEnemy()
        && (adaptive || getGameCycleCount() >= MILLI2CYCLES(15 * 60000))) {
        int strongest = 0;
        std::array<int, NUM_HOUSES> teamValues{};
        for (int h=0; h<NUM_HOUSES; ++h) {
            const House* house = getHouse(h);
            // The Natives are always "alive" but are no opposing house.
            if (!house || house->isNatives() || (!honestEnemyKnowledgeActive() && !house->isAlive())
                || house->getTeamID()==getHouse()->getTeamID()) continue;
            int value = 0;
            for (Uint32 item = Unit_FirstID; item <= (ModManager::instance().usesExtendedUnits() ? ItemID_LastID : Unit_LastID); ++item)
                if (QuantBotBuildPolicy::militaryItem(item) && item != Unit_Frigate
                    && !isAmbientUnit(item))
                    value += (honestEnemyKnowledgeActive()
                        ? knownEnemyKnowledge().itemCount(h, item, getGameCycleCount()) : house->getNumItems(item))
                        * currentGame->objectData.data[item][h].price;
            int slot = h;
            if (adaptive) {
                for (int ally = 0; ally < h; ++ally)
                    if (const House* allied = getHouse(ally); allied && allied->getTeamID() == house->getTeamID()) {
                        slot = ally;
                        break;
                    }
            }
            teamValues[slot] += value;
            strongest = std::max(strongest, teamValues[slot]);
        }
        const int opponentThreshold = std::min(std::max(2000, strongest * 5 / 4), militaryValueLimit * 3 / 4);
        required = adaptive ? std::min(required, opponentThreshold) : opponentThreshold;
        if (botConfig().force.campaignAllyStrengthFloor && !currentGame->isCitySimEnabled())
            required = std::max(required, std::min(strongest, militaryValueLimit * 3 / 4));
    }
    // Once the map is depleted, stop waiting for a larger army. A leftover
    // cash balance or a few cheap survivors must not keep the game idle.
    // Dispatch still enforces home reserves, opening and enemy wave limits.
    // Delay this fallback beyond the initial spice scan and opening phase.
    if (getGameCycleCount() >= MILLI2CYCLES(15 * 60000) && lastCalculatedSpice == 0) {
        bool depleted=true;
        if (honestEnemyKnowledgeActive()) {
            size_t surveyed=0;
            for (const auto& [at, record] : knownEnemyKnowledge().terrain)
                if (QuantBotKnowledge::recent(record,getGameCycleCount())) {
                    ++surveyed;
                    if (record.spice>0) depleted=false;
                }
            depleted=depleted && surveyed==size_t(getMap().getSizeX())*getMap().getSizeY();
        }
        if (depleted) required=0;
    }
    // CampaignHelperReadinessCap (default 0 = off): a support house stops waiting once its
    // army reaches this value, whatever the enemy alliance holds.
    if (const int cap = botConfig().force.campaignHelperReadinessCap; cap > 0 && campaignEconomySupport())
        required = std::min(required, cap);
    // QuantBot Easiest: its lower army ceiling must still be able to launch a wave.
    if (easiestCampaign()) required = EasiestPolicy::readiness(required, easiestArmyCeiling());
    return required;
}

bool QuantBot::mcvRushFirstWaveActive() const {
    return botConfig().force.rushMcvFirstWave && mcvRushStart() && customWave.launched == 0;
}

bool QuantBot::mcvRushGarrisonActive() const {
    return botConfig().force.rushMcvGarrison && mcvRushStart()
        && getHouse()->getNumItems(Structure_ConstructionYard) > 0;
}

Coord QuantBot::mcvRushHome() const {
    const StructureBase* yard = nullptr;
    for (const auto* building : getStructureList())
        if (building->getOwner() == getHouse() && building->getItemID() == Structure_ConstructionYard
            && (!yard || building->getObjectID() < yard->getObjectID())) yard = building;
    return yard ? yard->getLocation() : Coord::Invalid();
}

int QuantBot::mcvRushVisibleThreatValue() const {
    const Coord home = mcvRushHome();
    if (home.isInvalid()) return 0;
    const int team = getHouse()->getTeamID();
    int value = 0;
    for (const auto* unit : getUnitList()) {
        if (!currentlyObserves(unit, team, true)) continue;
        if (unit->getOwner()->getTeamID() == team || unit->getOwner()->isNatives()) continue;
        if (unit->getHealth() <= 0 || !unit->isActive() || !unit->isAGroundUnit() || !unit->canAttack()
            || blockDistance(home, unit->getLocation()) > 16) continue;
        value += currentGame->objectData.data[unit->getItemID()][unit->getProductionHouseID()].price;
    }
    return value;
}

int QuantBot::mcvRushHomeUnitValue(const UnitBase* unit, Coord home) const {
    if (!orderableCombatUnit(unit) || !unit->isAGroundUnit()
        || blockDistance(home, unit->getLocation()) > 16
        || unitRole(unit, {UnitRole::Human, UnitRole::Repair, UnitRole::Wave, UnitRole::Escort}) != UnitRole::Free)
        return 0;
    return (FixPoint(currentGame->objectData.data[unit->getItemID()][unit->getProductionHouseID()].price)
        * unit->getHealth() / unit->getMaxHealth()).lround();
}

int QuantBot::mcvRushHomeArmyValue() const {
    const Coord home = mcvRushHome();
    if (home.isInvalid()) return 0;
    int value = 0;
    for (const auto* unit : getUnitList()) value += mcvRushHomeUnitValue(unit, home);
    return value;
}

void QuantBot::maintainMcvHomeGuard() {
    if (!mcvRushGarrisonActive()) return;
    const Coord home = mcvRushHome();
    std::vector<Uint32> available;
    for (const auto* unit : getUnitList())
        if (orderableCombatUnit(unit) && unit->isAGroundUnit()
            && unitRole(unit, {UnitRole::Human, UnitRole::Repair, UnitRole::Wave,
                UnitRole::LiveDefence, UnitRole::Escort}) == UnitRole::Free)
            available.push_back(unit->getObjectID());
    // Reuse the dispatch reservation; native defenders actually at home count
    // towards it. A departure never retires this guard or borrows its soldiers.
    for (const auto id : homeReserve(available)) {
        const auto* unit = static_cast<const UnitBase*>(getObject(id));
        if (blockDistance(unit->getLocation(), home) <= 8) {
            if (unit->getGuardPoint().isInvalid() || blockDistance(unit->getGuardPoint(), home) > 8)
                const_cast<UnitBase*>(unit)->setGuardPoint(unit->getLocation());
            if (unit->getAttackMode() != AREAGUARD) doSetAttackMode(unit, AREAGUARD);
        } else {
            withdrawUnit(unit, home, 8, nullptr, nullptr);
        }
    }
}

bool QuantBot::rushFirstWaveActive() const {
    if (mcvRushFirstWaveActive()) return true;
    return currentGame && botConfig().force.rushFirstWave
        && gameMode == GameMode::Custom && !campaignPolicyApplies() && !builderOnly()
        && (difficulty == Difficulty::Medium || difficulty == Difficulty::Hard || difficulty == Difficulty::Brutal)
        && customWave.launched == 0 && rushStartKitAllowsOpening();
}

int64_t QuantBot::rushFirstWaveReadiness(int64_t required) const {
    if (mcvRushFirstWaveActive()) return std::min<int64_t>(required, 900);
    return rushFirstWaveActive() ? std::min<int64_t>(required, 2400) : required;
}

bool QuantBot::rushWaveDefenceActive() const {
    return botConfig().force.rushWaveDefenceCheck && rushFirstWaveActive()
        && initialMilitaryValue == 0 && initialItemCount[Structure_Refinery] > 0
        && (initialItemCount[Structure_HeavyFactory] > 0 || initialItemCount[Structure_LightFactory] > 0)
        && initialItemCount[Structure_HighTechFactory] == 0;
}

bool QuantBot::rushWaveDefenceAllowsLaunch(const std::vector<Uint32>& selected, const ObjectBase* objective) const {
    // No saved clock: at six game minutes this additional gate always stands down,
    // even if losses or native readiness prevented an earlier dispatch.
    if (!rushWaveDefenceActive()) return true;
    if (getGameCycleCount() >= MILLI2CYCLES(6 * 60000)) {
        traceDecision("rush_wave_defence", AITelemetry::Record().set("hold", 0).set("deadline", 1));
        return true;
    }
    const int team = getHouse()->getTeamID();
    int64_t own = 0;
    int x = 0, y = 0, count = 0, standOff = std::numeric_limits<int>::max();
    const UnitBase* lead = nullptr;
    for (const Uint32 id : selected)
        if (const auto* unit = dynamic_cast<const UnitBase*>(getObject(id))) {
            own += liveValue(unit);
            x += unit->getX(); y += unit->getY(); ++count;
            standOff = std::min(standOff, std::max(1, unit->getWeaponRange()));
            if (!lead || (lead->isInfantry() && !unit->isInfantry())) lead = unit;
        }
    if (!lead) return true;
    const Coord start(x / count, y / count);
    auto tiles = [](Coord a, Coord b) { return std::max(std::abs(a.x - b.x), std::abs(a.y - b.y)); };
    auto distanceToApproach = [&](Coord at, Coord end) {
        if (end.isInvalid()) return std::numeric_limits<int>::max();
        const int dx = end.x - start.x, dy = end.y - start.y;
        const int64_t squared = int64_t(dx) * dx + int64_t(dy) * dy;
        const int64_t along = squared > 0
            ? std::clamp<int64_t>(int64_t(at.x - start.x) * dx + int64_t(at.y - start.y) * dy, 0, squared) : 0;
        const Coord nearest = squared > 0 ? Coord(start.x + int(dx * along / squared),
                                                  start.y + int(dy * along / squared)) : start;
        return tiles(at, nearest);
    };
    const bool fog = currentGame->getGameInitSettings().getGameOptions().fogOfWar;
    auto observed = [&](const ObjectBase* contact) {
        if (honestEnemyKnowledgeActive()) return contact && currentlyObserves(contact, team);
        if (!contact || !contact->isVisible(team)) return false;
        if (!fog) return true;
        // Object visibility is also a cloak/ownership flag; it is not proof
        // that our house has actually seen this tile through the fog.
        const Coord at = contact->getClosestPoint(start);
        return getMap().tileExists(at) && getMap().getTile(at)->isExploredByTeam(team)
            && !getMap().getTile(at)->isFoggedByTeam(team);
    };
    if (!observed(objective)) objective = nullptr;
    std::array<Coord, 2> approaches{{Coord::Invalid(), Coord::Invalid()}};
    auto approach = [&](const ObjectBase* target) {
        if (!target) return Coord::Invalid();
        const Coord end = target->getClosestPoint(start);
        const int length = tiles(start, end);
        // Judge the firing edge, not a fictional march through the whole building.
        const int steps = std::max(0, length - standOff);
        return length > 0 ? Coord(start.x + (end.x - start.x) * steps / length,
                                  start.y + (end.y - start.y) * steps / length) : start;
    };
    approaches[0] = approach(objective);
    // The recorded front is only an observation anchor. Plain Hunt can initially
    // select something else; inspect that legitimately visible approach too.
    const ObjectBase* nativeTarget = honestEnemyKnowledgeActive()
        ? lead->findClosestTargetForTeam(team) : lead->findClosestTarget();
    if (!observed(nativeTarget)) nativeTarget = nullptr;
    approaches[1] = approach(nativeTarget);
    std::vector<const StructureBase*> turrets;
    for (const auto* turret : getStructureList())
        if (turret->getOwner()->getTeamID() != team && !turret->getOwner()->isNatives()
            && (!honestEnemyKnowledgeActive() || currentlyObserves(turret, team))
            && turret->isActive() && turret->getHealth() > 0 && observed(turret)
            && (turret->getItemID() == Structure_RocketTurret || turret->getItemID() == Structure_GunTurret))
            turrets.push_back(turret);
    // Forecast the first defensive screen, not an imaginary march through the
    // observation anchor (which can be a yard behind otherwise separated guns).
    // Supporting guns covering that first fight count together with the screen.
    const StructureBase* screen = nullptr;
    for (const auto* turret : turrets)
        if (turret == nativeTarget) { screen = turret; break; }
    int screenDistance = std::numeric_limits<int>::max();
    if (!screen && objective)
        for (const auto* turret : turrets) {
            if (turret->getOwner()->getTeamID() != objective->getOwner()->getTeamID()
                || distanceToApproach(turret->getLocation(), objective->getClosestPoint(start)) > turret->getWeaponRange())
                continue;
            const int distance = tiles(lead->getLocation(), turret->getClosestPoint(lead->getLocation()));
            if (distance < screenDistance) { screen = turret; screenDistance = distance; }
        }
    if (screen) approaches[0] = screen->getClosestPoint(start);
    else if (nativeTarget) approaches[0] = nativeTarget->getClosestPoint(start);
    int64_t peakTurretValue = 0;
    int peakTurrets = 0;
    for (const Coord end : approaches) {
        if (end.isInvalid()) continue;
        const int length = tiles(start, end);
        for (int step = 0; step <= length; ++step) {
            const Coord at = length > 0 ? Coord(start.x + (end.x - start.x) * step / length,
                                               start.y + (end.y - start.y) * step / length) : start;
            int64_t cover = 0;
            int covering = 0;
            for (const auto* turret : turrets)
                if (tiles(at, turret->getClosestPoint(at)) <= turret->getWeaponRange()) {
                    cover += liveValue(turret);
                    ++covering;
                }
            if (cover > peakTurretValue) { peakTurretValue = cover; peakTurrets = covering; }
        }
    }
    int64_t mobile = 0;
    int mobileUnits = 0;
    for (const auto* unit : getUnitList())
        if (unit->getOwner()->getTeamID() != team && !unit->getOwner()->isNatives()
            && (!honestEnemyKnowledgeActive() || currentlyObserves(unit, team))
            && unit->isActive() && unit->getHealth() > 0 && unit->canAttack()
            && mobileCombatItem(unit->getItemID()) && observed(unit)
            && (distanceToApproach(unit->getLocation(), approaches[0]) <= 12
                || distanceToApproach(unit->getLocation(), approaches[1]) <= 12)) {
            mobile += liveValue(unit);
            ++mobileUnits;
        }
    const auto& config = botConfig().force;
    // Static guns' purchase prices understate their sustained fire on cheap
    // units. The experimental weight and combined margin are independently
    // configurable; overlapping Rocket/Gun cover is counted at the same point.
    const int64_t defence = mobile + (peakTurretValue * config.rushWaveDefenceTurretWeightPercent + 99) / 100;
    const int64_t required = (defence * config.rushWaveDefenceMarginPercent + 99) / 100;
    const bool hold = own < required;
    traceDecision("rush_wave_defence", AITelemetry::Record().set("hold", int(hold)).set("deadline", 0)
        .set("healthy_wave_value", own).set("required_value", required)
        .set("peak_turret_value", peakTurretValue).set("peak_turrets", peakTurrets)
        .set("visible_mobile_value", mobile).set("visible_mobile_units", mobileUnits)
        .set("margin_percent", config.rushWaveDefenceMarginPercent)
        .set("turret_weight_percent", config.rushWaveDefenceTurretWeightPercent)
        .set("objective", objective ? objective->getObjectID() : NONE_ID)
        .set("native_target", nativeTarget ? nativeTarget->getObjectID() : NONE_ID)
        .set("screen", screen ? screen->getObjectID() : NONE_ID)
        .set("approach_x", approaches[0].x).set("approach_y", approaches[0].y));
    return !hold;
}

int QuantBot::houseAttackThreshold() const {
    // Campaign mode: the difficulty's threshold; Custom: the global one, except Brutal's own.
    const QuantBotConfig& config = botConfig();
    const int cityPercent = cityCampaignBrutalAttackPercent();
    const float percent = cityPercent > 0 ? cityPercent / 100.0f
        : (gameMode == GameMode::Campaign || difficulty == Difficulty::Brutal)
        ? config.getSettings(static_cast<int>(difficulty)).attackThresholdPercent : config.attackThresholdPercent;
    const FixPoint threshold = FixPoint(static_cast<int>(percent * 100)) / 100;
    const bool vanillaCustom = gameMode == GameMode::Custom && !getHouse()->isPowerRequired();
    const int required = reachableAttackThreshold(vanillaCustom
        ? DuneCity::vanillaAttackThreshold((militaryValueLimit * threshold).lround(), static_cast<int>(difficulty))
        : (militaryValueLimit * threshold).lround());
    // A Razor mission hands the player a few units worth most of a wave at the mod's prices. They are no
    // reason to march on a finished base: the wave waits for an army of the house's own.
    const int own = costlyEconomy() && currentGame->getGameInitSettings().isRazorMissionsCampaign()
        ? SimpleArmyPolicy::reachableReadiness(required + std::clamp(initialMilitaryValue, 0, required),
            militaryUnitValue(), getHouse()->getCredits(), lastCalculatedSpice) : required;
    const auto boom = cityBoomSpiceKind();
    const int waiting = lastCalculatedSpice > 0 && customWave.launched == 0 && boom != CityBoomKind::Native && boom != CityBoomKind::ShortTax
        ? std::max(12000, required) : own;
    // QuantBot Easiest: its lower army ceiling must still be able to launch a wave.
    return rushFirstWaveReadiness(easiestCustom() ? EasiestPolicy::readiness(waiting, easiestArmyCeiling()) : waiting);
}

namespace {
// The custom-game military limit of \a settings on this map (the size classes of QuantBot's
// initialisation, QuantBot.cpp).
int customMapLimit(const QuantBotConfig::DifficultySettings& settings) {
    const int mapsize = currentGameMap ? currentGameMap->getSizeX() * currentGameMap->getSizeY() : 4096;
    return mapsize <= 1024 ? settings.militaryValueLimitCustomSmallMap
        : mapsize <= 4096 ? settings.militaryValueLimitCustomMediumMap
        : mapsize <= 16384 ? settings.militaryValueLimitCustomLargeMap
        : settings.militaryValueLimitCustomHugeMap;
}
} // namespace

int QuantBot::reachableAttackThreshold(int required) const {
    // Custom games only (docs/ai-scenario-matrix.md, "Difficulty ladder"): campaign enemies keep
    // their scripted readiness and helpers do not launch waves.
    if (builderOnly() || currentGame == nullptr || campaignPolicyApplies()) return required;
    required = SimpleArmyPolicy::reachableReadiness(required, militaryUnitValue(), getHouse()->getCredits(),
                                                    lastCalculatedSpice);
    // The opening of a whole-army house that started without an army able to launch a wave (a
    // Construction Yard or small-army start, the one ForceConcentrationPolicy::openingReadiness
    // holds to full readiness) ends at its own threshold share of at most Medium's limit: a
    // higher difficulty's larger limit buys a larger army later, not a later first wave. Brutal
    // waiting for 20,000 (25% of 80,000) on a 96x96 map was killed at home by Medium's first wave
    // of 10,000 in 23 of 72 ladder games; now Brutal 6,250, Hard 7,500, Medium 10,000. A starting
    // army that can strike keeps its thresholds (quantbot_ffa_army_deploys).
    if (autonomousCustomArmy() && customWave.launched == 0
        && initialMilitaryValue < ForceConcentrationPolicy::scaledReadiness(required, waveReadinessPercent())) {
        const auto& config = botConfig();
        const float own = config.getSettings(static_cast<int>(difficulty)).attackThresholdPercent;
        const int base = std::min(militaryValueLimit,
                                  customMapLimit(config.getSettings(static_cast<int>(Difficulty::Medium))));
        required = std::min(required, (base * (FixPoint(static_cast<int>(own * 100)) / 100)).lround());
    }
    return required;
}

bool QuantBot::bundleArmyReady() const {
    // The house attack threshold at the configured wave readiness (100% under I before the first
    // wave), exactly as attack() applies it (D's outnumbered raise aside): below it the reserve
    // stays on the home rally.
    const int64_t required = rushFirstWaveReadiness(ForceConcentrationPolicy::scaledReadiness(
        houseAttackThreshold(), openingReadinessPercent()));
    return militaryUnitValue() >= required;
}


void QuantBot::attack(int militaryValue) {
    AITelemetry::PerformanceScope perfScope("ai.attack", getGameCycleCount(), getHouse()->getHouseID());
	if (builderOnly()) {
		attackTimer = std::numeric_limits<Sint32>::max();
		return;
	}
    if (AgentSeat::ordersAttacks(this)) return;
    if (isCampaignEnemy() && !campaignCanLaunch()) return;
    // QuantBot Easiest: no attack leaves its custom-game base in the first minutes. Base defence
    // is a separate path and is not held.
    if (easiestCustom() && EasiestPolicy::attackHeld(getGameCycleCount(),
            MILLI2CYCLES(EasiestPolicy::kCustomFirstAttackMin * 60000))) {
        attackTimer = MILLI2CYCLES(15000);
        traceDecision("attack_deferred", AITelemetry::Record().set("reason", "easiest_opening"));
        return;
    }

    // Get config for this difficulty
    const QuantBotConfig& config = botConfig();
    const QuantBotConfig::DifficultySettings& diffSettings = config.getSettings(static_cast<int>(difficulty));

    if (isCampaignEnemy()) attackTimer=0;
    else {
        const bool campaignAlly = campaignPolicyApplies() && isAlliedWithHuman();
        attackTimer = campaignAlly ? MILLI2CYCLES(60000)
            : SimpleArmyPolicy::attackDelay(MILLI2CYCLES(config.attackTimerMs),
                currentGame->getGameInitSettings().getRandomSeed(), getGameCycleCount(), getHouse()->getHouseID());
        traceDecision("attack_schedule",AITelemetry::Record().set("delay_cycles",attackTimer)
            .set("base_cycles",MILLI2CYCLES(campaignAlly ? 60000 : config.attackTimerMs)));
    }

	// Check if this difficulty is allowed to attack at all
	if (!diffSettings.attackEnabled) {
		traceDecision("attack_deferred", AITelemetry::Record().set("reason", "difficulty_disabled"));
		logDebug("Don't attack. Difficulty %d has attackEnabled = false", static_cast<int>(difficulty));
		return;
	}
    const bool exhausted = exhaustedArmyEconomy();
    if (exhausted) releaseExhaustedArmyRepairs();

    if (!isCampaignEnemy()) tryLaunchOrnithopterStrike(diffSettings, config);
    if (mcvRushGarrisonActive() && getGameCycleCount() < MILLI2CYCLES(6 * 60000)) {
        attackTimer = std::min(attackTimer, static_cast<Sint32>(MILLI2CYCLES(15000)));
        traceDecision("attack_deferred", AITelemetry::Record().set("reason", "rush_mcv_garrison")
            .set("military", militaryValue).set("home_cohort_value", 1050));
        traceDecision("rush_mcv_garrison", AITelemetry::Record()
            .set("military", militaryValue).set("home_cohort_value", 1050));
        return;
    }

	// Main attack loop - check military strength threshold
	// Campaign mode: Use difficulty-specific threshold from config
	// Custom mode: global threshold, except Brutal uses its 25% difficulty threshold.
	float attackThresholdPercent = cityCampaignBrutalAttackPercent() > 0 ? cityCampaignBrutalAttackPercent() / 100.0f
		: (gameMode == GameMode::Campaign || difficulty == Difficulty::Brutal)
		? diffSettings.attackThresholdPercent
		: config.attackThresholdPercent;
	const bool vanillaCustom = gameMode == GameMode::Custom && !getHouse()->isPowerRequired();
	int requiredMilitary = houseAttackThreshold();
    const bool campaign = campaignPolicyApplies();
    if (campaign) requiredMilitary=campaignRequiredArmy(requiredMilitary);
    // Wave size (docs/formations.md, "Concentrating force"): the house threshold scales with
    // the wave readiness (QuantBotConfig::force.waveReadinessPercent; duel labels L / Q; D
    // raises it to 100% while the house is outnumbered).
    if (const int percent=launchReadinessPercent(); percent!=100)
        requiredMilitary=int(ForceConcentrationPolicy::scaledReadiness(requiredMilitary,percent));
    requiredMilitary = rushFirstWaveReadiness(requiredMilitary);
    // CampaignHelperUnitCapLaunch (default off): a support house at the ground unit limit
    // cannot grow its army any further, so it goes with what it has.
    if (botConfig().force.campaignHelperUnitCapLaunch && campaign && campaignEconomySupport()
        && militaryValue < requiredMilitary && militaryValue > 0 && getHouse()->isGroundUnitLimitReached()) {
        traceDecision("helper_unit_cap_launch", AITelemetry::Record().set("military", militaryValue)
            .set("required_military", requiredMilitary).set("max_units", getHouse()->getMaxUnits()));
        requiredMilitary = militaryValue;
    }
    // CampaignHelperCounterAttack (default 0): a support house that has just beaten a wave at
    // home follows it out with this percent of its readiness. Only this readiness test is
    // relaxed; the gates below and launchGroundHunt() decide the rest as usual.
    const bool counterAttack = botConfig().force.campaignHelperCounterAttack > 0 && campaign && !exhausted
        && militaryValue < requiredMilitary && campaignEconomySupport()
        && campaignHelperCounterAttackReady(militaryValue, requiredMilitary);
    if (counterAttack) {
        customWave.lastActive = getGameCycleCount();
        traceDecision("helper_counter_attack", AITelemetry::Record().set("military", militaryValue)
            .set("required_military", requiredMilitary)
            .set("percent", botConfig().force.campaignHelperCounterAttack));
    }
    // Directed waves (CounterPunch / LeaderRaid / GangUpLeader, default off): a counter-punch or a
    // raid on the leader leaves with whatever viable wave there is, past the army threshold and the
    // outnumbered gate; while such a window may open the next check comes in 15 s.
    pendingDirected = directedWave();
    pendingDirectedCycle = getGameCycleCount();
    if (pendingDirected.watch) attackTimer = std::min(attackTimer, static_cast<Sint32>(MILLI2CYCLES(15000)));
    // JoinAllyWaves (team play): an allied QuantBot's wave that has just left is joined by
    // whatever viable wave we have, whatever our own readiness.
    if (!exhausted && militaryValue < requiredMilitary
        && !(honestEnemyKnowledgeActive() ? alliedOffensiveContact(false) != nullptr : allyWaveObjective() != nullptr) && !counterAttack
        && !pendingDirected.bypass) {
        // Recheck readiness promptly; do not miss a short-lived strength window.
        if (rushFirstWaveActive() && attackTimer > MILLI2CYCLES(15000))
            traceDecision("rush_first_wave_retry", AITelemetry::Record().set("previous_delay", attackTimer)
                .set("delay", MILLI2CYCLES(15000)).set("reason", "army_threshold"));
        if (campaign || (vanillaCustom && difficulty == Difficulty::Brutal) || rushFirstWaveActive())
            attackTimer = std::min(attackTimer, static_cast<int>(MILLI2CYCLES(15000)));
		traceDecision("attack_deferred", AITelemetry::Record().set("reason", "army_threshold").set("military", militaryValue).set("limit", militaryValueLimit)
            .set("required_military", requiredMilitary));
		logDebug("Don't attack. Not enough troops: house: %d  dif: %d  mStr: %d  mLim: %d (need %.1f%%)",
			getHouse()->getHouseID(), static_cast<Uint8>(difficulty), militaryValue, militaryValueLimit, attackThresholdPercent * 100.0f);
		return;
	}

	// Campaign attacks must remain possible after losing a repair yard, or on
    // scenarios where it cannot be built. Repair remains useful, not mandatory.
    // A Fighter cannot build one, so it never waits for one either, unless an agent seat builds for it.
	if (!campaign && !exhausted && (!fighterOnly() || AgentSeat::ownsBuild(this)) && !lightFirstOpening() && !mcvRushFirstWaveActive() && (difficulty!=Difficulty::Medium || initialItemCount[Structure_RepairYard]>0) && getHouse()->getNumItems(Structure_RepairYard) == 0 && getHouse()->getTechLevel() > 4) {
		traceDecision("attack_deferred", AITelemetry::Record().set("reason", "repair_prerequisite"));
		logDebug("Don't attack. Wait until you have a repair yard.");
		return;
	}

    // Recovery suppresses fresh offensive dispatch. Base defence, repair,
    // production and the anti-air planner above are untouched: this only stops
    // new ground waves being sent out while the army is coming home or
    // rebuilding.
    if (recoveryActive() && ArmyPosturePolicy::suppressesOffensiveDispatch(armyPosture)) {
        attackTimer = std::min(attackTimer, static_cast<Sint32>(MILLI2CYCLES(15000)));
        traceDecision("attack_deferred", AITelemetry::Record().set("reason", "army_recovery")
            .set("posture", ArmyPosturePolicy::postureName(armyPosture))
            .set("posture_age_cycles", int(ArmyPosturePolicy::elapsed(getGameCycleCount(), postureSince))));
        return;
    }

    // Outnumbered dispatch gate. While the observed hostile front is at least
    // the configured multiple of what we can bring, a normal ground offensive
    // waits until healthy deployable military value reaches the configured share
    // of the CONFIGURED militaryValueLimit. Nothing here caps production or unit
    // counts, and the bypass is not permission to ignore an urgent withdrawal:
    // the posture check above runs first.
    if (recoveryActive() && !exhausted) {
        // updateArmyPosture() already surveyed this cycle on the ordinary path.
        // Recompute from live state if anything reaches here out of band, so the
        // gate never judges on a stale observation.
        if (lastSurveyCycle != getGameCycleCount()) {
            lastSurvey = surveyArmy();
            lastSurveyCycle = getGameCycleCount();
        }
        const ArmySurvey& survey = lastSurvey;
        const auto gate = offensiveDispatchGate(survey);
        const auto thresholds = postureThresholds();
        if (gate.defer && !pendingDirected.bypass) {
            attackTimer = std::min(attackTimer, static_cast<Sint32>(MILLI2CYCLES(15000)));
            traceDecision("attack_deferred", AITelemetry::Record().set("reason", "outnumbered_front")
                .set("gate_reason", gate.reason)
                .set("own_effective_power", survey.allied.offensive())
                .set("enemy_effective_power", CombatPowerPolicy::hostileGroundOnly(survey.hostileFront))
                .set("enemy_air_power", survey.hostileFront.air)
                .set("outnumbered_bps", thresholds.outnumberedBps)
                .set("configured_limit", militaryValueLimit)
                .set("bypass_threshold_value",
                     ArmyPosturePolicy::dispatchBypassValue(militaryValueLimit, thresholds))
                .set("bypass_bps", thresholds.dispatchBypassBps)
                .set("healthy_deployable_value", survey.deployableValue)
                .set("healthy_deployable_ground_value", survey.deployableGroundValue)
                .set("healthy_deployable_air_value", survey.deployableAirValue)
                .set("bypass", gate.bypass)
                .set("front_observed", survey.frontObserved));
            return;
        }
        if (gate.outnumbered) traceDecision("attack_outnumbered_bypass", AITelemetry::Record()
            .set("gate_reason", gate.reason)
            .set("own_effective_power", survey.allied.offensive())
            .set("enemy_effective_power", CombatPowerPolicy::hostileGroundOnly(survey.hostileFront))
            .set("configured_limit", militaryValueLimit)
            .set("bypass_threshold_value",
                 ArmyPosturePolicy::dispatchBypassValue(militaryValueLimit, thresholds))
            .set("healthy_deployable_value", survey.deployableValue)
            .set("healthy_deployable_ground_value", survey.deployableGroundValue)
            .set("healthy_deployable_air_value", survey.deployableAirValue));
    }

    // Garrison (G, test-only, docs/formations.md "Round 5"): while the remembered enemy army
    // outnumbers ours, no wave leaves; the reserve holds the protected rally and the enemy
    // attacks into the turrets. The next check after a won defence launches as usual.
    if (garrisoned()) {
        ++forceStats.garrisonHolds;
        attackTimer = std::min(attackTimer, static_cast<Sint32>(MILLI2CYCLES(15000)));
        traceDecision("attack_deferred", AITelemetry::Record().set("reason", "garrison")
            .set("own_value", ownGroundArmyValue()).set("enemy_estimate", enemyThreatEstimate()));
        return;
    }

    if (teamAttackCoordinator() && !teamAttackReady()) {
        attackTimer = std::min(attackTimer, static_cast<Sint32>(MILLI2CYCLES(5000)));
        traceDecision("attack_deferred", AITelemetry::Record().set("reason", "team_wait_partner"));
        return;
    }

    launchGroundHunt();
    if (isCampaignEnemy()) tryLaunchOrnithopterStrike(diffSettings, config);
}

bool QuantBot::managesAutonomousLauncherHunt(const UnitBase* unit) const {
    return currentGame && huntingLauncher(unit) && unitRole(unit, {UnitRole::Human}) == UnitRole::Free;
}

bool QuantBot::managesAutonomousRocketHunt(const UnitBase* unit) const {
    // A Trooper answers aircraft with its own SmallRocket over five tiles, not the
    // launcher's Rocket over nine, so the projectile is not the same one. What is the
    // same is the selection problem: the engine releases any flying target beyond
    // weapon range, so a distant Ornithopter stalls a hunting Trooper exactly as it
    // stalls a hunting launcher. They share the candidate filter for that reason and
    // nothing else - the close-range spacing and the tracked wave stay launcher-only.
    return currentGame && unitRole(unit, {UnitRole::Human}) == UnitRole::Free
        && (huntingLauncher(unit)
            || (engineHuntAttack(unit)
                && (unit->getItemID()==Unit_Trooper || unit->getItemID()==Unit_Troopers)));
}

bool QuantBot::engineHuntAttack(const UnitBase* unit) const {
    return unit && unit->getOwner()==getHouse() && unit->isAGroundUnit()
        && unit->getAttackMode()==HUNT && autonomousCustomArmy();
}

bool QuantBot::huntingLauncher(const UnitBase* unit) const {
    // The true launchers only. Deviators keep their established non-Hunt
    // spacing, and no other hunting attacker is pulled out of contact here.
    return engineHuntAttack(unit)
        && (unit->getItemID()==Unit_Launcher || unit->getItemID()==Unit_EliteLauncher);
}

int QuantBot::launcherEscapeRange(const UnitBase* launcher, const QuantBotKnowledge::Contact& threat) const {
    // Fresh observation only, as the legacy visibility gate: no dodging a remembered ghost.
    if (!threat.current || threat.structure || isFlyingUnit(threat.item) || !threat.armed) return 0;
    const int weaponRange = currentGame->objectData.data[launcher->getItemID()][getHouse()->getHouseID()].weaponrange;
    if (weaponRange <= 2) return 0;
    const int reach = std::max(1, threat.range);
    const int closeBand = std::min(reach + 1, weaponRange / 2 + 1);
    if (blockDistance(launcher->getLocation(), threat.location).lround() > closeBand) return 0;
    return std::clamp(reach + 2 + botConfig().force.launcherKiteExtraDistance, closeBand + 1, weaponRange);
}

int QuantBot::launcherEscapeRange(const UnitBase* launcher, const ObjectBase* threat) const {
    if (!launcher || !threat || !currentGame || !threat->isAUnit()) return 0;
    const auto* hostile = static_cast<const UnitBase*>(threat);
    if (!hostile->isActive() || hostile->getHealth()<=0 || hostile->isAFlyingUnit()) return 0;
    if (!hostile->getOwner() || !launcher->getOwner()
        || hostile->getOwner()->getTeamID()==launcher->getOwner()->getTeamID()) return 0;
    // Observation only: an enemy this house cannot see does not move its units.
    if (!hostile->isVisible(launcher->getOwner()->getTeamID())) return 0;
    // Only an enemy that can actually shoot this launcher is a reason to stop
    // firing and move. A worker or a carryall closing on it is not.
    if (!hostile->canAttack(launcher)) return 0;
    const int weaponRange = currentGame->objectData.data[launcher->getItemID()]
        [getHouse()->getHouseID()].weaponrange;
    if (weaponRange <= 2) return 0;                 // Nothing to kite with.
    const int reach = std::max(1, hostile->getWeaponRange());
    // "Too close" needs both: inside the enemy's own reach and inside the inner
    // part of the launcher's band. A distant enemy therefore never pulls an
    // attacker backwards, including one that has just landed a hit.
    const int closeBand = std::min(reach + 1, weaponRange/2 + 1);
    if (blockDistance(launcher->getLocation(),hostile->getLocation()).lround() > closeBand) return 0;
    // Keep the extra two-tile escape inside the launcher's own firing range.
    // The close-band trigger stays unchanged: distant enemies never cause a dodge.
    return std::clamp(reach + 2 + botConfig().force.launcherKiteExtraDistance,
                      closeBand + 1, weaponRange);
}

const ObjectBase* QuantBot::closeThreatWhileHunting(const UnitBase* launcher, const ObjectBase* knownThreat,
                                                    int* desiredRange) const {
    if (!huntingLauncher(launcher) || !launcher->isActive() || !launcher->isRespondable()) return nullptr;
    // Everything that outranks fresh offence keeps outranking it: a human order,
    // a repair run, a carryall pickup and a live defence contact stay with their
    // owner rather than being turned into a dodge. The one exception is a
    // launcher hunting an attack on a building we own: that contact is answered
    // by hunting it, so the launcher keeps its spacing step and resumes firing
    // across the gap instead of dying at point-blank range in its own base.
    const UnitRole role = unitRole(launcher, {UnitRole::Human, UnitRole::Repair,
                                              UnitRole::BaseDefence, UnitRole::LiveDefence});
    if (role == UnitRole::Human || role == UnitRole::Repair || role == UnitRole::LiveDefence) return nullptr;
    if (static_cast<const GroundUnit*>(launcher)->isAwaitingPickup()) return nullptr;
    const ObjectBase* threat = nullptr;
    int range = 0;
    if (knownThreat) {
        // A hit is authoritative about who is shooting, but not about distance.
        range = launcherEscapeRange(launcher,knownThreat);
        if (range) threat = knownThreat;
    } else {
        FixPoint nearest = FixPt_MAX;
        auto consider = [&](const ObjectBase* candidate) {
            const int candidateRange = launcherEscapeRange(launcher,candidate);
            if (!candidateRange) return;
            const FixPoint distance = blockDistance(launcher->getLocation(),candidate->getLocation());
            if (!threat || distance < nearest
                || (distance == nearest && candidate->getObjectID() < threat->getObjectID())) {
                nearest = distance; threat = candidate; range = candidateRange;
            }
        };
        // Nobody outside this radius can qualify: the close band is at most half
        // the launcher's own range plus one. Searching the engine's tile grid
        // over that small box keeps the work per launcher constant, instead of
        // walking the whole unit list once per launcher - which in a match with
        // hundreds of units would make an ordinary pass quadratic.
        const int weaponRange = currentGame->objectData.data[launcher->getItemID()]
            [getHouse()->getHouseID()].weaponrange;
        const int radius = std::max(1, weaponRange/2 + 1);
        const Coord at = launcher->getLocation();
        if (currentGameMap) {
            // Fixed ascending tile order, so every peer examines the same
            // candidates and the distance/id tie-break alone decides.
            for (int y = at.y - radius; y <= at.y + radius; ++y)
                for (int x = at.x - radius; x <= at.x + radius; ++x) {
                    if (!currentGameMap->tileExists(x,y)) continue;
                    const Tile* tile = currentGameMap->getTile(x,y);
                    if (!tile || !tile->hasAGroundObject()) continue;
                    for (const Uint32 id : tile->getNonInfantryGroundObjectList()) consider(getObject(id));
                    for (const Uint32 id : tile->getInfantryList()) consider(getObject(id));
                }
        } else {
            // No grid to search yet: the ordinary list, same tie-break.
            for (const UnitBase* candidate : getUnitList()) consider(candidate);
        }
    }
    if (threat && desiredRange) *desiredRange = range;
    return threat;
}

bool QuantBot::escapeKnownThreatWhileHunting(const UnitBase* launcher, Uint32 knownThreatID) {
    if (!huntingLauncher(launcher) || !launcher->isActive() || !launcher->isRespondable()
        || !defenceOrdersAllowed(launcher) || static_cast<const GroundUnit*>(launcher)->isAwaitingPickup()) return false;
    const UnitRole role = unitRole(launcher, {UnitRole::Repair, UnitRole::BaseDefence, UnitRole::LiveDefence});
    if (role == UnitRole::Repair || role == UnitRole::LiveDefence) return false;
    const QuantBotKnowledge::Contact* best = nullptr;
    int range = 0;
    FixPoint nearest = FixPt_MAX;
    const auto consider = [&](const QuantBotKnowledge::Contact& contact) {
        const int desired = launcherEscapeRange(launcher, contact);
        if (!desired) return;
        const auto distance = blockDistance(launcher->getLocation(), contact.location);
        if (!best || distance < nearest || (distance == nearest && contact.id < best->id)) {
            best = &contact; nearest = distance; range = desired;
        }
    };
    if (knownThreatID != NONE_ID) {
        if (const auto* contact = defenceContact(knownThreatID)) consider(*contact);
    } else for (const auto& [id, contact] : knownEnemyKnowledge().contacts)
        if (QuantBotKnowledge::retained(contact, getGameCycleCount())
            && QuantBotKnowledge::hostile(contact, *currentGame, getHouse()->getTeamID())) consider(contact);
    if (!best) return false;
    const Coord anchor = launcher->getGuardPoint();
    kiteAwayFromThreat(launcher, best->location, best->id, range);
    if (role == UnitRole::BaseDefence) const_cast<UnitBase*>(launcher)->setGuardPoint(anchor);
    return true;
}

bool QuantBot::escapeCloseThreatWhileHunting(const UnitBase* launcher, const ObjectBase* knownThreat) {
    if (honestEnemyKnowledgeActive())
        return escapeKnownThreatWhileHunting(launcher, knownThreat ? knownThreat->getObjectID() : Uint32(NONE_ID));
    int desiredRange = 0;
    const ObjectBase* threat = closeThreatWhileHunting(launcher, knownThreat, &desiredRange);
    if (!threat) return false;
    // The established spacing helper, which issues one forced step and restores
    // Hunt after it. No Area Guard, no new target, no change to the tracked
    // army: this stays a hunter that is opening a firing gap.
    const bool baseHunter=unitRole(launcher, {UnitRole::BaseDefence}) == UnitRole::BaseDefence;
    kiteAwayFromThreat(launcher,threat,desiredRange);
    // The spacing move sets a guard point; the base hunter still has no post.
    if (baseHunter) const_cast<UnitBase*>(launcher)->setGuardPoint(Coord::Invalid());
    return true;
}

int QuantBot::waveFormationShape() const {
    return waveFormationOverride != kNoWaveFormationOverride ? waveFormationOverride : botConfig().waveFormation;
}

void QuantBot::launchGroundHunt() {
    if (builderOnly()) return;
    const bool honest = honestEnemyKnowledgeActive();
    const HarvesterRaidPlan harvesterRaid = planHarvesterRaid();
    const bool limited = isCampaignEnemy();
    const bool custom = !campaignPolicyApplies();
    const bool firstWave = rushFirstWaveActive();
    const bool mcvFirstWave = mcvRushFirstWaveActive();
    const int firstWaveMinimum = mcvFirstWave ? 0 : rushFirstWaveReadiness(minWaveValue());
    int legacyFirstWaveReadiness = 0;
    if (limited && !campaignCanLaunch()) return;
    const auto profile = limited ? campaignProfile()
        : CampaignDifficultyPolicy::profile(static_cast<int>(difficulty),getHouse()->getTechLevel());
    // Caps apply to this dispatch. The roster separately tracks all survivors.
    CampaignDifficultyPolicy::Pressure pressure;
    const float ratio = botConfig().getSettings(static_cast<int>(difficulty)).attackForceMilitaryValueRatio;
    int percent = std::isfinite(ratio) ? static_cast<int>(std::clamp(ratio,0.0f,1.0f)*100.0f+0.5f) : 0;
    // Campaign roles define commitment even with older saved config defaults.
    // Keep an explicit zero as the opt-out; each house uses its own difficulty.
    if (limited && percent>0) percent=profile.enemyCommitPercent;
    const bool exhausted = percent > 0 && exhaustedArmyEconomy();
    if (exhausted) releaseExhaustedArmyRepairs();
    int armyValue=0, committedValue=0, availableValue=0, requiredReady=0;
    // Ground pressure is tracked on its own: ornithopters and other non-ground
    // troops must not inflate a budget that can only ever buy ground units.
    int groundArmyValue=0, groundCommittedUnits=0, groundCommittedValue=0;
    // Custom Medium/Hard/Brutal dispatch is a single whole-army launch, by decision of
    // the project owner. No share of the standing army, no local assembly
    // cohort, no colony holdback and no per-unit exclusion for merely having a
    // target or a move order may hold a troop back. Hunters already in the
    // field are not reset; they are tracked with the army that joins them.
    const bool wholeArmy=!limited && (autonomousCustomArmy() || exhausted);
    const bool strikePool=wholeArmy && strikeStaging();
    const bool reactiveFirstStrike = customWave.launched == 0 && vanillaReactiveKnowledge();
    const bool ffaTargeting=reactiveFirstStrike || ((botConfig().force.vanillaFfaWeakestTarget
        || botConfig().force.vanillaFfaNearbyTarget) && vanillaMultiEnemyGame());
    const bool ffaSingleFront = botConfig().force.vanillaFfaSingleFront && recoveryActive()
        && vanillaMultiEnemyGame() && lastCalculatedSpice > 0;
    bool ffaDirected = ffaTargeting || ffaSingleFront;
    // Directed waves (default off): attack() decided this cycle; nothing carries over.
    const DirectedWave directed = pendingDirectedCycle == getGameCycleCount() ? pendingDirected : DirectedWave{};
    if (directed.team >= 0) ffaDirected = true;
    // JoinAllyWaves: the objective of an allied wave that has just left; ours joins it.
    const bool synchronisedTeam = wholeArmy && teamAttackCoordinator();
    const ObjectBase* allyFront = synchronisedTeam ? teamAttackObjective()
        : wholeArmy ? allyWaveObjective() : nullptr;
    const auto* knownAlly = honest && wholeArmy ? alliedOffensiveContact(synchronisedTeam) : nullptr;
    std::vector<Uint32> existingHunters;
    std::vector<SimpleArmyPolicy::Responder> candidates;
    // Launcher accounting for the dispatch audit. launchGroundHunt() has never
    // excluded launchers by type, so "no launchers in the waves" can only be a
    // live defence claim, a repair run, a human order or an empty wave - and
    // which of those it is was not observable from the ground_hunt record.
    int launcherCandidates=0, launchersHeldByDefence=0, launchersAlreadyHunting=0,
        launcherDispatched=0, launchersUnavailable=0;
    auto launcherItem=[](const UnitBase* unit) {
        return unit->getItemID()==Unit_Launcher || unit->getItemID()==Unit_EliteLauncher;
    };
    for (const auto* unit : getUnitList()) {
        if (honest && !defenceOrdersAllowed(unit)) continue;
        if (unit->getOwner()==getHouse() && launcherItem(unit)
            && (unit->getHealth()<=0 || !unit->isActive() || !unit->isRespondable()
                || unitRole(unit, {UnitRole::Human}) != UnitRole::Free)) ++launchersUnavailable;
        if (unit->getOwner()!=getHouse() || unit->getHealth()<=0 || !unit->isActive() || !unit->isRespondable()
            || !unit->canAttack() || unit->getItemID()==Unit_Saboteur
            || unitRole(unit, {UnitRole::Human}) != UnitRole::Free
            || QuantBotInternal::harvesterItem(unit->getItemID()) || unit->getItemID()==Unit_Sandworm) continue;
        // The bounded raid (including its assembling reserve) owns its light
        // vehicles, not the normal whole-army dispatch.
        if (harvesterRaid.contains(unit)) continue;
        // Summoned/scripted troops can have zero purchase price. They still
        // consume combat pressure rather than being effectively free attackers.
        const int price=std::max(100,currentGame->objectData.data[unit->getItemID()][unit->getProductionHouseID()].price);
        armyValue+=price;
        if (unit->getAttackMode()==HUNT) committedValue+=price;
        const bool ground=unit->isAGroundUnit();
        if (ground) groundArmyValue+=price;
        if (wholeArmy) {
            // A hunt party's members (Blob waves) are committed while they gather, march, wait
            // for the rear or fall back, whatever attack mode that leaves them in; so are the
            // groups of a split wave walking to or waiting at their release points.
            const bool inParty=huntPartyOf(unit->getObjectID())!=nullptr
                || (!splits.empty() && splitOf(unit->getObjectID()));
            if (ground && (unit->getAttackMode()==HUNT || inParty
                || unitRole(unit, {UnitRole::Wave}) == UnitRole::Wave)) {
                ++groundCommittedUnits; groundCommittedValue+=price;
            }
            // Aircraft keep their own planner, workers and transports cannot
            // attack, repair runs keep their unit, and a troop answering a live
            // emergency on one of our own assets - including an anti-air rescue
            // - stays on that job. Everything else is available.
            if (!ground) continue;
            if (exhausted && unitRole(unit, {UnitRole::Defence, UnitRole::BaseDefence,
                    UnitRole::LiveDefence, UnitRole::ColonyGuard}) != UnitRole::Free) continue;
            const UnitRole role=unitRole(unit, {UnitRole::Repair, UnitRole::LiveDefence});
            if (role==UnitRole::Repair) {
                if (launcherItem(unit)) ++launchersUnavailable;
                continue;
            }
            if (role==UnitRole::LiveDefence) {
                if (launcherItem(unit)) ++launchersHeldByDefence;
                continue;
            }
            // StrikeStaging pools only the free field army: a troop on its way into one of our zone
            // garrisons (a capture order at a zone, as Player's garrisonBound keeps it) and the
            // holders of a defence role stay on their jobs, and their value is not counted as ready.
            if (strikePool) {
                const auto* garrison = unit->getAttackMode()==CAPTURE && ZoneStructure::garrisonsEnabled()
                    ? (honest ? observedArmyTarget(unit) : unit->getTarget()) : nullptr;
                const bool garrisonBound=unit->getAttackMode()==CAPTURE && ZoneStructure::garrisonsEnabled()
                    && dynamic_cast<const ZoneStructure*>(garrison)!=nullptr;
                if (garrisonBound || unitRole(unit, {UnitRole::Defence, UnitRole::BaseDefence}) != UnitRole::Free) {
                    if (launcherItem(unit) && !garrisonBound) ++launchersHeldByDefence;
                    continue;
                }
            }
            if (inParty || (!musters.empty() && musterOf(unit->getObjectID()))) continue;
            // Opening raiders are derived from live state, not an unsaved set.
            if (styleRaiders.count(unit->getObjectID()) || duelOpeningRaider(unit)) continue;
            if (unit->getAttackMode()==HUNT) {
                existingHunters.push_back(unit->getObjectID());
                if (launcherItem(unit)) ++launchersAlreadyHunting;
                continue;
            }
            // An escort stays with its colonist until the colony stands.
            if (unitRole(unit, {UnitRole::Escort}) == UnitRole::Escort) continue;
            candidates.push_back({unit->getObjectID(),price,0});
            if (launcherItem(unit)) ++launcherCandidates;
            availableValue+=price;
            continue;
        }
        if (launcherItem(unit)) {
            if (unitRole(unit, {UnitRole::Defence}) == UnitRole::Defence) ++launchersHeldByDefence;
            else if (unit->getAttackMode()==HUNT) ++launchersAlreadyHunting;
        }
        const bool free=unit->getAttackMode()!=RETREAT && !unit->hasATarget()
            && unitRole(unit, {UnitRole::Repair, UnitRole::Defence, UnitRole::ColonyGuard,
                               UnitRole::Escort}) == UnitRole::Free;
        // Every existing hunter counts, including forced moves and busy targets.
        // Never select it again or silently drop it from the pressure budget.
        // Tracked members also count while a withdrawal or base-defence order
        // temporarily replaces Hunt. Otherwise the next pass could commit the
        // configured share a second time.
        // updateCustomWave() releases a member that has genuinely stopped
        // attacking, so this cannot accumulate phantom commitment.
        const bool trackedMember=recoveryActive() && unitRole(unit, {UnitRole::Wave}) == UnitRole::Wave;
        if (ground && (unit->getAttackMode()==HUNT || trackedMember)) {
            ++groundCommittedUnits; groundCommittedValue+=price;
        }
        if (trackedMember) continue;
        if (!free || (custom && unit->getAttackMode()==HUNT)) continue;
        if (!limited && (!ground || unit->getItemID()==Unit_Saboteur
            || (unit->getAttackMode()==HUNT && !unit->wasForced()))) continue;
        if (limited && (scriptedAssaults.count(unit->getObjectID())
            || campaignWave.members.count(unit->getObjectID()))) continue;
        // Campaign waves recruit aircraft only on the raiding difficulties. The
        // air planner owns every other aircraft, including a defensive one.
        if (limited && QuantBotInternal::ornithopterItem(unit->getItemID()) && !autonomousAircraftRaids()) continue;
        candidates.push_back({unit->getObjectID(),price,0});
        if (launcherItem(unit)) ++launcherCandidates;
        availableValue+=price;
    }
    std::stable_sort(candidates.begin(),candidates.end(),[](const auto& a,const auto& b){return a.id<b.id;});
    if (limited) committedValue=campaignPressure().value;
    // Every custom difficulty commits its configured percentage of the current
    // ground army, without any additional unit count or flat value ceiling.
    const int customBudget=SimpleArmyPolicy::attackBudget(groundArmyValue,percent);
    std::vector<Uint32> selected;
    // StrikeStaging's release of this launch (ForceConcentrationPolicy::StrikeRelease; 0: not staged),
    // the size the pool gathered for, the readiness that size started from, the largest strike and
    // the value at the point.
    int strikeLeave=0;
    int64_t strikeGoal=0, strikeStart=0, strikeTop=0, strikeGathered=0;
    if (limited) {
        const auto& settings=botConfig().getSettings(static_cast<int>(difficulty));
        const FixPoint threshold=FixPoint(static_cast<int>(settings.attackThresholdPercent*100))/100;
        requiredReady=campaignRequiredArmy((militaryValueLimit*threshold).lround());
        // Away, injured, repairing and busy troops cannot assemble a new wave.
        // Requiring readiness here prevents repeated checks dripping out reserves.
        if (availableValue<requiredReady) {
            traceDecision("attack_deferred",AITelemetry::Record().set("reason","wave_readiness")
                .set("available_value",availableValue).set("required_military",requiredReady)
                .set("committed_value",committedValue));
            return;
        }
        const int houseUnits=profile.limitedWave ? profile.units : INT32_MAX;
        const int houseValue=profile.limitedWave ? profile.value : INT32_MAX;
        const int budget=std::max(0,std::min(houseValue,
            SimpleArmyPolicy::attackBudget(availableValue,percent)));
        int value=0;
        for (const auto& candidate : candidates) {
            if (static_cast<int>(selected.size())>=houseUnits) break;
            if (candidate.value>budget-value || !CampaignDifficultyPolicy::fits(profile,pressure,candidate.value)) continue;
            selected.push_back(candidate.id); value+=candidate.value;
            ++pressure.units; pressure.value+=candidate.value;
        }
        // Avoid rounding a single ready Hard/Brutal unit down to no attack.
        if (selected.empty() && pressure.units==0 && percent>0 && difficulty>=Difficulty::Hard) {
            const SimpleArmyPolicy::Responder* cheapest=nullptr;
            for (const auto& candidate : candidates)
                if (CampaignDifficultyPolicy::fits(profile,pressure,candidate.value)
                    && (!cheapest || candidate.value<cheapest->value)) cheapest=&candidate;
            if (cheapest) {selected.push_back(cheapest->id);++pressure.units;pressure.value+=cheapest->value;}
        }
    } else if (campaignPolicyApplies()) {
        // Shared-house helpers retain a modest home reserve, without enemy caps.
        selected=SimpleArmyPolicy::limitedAttack(armyValue,committedValue,100-profile.reservePercent,candidates);
    } else {
        // Custom Medium/Hard/Brutal: one whole-army launch. The only pre-dispatch
        // condition is that what is available is itself a main wave rather than
        // a patrol - the house readiness value plus the established six-unit,
        // three-thousand-credit minimum. That is also what stops the drip feed
        // while an army is out: whatever is produced next accumulates at home
        // until it is a full wave again, instead of trickling forward.
        // Easy keeps its established share while rebuilding remains possible.
        if (wholeArmy) {
            const auto& settings=botConfig().getSettings(static_cast<int>(difficulty));
            const FixPoint threshold=FixPoint(static_cast<int>(settings.attackThresholdPercent*100))/100;
            requiredReady=reachableAttackThreshold((militaryValueLimit*threshold).lround());
            // Wave size: the configured readiness percentage (duel labels L / Q: 150% / 60%; D:
            // 100% while outnumbered).
            if (const int percent=launchReadinessPercent(); percent!=100)
                requiredReady=int(ForceConcentrationPolicy::scaledReadiness(requiredReady,percent));
            legacyFirstWaveReadiness = requiredReady;
            requiredReady = rushFirstWaveReadiness(requiredReady);
            // The MCV opening uses the paid force available above its real home
            // guard, not another fixed-value floor. The real-unit minimum and
            // all subsequent visibility/front-safety checks still apply.
            if (mcvFirstWave) requiredReady = std::min(requiredReady, availableValue);
            int availableUnits=0;
            for (const auto& candidate : candidates) if (candidate.value>0) ++availableUnits;
            // A viable main wave, not a patrol: the established minimum is six
            // units and three thousand credits of value (a test-only play style may change it).
            const bool viable = exhausted ? availableUnits > 0
                : availableUnits >= minWaveUnits() && availableValue >= firstWaveMinimum;
            if ((!exhausted && !directed.bypass && availableValue<requiredReady
                    && (!(honest ? knownAlly != nullptr : allyFront != nullptr) || synchronisedTeam))
                || !viable) {
                // A wave that is no longer ready stops waiting for the bundle: its next
                // readiness starts a fresh 60 s wait rather than inheriting an old one.
                // A staging strike keeps its clock (only a launch ends it), so its anti-stall
                // timeout fires as soon as the wave is ready again.
                if (!strikeStaging()) bundleGateSince=0;
                if (firstWave && attackTimer > MILLI2CYCLES(15000))
                    traceDecision("rush_first_wave_retry", AITelemetry::Record().set("previous_delay", attackTimer)
                        .set("delay", MILLI2CYCLES(15000)).set("reason", "wave_readiness"));
                if (firstWave)
                    attackTimer=std::min(attackTimer,static_cast<Sint32>(MILLI2CYCLES(15000)));
                traceDecision("attack_deferred",AITelemetry::Record().set("reason","wave_readiness")
                    .set("available_value",availableValue).set("available_units",availableUnits)
                    .set("required_military",requiredReady).set("viable_main_wave",viable)
                    .set("committed_value",groundCommittedValue)
                    .set("committed_units",groundCommittedUnits)
                    .set("posture",ArmyPosturePolicy::postureName(armyPosture)));
                return;
            }
            // Fortified objective (K, docs/formations.md "Free-for-all: finishing the game"):
            // against kFortifiedTurrets known turrets around the objective a ready wave keeps
            // bundling until it is worth kFortifiedLimitPercent of the military limit, at most
            // until kFortifiedMaxHoldMs after the last wave left (game start counts as one).
            if (!exhausted && forceVariant(kForceFortifiedWaves)) {
                const UnitBase* lead=nullptr;
                for (const auto& candidate : candidates) {
                    const auto* unit=dynamic_cast<const UnitBase*>(getObject(candidate.id));
                    if (unit && unit->isAGroundUnit() && (!lead || (lead->isInfantry() && !unit->isInfantry()))) lead=unit;
                }
                const ObjectBase* objective=forceVariant(kForceFinishWeakest) ? finishObjective(lead,finishTargetTeam(lead))
                                                                            : customWaveObjective(lead);
                const auto* known = honest ? knownOffensiveObjective(lead,
                    forceVariant(kForceFinishWeakest) ? finishTargetTeam(lead) : -1) : nullptr;
                int turrets=knownTurretsNear(objective);
                if (known) {
                    turrets = 0;
                    for (const auto& [id, contact] : knownEnemyKnowledge().contacts)
                        if (contact.structure && contact.armed
                            && QuantBotKnowledge::hostile(contact, *currentGame, getHouse()->getTeamID())
                            && blockDistance(known->location, contact.location)
                                <= ForceConcentrationPolicy::kFortifiedRadiusTiles) ++turrets;
                }
                const int64_t needed=ForceConcentrationPolicy::fortifiedReady(requiredReady,militaryValueLimit,turrets);
                const bool overdue=ArmyPosturePolicy::elapsed(getGameCycleCount(),customWave.launched)
                    >=Uint32(MILLI2CYCLES(ForceConcentrationPolicy::kFortifiedMaxHoldMs));
                if (availableValue<needed && !overdue) {
                    ++forceStats.fortifiedHolds;
                    attackTimer=std::min(attackTimer,static_cast<Sint32>(MILLI2CYCLES(15000)));
                    traceDecision("attack_deferred",AITelemetry::Record().set("reason","fortified")
                        .set("turrets",turrets).set("needed",needed).set("available_value",availableValue));
                    return;
                }
            }
            // Mass assault (Z, test-only, docs/formations.md "Free-for-all: finishing the game"):
            // the objective is the weakest known house's (H's choice); when it is fortified the
            // ready wave keeps bundling until it is worth kAssaultLimitPercent of the military
            // limit, at most until kAssaultMaxHoldMs after the last wave left.
            if (!exhausted && forceVariant(kForceMassAssault)) {
                const UnitBase* lead=nullptr;
                for (const auto& candidate : candidates) {
                    const auto* unit=dynamic_cast<const UnitBase*>(getObject(candidate.id));
                    if (unit && unit->isAGroundUnit() && (!lead || (lead->isInfantry() && !unit->isInfantry()))) lead=unit;
                }
                const ObjectBase* objective=finishObjective(lead,finishTargetTeam(lead));
                if (!objective) objective=customWaveObjective(lead);
                const auto* known = honest ? knownOffensiveObjective(lead, finishTargetTeam(lead)) : nullptr;
                int turrets=knownTurretsNear(objective);
                if (known) {
                    turrets = 0;
                    for (const auto& [id, contact] : knownEnemyKnowledge().contacts)
                        if (contact.structure && contact.armed
                            && QuantBotKnowledge::hostile(contact, *currentGame, getHouse()->getTeamID())
                            && blockDistance(known->location, contact.location)
                                <= ForceConcentrationPolicy::kFortifiedRadiusTiles) ++turrets;
                }
                const int64_t needed=ForceConcentrationPolicy::assaultReady(requiredReady,militaryValueLimit,turrets);
                const bool overdue=ArmyPosturePolicy::elapsed(getGameCycleCount(),customWave.launched)
                    >=Uint32(MILLI2CYCLES(ForceConcentrationPolicy::kAssaultMaxHoldMs));
                if (availableValue<needed && !overdue) {
                    ++forceStats.assaultHolds;
                    attackTimer=std::min(attackTimer,static_cast<Sint32>(MILLI2CYCLES(15000)));
                    traceDecision("attack_deferred",AITelemetry::Record().set("reason","mass_assault")
                        .set("turrets",turrets).set("needed",needed).set("available_value",availableValue));
                    return;
                }
            }
            // Strength-aware waves (A, test-only, docs/formations.md "Round 5"): a ready wave
            // leaves only when it is worth forceStrengthBps of the remembered enemy army; until
            // then it keeps bundling.
            if (!exhausted && forceVariant(kForceStrengthWaves)) {
                std::vector<Uint32> ids;
                ids.reserve(candidates.size());
                for (const auto& candidate : candidates) ids.push_back(candidate.id);
                const int64_t wave=groundValueOf(ids), enemy=enemyThreatEstimate();
                if (!ForceConcentrationPolicy::strongEnough(wave,enemy,forceStrengthBps)) {
                    ++forceStats.strengthHolds;
                    attackTimer=std::min(attackTimer,static_cast<Sint32>(MILLI2CYCLES(15000)));
                    traceDecision("attack_deferred",AITelemetry::Record().set("reason","wave_strength")
                        .set("wave_value",wave).set("enemy_estimate",enemy).set("ratio_bps",forceStrengthBps));
                    return;
                }
            }
            // Strike staging (StrikeStaging, docs/formations.md "Strike staging"), in place of the W
            // gate below: the free ground army pools at the home staging point (bundling walks every
            // idle unit there: field units, new units and a strike's survivors) and leaves as one
            // strike once what can leave is worth the strike size, wherever it stands (strikeSizeNow:
            // the readiness at first, a growth step larger after each failed strike, at most
            // StrikeStagingMaxPercent of the military value limit). One strike is out at a time: the
            // pool waits until updateStrike has scored it, so the next size knows how it went. A
            // crowded house (its army within kStrikeCapSlackPercent of the limit) cannot grow its
            // pool: it leaves at once, and while a strike is out it joins that strike. After
            // StrikeStagingHoldMinutes since it was first ready (bundleGateSince, saved, which only a
            // launch resets) the pool leaves with whatever it has. Pooled units keep no role: base
            // defence takes them as it takes the bundled reserve.
            const bool staging=!exhausted && !directed.bypass
                && (!(honest ? knownAlly != nullptr : allyFront != nullptr) || synchronisedTeam) && strikeStaging();
            if (staging) {
                const Uint32 now=getGameCycleCount();
                const int army=militaryUnitValue();
                if (strike.out()) {
                    if (!ForceConcentrationPolicy::strikeCrowded(army,militaryValueLimit)) {
                        attackTimer=std::min(attackTimer,static_cast<Sint32>(MILLI2CYCLES(15000)));
                        traceDecision("attack_deferred",AITelemetry::Record().set("reason","strike_out")
                            .set("available_value",availableValue).set("strike_value",strike.value)
                            .set("army_value",army).set("military_limit",militaryValueLimit)
                            .set("out_cycles",static_cast<int64_t>(ArmyPosturePolicy::elapsed(now,strike.launched))));
                        return;
                    }
                    strikeLeave=ForceConcentrationPolicy::kStrikeJoin;
                } else {
                    std::vector<Uint32> ids;
                    ids.reserve(candidates.size());
                    for (const auto& candidate : candidates) ids.push_back(candidate.id);
                    const bool point=forceVariant(kForceBundle) && !reserveHeldHome()
                        && (bundlePoint.isValid() || bundleCentre.isValid());
                    const int radius=ForceConcentrationPolicy::bundleRadius(int(ids.size()));
                    // The value standing at the point, for the logs (the release counts what can leave).
                    int64_t total=0;
                    strikeGathered=point ? bundledValue(ids,radius+2,total) : availableValue;
                    if (bundleGateSince==0) bundleGateSince=std::max<Uint32>(1,now);
                    const Uint32 held=ArmyPosturePolicy::elapsed(now,bundleGateSince);
                    strikeStart=std::max(0,requiredReady);
                    strikeGoal=strikeSizeNow(strikeStart,strikeTop);
                    if (mcvFirstWave) strikeGoal = std::min<int64_t>(strikeGoal, firstWaveMinimum);
                    strikeLeave=ForceConcentrationPolicy::strikeRelease(availableValue,strikeGoal,army,militaryValueLimit,
                        held>=Uint32(MILLI2CYCLES(botConfig().force.strikeStagingHoldMinutes*60000)));
                    if (strikeLeave==ForceConcentrationPolicy::kStrikeHold) {
                        ++forceStats.strikeHolds;
                        attackTimer=std::min(attackTimer,static_cast<Sint32>(MILLI2CYCLES(15000)));
                        if (!forceStats.strikeHoldLogged) {
                            forceStats.strikeHoldLogged=1;
                            const Coord at=bundlePoint.isValid() ? bundlePoint : bundleCentre;
                            SDL_Log("STRIKE_STAGING: house=%d event=hold size=%lld start=%lld cap=%lld streak=%d available=%d "
                                    "gathered=%lld army=%d limit=%d point=%d,%d cycle=%u", getHouse()->getHouseID(),
                                    static_cast<long long>(strikeGoal), static_cast<long long>(strikeStart),
                                    static_cast<long long>(strikeTop), strike.successes, availableValue,
                                    static_cast<long long>(strikeGathered), army, militaryValueLimit,
                                    point ? at.x : -1, point ? at.y : -1, now);
                        }
                        traceDecision("attack_deferred",AITelemetry::Record().set("reason","strike_staging")
                            .set("available_value",availableValue).set("strike_size",strikeGoal)
                            .set("gathered_value",strikeGathered).set("army_value",army)
                            .set("military_limit",militaryValueLimit).set("held_cycles",static_cast<int64_t>(held)));
                        return;
                    }
                }
            }
            // Launch from the bundle (W, on by default): a ready wave leaves once most of it
            // stands in the bundle - only while there is one and bundling owns the reserve.
            if (!staging && !exhausted && !directed.bypass
                && (!(honest ? knownAlly != nullptr : allyFront != nullptr) || synchronisedTeam)
                && forceVariant(kForceBundle) && forceVariant(kForceBundleGate) && !reserveHeldHome()
                && (bundlePoint.isValid() || bundleCentre.isValid())) {
                std::vector<Uint32> ids;
                ids.reserve(candidates.size());
                for (const auto& candidate : candidates) ids.push_back(candidate.id);
                const int share=bundledShareBps(ids,ForceConcentrationPolicy::bundleRadius(int(ids.size()))+2);
                const Uint32 now=getGameCycleCount();
                if (bundleGateSince==0) bundleGateSince=std::max<Uint32>(1,now);
                const bool late=ArmyPosturePolicy::elapsed(now,bundleGateSince)
                    >=Uint32(MILLI2CYCLES(ForceConcentrationPolicy::kBundleGateMaxMs));
                if (share<ForceConcentrationPolicy::kBundleGateBps && !late) {
                    ++forceStats.gateHolds;
                    attackTimer=std::min(attackTimer,static_cast<Sint32>(MILLI2CYCLES(ForceConcentrationPolicy::kBundleRecheckMs)));
                    traceDecision("attack_deferred",AITelemetry::Record().set("reason","bundle_gate")
                        .set("bundled_bps",share).set("available_value",availableValue));
                    return;
                }
                if (share<ForceConcentrationPolicy::kBundleGateBps) ++forceStats.gateTimeouts;
                bundleGateSince=0;
            }
            // Everything available, wherever it stands. Candidate order is the
            // id order the stable sort above produced, so every peer builds the
            // identical dispatch list.
            selected.reserve(candidates.size());
            for (const auto& candidate : candidates) selected.push_back(candidate.id);
            // Experimental R retains its explicit share; the MCV guard is a
            // separate real home requirement, not implicit activation of R.
            if (mcvRushGarrisonActive() || (!exhausted && (forceVariant(kForceReserve)
                || (botConfig().force.vanillaFfaReserve && vanillaMultiEnemyGame())))) {
                const auto kept=homeReserve(selected);
                if (!kept.empty()) {
                    int keptValue=0, leftUnits=0, leftValue=0;
                    for (const auto& candidate : candidates) {
                        if (std::find(kept.begin(),kept.end(),candidate.id)!=kept.end()) keptValue+=candidate.value;
                        else { ++leftUnits; leftValue+=candidate.value; }
                    }
                    if (leftUnits<minWaveUnits() || (!mcvFirstWave && leftValue<minWaveValue())) {
                        attackTimer=std::min(attackTimer,static_cast<Sint32>(MILLI2CYCLES(15000)));
                        traceDecision("attack_deferred",AITelemetry::Record().set("reason","home_reserve")
                            .set("kept_value",keptValue).set("left_value",leftValue));
                        return;
                    }
                    selected.erase(std::remove_if(selected.begin(),selected.end(),[&](Uint32 id) {
                        return std::find(kept.begin(),kept.end(),id)!=kept.end();
                    }),selected.end());
                    forceStats.reserveKept+=int(kept.size());
                }
                if (mcvRushGarrisonActive()) {
                    const Coord home = mcvRushHome();
                    int remainingHome = mcvRushHomeArmyValue();
                    for (const auto id : selected)
                        remainingHome -= mcvRushHomeUnitValue(static_cast<const UnitBase*>(getObject(id)), home);
                    const int requiredHome = std::max(1050, mcvRushVisibleThreatValue());
                    if (remainingHome < requiredHome) {
                        attackTimer = std::min(attackTimer, static_cast<Sint32>(MILLI2CYCLES(15000)));
                        traceDecision("attack_deferred", AITelemetry::Record().set("reason", "mcv_home_assembly")
                            .set("remaining_home", remainingHome).set("required_home", requiredHome));
                        return;
                    }
                }
            }
        }
        // A custom wave commits the configured share of the ground army, minus
        // everything already out there. Survivors keep their place in the share,
        // so repeated passes reinforce a wave instead of stacking new ones.
        if (!wholeArmy) selected=SimpleArmyPolicy::customAttack(groundArmyValue,groundCommittedValue,
            percent,candidates);
    }
    int count=0,value=0;
    if (limited && !selected.empty()) {
        campaignWave.launched=getGameCycleCount();
        campaignWave.lastActive=getGameCycleCount();
        campaignWave.members.insert(selected.begin(),selected.end());
    }
    if (campaignCombatBudgetActive() && !selected.empty())
        campaignWave.launched=getGameCycleCount();
    // Custom Hard/Brutal tracks which troops it has committed, so a withdrawal
    // can recall them and so they are distinguishable from the reserve held at
    // home. Tracking is accounting only: the attackers themselves hunt, and
    // this controller issues no movement or target orders to them while the
    // house is offensive. The engine's own target acquisition is what an
    // attacking Dune army uses, and overriding it per unit was both micro and
    // the thing that walked a dispatched wave back into its own base.
    const bool trackedCustomWave=(wholeArmy || recoveryActive()) && !limited && !selected.empty();
    const ObjectBase* observedFront=nullptr;
    const QuantBotKnowledge::Contact* knownFront = nullptr;
    bool continuedFront = false;
    if (trackedCustomWave) {
        if (recoveryActive() && ArmyPosturePolicy::suppressesOffensiveDispatch(armyPosture)) return;
        // Judge the wave that can actually leave, not hunters already committed
        // elsewhere or units retained by native repair/defence/escort ownership.
        const int vultureTeam = wholeArmy ? vultureOpportunity(selected) : -1;
        if (vultureTeam == -2) {
            attackTimer = std::min(attackTimer, static_cast<Sint32>(MILLI2CYCLES(15000)));
            return;
        }
        ffaDirected = ffaDirected || vultureTeam >= 0;
        // The objective is used as an OBSERVATION anchor for the front strength
        // comparison below, and is recorded for telemetry and the same anchor
        // after a load. Idle committed launchers may rejoin this front after
        // engine Hunt ends; ordinary hunters retain their own target selection.
        const UnitBase* lead=nullptr;
        for (const auto id : selected) {
            const auto* unit=dynamic_cast<const UnitBase*>(getObject(id));
            if (unit && (!lead || (lead->isInfantry() && !unit->isInfantry()))) lead=unit;
        }
        if (honest) {
            if (ffaSingleFront && !knownAlly) {
                const auto* previous = defenceContact(customWave.front);
                if (previous && knownObjectiveReachable(lead, *previous) && !customWave.members.empty()) {
                    knownFront = previous;
                    continuedFront = true;
                }
            }
            if (!knownFront) knownFront = knownAlly ? knownAlly
                : knownOffensiveObjective(lead, vultureTeam >= 0 ? vultureTeam : directed.team >= 0 ? directed.team
                    : ffaTargeting || forceVariant(kForceFinishWeakest) || forceVariant(kForceMassAssault)
                        || (forceVariant(kForceFinishLeading) && finishLeading()) ? finishTargetTeam(lead) : -1,
                    botConfig().force.campaignHelperSingleTarget && campaignEconomySupport()
                        ? campaignHelperTargetHouse(lead) : -1);
            if (!knownFront && vultureTeam >= 0) return;
            if (!knownFront) knownFront = knownOffensiveObjective(lead);
            observedFront = knownFront ? observedDefenceTarget(*knownFront) : nullptr;
        } else {
        if (vultureTeam >= 0) {
            observedFront = vultureObjective(lead, vultureTeam);
            // Do not silently send the patient army to an unrelated rival.
            if (!observedFront) return;
        }
        if (ffaSingleFront && !allyFront) {
            const auto* previous = dynamic_cast<const StructureBase*>(getObject(customWave.front));
            if (previous && knownEnemyStructure(previous) && groundAttackReachable(lead, previous)) {
                for (const auto id : customWave.members) {
                    const auto* member = dynamic_cast<const UnitBase*>(getObject(id));
                    if (!member || member->getOwner() != getHouse() || member->getHealth() <= 0
                        || !member->isActive() || !member->isAGroundUnit()
                        || !mobileCombatItem(member->getItemID())
                        || unitRole(member, {UnitRole::Human, UnitRole::Repair, UnitRole::Defence}) != UnitRole::Free)
                        continue;
                    if (member->getAttackMode() != HUNT && !member->hasATarget() && !member->isMoving()) continue;
                    observedFront = previous;
                    continuedFront = true;
                    break;
                }
            }
            // Preserve the native first-wave finishing choice when it already
            // has one; otherwise establish the ordinary nearest observed front.
            if (!observedFront && !ffaTargeting
                && (forceVariant(kForceFinishWeakest) || forceVariant(kForceMassAssault)
                    || (forceVariant(kForceFinishLeading) && finishLeading())))
                observedFront = finishObjective(lead, finishTargetTeam(lead));
        }
        if (!observedFront && !allyFront && directed.team >= 0) observedFront=finishObjective(lead,directed.team);
        if (!observedFront)
            observedFront=allyFront ? allyFront : ffaTargeting ? finishObjective(lead,finishTargetTeam(lead))
                                                            : customWaveObjective(lead);
        if (ffaTargeting && !observedFront) observedFront=customWaveObjective(lead);
        }
        const ArmySurvey planned=surveyArmy(observedFront);
        const auto gate=offensiveDispatchGate(planned);
        if (recoveryActive() && !exhausted && gate.defer && !directed.bypass) {
            attackTimer=std::min(attackTimer,static_cast<Sint32>(MILLI2CYCLES(15000)));
            traceDecision("attack_deferred",AITelemetry::Record().set("reason","outnumbered_planned_front")
                .set("own_effective_power",planned.allied.offensive())
                .set("enemy_effective_power",planned.hostileFront.offensive())
                .set("healthy_deployable_value",planned.deployableValue)
                .set("configured_limit",militaryValueLimit)
                .set("bypass_threshold_value",ArmyPosturePolicy::dispatchBypassValue(militaryValueLimit,postureThresholds()))
                .set("bypass",gate.bypass));
            return;
        }
        if (!rushWaveDefenceAllowsLaunch(selected, observedFront)) {
            attackTimer = std::min(attackTimer, static_cast<Sint32>(MILLI2CYCLES(15000)));
            return;
        }
        customWave.launched=getGameCycleCount();
        customWave.lastActive=getGameCycleCount();
        customWave.members.insert(selected.begin(),selected.end());
        // Troops already hunting join the same tracked army. They keep their
        // engine Hunt - nothing resets a unit that is already fighting - but a
        // withdrawal, the commitment accounting and the sortie clock now see
        // one army rather than a dispatched wave plus untracked stragglers.
        customWave.members.insert(existingHunters.begin(),existingHunters.end());
        customWave.front=honest ? (knownFront ? knownFront->id : Uint32(NONE_ID))
            : observedFront ? observedFront->getObjectID() : NONE_ID;
        if (*directed.kind) traceDecision("directed_wave",AITelemetry::Record().set("kind",directed.kind)
            .set("team",directed.team).set("bypass",directed.bypass).set("members",int(selected.size()))
            .set("own",directed.own).set("leader",directed.leader).set("others",directed.others)
            .set("guard",directed.guard).set("away",directed.away)
            .set("front",observedFront ? int(observedFront->getObjectID()) : -1));
    }
    // Wave formations (docs/formations.md, QuantBot waves): who goes, when and against
    // what is decided exactly as without them; only how the ground members travel
    // changes. With WaveFormation=None every unit gets the per-unit order below. Blob is not
    // a shape: a Custom Hard/Brutal wave becomes a hunt party (startHuntParty, "Blob waves"),
    // every other wave moves as None.
    const int waveShape=QuantBotConfig::formationShapeOf(waveFormationShape());
    const bool formationWave=waveShape!=QuantBotConfig::kWaveFormationNone;
    const bool partyWave=trackedCustomWave && wholeArmy && huntParties();
    // Test-only two-angle attack (S / T): the ground members split in two groups.
    const bool splitWave=trackedCustomWave && wholeArmy && !partyWave && (observedFront || knownFront)
        && (forceVariant(kForceSplit) || forceVariant(kForceFlank));
    std::vector<const UnitBase*> splitUnits;
    std::vector<const UnitBase*> partyUnits;
    // The Hard/Brutal campaign flank detour: a point beside the half-way mark, 8 tiles
    // off the line from 'start' to the objective; invalid when the trip is short or the
    // point cannot be stood on.
    auto flankApproach=[&](Coord start, Coord end, const UnitBase* walker) {
        const int dx=end.x-start.x, dy=end.y-start.y;
        const int length=std::max({1,std::abs(dx),std::abs(dy)});
        const int side=difficulty==Difficulty::Brutal && getHouse()->getHouseID()%2 ? -1 : 1;
        const Coord approach((start.x+end.x)/2-side*dy*8/length,
                             (start.y+end.y)/2+side*dx*8/length);
        if (length>12 && getMap().tileExists(approach) && armyPlanningPassable(walker,approach)) return approach;
        return Coord::Invalid();
    };
    std::vector<const UnitBase*> hunters;                      // engine-Hunt ground members
    std::vector<const UnitBase*> finishers;                    // H / Z: hunt towards the weakest house
    const bool massAssault=trackedCustomWave && wholeArmy && forceVariant(kForceMassAssault);
    const bool finishWave=trackedCustomWave && wholeArmy && (forceVariant(kForceFinishWeakest) || massAssault
        || synchronisedTeam || ffaDirected || (forceVariant(kForceFinishLeading) && finishLeading()));
    std::map<Uint32,std::vector<const UnitBase*>> assaults;    // campaign objective -> its attackers
    std::map<Uint32,std::vector<const UnitBase*>> flankers;    // campaign objective -> its flankers
    const ObjectBase* front=nullptr;
    for (auto id : selected) {
        const auto* unit=dynamic_cast<const UnitBase*>(getObject(id));
        if (!unit) continue;
        doSetAttackMode(unit,GUARD);
        if (limited && unit->isAGroundUnit()) {
            if (honest) {
                const auto* objective = knownOffensiveObjective(unit, -1, -1, count % 2);
                if (count == 0) campaignWave.front = objective ? objective->id : Uint32(NONE_ID);
                if (objective && formationWave) {
                    (difficulty >= Difficulty::Hard && count % 2 ? flankers : assaults)[objective->id].push_back(unit);
                } else if (objective && difficulty >= Difficulty::Hard && count % 2) {
                    const Coord approach = flankApproach(unit->getLocation(), objective->location, unit);
                    if (approach.isValid()) doMove2Pos(unit, approach.x, approach.y, true);
                    else advanceKnownObjective(unit, objective, true);
                } else advanceKnownObjective(unit, objective, true);
            } else {
            if (!front || difficulty>=Difficulty::Hard) front=campaignObjective(unit,count%2);
            if (count==0) campaignWave.front=front ? front->getObjectID() : NONE_ID;
            if (front) {
                doSetAttackMode(unit,AREAGUARD);
                const bool flank=difficulty>=Difficulty::Hard && count%2;
                if (formationWave) {
                    (flank ? flankers : assaults)[front->getObjectID()].push_back(unit);
                } else {
                    const Coord approach=flank ? flankApproach(unit->getLocation(),front->getLocation(),unit) : Coord::Invalid();
                    if (approach.isValid()) doMove2Pos(unit,approach.x,approach.y,true);
                    else doAttackObject(unit,front,true);
                }
            }
            else if (formationWave) hunters.push_back(unit);
            else doSetAttackMode(unit,HUNT);
            }
        } else if (unit->isAGroundUnit()) {
            if (formationWave) hunters.push_back(unit);
            else if (partyWave) partyUnits.push_back(unit);
            else if (splitWave) splitUnits.push_back(unit);
            else if (finishWave) finishers.push_back(unit);
            else if (honest) advanceKnownObjective(unit, knownFront);
            else doSetAttackMode(unit,HUNT);
        }
        if (launcherItem(unit)) ++launcherDispatched;
        ++count; value+=std::max(100,currentGame->objectData.data[unit->getItemID()][unit->getProductionHouseID()].price);
    }
    int formationMembers=0;
    if (formationWave) {
        // The members that can march in a formation, and their integer centroid.
        auto marching=[](const std::vector<const UnitBase*>& units, Coord& centre) {
            int n=0, x=0, y=0;
            for (const auto* unit : units) if (FormationOrders::eligible(unit)) {
                ++n; x+=unit->getLocation().x; y+=unit->getLocation().y;
            }
            if (n>0) centre=Coord(x/n,y/n);
            return n;
        };
        if (!hunters.empty()) {
            // A Hunt wave hunts its way to the objective the wave was given: the tracked
            // wave's front, else the same observed enemy base choice, else the target engine
            // Hunt itself picks for the lead. The first contact breaks it into engine Hunt.
            Coord centre;
            const int n=marching(hunters,centre);
            const ObjectBase* objective=nullptr;
            if (n>=FormationOrders::kMinAIGroup) {
                const UnitBase* lead=nullptr;
                for (const auto* unit : hunters)
                    if (!lead || (lead->isInfantry() && !unit->isInfantry())) lead=unit;
                objective=observedFront ? observedFront : customWaveObjective(lead);
                if (!objective) objective = (honestEnemyKnowledgeActive() || mcvFirstWave)
                    ? lead->findClosestTargetForTeam(getHouse()->getTeamID()) : lead->findClosestTarget();
                if (mcvFirstWave && objective
                    && !currentlyObserves(objective, getHouse()->getTeamID(), true)) objective = nullptr;
                // A worm or crime trooper (the Natives) is no wave objective: plain Hunt then.
                if (objective && objective->getOwner() && objective->getOwner()->isNatives()) objective=nullptr;
            }
            const auto* remembered = honest ? knownFront : nullptr;
            if (honest && !remembered && n >= FormationOrders::kMinAIGroup)
                remembered = knownOffensiveObjective(hunters.front());
            if (remembered) {
                const Coord goal = knownObjectivePoint(*remembered, centre);
                doFormationHuntToward(hunters, goal.x, goal.y, waveShape);
                formationMembers += n;
            } else
            if (objective) {
                const Coord goal=objective->getClosestPoint(centre);
                doFormationHuntToward(hunters,goal.x,goal.y,waveShape);
                formationMembers+=n;
            } else {
                for (const auto* unit : hunters)
                    if (honest) advanceKnownObjective(unit, nullptr); else doSetAttackMode(unit,HUNT);
            }
        }
        for (auto& [id,units] : flankers) {
            // The flank detour is one formation leg from the group's centre; once there the
            // members are idle and campaignControlsUnit() sends them at the objective.
            const auto* known = honest ? defenceContact(id) : nullptr;
            const auto* objective=honest ? (known ? observedDefenceTarget(*known) : nullptr) : getObject(id);
            const Coord end = known ? known->location : objective ? objective->getLocation() : Coord::Invalid();
            if (end.isInvalid()) continue;
            Coord centre;
            const int n=marching(units,centre);
            const Coord approach=n>=FormationOrders::kMinAIGroup ? flankApproach(centre,end,units.front())
                                                                  : Coord::Invalid();
            if (approach.isValid()) {
                doFormationMove(units,approach.x,approach.y,true,waveShape);
                formationMembers+=n;
                continue;
            }
            for (const auto* unit : units) {
                const Coord own=flankApproach(unit->getLocation(),end,unit);
                if (own.isValid()) doMove2Pos(unit,own.x,own.y,true);
                else if (honest) advanceKnownObjective(unit,known,true);
                else doAttackObject(unit,objective,true);
            }
        }
        for (auto& [id,units] : assaults) {
            const auto* known = honest ? defenceContact(id) : nullptr;
            const auto* objective=honest ? (known ? observedDefenceTarget(*known) : nullptr) : getObject(id);
            if (!known && !objective) continue;
            Coord centre;
            const int n=marching(units,centre);
            if (n>=FormationOrders::kMinAIGroup) {
                const Coord goal=known ? knownObjectivePoint(*known,centre) : objective->getClosestPoint(centre);
                doFormationHuntToward(units,goal.x,goal.y,waveShape);
                formationMembers+=n;
            } else {
                for (const auto* unit : units)
                    if (honest) advanceKnownObjective(unit,known,true); else doAttackObject(unit,objective,true);
            }
        }
    }
    // Finish the weakest (H): the plain Hunt wave hunts its way towards the weakest known enemy
    // house's production and economy; each member stops for what it meets on the way (doHuntToward).
    // Mass assault (Z): the same objective, every member to one point of it (the lead's side).
    int finishTeam=-1;
    if (!finishers.empty()) {
        const UnitBase* lead=nullptr;
        for (const auto* unit : finishers) if (!lead || (lead->isInfantry() && !unit->isInfantry())) lead=unit;
        finishTeam=ffaDirected ? (observedFront ? observedFront->getOwner()->getTeamID() : -1) : finishTargetTeam(lead);
        const ObjectBase* objective=allyFront ? allyFront : ffaDirected ? observedFront
                                                                      : finishObjective(lead,finishTeam);
        if (!objective && massAssault) objective=observedFront;
        if (honest) {
            if (!knownFront) knownFront = knownOffensiveObjective(lead,finishTeam);
            if (knownFront) finishTeam = getHouse(knownFront->owner)->getTeamID();
        }
        const Coord point=objective ? objective->getClosestPoint(lead->getLocation()) : Coord::Invalid();
        for (const auto* unit : finishers) {
            if (honest) { advanceKnownObjective(unit,knownFront); continue; }
            if (!objective) { doSetAttackMode(unit,HUNT); continue; }
            const Coord goal=massAssault ? point : objective->getClosestPoint(unit->getLocation());
            doHuntToward(unit,goal.x,goal.y);
        }
        if (objective) ++(massAssault ? forceStats.assaultWaves : forceStats.finishWaves);
    }
    if (!partyUnits.empty()) startHuntParty(partyUnits,observedFront);
    if (!splitUnits.empty() && !startSplit(splitUnits,observedFront))
        for (const auto* unit : splitUnits) doSetAttackMode(unit,HUNT);
    if (count==0) return; // An empty house checking readiness is not an attack.
    if (trackedCustomWave && wholeArmy) {
        // Wave size for the reports (StrikeStaging or not): telemetry only, never read back.
        const int limitBps=militaryValueLimit>0 ? int(int64_t(value)*10000/militaryValueLimit) : 0;
        ++forceStats.wavesLaunched;
        forceStats.waveLimitBps+=limitBps;
        forceStats.lastWaveValue=value;
        forceStats.lastWaveMembers=count;
        forceStats.lastWaveRelease=strikeLeave;
        if (strikeStaging()) {
            // The wave left: the next staging starts its own clock and staging point.
            bundleGateSince=0;
            forceStats.strikeHoldLogged=0;
        }
        if (strikeLeave==ForceConcentrationPolicy::kStrikeJoin) {
            ++forceStats.strikeJoins;
            joinStrike(selected,value);
            SDL_Log("STRIKE_STAGING: house=%d event=join value=%d members=%d strike_value=%d strike_members=%zu "
                    "army=%d limit=%d cycle=%u", getHouse()->getHouseID(), value, count, strike.value,
                    strike.members.size(), militaryUnitValue(), militaryValueLimit, getGameCycleCount());
        } else if (strikeLeave!=0) {
            ++(strikeLeave==ForceConcentrationPolicy::kStrikeThreshold ? forceStats.strikeThreshold
               : strikeLeave==ForceConcentrationPolicy::kStrikeCap ? forceStats.strikeCaps : forceStats.strikeTimeouts);
            startStrike(selected,value,strikeGoal,strikeStart,observedFront);
            SDL_Log("STRIKE_STAGING: house=%d event=strike reason=%s value=%d size=%lld start=%lld cap=%lld gathered=%lld "
                    "limit=%d limit_bps=%d members=%d met=%d target=%d target_at=%d,%d cycle=%u", getHouse()->getHouseID(),
                    ForceConcentrationPolicy::strikeReleaseName(strikeLeave), value, static_cast<long long>(strikeGoal),
                    static_cast<long long>(strikeStart), static_cast<long long>(strikeTop),
                    static_cast<long long>(strikeGathered), militaryValueLimit, limitBps, count, int(value>=strikeGoal),
                    strike.target==NONE_ID ? -1 : int(strike.target), strike.targetAt.x, strike.targetAt.y,
                    getGameCycleCount());
        }
    }
    if (synchronisedTeam) {
        wakeTeamAttackPartners();
        traceDecision("team_attack", AITelemetry::Record().set("members", count).set("value", value)
            .set("target", observedFront ? observedFront->getObjectID() : NONE_ID)
            .set("target_house", observedFront ? observedFront->getOwner()->getHouseID() : -1));
    }
    if (limited && profile.limitedWave) {
        attackTimer=MILLI2CYCLES(CampaignDifficultyPolicy::repeatDelayMs(
            static_cast<int>(difficulty),
            getGameInitSettings().getRandomSeed(),getGameCycleCount(),getHouse()->getHouseID()));
        traceDecision("attack_schedule",AITelemetry::Record().set("delay_cycles",attackTimer)
            .set("reason","next_wave_after_dispatch"));
    }
    auto observeSingleFront = [&](AITelemetry::Record& details) -> AITelemetry::Record& {
        if (ffaSingleFront) details.set("front_continued",continuedFront);
        return details;
    };
    if (firstWave && count > 0)
        traceDecision(mcvFirstWave ? "rush_mcv_first_wave" : "rush_first_wave",
            AITelemetry::Record().set("members", count).set("value", value)
            .set("available_value", availableValue).set("legacy_required", legacyFirstWaveReadiness)
            .set("gate_relaxed", availableValue < legacyFirstWaveReadiness || availableValue < minWaveValue())
            .set("required_ready", requiredReady).set("legacy_minimum", minWaveValue())
            .set("minimum", firstWaveMinimum));
    traceDecision("ground_hunt",observeSingleFront(AITelemetry::Record().set("members",count).set("value",value)
        .set("wave_formation",QuantBotConfig::waveFormationName(waveFormationShape()))
        .set("hunt_party",int(partyUnits.size()))
        .set("formation_members",formationMembers)
        .set("finish_team",finishTeam)
        .set("front_house", observedFront ? observedFront->getOwner()->getHouseID() : -1)
        .set("front_object", observedFront ? observedFront->getObjectID() : NONE_ID)
        .set("campaign_limited",limited).set("army_value",armyValue)
        .set("committed_value",custom ? groundCommittedValue : committedValue)
        .set("committed_units",limited ? campaignPressure().units : groundCommittedUnits)
        .set("ground_army_value",groundArmyValue)
        .set("pressure_units",limited ? campaignPressure().units : groundCommittedUnits+count)
        .set("pressure_value",limited ? campaignPressure().value : groundCommittedValue+value)
        // Custom attacks have no unit or value ceiling any more; the fields stay
        // in the record at their existing "no cap" sentinel for audit tooling.
        .set("attack_unit_cap",-1)
        .set("attack_value_cap",-1)
        .set("available_value",availableValue).set("required_ready",requiredReady)
        // A whole-army dispatch has no budget at all: the sentinel says so
        // rather than reporting a share that nothing consults.
        .set("whole_army",wholeArmy)
        .set("exhausted_economy",exhausted)
        // Launcher inclusion, straight from this dispatch rather than inferred
        // from the aggregate member count. launchers_dispatched counts the
        // launchers this wave actually ordered to Hunt; the other three say
        // where the rest went.
        .set("launchers_dispatched",launcherDispatched)
        .set("launchers_available",launcherCandidates)
        .set("launchers_held_by_defence",launchersHeldByDefence)
        .set("launchers_already_hunting",launchersAlreadyHunting)
        .set("launchers_unavailable",launchersUnavailable)
        .set("existing_hunters",int(existingHunters.size()))
        .set("attack_percent",wholeArmy ? 100 : percent)
        .set("attack_budget",wholeArmy ? -1 : (limited ? SimpleArmyPolicy::attackBudget(availableValue,percent) : (custom ? customBudget : SimpleArmyPolicy::attackBudget(armyValue,100-profile.reservePercent))))
        .set("active_units",limited ? campaignPressure().units : count)
        .set("active_value",limited ? campaignPressure().value : value)
        .set("alliance_units",pressure.units).set("alliance_value",pressure.value)
        .set("alliance_unit_cap",profile.limitedWave ? profile.units : -1)
        .set("alliance_value_cap",profile.limitedWave ? profile.value : -1)
        .set("alliance_house_cap",profile.houses)));
}

// ===========================================================================
//  Army posture: recovery, cohesion and the outnumbered dispatch gate.
//
//  Restricted to Custom Hard/Brutal. Campaign pacing and roles, human-allied
//  helpers, support mode and the established Easy/Medium small-wave home
//  reserve are deliberately untouched; recoveryActive() is the only gate and
//  every call site consults it.
// ===========================================================================

bool QuantBot::retreatPreserveActive() const {
    // Test the switch first: OFF does not survey, reserve or issue any orders.
    return botConfig().force.retreatPreserve && currentGame && !builderOnly() && !switchedOff()
        && gameMode == GameMode::Custom && !campaignPolicyApplies()
        && !isAlliedWithHuman();
}

bool QuantBot::preserveCombatUnit(const UnitBase* unit, int& orderBudget, int radius) {
    if (!retreatPreserveActive() || !orderableCombatUnit(unit) || !unit->isAGroundUnit()) return false;
    const auto* ground = static_cast<const GroundUnit*>(unit);
    if (ground->isAwaitingPickup()) return true;
    const bool repair = !unit->isInfantry() && unit->isEligibleForRepair()
        && reserveDamagedUnitForRepair(unit) && getHouse()->hasRepairYard();
    // Repair has higher authority than defence. An undamaged emergency defender
    // keeps its fight even while the house's offensive wave withdraws.
    if (!repair && unitRole(unit, {UnitRole::BaseDefence, UnitRole::LiveDefence,
            UnitRole::Defence, UnitRole::Escort, UnitRole::ColonyGuard}) != UnitRole::Free) return false;
    if (!repair && !ArmyPosturePolicy::holdsReinforcementsAtHome(armyPosture)) return false;
    const auto* target = honestEnemyKnowledgeActive() ? observedArmyTarget(unit) : unit->getTarget();
    if (target && target->getOwner() == getHouse() && target->getItemID() == Structure_RepairYard
        && unit->getHealth() < unit->getMaxHealth()) return true;
    if (orderBudget <= 0) return true;
    if (repair) {
        // The engine chooses an actually free bay and books its ordinary trip.
        // A busy yard is not an excuse to keep a damaged vehicle in the fight.
        doRepair(unit);
        target = honestEnemyKnowledgeActive() ? observedArmyTarget(unit) : unit->getTarget();
        if (target && target->getOwner() == getHouse() && target->getItemID() == Structure_RepairYard) {
            --orderBudget;
            return true;
        }
    }
    refreshTacticalDanger();
    protectedRally = findProtectedRallyLocation();
    if (currentGame->getPathRequestQueueSize() <= 150 || unit->hasPendingPathRequest()) {
        if (withdrawUnit(unit, protectedRally, radius)) --orderBudget;
    }
    return true;
}

bool QuantBot::recoveryActive() const {
    return (autonomousCustomArmy() && botConfig().recovery.enabled) || retreatPreserveActive();
}

ArmyPosturePolicy::Thresholds QuantBot::postureThresholds() const {
    const auto& settings = botConfig().recovery;
    ArmyPosturePolicy::Thresholds t;
    t.windowCycles = static_cast<Uint32>(std::max(1, MILLI2CYCLES(std::max(1000, settings.attritionWindowMs))));
    t.sampleStrideCycles = std::max<Uint32>(1, t.windowCycles / 8);
    t.lossShareBps = settings.lossShareBps;
    t.tradeShareBps = settings.tradeShareBps;
    t.lossFloor = std::max(0, settings.lossFloorCredits);
    t.localWithdrawBps = settings.localWithdrawBps;
    t.localSevereBps = settings.localSevereBps;
    t.localPersistCycles = static_cast<Uint32>(std::max(0, MILLI2CYCLES(std::max(0, settings.localPersistMs))));
    t.resumeAssembledBps = settings.resumeAssembledBps;
    t.resumeAdvantageBps = settings.resumeAdvantageBps;
    t.stabiliseCycles = static_cast<Uint32>(std::max(0, MILLI2CYCLES(std::max(0, settings.stabiliseMs))));
    t.minWithdrawCycles = static_cast<Uint32>(std::max(0, MILLI2CYCLES(std::max(0, settings.minWithdrawMs))));
    t.maxWithdrawCycles = static_cast<Uint32>(std::max(0, MILLI2CYCLES(std::max(0, settings.maxWithdrawMs))));
    t.maxRecoverCycles = static_cast<Uint32>(std::max(0, MILLI2CYCLES(std::max(0, settings.maxRecoverMs))));
    t.outnumberedBps = settings.outnumberedBps;
    t.dispatchBypassBps = settings.dispatchBypassBps;
    if (retreatPreserveActive()) {
        t.localWithdrawBps = botConfig().force.retreatPreserveLevel == 2 ? 20000 : 15000;
        t.localSevereBps = t.localWithdrawBps;
        t.localPersistCycles = 0;
    }
    return t;
}

bool QuantBot::activeDefenceAssignment(const UnitBase* unit) const {
    if (!unit) return false;
    const auto assignment=defenceAssignments.find(unit->getObjectID());
    if (assignment==defenceAssignments.end()) return false;
    if (honestEnemyKnowledgeActive()) {
        if (!defenceOrdersAllowed(unit)) return false;
        if (const auto* contact = defenceContact(assignment->second))
            return isFlyingUnit(contact->item) ? airAttackContinues(unit, contact->id)
                : campaignDefensiveContact(unit, contact->id);
        return localDefenceRequestActive(unit) || vanillaCoreGuardAssignment(unit);
    }
    // A unit scrambled to one of our buildings is on that job until the upkeep
    // in checkAllUnits() releases it; the recall and the ordinary rally must
    // not claim it on the way.
    if (baseDefenceAssignment(unit)) return true;
    if (vanillaCoreGuardAssignment(unit)) return true;
    const auto* target=getObject(assignment->second);
    if (!target || target->getHealth()<=0 || !target->isActive() || !target->getOwner()
        || target->getOwner()->getTeamID()==getHouse()->getTeamID()) return false;
    // Use the same contact lifetime as the defence scan, including ended air
    // attacks and ground contacts that have left their anchored district.
    return target->isAFlyingUnit() ? airAttackContinues(unit,target->getObjectID())
        : campaignDefensiveContact(unit,target->getObjectID());
}

bool QuantBot::orderableCombatUnit(const UnitBase* unit) const {
    if (!unit || unit->getOwner() != getHouse() || unit->getHealth() <= 0) return false;
    if (honestEnemyKnowledgeActive() && !defenceOrdersAllowed(unit)) return false;
    // Inactive means inside a carryall or a repair/refinery bay. Those units are
    // neither deployable strength nor available for an order.
    if (!unit->isActive() || !unit->isRespondable()) return false;
    if (ModManager::instance().isTornieFamilyContentActive() && unit->getAttackMode() == SABOTAGE) return false;
    if (!mobileCombatItem(unit->getItemID()) || !unit->canAttack()) return false;
    return unitRole(unit, {UnitRole::Human}) == UnitRole::Free;
}

QuantBot::ArmySurvey QuantBot::surveyArmy(const ObjectBase* plannedFront) {
    ArmySurvey survey;
    if (currentGame == nullptr) return survey;
    const auto& data = currentGame->objectData.data;
    const int myTeam = getHouse()->getTeamID();
    const bool preserve = retreatPreserveActive();
    const bool strictSight = botConfig().force.fogHonestSightings
        && currentGame->getGameInitSettings().getGameOptions().fogOfWar;
    int frontRejected = 0, populationRejected = 0;
    const auto frontCurrentlyObserved = [&](const ObjectBase* object) {
        const bool observed = currentlyObserves(object, myTeam);
        if (!observed && object->isVisible(myTeam)) ++frontRejected;
        return observed;
    };

    // Every front-anchor fallback uses the same observation predicate, including
    // customWaveObjective: an object's visible bit alone does not establish sight.
    const bool honest = honestEnemyKnowledgeActive();
    if (honest) {
        const auto* known = plannedFront ? defenceContact(plannedFront->getObjectID()) : defenceContact(customWave.front);
        if (!known) known = knownOffensiveObjective(nullptr);
        if (known) survey.frontAnchor = known->location;
    } else if (const auto* objective = plannedFront ? plannedFront : getObject(customWave.front)) {
        if (objective->getOwner() && objective->getOwner()->getTeamID() != myTeam
            && frontCurrentlyObserved(objective) && objective->getHealth() > 0)
            survey.frontAnchor = objective->getLocation();
    }
    if (survey.frontAnchor.isInvalid()) {
        const UnitBase* lead=nullptr;
        for (const auto* unit : getUnitList()) {
            if (!orderableCombatUnit(unit) || !unit->isAGroundUnit()
                || unitRole(unit, {UnitRole::Repair}) != UnitRole::Free || unit->hasATarget()) continue;
            if (!lead || (lead->isInfantry() && !unit->isInfantry())) lead=unit;
        }
        if (const auto* objective=customWaveObjective(lead); objective && frontCurrentlyObserved(objective))
            survey.frontAnchor=objective->getLocation();
    }
    if (survey.frontAnchor.isInvalid()) {
        const Coord base=protectedRally.isValid() ? protectedRally : findBaseCentre(getHouse()->getHouseID());
        int closest = std::numeric_limits<int>::max();
        // A visible army is sufficient intelligence even when its base is
        // still hidden. Never require a building sighting to notice that force.
        for (const auto* unit : getUnitList()) {
            if (honest && !currentlyObserves(unit,myTeam)) continue;
            // Crime troopers (the Natives) are no enemy army to face.
            if (!unit->getOwner() || unit->getOwner()->getTeamID()==myTeam || unit->getOwner()->isNatives()
                || !unit->isActive() || unit->getHealth()<=0 || !unit->canAttack()
                || !mobileCombatItem(unit->getItemID()) || !frontCurrentlyObserved(unit)) continue;
            const int d=base.isValid() ? blockDistance(base,unit->getLocation()).lround() : 0;
            if (d<closest) { closest=d; survey.frontAnchor=unit->getLocation(); }
        }
    }
    survey.frontObserved = survey.frontAnchor.isValid();

    // How far from the anchor counts as "this front". Provisional, and only used
    // to scope an observation, never to decide a battle.
    constexpr int kFrontRadius = 32;
    constexpr int kSquadRadius = 14;
    // Local corroboration radius for an attack on a core asset.
    constexpr int kCoreRadius = 12;

    // The assembly point and radius have to be the ones the orders actually
    // use, or "assembled" would be measured against a different area than the
    // one the units are being sent to and the house could never report itself
    // ready. armyAssemblyAnchor() is that single source: the exterior staging
    // slot while offensive, the protected shelter while coming home.
    const Coord assembly = armyAssemblyAnchor();
    const int rallyRadius = armyAssemblyRadius();

    Coord squadCentre = Coord::Invalid();
    int squadCount = 0, squadX = 0, squadY = 0;
    const UnitBase* fightingLead = nullptr;
    for (const auto id : customWave.members) {
        const auto* member = dynamic_cast<const UnitBase*>(getObject(id));
        if (!orderableCombatUnit(member)) continue;
        squadX += member->getX(); squadY += member->getY(); ++squadCount;
    }
    if (squadCount) squadCentre = Coord(squadX / squadCount, squadY / squadCount);
    // Full-knowledge preservation also owns fights of raiders that deliberately
    // stay outside customWave. No membership is stolen from their controller.
    if (preserve) for (const auto* fighter : getUnitList()) {
        if (!orderableCombatUnit(fighter) || !fighter->isAGroundUnit()
            || unitRole(fighter, {UnitRole::Repair, UnitRole::LiveDefence,
                UnitRole::Escort, UnitRole::ColonyGuard}) != UnitRole::Free) continue;
        const auto* target = honest ? observedArmyTarget(fighter) : fighter->getTarget();
        if (target && target->getOwner() && target->getOwner()->getTeamID() != myTeam
            && !target->getOwner()->isNatives() && target->getHealth() > 0 && target->isActive()
            && blockDistance(fighter->getLocation(), target->getClosestPoint(fighter->getLocation())).lround() <= kSquadRadius
            && (!fightingLead || fighter->getObjectID() < fightingLead->getObjectID())) fightingLead = fighter;
    }
    if (fightingLead) squadCentre = fightingLead->getLocation();
    survey.preservationContact = fightingLead != nullptr;
    survey.waveMembers = squadCount;

    // Core assets of ours that an observed hostile unit is actually shooting at,
    // each with its OWN threat and its own local defence. Collected first so the
    // hostile sweep below can measure the force on them instead of treating one
    // raider in weapon range as a house emergency.
    //
    // Per asset, not summed over the house: a single total lets the garrison of
    // a strong main base cover for a raid on an undefended forward colony, and
    // conversely lets a raid on the main base look overwhelming because a
    // distant colony contributes nothing. Both were wrong in opposite
    // directions. The emergency is local, so the measurement is local.
    struct AttackedCore { Coord at; int64_t threat = 0; int64_t holding = 0; bool wounded = false; };
    std::vector<AttackedCore> attackedCores;
    auto coreEntry = [&](Coord at) -> AttackedCore& {
        for (auto& core : attackedCores) if (core.at == at) return core;
        attackedCores.push_back({at, 0, 0, false});
        return attackedCores.back();
    };

    if (honest) for (const auto& [id, contact] : knownEnemyKnowledge().contacts) {
        if (!contact.armed || contact.structure || !QuantBotKnowledge::retained(contact,getGameCycleCount())
            || !QuantBotKnowledge::hostile(contact,*currentGame,myTeam)) continue;
        const bool flying = !contact.groundFighter;
        const bool natives = getHouse(contact.owner)->isNatives();
        const auto power = CombatPowerPolicy::unitPower(data[contact.item][contact.owner].price,
            contact.health,contact.maxHealth);
        const bool air = CombatPowerPolicy::airCapableItem(int(contact.item));
        if (!natives && survey.frontObserved && blockDistance(survey.frontAnchor,contact.location).lround() <= kFrontRadius) {
            if (flying) survey.hostileFront.addAir(power,air); else survey.hostileFront.addGround(power,air);
        }
        if (!natives && squadCentre.isValid() && blockDistance(squadCentre,contact.location).lround() <= kSquadRadius) {
            if (flying) survey.squadHostile.addAir(power,air); else survey.squadHostile.addGround(power,air);
        }
        if (const auto* victim = threatenedDefenceAsset(contact); victim && victim->getOwner() == getHouse()
            && victim->isAStructure() && RocketTurretPolicy::coreAsset(victim->getItemID())) {
            auto& core = coreEntry(victim->getLocation());
            core.threat += power;
            if (victim->getHealth()*2 <= victim->getMaxHealth()) core.wounded = true;
        }
    }
    for (const auto* unit : getUnitList()) {
        if (honest && unit->getOwner()->getTeamID() != myTeam) continue;
        if (!unit || !unit->getOwner() || unit->getHealth() <= 0) continue;
        const Uint32 item = unit->getItemID();
        const bool combat = mobileCombatItem(item) && unit->canAttack();
        const bool flying = unit->isAFlyingUnit();
        const bool hostile = unit->getOwner()->getTeamID() != myTeam;
        const int price = data[item][unit->getProductionHouseID()].price;
        const int64_t power = CombatPowerPolicy::unitPower(price, unit->getHealth().lround(),
                                                           unit->getMaxHealth());
        // Real engine capability, not a weapon-range guess: see
        // CombatPowerPolicy::airCapableItem for the overrides it mirrors.
        const bool canHitAir = CombatPowerPolicy::airCapableItem(int(item));

        if (hostile) {
            // Observation only: active, visible to our team, able to fight, and
            // never a neutral worm or ambient aircraft.
            if (!combat || !unit->isActive()) continue;
            const bool observed = currentlyObserves(unit, myTeam);
            if (!observed && unit->isVisible(myTeam)) ++populationRejected;
            if (!observed && (!preserve || strictSight)) continue;
            const Coord at = unit->getLocation();
            // Crime troopers (the Natives) are no enemy front or army to weigh a wave against;
            // only their raid on a core asset below still counts, as base defence.
            const bool natives = unit->getOwner()->isNatives();
            if (!natives && observed && survey.frontObserved && blockDistance(survey.frontAnchor, at).lround() <= kFrontRadius) {
                if (flying) survey.hostileFront.addAir(power, canHitAir);
                else survey.hostileFront.addGround(power, canHitAir);
            }
            if (!natives && squadCentre.isValid() && blockDistance(squadCentre, at).lround() <= kSquadRadius) {
                if (flying) survey.squadHostile.addAir(power, canHitAir);
                else survey.squadHostile.addGround(power, canHitAir);
            }
            // Full knowledge belongs only to this local preservation experiment,
            // not to the ordinary front/dispatch or base-emergency observation.
            if (!observed) continue;
            // An attack on a production/economy core asset is a candidate house
            // emergency, but only a candidate: the raid still has to outweigh
            // what is defending that asset, or seriously have damaged it. One
            // trike shooting a refinery must not recall the whole army.
            const auto* victim = unit->getTarget();
            if (victim && victim->isAStructure() && victim->getOwner() == getHouse()
                && RocketTurretPolicy::coreAsset(victim->getItemID())
                && unit->isInWeaponRange(victim)) {
                auto& core = coreEntry(victim->getLocation());
                core.threat += power;
                if (victim->getHealth() * 2 <= victim->getMaxHealth()) core.wounded = true;
            }
            continue;
        }

        if (!combat) continue;
        const bool allied = unit->getOwner() != getHouse();
        if (allied) {
            // An ally's troops are not ours to order. They count as strength
            // only where they actually are: near the chosen front, or beside our
            // own main cohort. A friendly army sitting at its own base on the
            // far side of the map must not bypass the outnumbered veto.
            if (!unit->isActive()) continue;
            const Coord at = unit->getLocation();
            const bool nearFront = survey.frontObserved
                && blockDistance(survey.frontAnchor, at).lround() <= kFrontRadius;
            const bool nearCohort = squadCentre.isValid()
                && blockDistance(squadCentre, at).lround() <= kSquadRadius;
            if (!nearFront && !nearCohort) continue;
            if (flying) survey.allied.addAir(power, canHitAir);
            else survey.allied.addGround(power, canHitAir);
            if (nearCohort) {
                if (flying) survey.squadSupport.addAir(power, canHitAir);
                else survey.squadSupport.addGround(power, canHitAir);
            }
            continue;
        }
        if (!orderableCombatUnit(unit)) continue;
        // A unit held back for repair is not deployable strength.
        if (unitRole(unit, {UnitRole::Repair}) != UnitRole::Free) continue;
        if (flying) { survey.deployable.addAir(power, canHitAir); survey.allied.addAir(power, canHitAir); }
        else { survey.deployable.addGround(power, canHitAir); survey.allied.addGround(power, canHitAir); }
        // Credit value over the same combat population the configured
        // militaryValueLimit covers: armed aircraft included, actual price, HP
        // weighted. The ground and air parts are also kept apart so the ground
        // power comparisons are never contaminated by an air wing.
        const int64_t value = CombatPowerPolicy::unitValue(price, unit->getHealth().lround(),
                                                           unit->getMaxHealth());
        survey.deployableValue += value;
        if (flying) survey.deployableAirValue += value;
        else survey.deployableGroundValue += value;
        if (!flying) {
            survey.designatedPower += power;
            if (assembly.isValid() && blockDistance(assembly, unit->getLocation()).lround() <= rallyRadius
                && offensiveAssemblySlot(unit->getLocation()))
                survey.assembledPower += power;
        }
        if (unitRole(unit, {UnitRole::Wave}) == UnitRole::Wave) {
            if (flying) survey.squad.addAir(power, canHitAir);
            else {
                survey.squad.addGround(power, canHitAir);
                if (assembly.isValid()
                    && blockDistance(assembly, unit->getLocation()).lround() <= rallyRadius)
                    survey.assembledWavePower += power;
            }
            if (squadCentre.isValid()
                && blockDistance(squadCentre, unit->getLocation()).lround() <= kSquadRadius) {
                if (flying) survey.squadSupport.addAir(power, canHitAir);
                else {
                    survey.squadSupport.addGround(power, canHitAir);
                    survey.localWavePower += power;
                }
            }
        } else if (squadCentre.isValid()
            && blockDistance(squadCentre, unit->getLocation()).lround() <= kSquadRadius) {
            // Our own non-wave troops standing with the squad are part of the
            // strength it can actually call on.
            if (flying) survey.squadSupport.addAir(power, canHitAir);
            else survey.squadSupport.addGround(power, canHitAir);
        }
    }

    // Static defence. Emplacements covering the assembly point hold that ground;
    // emplacements covering an attacked core asset are what decides whether a
    // raid on it is an emergency or an ordinary nuisance. Defensive only: never
    // part of the offensive strength the dispatch gate compares.
    {
        const int radius = std::max(1, data[Structure_RocketTurret][getHouse()->getHouseID()].weaponrange - 1);
        for (const auto* structure : getStructureList()) {
            if (honest && structure->getOwner()->getTeamID() != myTeam) continue;
            if (structure->getHealth() <= 0) continue;
            const Uint32 item = structure->getItemID();
            if (item != Structure_RocketTurret && item != Structure_GunTurret) continue;
            if (preserve && squadCentre.isValid() && structure->isActive()
                && blockDistance(structure->getClosestPoint(squadCentre), squadCentre).lround() <= structure->getWeaponRange()) {
                const int64_t power = CombatPowerPolicy::turretPower(
                    data[item][structure->getProductionHouseID()].price,
                    structure->getHealth().lround(), structure->getMaxHealth());
                if (structure->getOwner()->getTeamID() != myTeam && !structure->getOwner()->isNatives())
                    survey.squadHostile.addGround(power, CombatPowerPolicy::airCapableItem(int(item)));
                else if (structure->getOwner() != getHouse() && structure->getOwner()->getTeamID() == myTeam)
                    survey.squadSupport.addDefence(power, CombatPowerPolicy::airCapableItem(int(item)));
            }
            if (structure->getOwner() != getHouse()) continue;
            const int64_t turret = CombatPowerPolicy::turretPower(
                data[item][getHouse()->getHouseID()].price,
                structure->getHealth().lround(), structure->getMaxHealth());
            const bool answersAir = CombatPowerPolicy::airCapableItem(int(item));
            if (assembly.isValid()
                && blockDistance(structure->getLocation(), assembly).lround() <= radius)
                survey.deployable.addDefence(turret, answersAir);
            if (squadCentre.isValid()
                && blockDistance(structure->getLocation(), squadCentre).lround() <= radius)
                survey.squadSupport.addDefence(turret, answersAir);
            // Cover is credited to every attacked asset it actually reaches,
            // and only to those: a turret at another colony defends nothing
            // here.
            for (auto& core : attackedCores)
                if (blockDistance(structure->getLocation(), core.at).lround() <= radius)
                    core.holding += turret;
        }
    }
    if (honest && preserve && squadCentre.isValid())
        for (const auto& [id, contact] : knownEnemyKnowledge().contacts)
            if (contact.structure && contact.armed
                && QuantBotKnowledge::hostile(contact,*currentGame,myTeam)
                && !getHouse(contact.owner)->isNatives()
                && blockDistance(knownObjectivePoint(contact,squadCentre),squadCentre).lround() <= contact.range)
                survey.squadHostile.addGround(CombatPowerPolicy::turretPower(data[contact.item][contact.owner].price,
                    contact.health,contact.maxHealth),CombatPowerPolicy::airCapableItem(int(contact.item)));
    // Our own mobile troops standing near an attacked core asset are the rest of
    // its local holding strength - again per asset, so troops massed at one
    // colony never count as the defence of another.
    if (!attackedCores.empty()) {
        for (const auto* unit : getUnitList()) {
            if (!orderableCombatUnit(unit) || unitRole(unit, {UnitRole::Repair}) != UnitRole::Free) continue;
            const int price = data[unit->getItemID()][unit->getProductionHouseID()].price;
            const int64_t power = CombatPowerPolicy::unitPower(price,
                unit->getHealth().lround(), unit->getMaxHealth());
            for (auto& core : attackedCores)
                if (blockDistance(unit->getLocation(), core.at).lround() <= kCoreRadius)
                    core.holding += power;
        }
        // The emergency: a material raid on ONE asset that outweighs what is
        // actually holding THAT asset, at half the bar when the asset is already
        // half destroyed. Anything less is handled by the ordinary scramble,
        // which is untouched.
        //
        // "Already half destroyed" is deliberately not an emergency on its own:
        // a damaged building stays damaged, so one raider in range of it would
        // otherwise re-declare the emergency on every single evaluation, and a
        // mature Brutal house could never finish an offensive. That is the
        // observed 1.0.803 regression: house 1 recalled a 137-unit wave for a
        // 859k raid on an asset held by 10.06M of its own defence.
        const int64_t floorPower =
            std::max<int64_t>(1, postureThresholds().lossFloor) * CombatPowerPolicy::kPowerScale;
        // Report the asset that actually decided - the first triggering one, or
        // else the worst local margin - so the telemetry names a real place
        // instead of a house-wide total that describes none of them.
        const AttackedCore* worst = nullptr;
        for (const auto& core : attackedCores) {
            const bool emergency =
                ArmyPosturePolicy::coreEmergency(core.threat, core.holding, core.wounded, floorPower);
            if (emergency && !survey.coreUnderAttack) { survey.coreUnderAttack = true; worst = &core; }
            if (!survey.coreUnderAttack
                && (!worst || core.threat - core.holding > worst->threat - worst->holding)) worst = &core;
        }
        if (worst) {
            survey.coreThreatPower = worst->threat;
            survey.coreHoldingPower = worst->holding;
            survey.coreSeriouslyDamaged = worst->wounded;
            survey.coreAt = worst->at;
        }
    }
    if (frontRejected) traceDecision("fog_honest_sightings", AITelemetry::Record()
        .set("site", "survey_front").set("rejected", frontRejected)
        .set("front_observed", int(survey.frontObserved)));
    if (populationRejected) traceDecision("fog_honest_sightings", AITelemetry::Record()
        .set("site", "survey_population").set("rejected", populationRejected)
        .set("known_power", survey.hostileFront.ground));
    return survey;
}

void QuantBot::updateArmyPosture() {
    if (!recoveryActive()) {
        // A loaded save, a changed difficulty or a helper role must not leave a
        // house frozen in a posture it no longer runs.
        if (armyPosture != ArmyPosturePolicy::Posture::Offensive) {
            armyPosture = ArmyPosturePolicy::Posture::Offensive;
            postureSince = getGameCycleCount();
        }
        customWave.members.clear();
        return;
    }
    AITelemetry::PerformanceScope scope("ai.armyPosture", getGameCycleCount(), getHouse()->getHouseID());
    const Uint32 now = getGameCycleCount();
    const auto thresholds = postureThresholds();
    refreshTacticalDanger();
    // A save from before the posture existed, or a difficulty change into
    // Hard/Brutal, leaves autonomous attackers that no recall would ever touch.
    adoptLegacyHuntersIntoWave();
    updateCustomWave();
    protectedRally = findProtectedRallyLocation();

    ArmySurvey survey = surveyArmy();

    // One baseline per stride. The deployable cost stored with it is what the
    // window share is measured against, so the comparison is always against the
    // force that was actually in the field when the window opened.
    attrition.sample(now, survey.deployableValue, thresholds.sampleStrideCycles);

    ArmyPosturePolicy::Situation situation;
    situation.cycle = now;
    if (const auto* start = attrition.windowStart(now, thresholds.windowCycles)) {
        situation.windowCovered = true;
        situation.windowStartDeployable = start->deployable;
        situation.windowLoss = std::max<int64_t>(0, attrition.lostCost - start->lostCost);
        situation.windowKill = std::max<int64_t>(0, attrition.killCost - start->killCost);
        // Readiness trend from the same samples: no extra state, and it cannot
        // disagree with the window it corroborates.
        situation.readinessWorsening =
            survey.deployableValue * 10 < start->deployable * 9;
    }
    // Quiet test: how long since the last material mobile-combat loss. A resume
    // is measured against this, not against how long the posture has been set.
    situation.quietCycles = lastMaterialLossCycle == std::numeric_limits<Uint32>::max()
        ? std::numeric_limits<Uint32>::max()
        : ArmyPosturePolicy::elapsed(now, lastMaterialLossCycle);
    situation.recentSeriousLoss = situation.windowCovered
        && situation.windowLoss >= std::max<int64_t>(1, thresholds.lossFloor)
        && situation.quietCycles < thresholds.stabiliseCycles;
    // The front comparison is honest about aircraft: an enemy wing inflicts the
    // losses the attrition window measures whether or not we can shoot back.
    const int64_t hostileFront = CombatPowerPolicy::hostileThreatToGround(survey.hostileFront);
    situation.canAnswerAir = CombatPowerPolicy::canAnswerAir(survey.deployable);
    situation.adverseMainFront = survey.frontObserved && hostileFront > 0
        && hostileFront * 10000 >= int64_t(thresholds.localWithdrawBps) * std::max<int64_t>(1, survey.allied.offensive());
    situation.coreUnderAttack = survey.coreUnderAttack;
    situation.assembledPower = survey.assembledPower;
    situation.designatedPower = survey.designatedPower;
    situation.frontFriendly = survey.allied.offensive();
    situation.frontHostile = hostileFront;
    situation.frontObserved = survey.frontObserved;
    // Release readiness for a rebuilt army, recomputed here every evaluation and
    // never stored: the house's own offensive value threshold - the same
    // militaryValueLimit share launchGroundHunt() requires, with the established
    // main-wave credit floor underneath it - plus the established
    // outnumbered/80%-of-configured dispatch gate. A legitimately outnumbered
    // house below that 80% therefore keeps waiting rather than being pushed out.
    const auto& releaseSettings = botConfig().getSettings(static_cast<int>(difficulty));
    const FixPoint releasePercent =
        FixPoint(static_cast<int>(releaseSettings.attackThresholdPercent * 100)) / 100;
    const int64_t attackThresholdValue = (militaryValueLimit * releasePercent).lround();
    // Keep the established main-wave floor while rebuilding is possible. An
    // exhausted economy cannot reach it; the policy still retains its dwell and
    // ongoing core/severe-defeat veto before releasing the surviving army.
    const bool exhausted = exhaustedArmyEconomy();
    const int64_t releaseFloor = exhausted ? 1 : std::max<int64_t>(3000, attackThresholdValue);
    const auto releaseGate = offensiveDispatchGate(survey);
    situation.readyForOffensive = survey.deployableGroundValue >= releaseFloor
        && (exhausted || !releaseGate.defer);

    // Local squad verdict. Friendly strength is what is actually beside the
    // squad - its own members, our nearby troops, nearby allies and the static
    // cover that reaches it - rather than every member anywhere on the map.
    const int64_t squadHostile = CombatPowerPolicy::hostileThreatToGround(survey.squadHostile);
    // squadSupport already includes the local wave members, exactly once.
    // Distant members are readiness, not support in this engagement.
    const int64_t squadFriendly = survey.squadSupport.holding();
    const bool materialCohort = retreatPreserveActive() ? survey.localWavePower > 0 || survey.preservationContact
        : survey.localWavePower >= std::max<int64_t>(1, thresholds.lossFloor) * CombatPowerPolicy::kPowerScale
            && survey.localWavePower * 5 >= survey.squad.offensive();
    // Pressure starts when the ENEMY reaches the ratio, which is the direction
    // the threshold is expressed in. The previous form had the comparison the
    // wrong way round and so started the clock on a squad that was winning.
    const bool outmatchedNow = materialCohort && squadHostile > 0
        && squadHostile * 10000 >= int64_t(thresholds.localWithdrawBps)
            * std::max<int64_t>(1, squadFriendly);
    if (outmatchedNow) {
        if (localPressureSince == std::numeric_limits<Uint32>::max()) localPressureSince = now;
    } else localPressureSince = std::numeric_limits<Uint32>::max();
    const auto local = ArmyPosturePolicy::localVerdict(squadFriendly, squadHostile,
        localPressureSince == std::numeric_limits<Uint32>::max() ? 0u
            : ArmyPosturePolicy::elapsed(now, localPressureSince), thresholds);
    // Native recovery requires a material main cohort. This experiment instead
    // preserves any live local offensive fight at its chosen true-force ratio. Blob's
    // optional short fallback must not suppress the experiment's withdrawal.
    situation.severeLocalDefeat = local.severe && (survey.waveMembers > 0 || survey.preservationContact) && materialCohort
        && (retreatPreserveActive() || !tacticalRetreat());
    // Sustained local withdrawal intent. Once it starts, it holds until the
    // squad is actually home or the house is ready again: otherwise the enemy
    // drifting one tile outside the measuring radius let the same units resume
    // the forced objective they were being pulled off.
    if (local.withdraw && materialCohort && (survey.waveMembers > 0 || survey.preservationContact)) {
        if (localWithdrawSince == std::numeric_limits<Uint32>::max()) localWithdrawSince = now;
    } else if (localWithdrawSince != std::numeric_limits<Uint32>::max()) {
        const bool squadHome = survey.squad.offensive() <= 0
            || (survey.assembledWavePower * 10000
                >= int64_t(thresholds.resumeAssembledBps) * std::max<int64_t>(1, survey.squad.offensive()));
        const bool timedOut = thresholds.maxWithdrawCycles > 0
            && ArmyPosturePolicy::elapsed(now, localWithdrawSince) >= thresholds.maxWithdrawCycles;
        if (squadHome || timedOut) localWithdrawSince = std::numeric_limits<Uint32>::max();
    }
    const bool wasLocalWithdraw = localSquadWithdraw;
    localSquadWithdraw = localWithdrawSince != std::numeric_limits<Uint32>::max();
    // AirliftRetreatLift reads the verdict itself, before the withdrawal switch below masks it.
    airliftLocalDefeat = localSquadWithdraw;

    // Withdrawals are off by default (QuantBotConfig::RecoverySettings::withdrawalsEnabled):
    // measured on six all-against-Atreides seeds, every withdrawal trigger together cost a
    // lost game and 2-5 minutes per win, and no single trigger alone was the culprit.
    // Fall-back (Y, test-only, docs/formations.md "Round 5") keeps the local withdrawal alone:
    // a wave outmatched where it stands comes back to the protected rally and relaunches.
    if (!botConfig().recovery.withdrawalsEnabled) {
        situation.severeLocalDefeat = retreatPreserveActive() && situation.severeLocalDefeat;
        situation.coreUnderAttack = false;
        situation.windowCovered = false;
        // SquadRetreat (default off) is that same local withdrawal as a config switch.
        localSquadWithdraw = localSquadWithdraw
            && (retreatPreserveActive() || forceVariant(kForceFallBack) || squadRetreatActive());
    }
    if (localSquadWithdraw && !wasLocalWithdraw && squadRetreatActive()) ++airliftStats.squadRetreats;
    if (localSquadWithdraw && !wasLocalWithdraw && forceVariant(kForceFallBack)) ++forceStats.fallBacks;
    const auto previous = armyPosture;
    const auto decision = ArmyPosturePolicy::evaluate(armyPosture, postureSince, situation, thresholds);
    if (decision.changed) {
        const bool released = previous == ArmyPosturePolicy::Posture::Recovering
            && decision.posture == ArmyPosturePolicy::Posture::Offensive;
        armyPosture = decision.posture;
        postureSince = now;
        recallCursor = 0;
        if (released) {
            // The army that paid for the last battle is gone; this is a rebuilt
            // one. Start its attrition window and its local pressure clocks from
            // here, or the losses that caused the withdrawal would still be
            // inside the window and would send the fresh army straight home.
            // Cumulative loss and kill totals are deliberately kept, so the
            // house ledger and every future window still work normally.
            attrition.resetBaselines();
            localPressureSince = std::numeric_limits<Uint32>::max();
            localWithdrawSince = std::numeric_limits<Uint32>::max();
            localSquadWithdraw = false;
        }
    }
    lastSurvey = survey;
    lastSurveyCycle = now;

    if (decision.changed || decision.emergency || AITelemetry::log().enabled()) {
        if (decision.changed || decision.emergency)
            traceDecision("army_posture", AITelemetry::Record()
                .set("from", ArmyPosturePolicy::postureName(previous))
                .set("to", ArmyPosturePolicy::postureName(armyPosture))
                .set("reason", decision.reason)
                .set("emergency", decision.emergency)
                .set("window_covered", situation.windowCovered)
                .set("window_loss", situation.windowLoss)
                .set("window_kill", situation.windowKill)
                .set("window_start_deployable", situation.windowStartDeployable)
                .set("readiness_worsening", situation.readinessWorsening)
                .set("adverse_main_front", situation.adverseMainFront)
                .set("core_under_attack", situation.coreUnderAttack)
                .set("severe_local_defeat", situation.severeLocalDefeat)
                .set("deployable_power", survey.deployable.offensive())
                .set("deployable_value", survey.deployableValue)
                .set("deployable_ground_value", survey.deployableGroundValue)
                .set("deployable_air_value", survey.deployableAirValue)
                .set("assembled_power", situation.assembledPower)
                .set("designated_power", situation.designatedPower)
                .set("assembled_wave_power", survey.assembledWavePower)
                .set("front_friendly", situation.frontFriendly)
                .set("front_hostile", situation.frontHostile)
                .set("front_hostile_ground", CombatPowerPolicy::hostileGroundOnly(survey.hostileFront))
                .set("front_hostile_air", survey.hostileFront.air)
                .set("front_observed", situation.frontObserved)
                .set("can_answer_air", situation.canAnswerAir)
                .set("quiet_cycles", int64_t(situation.quietCycles))
                .set("recent_serious_loss", situation.recentSeriousLoss)
                .set("ready_for_offensive", situation.readyForOffensive)
                .set("release_floor_value", releaseFloor)
                .set("release_gate_reason", releaseGate.reason)
                .set("local_withdraw", localSquadWithdraw)
                .set("core_threat_power", survey.coreThreatPower)
                .set("core_holding_power", survey.coreHoldingPower)
                .set("core_seriously_damaged", survey.coreSeriouslyDamaged)
                // Which colony the emergency was actually measured at, so a
                // live log names the place instead of a house-wide total.
                .set("core_x", survey.coreAt.x).set("core_y", survey.coreAt.y)
                .set("wave_members", survey.waveMembers)
                .set("local_wave_power", survey.localWavePower)
                .set("wave_power", survey.squad.offensive())
                .set("rally_x", protectedRally.x).set("rally_y", protectedRally.y)
                .set("staging_x", armyAssemblyAnchor().x)
                .set("staging_y", armyAssemblyAnchor().y));
    }
}

void QuantBot::updateCustomWave() {
    if (!recoveryActive()) { customWave.members.clear(); return; }
    const Uint32 now = getGameCycleCount();
    // A Custom sortie expires like a campaign one, so a wave that has stopped
    // achieving anything releases its members instead of trickling forward for
    // the rest of the match. Provisional: four minutes of game time.
    const Uint32 sortieCycles = static_cast<Uint32>(MILLI2CYCLES(240000));
    const bool hadWave = !customWave.members.empty();
    if (honestEnemyKnowledgeActive()) {
        const auto* front = defenceContact(customWave.front);
        const bool lostFront=!front && customWave.front!=NONE_ID;
        if (!front) customWave.front = NONE_ID;
        const bool home = ArmyPosturePolicy::holdsReinforcementsAtHome(armyPosture) || localSquadWithdraw;
        for (auto it = customWave.members.begin(); it != customWave.members.end();) {
            const auto* unit = dynamic_cast<const UnitBase*>(getObject(*it));
            if (!unit || !defenceOrdersAllowed(unit) || unit->getHealth() <= 0
                || !mobileCombatItem(unit->getItemID())
                || unitRole(unit,{UnitRole::Human,UnitRole::Repair}) != UnitRole::Free) {
                it = customWave.members.erase(it); continue;
            }
            const bool party = huntPartyOf(*it) || (!splits.empty() && splitOf(*it));
            if (lostFront && !party && !home && unit->isActive() && unit->isRespondable()
                && unit->isHuntingToward() && !unit->hasATarget()
                && unitRole(unit,{UnitRole::Defence})==UnitRole::Free) advanceKnownObjective(unit,nullptr);
            const bool expired = customWave.launched != 0 && now - customWave.launched >= sortieCycles;
            if (!party && !home && !expired && unit->isActive() && unit->isRespondable()
                && !unit->hasATarget() && !unit->isMoving() && !unit->hasPendingPathRequest()
                && unitRole(unit,{UnitRole::Defence}) == UnitRole::Free) {
                const auto* objective = front;
                if (!objective && forceVariant(kForcePressOn)) objective = knownOffensiveObjective(unit,
                    forceVariant(kForceFinishWeakest) ? finishTargetTeam(unit) : -1);
                if (advanceKnownObjective(unit,objective)) {
                    if (forceVariant(kForcePressOn)) ++forceStats.pressOnOrders;
                    ++it; continue;
                }
            }
            if (!party && !home && (expired || (unit->isActive() && unit->getAttackMode() != HUNT
                && !unit->hasATarget() && !unit->isMoving() && !unit->wasForced()
                && unitRole(unit,{UnitRole::Defence}) == UnitRole::Free))) {
                it = customWave.members.erase(it); continue;
            }
            ++it;
        }
        if (hadWave || !customWave.members.empty()) customWave.lastActive = now;
        updateStrike();
        return;
    }
    const auto* front=getObject(customWave.front);
    const bool usableGroundFront=front && front->getHealth()>0 && front->isActive()
        && !front->isAFlyingUnit() && front->getOwner()
        && front->getOwner()->getTeamID()!=getHouse()->getTeamID()
        && front->isVisible(getHouse()->getTeamID());
    const bool pressOn = forceVariant(kForcePressOn);
    std::vector<const StructureBase*> known;     // P: the known enemy structures, built on first need
    bool knownReady = false;
    int pressTeam = -1;
    for (auto it = customWave.members.begin(); it != customWave.members.end();) {
        const auto* unit = dynamic_cast<const UnitBase*>(getObject(*it));
        if (!unit || unit->getOwner() != getHouse() || unit->getHealth() <= 0
            || !mobileCombatItem(unit->getItemID())) { it = customWave.members.erase(it); continue; }
        if (unitRole(unit, {UnitRole::Human, UnitRole::Repair}) != UnitRole::Free) {
            it = customWave.members.erase(it); continue;
        }
        // Engine Hunt can end without a candidate. An idle committed launcher
        // still belongs with this active army when its observed ground front is
        // reachable. This fallback never recruits a new home reserve or replaces
        // combat, a manual order, repair, a retreat or a live defense assignment.
        if (usableGroundFront && wholeArmyBaseDefence() && !huntPartyOf(unit->getObjectID())
            && !ArmyPosturePolicy::holdsReinforcementsAtHome(armyPosture)
            && !localSquadWithdraw && unit->isActive() && unit->isRespondable()
            && (unit->getItemID()==Unit_Launcher || unit->getItemID()==Unit_EliteLauncher)
            && unit->getAttackMode()==GUARD && !unit->hasATarget()
            && !unit->isMoving() && !unit->wasForced()
            && unitRole(unit, {UnitRole::Defence}) == UnitRole::Free
            && (customWave.launched==0 || now-customWave.launched<sortieCycles)
            && unit->canAttack(front)
            && getMap().tileExists(front->getClosestPoint(unit->getLocation()))
            && getMap().getTile(front->getClosestPoint(unit->getLocation()))->isExploredByTeam(getHouse()->getTeamID())
            && !getMap().getTile(front->getClosestPoint(unit->getLocation()))->isFoggedByTeam(getHouse()->getTeamID())
            && groundAttackReachable(unit,front)) {
            doSetAttackMode(unit,HUNT);
            doAttackObject(unit,front,false);
            traceDecision("launcher_wave_rejoined",AITelemetry::Record()
                .set("unit",unit->getObjectID()).set("front",front->getObjectID()));
        }
        // Press on (P, docs/formations.md "Free-for-all: finishing the game"): a member whose
        // engine Hunt ran out of visible targets hunts on to the nearest enemy structure we have
        // seen - of the team H is finishing, else any - instead of standing where it stopped
        // and later walking back to the bundle. Not while the house holds its army at home.
        if (pressOn && !garrisoned() && !ArmyPosturePolicy::holdsReinforcementsAtHome(armyPosture)
            && !localSquadWithdraw && !huntPartyOf(unit->getObjectID())
            && (splits.empty() || !splitOf(unit->getObjectID())) && unit->isAGroundUnit()
            && unit->isActive() && unit->isRespondable() && unit->getAttackMode() != HUNT
            && !unit->hasATarget() && !unit->isMoving() && !unit->wasForced()
            && unitRole(unit, {UnitRole::Defence}) == UnitRole::Free) {
            if (!knownReady) {
                knownReady = true;
                for (const auto* structure : getStructureList())
                    if (knownEnemyStructure(structure)) known.push_back(structure);
                pressTeam = forceVariant(kForceFinishWeakest) ? finishTargetTeam(unit) : -1;
            }
            const StructureBase* target = pressOnTarget(unit, known, pressTeam);
            if (!target && pressTeam >= 0) target = pressOnTarget(unit, known, -1);
            if (target) {
                const Coord goal = target->getClosestPoint(unit->getLocation());
                doHuntToward(unit, goal.x, goal.y);
                ++forceStats.pressOnOrders;
                ++it;
                continue;
            }
        }
        // Membership is commitment accounting, so it has to end when the
        // commitment does. A dispatched attacker hunts; once it is active, no
        // longer hunting, has no target and is not travelling, it has stopped
        // attacking - base defence claimed it, a retreat order was given, or it
        // simply came home - and holding it in the wave would reserve its value
        // against every future dispatch budget for the rest of the match. That
        // phantom commitment is what shrank a 139-unit Brutal army's next wave
        // to 33 units while the rest stood in the base. The house posture, not
        // this bookkeeping, decides whether to send it out again.
        //
        // Withdrawing and recovering keep their members: the recall is driven
        // off exactly this list, and a unit standing at the shelter is still
        // the wave that is being brought home.
        // A hunt party's members gather, wait for the rear and reform standing still on
        // purpose (Blob waves): they stay committed while the party lasts.
        const bool inParty = huntPartyOf(unit->getObjectID()) != nullptr
            || (!splits.empty() && splitOf(unit->getObjectID()));
        if (!ArmyPosturePolicy::holdsReinforcementsAtHome(armyPosture) && !inParty
            && unit->isActive() && unit->getAttackMode() != HUNT
            && !unit->hasATarget() && !unit->isMoving() && !unit->wasForced()
            && unitRole(unit, {UnitRole::Defence}) == UnitRole::Free) {
            it = customWave.members.erase(it); continue;
        }
        if (!inParty && unit->isActive() && !unit->hasATarget() && !unit->isMoving()
            && customWave.launched != 0 && now >= customWave.launched
            && now - customWave.launched >= sortieCycles) {
            it = customWave.members.erase(it); continue;
        }
        ++it;
    }
    if (hadWave || !customWave.members.empty()) customWave.lastActive = now;
    // Native anchors require visibility; full-truth reactive or checkpointed single-front
    // waves may retain a live structure without turning the observer into a controller.
    if (customWave.front != NONE_ID) {
        const auto* objective = getObject(customWave.front);
        const bool remembered = (vanillaReactiveKnowledge()
                || (botConfig().force.vanillaFfaSingleFront && vanillaMultiEnemyGame() && lastCalculatedSpice > 0))
            && !customWave.members.empty() && objective
            && objective->isAStructure() && knownEnemyStructure(static_cast<const StructureBase*>(objective));
        if (!objective || objective->getHealth() <= 0 || !objective->getOwner()
            || objective->getOwner()->getTeamID() == getHouse()->getTeamID()
            || (!remembered && !objective->isVisible(getHouse()->getTeamID()))) customWave.front = NONE_ID;
    }
    // StrikeStaging: the strike that is out is followed and scored from the pruned membership.
    updateStrike();
}

bool QuantBot::groundAttackReachable(const UnitBase* unit, const ObjectBase* target) const {
    // Reuse the engine's own answer. Map::terrainAttackReachable is the test the
    // autonomous Hunt selection already uses to reject terrain-disconnected
    // targets, so the wave objective and the individual hunt agree about what is
    // reachable instead of each having its own idea.
    if (!unit || !target) return false;
    if (!unit->isAGroundUnit()) return true;      // Aircraft ignore terrain.
    if (honestEnemyKnowledgeActive() && target->getOwner()->getTeamID()!=getHouse()->getTeamID()) {
        const auto* contact=defenceContact(target->getObjectID());
        return contact && knownObjectiveReachable(unit,*contact);
    }
    return getMap().terrainAttackReachable(*unit, *target);
}

const ObjectBase* QuantBot::customWaveObjective(const UnitBase* unit) const {
    if (honestEnemyKnowledgeActive()) {
        const int house = botConfig().force.campaignHelperSingleTarget && campaignEconomySupport()
            ? campaignHelperTargetHouse(unit) : -1;
        const auto* contact = knownOffensiveObjective(unit,-1,house);
        return contact ? observedDefenceTarget(*contact) : nullptr;
    }
    // Observed, ground-reachable enemy structures anchor the strength survey.
    // This intelligence never becomes a unit movement or target order.
    const ObjectBase* chosen = nullptr;
    int best = std::numeric_limits<int>::max();
    // CampaignHelperSingleTarget (default off): a support house's wave finishes one enemy house
    // first; -1 keeps every hostile building in play.
    const int onlyHouse = botConfig().force.campaignHelperSingleTarget && campaignEconomySupport()
        ? campaignHelperTargetHouse(unit) : -1;
    for (const auto* building : getStructureList()) {
        if (mcvRushFirstWaveActive() && !currentlyObserves(building, getHouse()->getTeamID(), true)) continue;
        if (!building->getOwner() || building->getOwner()->getTeamID() == getHouse()->getTeamID()
            || building->getHealth() <= 0 || !building->isVisible(getHouse()->getTeamID())) continue;
        if (onlyHouse >= 0 && building->getOwner()->getHouseID() != onlyHouse) continue;
        int score = unit ? blockDistance(unit->getLocation(), building->getLocation()).lround()
                         : int(building->getObjectID());
        // Prefer the production and economy that rebuilds the army, as the
        // campaign objective chooser already does for Hard and above.
        if (building->getItemID() == Structure_Refinery
            || building->getItemID() == Structure_HeavyFactory
            || building->getItemID() == Structure_ConstructionYard) score -= 20;
        if (score >= best) continue;
        if (unit && !groundAttackReachable(unit, building)) continue;
        best = score; chosen = building;
    }
    return chosen;
}

void QuantBot::adoptLegacyHuntersIntoWave() {
    // A save written before the posture existed carries Hard/Brutal units that
    // are already hunting on their own. The recall only ever orders tracked
    // members, so without adopting them the old attackers would keep trickling
    // forward for the rest of the match while the new reinforcements correctly
    // held at home - the exact split this feature exists to remove.
    //
    // Deterministic: the unit list is walked in its stable order and membership
    // is a sorted set, so every peer adopts the same ids on the same cycle.
    // Runs once, and only for units this controller may actually order.
    if (legacyHuntersAdopted) return;
    legacyHuntersAdopted = true;
    if (!recoveryActive()) return;
    int adopted = 0;
    for (const auto* unit : getUnitList()) {
        if (!orderableCombatUnit(unit) || !unit->isAGroundUnit()) continue;
        if (unit->getAttackMode() != HUNT) continue;
        if (unitRole(unit, {UnitRole::Repair}) != UnitRole::Free) continue;
        if (customWave.members.insert(unit->getObjectID()).second) ++adopted;
    }
    if (adopted) {
        // They were dispatched before this build existed, so the sortie clock
        // starts now rather than pretending the wave launched at cycle zero.
        if (customWave.launched == 0) customWave.launched = getGameCycleCount();
        customWave.lastActive = getGameCycleCount();
        traceDecision("army_legacy_hunters_adopted",
            AITelemetry::Record().set("adopted", adopted)
                .set("members", int(customWave.members.size())));
    }
}

std::vector<QuantBot::ColonyCluster> QuantBot::colonyClusters() const {
    // Each of this house's core buildings, scored by the core buildings and the
    // living emplacements around it. One bounded pass over the structure list.
    //
    // findBaseCentre() averages every structure, which on a two-colony map puts
    // the anchor in the open sand between the colonies: the one place with no
    // cover, no repair and no production. These clusters are what let both the
    // shelter and the staging choice name an actual colony instead.
    std::vector<ColonyCluster> cores;
    std::vector<std::pair<Coord,int>> cover;   // emplacement, its cover radius
    const auto& data = currentGame->objectData.data;
    const int turretRadius = std::max(1,
        data[Structure_RocketTurret][getHouse()->getHouseID()].weaponrange - 1);
    for (const auto* structure : getStructureList()) {
        if (structure->getOwner() != getHouse() || structure->getHealth() <= 0) continue;
        const Uint32 item = structure->getItemID();
        if (item == Structure_RocketTurret || item == Structure_GunTurret) {
            cover.emplace_back(structure->getLocation(), turretRadius);
            continue;
        }
        if (!RocketTurretPolicy::coreAsset(item)) continue;
        cores.push_back({structure->getLocation(), structure->getObjectID(), 0, 0, 0});
    }
    // A cluster is "the core buildings within one emplacement range", which is
    // the same neighbourhood the defence planner already reasons about.
    for (auto& candidate : cores) {
        for (const auto& other : cores)
            if (blockDistance(candidate.at, other.at).lround() <= turretRadius * 2) ++candidate.cores;
        for (const auto& emplacement : cover)
            if (blockDistance(candidate.at, emplacement.first).lround() <= emplacement.second)
                ++candidate.cover;
        // Unchanged weights: the established shelter scoring, now expressed over
        // the counted parts so the staging choice can read them separately.
        candidate.score = int64_t(candidate.cores) * 10 + int64_t(candidate.cover) * 25 + 5;
    }
    return cores;
}

Coord QuantBot::shelterAnchor() {
    const auto clusters = colonyClusters();
    if (clusters.empty()) return findBaseCentre(getHouse()->getHouseID());
    // Deterministic: highest score, then lowest object id.
    const ColonyCluster* best = nullptr;
    for (const auto& candidate : clusters)
        if (!best || candidate.score > best->score
            || (candidate.score == best->score && candidate.id < best->id)) best = &candidate;
    return best ? best->at : findBaseCentre(getHouse()->getHouseID());
}

Coord QuantBot::stagingAnchor() const {
    const auto clusters = colonyClusters();
    if (clusters.empty()) return findBaseCentre(getHouse()->getHouseID());
    const ColonyCluster* strongest = nullptr;
    for (const auto& candidate : clusters)
        if (!strongest || candidate.score > strongest->score
            || (candidate.score == strongest->score && candidate.id < strongest->id))
            strongest = &candidate;
    if (!strongest) return findBaseCentre(getHouse()->getHouseID());
    const auto& data = currentGame->objectData.data;
    const int group = 2 * std::max(1,
        data[Structure_RocketTurret][getHouse()->getHouseID()].weaponrange - 1);
    // How far a forward colony may be from the main cluster and still be "the
    // same base area". Without this bound the strongest-cover colony on a
    // sprawling map can be on the far side of it, and the whole reserve spends
    // the match walking there instead of attacking - which is exactly what the
    // observed 1.0.803 house did when its shelter jumped to a corner outpost.
    const int reachBound = std::max(16, 2 * group);
    // Observed enemy positions only - visible bases, then the places our own
    // buildings have actually been lost. No omniscient enemy lookup.
    const Coord ownTowards = observedFrontDirection(strongest->at);
    if (ownTowards.x == 0 && ownTowards.y == 0) return strongest->at;
    const int ownReach = std::max(std::abs(ownTowards.x), std::abs(ownTowards.y));
    const ColonyCluster* best = nullptr;
    int bestReach = ownReach;
    for (const auto& candidate : clusters) {
        // A forward colony is only a staging choice if it is a real colony that
        // can actually hold ground. Massing the army at an uncovered outpost is
        // how an army gets caught in the open, which this must not do.
        if (candidate.cover <= 0 || candidate.cores < 2) continue;
        const int fromMain = blockDistance(strongest->at, candidate.at).lround();
        if (fromMain > reachBound) continue;
        const Coord towards = observedFrontDirection(candidate.at);
        if (towards.x == 0 && towards.y == 0) continue;
        const int reach = std::max(std::abs(towards.x), std::abs(towards.y));
        // Genuinely forward, and still ours rather than the enemy's doorstep.
        if (reach >= bestReach || fromMain >= reach) continue;
        bestReach = reach; best = &candidate;
    }
    return best ? best->at : strongest->at;
}

int QuantBot::colonyFootprintRadius(Coord anchor) const {
    if (anchor.isInvalid()) return 0;
    const auto& data = currentGame->objectData.data;
    // The colony is the buildings grouped with the anchor, on the same
    // neighbourhood the cluster scoring uses. A building belonging to another
    // colony must not inflate this radius and push staging into empty sand.
    const int group = 2 * std::max(1,
        data[Structure_RocketTurret][getHouse()->getHouseID()].weaponrange - 1);
    int reach = 2;
    for (const auto* structure : getStructureList()) {
        if (structure->getOwner() != getHouse() || structure->getHealth() <= 0) continue;
        const Coord at = structure->getLocation();
        const int distance = blockDistance(anchor, at).lround();
        if (distance > group) continue;
        const Coord size = structure->getStructureSize();
        reach = std::max(reach, distance + std::max(size.x, size.y) - 1);
    }
    // The neighbourhood above bounds the scan. Clipping the actual footprint
    // would classify the outer streets of a large colony as exterior ground.
    return reach;
}

Coord QuantBot::offensiveStagingLocation() const {
    const Uint32 now = getGameCycleCount();
    if (offensiveStagingCycle == now) return offensiveStaging;
    offensiveStagingCycle = now;
    offensiveStaging = Coord::Invalid();
    exteriorStagingAvailable = false;
    const Coord anchor = stagingAnchor();
    offensiveColonyAnchor = anchor;
    if (anchor.isInvalid()) return offensiveStaging;
    const auto& data = currentGame->objectData.data;
    const int turretRadius = std::max(1,
        data[Structure_RocketTurret][getHouse()->getHouseID()].weaponrange - 1);
    std::vector<Coord> turrets;
    for (const auto* structure : getStructureList())
        if (structure->getOwner() == getHouse() && structure->getHealth() > 0
            && (structure->getItemID() == Structure_RocketTurret
                || structure->getItemID() == Structure_GunTurret))
            turrets.push_back(structure->getLocation());

    auto usable = [&](Coord p) {
        if (!getMap().tileExists(p)) return false;
        const auto* tile = getMap().getTile(p);
        // Roads are the colony's exits. Standing on one blocks the traffic the
        // city simulation and the army both need, so staging never claims them.
        return !tile->isMountain() && !(honestEnemyKnowledgeActive() ? planningHasStructure(tile) : tile->hasAStructure()) && !planningSpiceBloom(p)
            && !armyPlanningRoad(p) && dangerAt(p) == 0;
    };
    const int footprint = colonyFootprintRadius(anchor);
    offensiveColonyFootprint = footprint;
    // Outside the buildings, and only just outside: a fixed narrow band, so the
    // search stays small on a 900-unit match and the result is "a little
    // outside the base" rather than a march. How much ground the gathering
    // force then needs is a separate question, answered by the arrival radius
    // in armyAssemblyRadius() around this point.
    const int inner = footprint + 1;
    const int outer = inner + kStagingBand;
    const Coord forward = observedFrontDirection(anchor);
    const int forwardLen = std::max(1, std::max(std::abs(forward.x), std::abs(forward.y)));
    Coord best = Coord::Invalid();
    int bestScore = std::numeric_limits<int>::min();
    for (int y = std::max(0, anchor.y - outer); y <= std::min(getMap().getSizeY() - 1, anchor.y + outer); ++y)
      for (int x = std::max(0, anchor.x - outer); x <= std::min(getMap().getSizeX() - 1, anchor.x + outer); ++x) {
        const Coord p(x, y);
        const int distance = blockDistance(anchor, p).lround();
        if (distance < inner || distance > outer) continue;
        if (!usable(p)) continue;
        int open = 0;
        for (const Coord d : {Coord(0,-1),Coord(1,0),Coord(0,1),Coord(-1,0)}) open += usable(p + d);
        // Room to stand and to leave. A single pocket between two buildings is
        // not a form-up point; it is the congestion being replaced.
        if (open < 2) continue;
        // Cover is a tiebreaker here, not a magnet: capped, so it can never
        // outweigh being outside the footprint the way an uncapped turret bonus
        // pulled the old shelter scoring into the middle of the base.
        int cover = 0;
        for (const Coord turret : turrets)
            if (blockDistance(turret, p).lround() <= turretRadius) ++cover;
        const int coverScore = std::min(cover, 3) * 20;
        // Facing the observed enemy, measured as the projection of the offset
        // onto the observed direction. Unknown enemy means no preference at all.
        const int projection = (forward.x == 0 && forward.y == 0) ? 0
            : ((p.x - anchor.x) * forward.x + (p.y - anchor.y) * forward.y) / forwardLen;
        // Prefer the near edge of the exterior band on the enemy-facing side;
        // distance must outweigh the reward for walking further forward.
        const int facing = 20 * projection / std::max(1,distance);
        const int value = coverScore + facing + open * 4 - (distance-inner) * 12;
        // Deterministic: best score, then the y-then-x scan order already fixes
        // the winner, so no identifier tiebreak is needed or used.
        if (value > bestScore) { bestScore = value; best = p; }
      }
    // No usable exterior ground: keep the established shelter rather than
    // inventing a point, so this is never worse than the previous behaviour.
    offensiveStaging = best.isValid() ? best : protectedRally;
    exteriorStagingAvailable = best.isValid();
    return offensiveStaging;
}

bool QuantBot::offensiveAssemblySlot(Coord at) const {
    if (!recoveryActive() || ArmyPosturePolicy::holdsReinforcementsAtHome(armyPosture)
        || localSquadWithdraw || garrisoned()) return true;
    offensiveStagingLocation();
    if (!exteriorStagingAvailable) return true; // No exterior: sheltered fallback.
    return getMap().tileExists(at) && !armyPlanningRoad(at)
        && blockDistance(offensiveColonyAnchor,at).lround()>offensiveColonyFootprint;
}

Coord QuantBot::findProtectedRallyLocation() {
    const Uint32 now = getGameCycleCount();
    const bool preserve = retreatPreserveActive();
    const int w = getMap().getSizeX(), h = getMap().getSizeY();
    const auto safe = [&](Coord p) {
        return dangerAt(p) == 0 && (!preserve || harvesterDanger.size() != static_cast<size_t>(w*h)
            || harvesterDanger[p.y*w+p.x] == 0);
    };
    // One bounded search per thirty simulation seconds, failures included, the
    // same cadence the established harvest rally uses - except that an anchor
    // which has become unsafe is re-chosen at once. Holding an army on a tile
    // that is now inside observed enemy fire for up to thirty seconds is the one
    // case where the throttle would do real harm.
    const bool currentUnsafe = protectedRally.isValid()
        && (!getMap().tileExists(protectedRally) || !safe(protectedRally)
            || getMap().getTile(protectedRally)->isMountain()
            || (honestEnemyKnowledgeActive() ? planningHasStructure(getMap().getTile(protectedRally))
                                            : getMap().getTile(protectedRally)->hasAStructure())
            || planningSpiceBloom(protectedRally));
    if (!currentUnsafe && protectedRallyCycle != std::numeric_limits<Uint32>::max()
        && now >= protectedRallyCycle && now - protectedRallyCycle < static_cast<Uint32>(MILLI2CYCLES(30000)))
        return protectedRally;
    protectedRallyCycle = now;
    const Coord base = shelterAnchor();
    if (base.isInvalid()) {
        // No base: fall back to the established rally rather than inventing one.
        return squadRallyLocation;
    }
    const auto& data = currentGame->objectData.data;
    const int turretRadius = std::max(1,
        data[Structure_RocketTurret][getHouse()->getHouseID()].weaponrange - 1);
    std::vector<Coord> turrets;
    for (const auto* structure : getStructureList())
        if (structure->getOwner() == getHouse() && structure->getHealth() > 0
            && (structure->getItemID() == Structure_RocketTurret
                || structure->getItemID() == Structure_GunTurret))
            turrets.push_back(structure->getLocation());

    auto usable = [&](Coord p) {
        if (!getMap().tileExists(p)) return false;
        const auto* tile = getMap().getTile(p);
        return !tile->isMountain() && !(honestEnemyKnowledgeActive() ? planningHasStructure(tile) : tile->hasAStructure()) && !planningSpiceBloom(p) && safe(p);
    };
    // The search window has to be able to hold the force that will gather in it.
    const int window = std::max(8, assemblyRadius(assemblyForceSize()));
    auto score = [&](Coord p) {
        int cover = 0;
        for (const Coord turret : turrets)
            if (blockDistance(turret, p).lround() <= turretRadius) ++cover;
        int open = 0;
        for (const Coord d : {Coord(0,-1),Coord(1,0),Coord(0,1),Coord(-1,0)}) open += usable(p + d);
        // Turret cover first, then distance from the observed enemy relative to
        // the base itself (rearScore), then compactness.
        return cover * 100 + rearScore(p, base) + open * 4
            - blockDistance(p, base).lround() * 2;
    };
    // Hysteresis: keep the established anchor while it is still safe and still
    // within a tenth of the best score, so the army is not marched around.
    const bool keepCurrent = protectedRally.isValid() && usable(protectedRally);
    Coord best = Coord::Invalid();
    int bestScore = std::numeric_limits<int>::min();
    for (int dy = -window; dy <= window; ++dy) for (int dx = -window; dx <= window; ++dx) {
        const Coord p = base + Coord(dx, dy);
        if (!usable(p)) continue;
        const int value = score(p);
        if (value > bestScore) { bestScore = value; best = p; }
    }
    if (keepCurrent && (best.isInvalid() || score(protectedRally) * 10 >= bestScore * 9))
        return protectedRally;
    if (best.isValid()) {
        traceDecision("protected_rally", AITelemetry::Record().set("x", best.x).set("y", best.y)
            .set("score", bestScore).set("turrets", int(turrets.size()))
            .set("anchor_x", base.x).set("anchor_y", base.y).set("window", window));
        return best;
    }
    // Every candidate in the window is blocked or dangerous. Look for a tile
    // beside a real owned building instead - findSquadRetreatLocation() returns
    // the closest point OF the structure, which is the structure's own occupied
    // footprint and is not somewhere a unit can stand, so the neighbourhood of
    // that point is searched for an actually usable tile. If there is none, this
    // house has no safe shelter and reports that: callers then issue no
    // withdrawal order rather than marching units onto a building.
    const Coord shelter = findSquadRetreatLocation();
    if (shelter.isValid()) {
        for (int ring = 1; ring <= 4; ++ring)
            for (int dy = -ring; dy <= ring; ++dy) for (int dx = -ring; dx <= ring; ++dx) {
                if (std::max(std::abs(dx), std::abs(dy)) != ring) continue;
                const Coord p = shelter + Coord(dx, dy);
                if (!usable(p)) continue;
                traceDecision("protected_rally", AITelemetry::Record().set("x", p.x).set("y", p.y)
                    .set("fallback", "structure_shelter").set("ring", ring));
                return p;
            }
    }
    // Last resort: the established harvest rally, but only if it is actually
    // standable. Otherwise there is no shelter at all and that is the answer.
    if (squadRallyLocation.isValid() && usable(squadRallyLocation)) {
        traceDecision("protected_rally", AITelemetry::Record()
            .set("x", squadRallyLocation.x).set("y", squadRallyLocation.y)
            .set("fallback", "harvest_rally"));
        return squadRallyLocation;
    }
    traceDecision("protected_rally", AITelemetry::Record().set("fallback", "no_safe_shelter")
        .set("anchor_x", base.x).set("anchor_y", base.y));
    return Coord::Invalid();
}

Coord QuantBot::armyAssemblyAnchor() const {
    // Two different jobs, two different places.
    //
    // While the house is offensive, troops that are not committed form up just
    // outside the staging colony. That is where an army can actually deploy
    // from; gathering them in the middle of their own base produced the
    // observed congestion, with a dense block of idle troops standing between
    // the buildings they were meant to leave.
    //
    // While it is withdrawing or recovering, they come to the protected shelter
    // inside the base, under turret cover and beside the repair yard. A retreat
    // is the one time being deep inside the colony is correct.
    //
    // Easy, Medium, campaign roles and helpers keep the established squad rally.
    if (!recoveryActive()) return squadRallyLocation;
    if (!ArmyPosturePolicy::holdsReinforcementsAtHome(armyPosture) && !localSquadWithdraw && !garrisoned()) {
        const Coord staging = offensiveStagingLocation();
        if (staging.isValid()) return staging;
    }
    if (protectedRally.isValid()) return protectedRally;
    return squadRallyLocation;
}

Coord QuantBot::assemblyPoint() { return armyAssemblyAnchor(); }

int QuantBot::assemblyRadius(int members) {
    // The established derivation - two units per squared radius, as
    // checkAllUnits() uses for its rally radius - but with no fixed ceiling.
    //
    // A ceiling is actively harmful here: the resume test asks whether eighty
    // percent of the force is inside this radius, so a radius that cannot
    // physically hold eighty percent of a nine-hundred unit army would make
    // "assembled" unreachable and the house would never leave recovery. The
    // bound is the map instead: a radius wider than the map is meaningless.
    const int wanted = std::max(1, members);
    int radius = 3;
    const int limit = currentGameMap != nullptr
        ? std::max(8, std::max(currentGameMap->getSizeX(), currentGameMap->getSizeY()))
        : 64;
    while (radius * radius * 2 < wanted && radius < limit) ++radius;
    return radius;
}

int QuantBot::assemblyForceSize() const {
    int count=0;
    for (const auto* unit : getUnitList())
        if (orderableCombatUnit(unit) && unit->isAGroundUnit()
            && unitRole(unit, {UnitRole::Repair}) == UnitRole::Free) ++count;
    return count;
}

int QuantBot::armyAssemblyRadius() const {
    const int count=assemblyForceSize();
    int radius=assemblyRadius(count);
    const Coord anchor=armyAssemblyAnchor();
    if (anchor.isInvalid()) return radius;
    const int needed=(int64_t(count)*postureThresholds().resumeAssembledBps+9999)/10000;
    const int limit=2*std::max(getMap().getSizeX(), getMap().getSizeY());
    // Count terrain capacity, including occupied but standable land. A clipped
    // circle at a map edge or a built-up colony may not fit the required share.
    // Each growth step tests only the ring the previous radius left out, so a
    // tile is examined at most once however far the radius has to grow.
    const int w=getMap().getSizeX(), h=getMap().getSizeY();
    int farthest=0;
    for (const Coord corner : {Coord(0,0), Coord(w-1,0), Coord(0,h-1), Coord(w-1,h-1)})
        farthest=std::max(farthest, int(blockDistance(anchor,corner).lround()));
    int capacity=0, counted=-1;
    while (radius < limit) {
        for (int y=std::max(0,anchor.y-radius); y<=std::min(h-1,anchor.y+radius); ++y)
          for (int x=std::max(0,anchor.x-radius); x<=std::min(w-1,anchor.x+radius); ++x) {
            const Coord p(x,y);
            const int distance=blockDistance(anchor,p).lround();
            if (distance > counted && distance <= radius && assemblySlotOpen(p)) ++capacity;
        }
        counted=radius;
        if (capacity >= needed) break;
        // The whole map is counted and still too small: no larger radius helps.
        if (counted >= farthest) return limit;
        radius=std::min(limit,radius+std::max(1,radius/4));
    }
    return radius;
}

bool QuantBot::assemblySlotOpen(Coord p) const {
    if (!getMap().tileExists(p)) return false;
    const auto* tile = getMap().getTile(p);
    if (tile->isMountain() || (honestEnemyKnowledgeActive() ? planningHasStructure(tile) : tile->hasAStructure())
        || planningSpiceBloom(p) || onPlannedSite(p)) return false;
    return offensiveAssemblySlot(p) && dangerAt(p) == 0;
}

std::vector<Coord> QuantBot::assemblySlots(Coord anchor, int radius) const {
    std::vector<Coord> slots;
    if (anchor.isInvalid()) return slots;
    const int r = std::max(1, radius);
    slots.reserve(size_t(2 * r + 1) * size_t(2 * r + 1));
    // Deterministic y-then-x order, so every peer builds the identical list.
    for (int y=std::max(0,anchor.y-r); y<=std::min(getMap().getSizeY()-1,anchor.y+r); ++y)
      for (int x=std::max(0,anchor.x-r); x<=std::min(getMap().getSizeX()-1,anchor.x+r); ++x) {
        const Coord p(x,y);
        // The same combat distance metric the arrival and "already walking
        // home" tests use. A box corner is further away than the radius under
        // that metric, so a unit sent there would never count as home and would
        // be reordered on every pass.
        if (blockDistance(anchor, p).lround() > r) continue;
        if (assemblySlotOpen(p)) slots.push_back(p);
    }
    return slots;
}

bool QuantBot::withdrawUnit(const UnitBase* unit, Coord anchor, int radius,
                            const std::vector<Coord>* slots, std::set<int64_t>* reserved) {
    if (!unit || anchor.isInvalid()) return false;
    if (honestEnemyKnowledgeActive() && !defenceOrdersAllowed(unit)) return false;
    // On a Carryall order already: a second order would cancel the pickup.
    if (!airliftJobs.empty() && airliftJobs.count(unit->getObjectID())) return false;
    const int arrival = std::max(1, radius);
    // Already home, or already walking to somewhere inside the assembly area.
    if (blockDistance(unit->getLocation(), anchor).lround() <= arrival) {
        if (unit->getAttackMode() != AREAGUARD) doSetAttackMode(unit, AREAGUARD);
        return false;
    }
    if (unit->wasForced() && unit->getDestination().isValid()
        && blockDistance(unit->getDestination(), anchor).lround() <= arrival) return false;
    // Spread deterministically around the anchor rather than marching a whole
    // army onto one tile: first the cheap hashed scatter the established regroup
    // uses, then a bounded walk of the slot list this pass already scanned. A
    // unit with nowhere safe to stand receives no order at all.
    Coord destination = Coord::Invalid();
    const auto key=[&](Coord p) { return int64_t(p.y)*getMap().getSizeX()+p.x; };
    const bool preserve = retreatPreserveActive();
    const int mapArea = getMap().getSizeX() * getMap().getSizeY();
    const auto usable = [&](int dx, int dy) {
        const Coord p = anchor + Coord(dx, dy);
        return getMap().tileExists(p) && blockDistance(anchor, p).lround() <= arrival
            && (!reserved || !reserved->count(key(p)))
            && !planningSpiceBloom(p) && !onPlannedSite(p)
            && armyPlanningPassable(unit,p) && dangerAt(p) == 0
            && (!preserve || harvesterDanger.size() != static_cast<size_t>(mapArea)
                || harvesterDanger[static_cast<size_t>(key(p))] == 0);
    };
    // The hashed scatter comes FIRST, and the bare anchor is only a last
    // resort. Taking the anchor whenever it happened to be standable sent every
    // recalled unit to the identical tile, which is not an assembly, it is a
    // queue: the engine then shuffles them around one square at a time and the
    // arrival test never settles.
    if (const auto offset = SimpleArmyPolicy::rallyOffset(unit->getObjectID(), radius, usable))
        destination = anchor + Coord(offset->first, offset->second);
    if (destination.isInvalid() && slots != nullptr && !slots->empty()) {
        // Walk the shared list from this unit's own offset, so a large army
        // distributes over the available ground instead of competing for the
        // same eight hashed tiles. Bounded by the list itself - at most
        // (2*radius+1)^2 tiles, already scanned this pass - and only reached by
        // a unit the cheap scatter could not place. Infantry and vehicles have
        // different terrain rules, so passability is per unit even though the
        // candidate list is shared.
        const size_t count = slots->size();
        const size_t start = size_t(unit->getObjectID() % count);
        for (size_t probe = 0; probe < count; ++probe) {
            const Coord p = (*slots)[(start + probe) % count];
            if (usable(p.x-anchor.x,p.y-anchor.y)) { destination = p; break; }
        }
    }
    // A lone unit with no scattered slot available still goes home.
    if (destination.isInvalid() && usable(0, 0)) destination = anchor;
    if (destination.isInvalid()) return false;
    // AREAGUARD first: doSetAttackMode(GUARD) would cancel the movement
    // (UnitBase.cpp:1364), and AREAGUARD does not. The forced move then clears
    // the current target (UnitBase.cpp:1251) and suppresses target acquisition
    // while travelling (UnitBase.cpp:1756), and the engine clears forced on
    // arrival (UnitBase.cpp:903,962), which is what re-enables area defence at
    // the rally. RETREAT is never used: it returns false from
    // isInGuardRange/isInAttackRange (UnitBase.cpp:1446,1492), so a retreating
    // army cannot shoot back at all.
    // SquadRetreatAirlift (default off): far from the rally, a free Carryall takes it there.
    if (airliftRetreatByAir(unit, destination)) {
        if (reserved) reserved->insert(key(destination));
        return true;
    }
    doSetAttackMode(unit, AREAGUARD);
    doMove2Pos(unit, destination.x, destination.y, true);
    if (reserved) reserved->insert(key(destination));
    return true;
}

void QuantBot::applyArmyPosture(int& orderBudget) {
    if (!recoveryActive()) return;
    // The house posture recalls everything; a locally outmatched squad pulls
    // itself back even while the house is still offensive.
    // With the tactical retreat a local disadvantage is a hunt party's short fall-back
    // (updateHuntParties), not a recall home; the house posture still recalls everything.
    if (!ArmyPosturePolicy::holdsReinforcementsAtHome(armyPosture) && (!localSquadWithdraw || tacticalRetreat())) return;
    const Coord rally = protectedRally;
    if (rally.isInvalid()) return;
    if (orderBudget <= 0) return;
    // Replacing an existing request adds no queue entry. During congestion,
    // allow those replacements plus two new requests: stopping every recall
    // behind a busy global queue leaves the losing units chasing indefinitely.
    const bool congested=currentGame->getPathRequestQueueSize()>150;
    int freshRemaining=congested ? std::min(2,orderBudget) : orderBudget;
    // Candidates are the tracked wave members only, so this is one pass over a
    // subset of our own units - never a global scan per unit. std::set iteration
    // is sorted by id, so the order is identical on every peer.
    const int radius = armyAssemblyRadius();
    struct Recall { Uint32 id; int danger; };
    std::vector<Recall> pending;
    pending.reserve(customWave.members.size());
    for (const auto id : customWave.members) {
        const auto* unit = dynamic_cast<const UnitBase*>(getObject(id));
        if (!orderableCombatUnit(unit)) continue;
        // Already home.
        if (blockDistance(unit->getLocation(), rally).lround() <= radius) continue;
        // Already walking home: leave the order alone rather than resubmitting a
        // different slot on every pass. This covers both a forced withdrawal
        // order and a unit that is simply already moving into the assembly area,
        // so a queued or in-flight path request is never duplicated.
        const Coord destination = unit->getDestination();
        const bool headingHome = destination.isValid()
            && blockDistance(destination, rally).lround() <= radius
            && (unit->wasForced() || unit->isMoving());
        if (headingHome) continue;
        // Emergency base defence outranks the withdrawal and keeps its unit.
        if (unitRole(unit, {UnitRole::Defence}) == UnitRole::Defence) continue;
        if (retreatPreserveActive() && unitRole(unit, {UnitRole::Repair}) != UnitRole::Free) continue;
        pending.push_back({id, dangerAt(unit->getLocation())});
    }
    if (pending.empty()) return;
    // One bounded scan of the assembly area per pass, shared by every unit this
    // pass orders home.
    const std::vector<Coord> slots = assemblySlots(rally, radius);
    std::set<int64_t> reserved;
    for (const auto* unit : getUnitList()) {
        if (unit->getOwner()!=getHouse() || !unit->isActive()) continue;
        const Coord target=unit->getDestination();
        if ((unit->isMoving() || unit->wasForced()) && target.isValid()
            && blockDistance(target,rally).lround()<=radius)
            reserved.insert(int64_t(target.y)*getMap().getSizeX()+target.x);
    }
    int issued = 0;
    std::vector<const UnitBase*> recalled;
    // Half the budget goes to the most endangered members first; the rest is a
    // round-robin from the saved cursor, which is what guarantees that every
    // member eventually gets its order even in a nine-hundred unit match.
    const int dangerBudget = std::max(1, orderBudget / 2);
    std::vector<Recall> byDanger = pending;
    std::stable_sort(byDanger.begin(), byDanger.end(), [](const Recall& a, const Recall& b) {
        return a.danger != b.danger ? a.danger > b.danger : a.id < b.id;
    });
    std::set<Uint32> done;
    for (const auto& candidate : byDanger) {
        if (issued >= dangerBudget || orderBudget <= 0) break;
        if (candidate.danger <= 0) break;
        const auto* unit = dynamic_cast<const UnitBase*>(getObject(candidate.id));
        const bool fresh=!unit->hasPendingPathRequest();
        if (fresh && freshRemaining<=0) continue;
        if (withdrawUnit(unit, rally, radius, &slots, &reserved)) {
            ++issued; --orderBudget; done.insert(candidate.id);
            recalled.push_back(unit);
            if (fresh) --freshRemaining;
        }
    }
    const size_t count = pending.size();
    size_t start = count ? size_t(recallCursor % count) : 0;
    for (size_t step = 0; step < count && orderBudget > 0; ++step) {
        const auto& candidate = pending[(start + step) % count];
        recallCursor = Uint32((start + step + 1) % count);
        if (done.count(candidate.id)) continue;
        const auto* unit = dynamic_cast<const UnitBase*>(getObject(candidate.id));
        const bool fresh=!unit->hasPendingPathRequest();
        if (fresh && freshRemaining<=0) continue;
        if (withdrawUnit(unit, rally, radius, &slots, &reserved)) {
            ++issued; --orderBudget;
            recalled.push_back(unit);
            if (fresh) --freshRemaining;
        }
    }
    // Gathering the army in the configured wave shape (docs/formations.md; WaveFormation=None,
    // the default, keeps withdrawUnit()'s plain moves and no pace): the troops recalled together
    // this pass take the planner's slots around the rally, facing the way they march home,
    // nothing in a sonic lane, wherever that slot is safe assembly ground by withdrawUnit()'s
    // rules and no other unit's destination; anyone else keeps the slot withdrawUnit() chose.
    // Ids in order, so every peer agrees. They come home together at the slowest one's pace.
    // Who is recalled is unchanged.
    const int recallShape = QuantBotConfig::formationShapeOf(waveFormationShape());
    const bool recallInFormation = recallShape != QuantBotConfig::kWaveFormationNone;
    if (recallInFormation && static_cast<int>(recalled.size()) >= FormationOrders::kMinAIGroup) {
        const auto plan = FormationOrders::planGroup(recalled, rally, FormationPlanner::shapeFromId(recallShape));
        const auto tileKey = [&](Coord p) { return int64_t(p.y)*getMap().getSizeX()+p.x; };
        std::map<int64_t, int> taken;    // the recalled units' destinations, as they stand
        for (const auto* unit : recalled) ++taken[tileKey(unit->getDestination())];
        for (const auto& slot : plan.slots) {
            const auto* unit = dynamic_cast<const UnitBase*>(getObject(slot.objectID));
            const Coord current = unit ? unit->getDestination() : Coord::Invalid();
            const Coord p = slot.tile;
            if (!unit || current.isInvalid() || p == current || !getMap().tileExists(p)) continue;
            const int64_t k = tileKey(p);
            if (taken.count(k) || reserved.count(k)
                || blockDistance(rally, p).lround() > std::max(1, radius)
                || planningSpiceBloom(p) || onPlannedSite(p) || !armyPlanningPassable(unit,p) || dangerAt(p) != 0) continue;
            doMove2Pos(unit, p.x, p.y, true);
            if (--taken[tileKey(current)] == 0) taken.erase(tileKey(current));
            ++taken[k];
        }
    }
    if (recallInFormation) doFormUp(recalled);
    if (issued) traceDecision("army_recall", AITelemetry::Record()
        .set("posture", ArmyPosturePolicy::postureName(armyPosture))
        .set("issued", issued).set("pending", int(count))
        .set("cursor", int(recallCursor)).set("radius", radius)
        .set("local_withdraw", localSquadWithdraw)
        .set("x", rally.x).set("y", rally.y));
}

const std::map<Uint32,Coord>& QuantBot::colonyGuardPosts() const {
    const Uint32 now = getGameCycleCount();
    if (colonyGuardCycle == now) return colonyGuardSet;
    colonyGuardCycle = now;
    colonyGuardSet.clear();
    if (!recoveryActive() || currentGame == nullptr) return colonyGuardSet;
    const auto& data = currentGame->objectData.data;
    const int turretRadius = std::max(1,
        data[Structure_RocketTurret][getHouse()->getHouseID()].weaponrange - 1);
    const int group = 2 * turretRadius;

    // One representative per colony: the strongest core building that is not
    // already inside an accepted colony. Deterministic - the candidates are
    // sorted by score then object id, and the structure list order never
    // reaches the result.
    auto clusters = colonyClusters();
    if (clusters.size() < 2) return colonyGuardSet;   // Single colony: the ordinary assembly covers it.
    std::stable_sort(clusters.begin(), clusters.end(),
        [](const ColonyCluster& a, const ColonyCluster& b) {
            return a.score != b.score ? a.score > b.score : a.id < b.id;
        });
    std::vector<ColonyCluster> colonies;
    for (const auto& candidate : clusters) {
        bool merged = false;
        for (const auto& accepted : colonies)
            if (blockDistance(accepted.at, candidate.at).lround() <= group) { merged = true; break; }
        if (!merged) colonies.push_back(candidate);
    }
    if (colonies.size() < 2) return colonyGuardSet;

    // The colony the army is already forming up at needs no separate garrison;
    // it has the whole reserve standing beside it.
    const Coord assembly = armyAssemblyAnchor();
    // One pass over the units: observed hostile combat power near each colony,
    // and our own mobile power already holding it.
    const int myTeam = getHouse()->getTeamID();
    const int watch = group + 4;
    std::vector<int64_t> hostile(colonies.size(), 0), holding(colonies.size(), 0);
    int orderableGround = 0;
    for (const auto* unit : getUnitList()) {
        if (honestEnemyKnowledgeActive() && unit->getOwner()->getTeamID() != myTeam
            && !currentlyObserves(unit,myTeam)) continue;
        if (!unit || !unit->getOwner() || unit->getHealth() <= 0 || !unit->isActive()) continue;
        const Uint32 item = unit->getItemID();
        if (!mobileCombatItem(item) || !unit->canAttack()) continue;
        const int price = data[item][unit->getProductionHouseID()].price;
        const int64_t power = CombatPowerPolicy::unitPower(price,
            unit->getHealth().lround(), unit->getMaxHealth());
        const bool enemy = unit->getOwner()->getTeamID() != myTeam;
        if (enemy && !unit->isVisible(myTeam)) continue;       // Observed enemies only.
        const bool mine = orderableCombatUnit(unit) && unitRole(unit, {UnitRole::Repair}) == UnitRole::Free;
        if (mine && unit->isAGroundUnit()) ++orderableGround;
        if (!enemy && !mine) continue;
        for (size_t i = 0; i < colonies.size(); ++i) {
            if (blockDistance(colonies[i].at, unit->getLocation()).lround() > watch) continue;
            if (enemy) hostile[i] += power; else holding[i] += power;
        }
    }
    // Offence is never starved for a garrison: the reserve is a fixed handful,
    // and only a house that can spare several times that commits one.
    if (orderableGround <= kColonyGuardMax * 3) return colonyGuardSet;

    // The worst threatened colony takes priority. Otherwise keep a small post
    // at a real forward colony nearer the observed enemy than the assembly
    // colony; waiting until it is already being shot at leaves it undefended.
    const Coord assemblyTowards=observedFrontDirection(assembly);
    const int assemblyReach=std::max(std::abs(assemblyTowards.x),std::abs(assemblyTowards.y));
    int chosen = -1;
    int64_t worst = 0;
    for (size_t i = 0; i < colonies.size(); ++i) {
        if (blockDistance(colonies[i].at, assembly).lround() <= watch) continue;
        const Coord towards=observedFrontDirection(colonies[i].at);
        const int reach=std::max(std::abs(towards.x),std::abs(towards.y));
        const bool forward=assemblyReach>0 && reach>0 && colonies[i].cores>=2
            && reach+group<assemblyReach;
        const int64_t shortfall = std::max<int64_t>(forward ? 1 : 0,hostile[i] - holding[i]);
        if (shortfall <= 0) continue;
        if (chosen < 0 || shortfall > worst
            || (shortfall == worst && colonies[i].id < colonies[size_t(chosen)].id)) {
            chosen = int(i); worst = shortfall;
        }
    }
    if (chosen < 0) return colonyGuardSet;
    const Coord post = colonies[size_t(chosen)].at;

    // Nearest eligible reserve units, never the troops already committed to an
    // offensive and never anything under a human or emergency-defence order.
    struct Pick { Uint32 id; int distance; };
    std::vector<Pick> picks;
    for (const auto* unit : getUnitList()) {
        if (!orderableCombatUnit(unit) || !unit->isAGroundUnit()) continue;
        // Never a repair run, a defender, a wave member or a colonist's escort.
        if (unitRole(unit, {UnitRole::Repair, UnitRole::Defence, UnitRole::Wave,
                            UnitRole::Escort}) != UnitRole::Free) continue;
        if (unit->getAttackMode() == HUNT) continue;   // Already attacking: leave it attacking.
        picks.push_back({unit->getObjectID(), blockDistance(post, unit->getLocation()).lround()});
    }
    std::stable_sort(picks.begin(), picks.end(), [](const Pick& a, const Pick& b) {
        return a.distance != b.distance ? a.distance < b.distance : a.id < b.id;
    });
    const size_t wanted = std::min<size_t>(kColonyGuardMax, picks.size());
    for (size_t i = 0; i < wanted; ++i) colonyGuardSet[picks[i].id] = post;
    return colonyGuardSet;
}

void QuantBot::assignColonyGuards(int& orderBudget) {
    if (!recoveryActive() || orderBudget <= 0) return;
    // A house that is pulling everything home is already answering the threat
    // with the whole army; a second, smaller answer would just fight the recall.
    if (ArmyPosturePolicy::holdsReinforcementsAtHome(armyPosture) || localSquadWithdraw) return;
    const auto& posts = colonyGuardPosts();
    if (posts.empty()) return;
    int issued = 0;
    Coord reported = Coord::Invalid();
    for (const auto& entry : posts) {
        if (orderBudget <= 0) break;
        const auto* unit = dynamic_cast<const UnitBase*>(getObject(entry.first));
        // The cached chooser is advisory. Revalidate authority at execution,
        // since a defence assignment or dispatch can occur in this same cycle.
        if (!orderableCombatUnit(unit) || !unit->isAGroundUnit()
            || unitRole(unit, {UnitRole::Repair, UnitRole::Defence, UnitRole::Wave}) != UnitRole::Free
            || unit->getAttackMode()==HUNT) continue;
        reported = entry.second;
        // Same order shape the withdrawal uses: Area Guard so the unit can
        // still shoot, plus a committed move. Already-there units are left
        // alone by withdrawUnit itself.
        const int radius = std::max(3, assemblyRadius(kColonyGuardMax));
        if (withdrawUnit(unit, entry.second, radius)) { ++issued; --orderBudget; }
    }
    if (issued) traceDecision("colony_guard", AITelemetry::Record()
        .set("x", reported.x).set("y", reported.y)
        .set("assigned", int(posts.size())).set("issued", issued)
        .set("reserve_cap", kColonyGuardMax));
}

ArmyPosturePolicy::DispatchGate QuantBot::offensiveDispatchGate(const ArmySurvey& survey) const {
    const auto thresholds = postureThresholds();
    // Strictly ground against ground. The veto asks whether a ground wave can
    // win the ground fight it is about to start; an enemy air wing is a danger
    // the recovery triggers assess, not something staying home avoids, so it is
    // deliberately out of this comparison.
    const int64_t hostile = CombatPowerPolicy::hostileGroundOnly(survey.hostileFront);
    // The denominator is the CONFIGURED militaryValueLimit, never the Brutal
    // rolling override budget: that budget is owned value plus headroom, so 80%
    // of it would be reachable at any army size and the gate would be a no-op.
    // Production is not affected by any of this; an explicit unit override of
    // zero stays unlimited and building past the limit continues as before.
    return ArmyPosturePolicy::dispatchGate(survey.allied.offensive(), hostile,
        militaryValueLimit, survey.deployableValue, thresholds);
}

int QuantBot::frontBatteryGoal(int coverageCap, int refineries, int heavyFactories, int repairYards) const {
    if (!recoveryActive() || !botConfig().recovery.frontBatteriesEnabled) return 0;
    return FrontBatteryPolicy::batteryGoal(coverageCap,
        FrontBatteryPolicy::economyReady(refineries, heavyFactories, repairYards));
}

Coord QuantBot::observedFrontDirection(Coord anchor) const {
    // Visible enemy bases first; then the direction our buildings have actually
    // been lost in. Never the harvest rally point, which is derived from where
    // the workers happen to be, and never another house's item list.
    Coord towards = Coord::Invalid();
    int closest = std::numeric_limits<int>::max();
    for (const Coord enemy : visibleEnemyBases) {
        const int d = blockDistance(anchor, enemy).lround();
        if (d < closest) { closest = d; towards = enemy; }
    }
    if (towards.isInvalid() && !recentStructureLosses.empty()) {
        int64_t x = 0, y = 0, n = 0;
        for (const auto& loss : recentStructureLosses) { x += loss.location.x; y += loss.location.y; ++n; }
        if (n) towards = Coord(int(x / n), int(y / n));
    }
    if (towards.isInvalid()) return Coord(0, 0);
    return towards - anchor;
}

void QuantBot::releaseLegacyGroundSquad() {
    if (!groundSquadPhase && groundSquad.empty()) return;
    for (const auto id:groundSquad) {
        const auto* unit=dynamic_cast<const UnitBase*>(getObject(id));
        if (honestEnemyKnowledgeActive() && !defenceOrdersAllowed(unit)) continue;
        if (!unit || unit->getOwner()!=getHouse() || unitRole(unit, {UnitRole::Human}) != UnitRole::Free
            || unit->getItemID()==Unit_Saboteur) continue;
        doSetAttackMode(unit,GUARD);
        doSetAttackMode(unit,groundSquadPhase==2 ? HUNT : AREAGUARD);
    }
    groundSquad.clear(); groundSquadPhase=0; groundSquadObjective=NONE_ID;
    squadRallyLocation=Coord::Invalid();
    rallySelectedCycle=std::numeric_limits<Uint32>::max();
}

Coord QuantBot::findSquadRallyLocation() {
    const Uint32 now=getGameCycleCount();
    // One bounded search per 30 simulation seconds, including failed searches.
    if (rallySelectedCycle!=std::numeric_limits<Uint32>::max()
        && now-rallySelectedCycle<MILLI2CYCLES(30000)) return squadRallyLocation;
    rallySelectedCycle=now;
    int x=0,y=0,count=0;
    for (const auto* unit:getUnitList()) {
        if (unit->getOwner()!=getHouse() || !unit->isActive() || !QuantBotInternal::harvesterItem(unit->getItemID())) continue;
        const auto* harvester=static_cast<const Harvester*>(unit);
        if (harvester->isReturning() || !harvester->isHarvesting()) continue;
        x+=unit->getX(); y+=unit->getY(); ++count;
    }
    Coord centre=count ? Coord(x/count,y/count) : findBaseCentre(getHouse()->getHouseID());
    if (centre.isInvalid()) return Coord::Invalid();
    const UnitBase* closest=nullptr;
    int distance=std::numeric_limits<int>::max();
    for (const auto* unit:getUnitList()) {
        if ((honestEnemyKnowledgeActive() && !currentlyObserves(unit,getHouse()->getTeamID()))
            || !unit->isActive() || !unit->canAttack() || unit->isAFlyingUnit()
            // Worms and crime troopers (the Natives) are not the side the enemy comes from.
            || unit->getOwner()->getTeamID()==getHouse()->getTeamID() || unit->getOwner()->isNatives()
            || !unit->isVisible(getHouse()->getTeamID())) continue;
        const int d=blockDistance(centre,unit->getLocation()).lround();
        if (d<distance) { distance=d; closest=unit; }
    }
    // Stand on the enemy-facing side of the working harvesters, without selecting
    // an enemy base as a compulsory destination for every unit.
    if (closest) {
        const Coord delta=closest->getLocation()-centre;
        const int scale=std::max(1,std::max(std::abs(delta.x),std::abs(delta.y)));
        centre+=Coord(delta.x*3/scale,delta.y*3/scale);
    }
    auto usable=[&](Coord p) { return getMap().tileExists(p) && !getMap().getTile(p)->isMountain()
        && !(honestEnemyKnowledgeActive() ? planningHasStructure(getMap().getTile(p))
                                        : getMap().getTile(p)->hasAStructure()) && dangerAt(p)==0; };
    if (squadRallyLocation.isValid() && blockDistance(centre,squadRallyLocation)<=5 && usable(squadRallyLocation))
        return squadRallyLocation;
    Coord best=Coord::Invalid(); int bestScore=std::numeric_limits<int>::max();
    for (int dy=-8;dy<=8;++dy) for (int dx=-8;dx<=8;++dx) {
        const Coord p=centre+Coord(dx,dy);
        if (!usable(p)) continue;
        int open=0;
        for (const Coord d:{Coord(0,-1),Coord(1,0),Coord(0,1),Coord(-1,0)}) open+=usable(p+d);
        const int score=(std::abs(dx)+std::abs(dy))*2+(4-open)*4;
        if (score<bestScore) { bestScore=score; best=p; }
    }
    if (best.isValid()) traceDecision("harvest_army_rally",AITelemetry::Record().set("x",best.x).set("y",best.y)
        .set("working_harvesters",count));
    return best;
}

Coord QuantBot::openingAnchor() {
    const Coord base=findBaseCentre(getHouse()->getHouseID());
    if (base.isValid()) return base;
    // No yard yet: the MCV stands where the base is about to be built.
    const UnitBase* mcv=nullptr;
    for (const auto* unit:getUnitList())
        if (unit->getOwner()==getHouse() && unit->isActive() && unit->getItemID()==Unit_MCV
            && (!mcv || unit->getObjectID()<mcv->getObjectID())) mcv=unit;
    return mcv ? mcv->getLocation() : Coord::Invalid();
}

Coord QuantBot::openingForwardOffset(Coord anchor) const {
    Coord towards=Coord::Invalid();
    int closest=std::numeric_limits<int>::max();
    auto consider=[&](const ObjectBase* object) {
        if (honestEnemyKnowledgeActive() && (!object || !currentlyObserves(object,getHouse()->getTeamID()))) return;
        if (!object || !object->getOwner() || !object->isActive()
            || object->getItemID()==Unit_Sandworm || object->getOwner()->isNatives()
            || object->getOwner()->getTeamID()==getHouse()->getTeamID()
            || !object->isVisible(getHouse()->getTeamID()) || object->getLocation().isInvalid()) return;
        const int d=blockDistance(anchor,object->getLocation()).lround();
        if (d<closest) { closest=d; towards=object->getLocation(); }
    };
    for (const auto* unit:getUnitList()) consider(unit);
    for (const auto* structure:getStructureList()) consider(structure);
    // Nothing hostile is visible at game start. The middle of the map is the
    // direction opponents lie in and needs no knowledge we have not earned.
    if (towards.isInvalid()) towards=Coord(getMap().getSizeX()/2,getMap().getSizeY()/2);
    return towards-anchor;
}

/**
    The combat units a custom game starts with stand on the home rock, which is
    the only ground the opening build-out can use. Step each of them a short way
    towards the enemy onto free sand, so the yard keeps its building space.

    This is an opening decision only: it never moves workers, transports or
    saboteurs, never starts an assault, and leaves alone any unit that is
    already off the rock, under a human order, fighting or hunting. A unit with
    no safe sand within reach receives no order here at all: the opening rally
    sweep that used to move everything regardless has been withdrawn, so
    "nowhere to step" now means the unit is left exactly where it stands.
*/
void QuantBot::applyOpeningSpaceDispersal() {
    openingDispersal.clear();
    openingDispersalUntil=0;
    // Campaign missions keep their scripted opening, and a helper bot never
    // reorders the units its human is commanding.
    if (builderOnly() || gameMode!=GameMode::Custom
        || (currentGame && campaignPolicyApplies())) return;
    const Coord anchor=openingAnchor();
    if (anchor.isInvalid()) return;
    refreshTacticalDanger();
    const Coord forward=openingForwardOffset(anchor);
    const bool hasForward=forward.x!=0 || forward.y!=0;
    const int scale=std::max(1,std::max(std::abs(forward.x),std::abs(forward.y)));

    // Worms are a hazard candidates keep clear of, but only the ones this
    // house can actually see: a site chosen from a worm nobody has spotted is
    // knowledge the AI has not earned.
    std::vector<Coord> worms;
    for (const auto* unit:getUnitList())
        if ((!honestEnemyKnowledgeActive() || currentlyObserves(unit,getHouse()->getTeamID()))
            && unit->isActive() && unit->getItemID()==Unit_Sandworm
            && unit->isVisible(getHouse()->getTeamID())) worms.push_back(unit->getLocation());

    std::vector<const UnitBase*> movers;
    for (const auto* unit:getUnitList()) {
        if (honestEnemyKnowledgeActive() && !defenceOrdersAllowed(unit)) continue;
        if (unit->getOwner()!=getHouse() || !unit->isActive() || !unit->isRespondable()
            || !unit->isAGroundUnit() || unit->isAFlyingUnit() || !unit->canAttack()) continue;
        const Uint32 item=unit->getItemID();
        if (item==Unit_MCV || item==Unit_Harvester || item==Unit_Carryall || item==Unit_Frigate
            || item==Unit_Saboteur || item==Unit_Sandworm) continue;
        if (unitRole(unit, {UnitRole::Human}) != UnitRole::Free || unit->wasForced() || unit->hasATarget()
            || unit->getAttackMode()==HUNT || unit->getAttackMode()==RETREAT) continue;
        if (!getMap().tileExists(unit->getLocation())) continue;
        // A unit already standing off the rock costs the base nothing.
        if (!getMap().getTile(unit->getLocation())->isRock()) continue;
        movers.push_back(unit);
    }
    if (movers.empty()) return;
    std::sort(movers.begin(),movers.end(),
        [](const UnitBase* a,const UnitBase* b) { return a->getObjectID()<b->getObjectID(); });

    // Ground actually connected to where the units stand. Traffic is ignored
    // because it moves; mountains and buildings are not.
    //
    // One shared flood fill would only prove that *some* mover can reach a
    // candidate. Label each connected piece of the window separately instead,
    // so a unit walled off behind its own neighbours is not handed a site on
    // the far side of that wall.
    const int window=kOpeningStepMax+4, span=window*2+1;
    const int x0=anchor.x-window, y0=anchor.y-window;
    auto inWindow=[&](Coord p) { return p.x>=x0 && p.y>=y0 && p.x<x0+span && p.y<y0+span; };
    auto slot=[&](Coord p) { return (p.y-y0)*span+(p.x-x0); };
    std::vector<int> component(static_cast<size_t>(span)*span,0);
    int components=0;
    std::vector<Coord> frontier;
    for (const auto* unit:movers) {
        const Coord from=unit->getLocation();
        if (!inWindow(from) || component[slot(from)]) continue;
        const int label=++components;
        component[slot(from)]=label;
        frontier.assign(1,from);
        for (size_t head=0;head<frontier.size();++head) {
            const Coord at=frontier[head];
            for (const Coord step:{Coord(0,-1),Coord(1,0),Coord(0,1),Coord(-1,0)}) {
                const Coord p=at+step;
                if (!inWindow(p) || component[slot(p)] || !getMap().tileExists(p)) continue;
                const auto* tile=getMap().getTile(p);
                if (tile->isMountain() || (honestEnemyKnowledgeActive() ? planningHasStructure(tile) : tile->hasAStructure())) continue;
                component[slot(p)]=label; frontier.push_back(p);
            }
        }
    }

    struct OpeningSite { Coord location; int score; };
    std::vector<OpeningSite> sites;
    for (int dy=-kOpeningStepMax;dy<=kOpeningStepMax;++dy)
        for (int dx=-kOpeningStepMax;dx<=kOpeningStepMax;++dx) {
            const int step=std::max(std::abs(dx),std::abs(dy));
            if (step<kOpeningStepMin) continue;
            const Coord p=anchor+Coord(dx,dy);
            if (!getMap().tileExists(p) || !inWindow(p) || !component[slot(p)]) continue;
            const auto* tile=getMap().getTile(p);
            // Free open ground only: rock is what is being freed, spice belongs
            if (honestEnemyKnowledgeActive() && (!tile->isExploredByTeam(getHouse()->getTeamID())
                || tile->isFoggedByTeam(getHouse()->getTeamID()))) continue;
            // to the harvesters and a bloom kills whoever parks on it.
            if (tile->isRock() || tile->isSpice() || tile->isSpiceBloom() || tile->isRoad()
                || (honestEnemyKnowledgeActive() ? planningHasGroundObject(tile) : tile->hasAnObject())) continue;
            if (dangerAt(p)>0) continue;
            bool wormNear=false;
            for (const Coord worm:worms)
                if (blockDistance(p,worm).lround()<=kOpeningWormClearance) wormNear=true;
            if (wormNear) continue;
            const int ahead=hasForward ? (dx*forward.x+dy*forward.y)*4/scale : 0;
            if (hasForward && ahead<=0) continue;   // Towards the enemy, never back into the base.
            sites.push_back({p,step*3-ahead});
        }

    std::set<int> taken;
    int placed=0;
    for (const auto* unit:movers) {
        const Coord from=unit->getLocation();
        // Only ground this unit itself is standing on a connected piece of.
        const int reachable=inWindow(from) ? component[slot(from)] : 0;
        if (!reachable) continue;
        const OpeningSite* best=nullptr;
        int bestScore=std::numeric_limits<int>::max();
        for (const auto& site:sites) {
            if (component[slot(site.location)]!=reachable) continue;
            if (taken.count(slot(site.location)) || !armyPlanningPassable(unit,site.location)) continue;
            const int walk=blockDistance(from,site.location).lround();
            if (walk>kOpeningStepMax+kOpeningStepMin) continue;
            const int score=site.score*2+walk;
            const bool earlier=best && (site.location.y<best->location.y
                || (site.location.y==best->location.y && site.location.x<best->location.x));
            if (score<bestScore || (score==bestScore && earlier)) { bestScore=score; best=&site; }
        }
        if (!best) continue;   // No safe sand within reach: this unit keeps its position.
        doMove2Pos(unit,best->location.x,best->location.y,true);
        openingDispersal[unit->getObjectID()]=best->location;
        taken.insert(slot(best->location));
        ++placed;
        traceDecision("opening_space_step",AITelemetry::Record().set("unit",unit->getObjectID())
            .set("item",unit->getItemID()).set("from_x",from.x).set("from_y",from.y)
            .set("x",best->location.x).set("y",best->location.y)
            .set("steps",blockDistance(from,best->location).lround()));
    }
    if (placed>0) openingDispersalUntil=getGameCycleCount()+MILLI2CYCLES(kOpeningHoldMs);
    traceDecision("opening_space_dispersal",AITelemetry::Record().set("anchor_x",anchor.x)
        .set("anchor_y",anchor.y).set("forward_x",forward.x).set("forward_y",forward.y)
        .set("candidates",static_cast<int>(sites.size()))
        .set("units",static_cast<int>(movers.size())).set("moved",placed)
        .set("without_site",static_cast<int>(movers.size())-placed));
}

bool QuantBot::holdsOpeningPosition(const UnitBase* unit) const {
    if (openingDispersal.empty() || getGameCycleCount()>=openingDispersalUntil) return false;
    return unit && openingDispersal.count(unit->getObjectID())>0;
}

Coord QuantBot::findSquadRetreatLocation() {
	Coord newSquadRetreatLocation = Coord::Invalid();

	FixPoint closestDistance = FixPt_MAX;
	for (const StructureBase* pStructure : getStructureList()) {
		// if it is our building, check to see if it is closer to the squad rally point then we are
		if (pStructure->getOwner()->getHouseID() == getHouse()->getHouseID()) {
			Coord closestStructurePoint = pStructure->getClosestPoint(squadRallyLocation);
			FixPoint structureDistance = blockDistance(squadRallyLocation, closestStructurePoint);

			if (structureDistance < closestDistance) {
				closestDistance = structureDistance;
				newSquadRetreatLocation = closestStructurePoint;
			}
		}
	}

	return newSquadRetreatLocation;
}
const UnitBase* QuantBot::findLightRaiderTarget(const UnitBase* raider) const {
    if (!raider || !currentGame) return nullptr;

    // Do not send raiders across the whole map looking for an ideal target.
    // Their normal hunt logic handles that; this only exploits visible prey in
    // a local combat pocket.
    constexpr int searchRadius = 12;
    const UnitBase* best = nullptr;
    FixPoint bestDistance = FixPt_MAX;
    for (const UnitBase* candidate : getUnitList()) {
        if (honestEnemyKnowledgeActive() && !currentlyObserves(candidate,getHouse()->getTeamID())) continue;
        if (!candidate || !candidate->isActive() || !candidate->isVisible(getHouse()->getTeamID())
            || !QuantBotBuildPolicy::isLightRaiderPreferredTarget(candidate->getItemID())
            || !raider->canAttack(candidate)) continue;
        const FixPoint distance = blockDistance(raider->getLocation(), candidate->getLocation());
        if (distance <= searchRadius && distance < bestDistance) {
            best = candidate;
            bestDistance = distance;
        }
    }
    return best;
}

const UnitBase* QuantBot::findThreateningTank(const UnitBase* raider) const {
    if (!raider || !currentGame) return nullptr;

    const UnitBase* threat = nullptr;
    FixPoint threatDistance = FixPt_MAX;
    for (const UnitBase* candidate : getUnitList()) {
        if (honestEnemyKnowledgeActive() && !currentlyObserves(candidate,getHouse()->getTeamID())) continue;
        if (!candidate || !candidate->isActive()
            || !QuantBotBuildPolicy::isArmoredTank(candidate->getItemID())
            || candidate->getOwner()->getTeamID() == getHouse()->getTeamID()
            || (!honestEnemyKnowledgeActive() && candidate->getTarget() != raider)) continue;
        const FixPoint distance = blockDistance(raider->getLocation(), candidate->getLocation());
        if (distance <= candidate->getWeaponRange() && distance < threatDistance) {
            threat = candidate;
            threatDistance = distance;
        }
    }
    return threat;
}

QuantBot::HarvesterRaidPlan QuantBot::planHarvesterRaid() const {
    HarvesterRaidPlan plan;
    if (!botConfig().force.harvesterRaid || !autonomousCustomArmy()
        || isAlliedWithHuman() || reserveHeldHome()) return plan;
    const int myTeam = getHouse()->getTeamID();
    // Tile distances in the engine's weapon-range metric.
    auto tiles = [](const Coord& a, const Coord& b) { return blockDistance(a, b).lround(); };
    plan.required = botConfig().force.harvesterRaidLevel == 1 ? 2 : 4;
    // Fixed storage, stable object-id order and no remembered membership: a
    // replay/reload derives the same group from the same simulation state.
    for (const auto* unit : getUnitList()) {
        if (!unit || !QuantBotBuildPolicy::isLightRaider(unit->getItemID())
            || !orderableCombatUnit(unit) || !unit->isAGroundUnit()
            || unit->getAttackMode() == HUNT || unit->getAttackMode() == RETREAT
            || static_cast<const GroundUnit*>(unit)->isAwaitingPickup()
            || unitRole(unit, {UnitRole::Repair, UnitRole::BaseDefence, UnitRole::LiveDefence,
                              UnitRole::Defence, UnitRole::Wave, UnitRole::Escort,
                              UnitRole::ColonyGuard}) != UnitRole::Free) continue;
        const auto* service = honestEnemyKnowledgeActive() ? observedArmyTarget(unit) : unit->getTarget();
        if (service && service->getItemID() == Structure_RepairYard && service->getOwner()
            && service->getOwner()->getTeamID() == myTeam) continue;
        int slot = 0;
        while (slot < plan.count && plan.members[slot]->getObjectID() < unit->getObjectID()) ++slot;
        if (slot >= plan.required) continue;
        for (int i = std::min(plan.count, plan.required - 1); i > slot; --i)
            plan.members[i] = plan.members[i - 1];
        plan.members[slot] = unit;
        plan.count = std::min(plan.count + 1, plan.required);
    }
    if (plan.count == 0) return plan;
    if (honestEnemyKnowledgeActive()) {
        const auto& knowledge = knownEnemyKnowledge();
        const Uint32 now = getGameCycleCount();
        auto eligible = [&](const QuantBotKnowledge::Contact& contact) {
            return QuantBotKnowledge::retained(contact, now)
                && QuantBotKnowledge::hostile(contact, *currentGame, myTeam)
                && !currentGame->getHouse(contact.owner)->isNatives();
        };
        // Known economic investment and counts are a proxy, not an estimate of
        // private income, cargo, tax receipts or unseen economic membership.
        int richest = -1;
        if (botConfig().force.harvesterRaidLevel == 1) {
            std::array<int64_t, NUM_HOUSES> investment{};
            std::array<int, NUM_HOUSES> economicCount{};
            for (const auto& [id, contact] : knowledge.contacts)
                if (eligible(contact) && (contact.item == Unit_Harvester || contact.item == Structure_Refinery)) {
                    investment[contact.owner] += contact.value;
                    ++economicCount[contact.owner];
                }
            for (int h = 0; h < NUM_HOUSES; ++h)
                if (economicCount[h] && (richest < 0 || investment[h] > investment[richest]
                    || (investment[h] == investment[richest] && economicCount[h] > economicCount[richest])))
                    richest = h;
            if (richest < 0) return plan;
        }
        Coord centre(0, 0);
        for (int i = 0; i < plan.count; ++i) centre += plan.members[i]->getLocation();
        centre = Coord(centre.x / plan.count, centre.y / plan.count);
        auto closest = [](const QuantBotKnowledge::Contact& contact, Coord from) {
            return Coord(std::clamp(from.x, contact.location.x, contact.location.x + contact.size.x - 1),
                         std::clamp(from.y, contact.location.y, contact.location.y + contact.size.y - 1));
        };
        auto protectedWorker = [&](const QuantBotKnowledge::Contact& worker) {
            const int team = currentGame->getHouse(worker.owner)->getTeamID();
            for (const auto& [id, defender] : knowledge.contacts) {
                if (!eligible(defender) || !defender.armed
                    || currentGame->getHouse(defender.owner)->getTeamID() != team) continue;
                if (tiles(worker.location, closest(defender, worker.location))
                    <= (defender.structure ? defender.range + 2 : std::max(8, defender.range + 2))) return true;
            }
            return false;
        };
        auto reachable = [&](const UnitBase* unit, const QuantBotKnowledge::Contact& target) {
            // The native terrain test's geometry, applied to the remembered
            // footprint rather than resolving the target's current position.
            const Coord from = unit->getLocation(), goal = closest(target, from);
            if (!getMap().tileExists(goal)) return false;
            const int range = unit->getWeaponRange();
            if (blockDistance(from, goal) <= range) return true;
            const int region = getMap().vehicleStartRegion(from);
            if (!region) return false;
            if (getMap().vehicleTerrainRegion(goal) == region) return true;
            for (int y = std::max(0, target.location.y - range);
                 y < std::min(getMap().getSizeY(), target.location.y + target.size.y + range); ++y)
                for (int x = std::max(0, target.location.x - range);
                     x < std::min(getMap().getSizeX(), target.location.x + target.size.x + range); ++x)
                    if (getMap().vehicleTerrainRegion(Coord(x, y)) == region
                        && blockDistance(Coord(x, y), closest(target, Coord(x, y))) <= range) return true;
            return false;
        };
        int bestDistance = std::numeric_limits<int>::max();
        auto consider = [&](const QuantBotKnowledge::Contact& target) {
            if (!eligible(target) || (richest >= 0 && target.owner != richest)) return;
            const int distance = tiles(centre, closest(target, centre));
            if (distance > bestDistance || (distance == bestDistance && plan.target.id != NONE_ID
                && target.id >= plan.target.id)) return;
            if (botConfig().force.harvesterRaidLevel == 2 && protectedWorker(target)) return;
            for (int i = 0; i < plan.count; ++i)
                if (!reachable(plan.members[i], target)) return;
            plan.target = target;
            bestDistance = distance;
        };
        for (const auto& [id, contact] : knowledge.contacts)
            if (!contact.structure && contact.item == Unit_Harvester) consider(contact);
        if (plan.target.id == NONE_ID && richest >= 0)
            for (const auto& [id, contact] : knowledge.contacts)
                if (contact.structure && contact.item == Structure_Refinery) consider(contact);
        return plan;
    }
    const House* richest = nullptr;
    FixPoint richestIncome = 0;
    if (botConfig().force.harvesterRaidLevel == 1) {
        for (int h = 0; h < NUM_HOUSES; ++h) {
            const auto* rival = currentGame->getHouse(h);
            if (!rival || rival->isNatives() || !rival->isAlive() || rival->getTeamID() == myTeam
                || (rival->getNumItems(Unit_Harvester) == 0 && rival->getNumItems(Structure_Refinery) == 0)) continue;
            // Gross lifetime income / common elapsed time ranks the mean
            // income rate. These are saved engine totals, never telemetry.
            const FixPoint income = rival->getHarvestedSpice() + rival->getCityTaxReceipts();
            if (!richest || income > richestIncome) {
                richest = rival;
                richestIncome = income;
            }
        }
        if (!richest) return plan;
    }
    int sx = 0, sy = 0;
    for (int i = 0; i < plan.count; ++i) {
        sx += plan.members[i]->getLocation().x;
        sy += plan.members[i]->getLocation().y;
    }
    const Coord centre(sx / plan.count, sy / plan.count);
    int bestDistance = std::numeric_limits<int>::max();
    auto protectedWorker = [&](const UnitBase* worker) {
        const int team = worker->getOwner()->getTeamID();
        const Coord at = worker->getLocation();
        // True positions, no lazy target resolution or visibility predicates.
        for (const auto* defender : getUnitList())
            if (defender->getOwner() && defender->getOwner()->getTeamID() == team
                && defender->getHealth() > 0 && defender->isActive() && defender->canAttack()
                && tiles(at, defender->getLocation()) <= std::max(8, defender->getWeaponRange() + 2))
                return true;
        for (const auto* defender : getStructureList())
            if (defender->getOwner() && defender->getOwner()->getTeamID() == team
                && defender->getHealth() > 0 && defender->isActive() && defender->canAttack()
                && tiles(at, defender->getClosestPoint(at)) <= defender->getWeaponRange() + 2)
                return true;
        return false;
    };
    auto consider = [&](const ObjectBase* target) {
        if (!target->getOwner() || target->getOwner()->isNatives()
            || target->getOwner()->getTeamID() == myTeam || target->getHealth() <= 0
            || !target->isActive() || (richest && target->getOwner() != richest)) return;
        const int distance = tiles(centre, target->getClosestPoint(centre));
        if (distance > bestDistance || (distance == bestDistance && plan.target.id != NONE_ID
            && target->getObjectID() >= plan.target.id)) return;
        if (botConfig().force.harvesterRaidLevel == 2
            && protectedWorker(static_cast<const UnitBase*>(target))) return;
        for (int i = 0; i < plan.count; ++i)
            if (!groundAttackReachable(plan.members[i], target)) return;
        plan.target.id = target->getObjectID();
        plan.target.item = target->getItemID();
        plan.target.owner = target->getOwner()->getHouseID();
        bestDistance = distance;
    };
    for (const auto* unit : getUnitList())
        if (unit->getItemID() == Unit_Harvester) consider(unit);
    // Only the income-leader arm attacks refinery buildings, and only when no
    // reachable active worker of that house is outside a bay/carryall.
    if (plan.target.id == NONE_ID && richest)
        for (const auto* structure : getStructureList())
            if (structure->getItemID() == Structure_Refinery) consider(structure);
    return plan;
}



Coord QuantBot::findSquadCenter(int houseID, bool preferHunting) {
    if (honestEnemyKnowledgeActive() && getHouse(houseID)
        && getHouse(houseID)->getTeamID()!=getHouse()->getTeamID()) {
        int count=0,x=0,y=0;
        for (const auto& [id, contact] : knownEnemyKnowledge().contacts)
            if (contact.owner==houseID && contact.groundFighter && QuantBotKnowledge::retained(contact,getGameCycleCount())) {
                ++count; x+=contact.location.x; y+=contact.location.y;
            }
        return count ? Coord(x/count,y/count) : Coord::Invalid();
    }
    int count=0, x=0, y=0, huntingCount=0, huntingX=0, huntingY=0, homeCount=0, homeX=0, homeY=0;
    for (const auto* unit : getUnitList()) {
        if (!unit || !unit->getOwner() || unit->getOwner()->getHouseID()!=houseID
            || !unit->isActive() || !unit->isRespondable() || !unit->isAGroundUnit()
            || !unit->canAttack() || unit->getItemID()==Unit_Saboteur || unit->getItemID()==Unit_Sandworm
            || unit->getAttackMode()==RETREAT || unitRole(unit, {UnitRole::Repair}) != UnitRole::Free) continue;
        ++count; x+=unit->getX(); y+=unit->getY();
        if (unit->getAttackMode()==HUNT) {
            ++huntingCount; huntingX+=unit->getX(); huntingY+=unit->getY();
        } else {
            ++homeCount; homeX+=unit->getX(); homeY+=unit->getY();
        }
    }
    // Reinforcements and home guards must not drag an attacking army backwards.
    if (preferHunting && huntingCount) return Coord(huntingX/huntingCount,huntingY/huntingCount);
    // The troops that stayed behind are the anchor for everyone still at home.
    if (!preferHunting) return homeCount ? Coord(homeX/homeCount,homeY/homeCount) : Coord::Invalid();
    return count ? Coord(x/count,y/count) : Coord::Invalid();
}


/**
 * Kite away from a threat while moving towards squad center.
 * Calculates a retreat position that maintains weapon range from the threat
 * while moving closer to the squad center.
 * 
 * @param pUnit The unit to move (must be non-null and respondable)
 * @param pThreat The threatening unit to kite away from (must be non-null)
 * @param desiredRange The desired distance to maintain from threat (typically weapon range)
 */
void QuantBot::kiteAwayFromThreat(const UnitBase* pUnit, const ObjectBase* pThreat, int desiredRange) {
    if (!pUnit || !pThreat) return;
    if (honestEnemyKnowledgeActive()) {
        if (const auto* contact = defenceContact(pThreat->getObjectID()))
            kiteAwayFromThreat(pUnit, contact->location, contact->id, desiredRange);
    } else kiteAwayFromThreat(pUnit, pThreat->getLocation(), pThreat->getObjectID(), desiredRange);
}

void QuantBot::kiteAwayFromThreat(const UnitBase* pUnit, Coord threatLocation, Uint32 threatID, int desiredRange) {
	// Safety checks
	if (!pUnit || !pUnit->isRespondable() || !currentGameMap) {
		return;
	}

	// Don't kite if pathfinding is overloaded
	if (currentGame && currentGame->isPathQueueStressed()) {
		return;
	}

	// CRITICAL: Prevent command spam - only issue kite commands if unit is not currently moving
	// or if destination is significantly different (>2 tiles)
	Coord unitLocation = pUnit->getLocation();
	Coord unitDestination = pUnit->getDestination();

	if (pUnit->isMoving() && unitDestination.isValid() && unitDestination != unitLocation) {
		// Unit is already moving - check if it's moving away from the threat
		FixPoint distDestToThreat = blockDistance(unitDestination, threatLocation);
		FixPoint distCurrentToThreat = blockDistance(unitLocation, threatLocation);

		// If already moving away from threat, don't interrupt
		if (distDestToThreat > distCurrentToThreat) {
			return;
		}
	}


	// Calculate current distance to threat
	FixPoint distToThreat = blockDistance(unitLocation, threatLocation);

	// If already at or beyond desired range, no need to kite
	if (distToThreat >= desiredRange) {
		return;
	}

	// Short combat spacing follows the fighting army, never the home rally. A
	// unit that was not sent on the wave backs onto the body it belongs to.
	Coord squadCenter = findSquadCenter(getHouse()->getHouseID(),
        campaignPolicyApplies() || gameMode!=GameMode::Custom
        || !raidShareDifficulty() || pUnit->getAttackMode()==HUNT);

	// If no squad center, just move directly away from threat
	if (!squadCenter.isValid()) {
		squadCenter = unitLocation;
	}

	// Calculate direction vectors
	FixPoint dx_threat = unitLocation.x - threatLocation.x;
	FixPoint dy_threat = unitLocation.y - threatLocation.y;
	FixPoint dx_squad = squadCenter.x - unitLocation.x;
	FixPoint dy_squad = squadCenter.y - unitLocation.y;

	// Normalize threat direction (away from threat)
	FixPoint threatDist = FixPoint::sqrt(dx_threat * dx_threat + dy_threat * dy_threat);
	if (threatDist < 0.1_fix) {
		threatDist = 0.1_fix;  // Avoid division by zero
	}
	FixPoint nx_away = dx_threat / threatDist;
	FixPoint ny_away = dy_threat / threatDist;

	// Normalize squad direction (towards squad)
	FixPoint squadDist = FixPoint::sqrt(dx_squad * dx_squad + dy_squad * dy_squad);
	if (squadDist < 0.1_fix) {
		squadDist = 0.1_fix;
	}
	FixPoint nx_squad = dx_squad / squadDist;
	FixPoint ny_squad = dy_squad / squadDist;

	// Blend: 70% away from threat, 30% towards squad
	// This prioritizes safety while still moving towards friendlies
	FixPoint blend_x = nx_away * 0.7_fix + nx_squad * 0.3_fix;
	FixPoint blend_y = ny_away * 0.7_fix + ny_squad * 0.3_fix;

	// Normalize blended direction
	FixPoint blendDist = FixPoint::sqrt(blend_x * blend_x + blend_y * blend_y);
	if (blendDist < 0.1_fix) {
		blendDist = 0.1_fix;
	}
	blend_x /= blendDist;
	blend_y /= blendDist;

	// Launchers take two more tiles in their spacing step; other units retain
	// the established two-tile cap. Never step past the requested firing gap.
	const bool launcher = pUnit->getItemID()==Unit_Launcher || pUnit->getItemID()==Unit_EliteLauncher;
	const int step = 2 + (launcher ? botConfig().force.launcherKiteExtraDistance : 0);
	FixPoint retreatDistance = std::min(FixPoint(step), desiredRange - distToThreat);
	if (retreatDistance < 1) {
		retreatDistance = 1;  // Minimum 1-tile retreat
	}

	// Calculate target position
	int targetX = lround(unitLocation.x + blend_x * retreatDistance);
	int targetY = lround(unitLocation.y + blend_y * retreatDistance);

	// Clamp to map boundaries with 1-tile safety margin
	int mapWidth = currentGameMap->getSizeX();
	int mapHeight = currentGameMap->getSizeY();
	targetX = std::max(1, std::min(mapWidth - 2, targetX));
	targetY = std::max(1, std::min(mapHeight - 2, targetY));

	// Issue move command (forced so unit actually retreats instead of immediately canceling to attack)
    const auto attackMode = pUnit->getAttackMode();
    doMove2Pos(pUnit, targetX, targetY, true);
    // Moving a Hunt unit implicitly changes it to Guard. Restore the mission
    // after the short dodge so it resumes attacking, not regrouping at home.
    if (attackMode == HUNT) doSetAttackMode(pUnit, HUNT);
    // A unit can reissue this exact retreat each AI tick. One record per
    // unit/threat encounter is enough to explain the tactical decision.
    const uint64_t kiteSignature = (uint64_t(threatID) << 16)
        | static_cast<uint64_t>(desiredRange & 0xffff);
    if (lastKiteTrace[pUnit->getObjectID()] != kiteSignature) {
        traceDecision("combat_kite", AITelemetry::Record().set("unit", pUnit->getObjectID())
            .set("target", threatID).set("distance", distToThreat.lround())
            .set("desired_range", desiredRange).set("x", targetX).set("y", targetY));
        lastKiteTrace[pUnit->getObjectID()] = kiteSignature;
    }
}

/**
 * Move a unit to the optimal squad position.
 * Chooses between actual squad center and squad rally point based on which is closer.
 * Only moves if the unit is outside the radius of both positions.
 * 
 * @param pUnit The unit to potentially move
 * @param squadRadius The acceptable radius around either position (unit won't move if within this radius)
 */
bool QuantBot::campaignRockHoldApplies(const UnitBase* unit, bool recall) const {
    const int level = botConfig().force.campaignHelperRockHold;
    return (recall ? level >= 2 : level == 1 || level == 2) && campaignEconomySupport()
        && unit && unit->isAGroundUnit() && unit->getAttackMode()!=RETREAT && unit->getAttackMode()!=HUNT;
}

bool QuantBot::holdOnCampaignRock(const UnitBase* unit, Coord anchor, int radius, int* orderBudget, bool forced) {
    if (honestEnemyKnowledgeActive() && !defenceOrdersAllowed(unit)) return false;
    const int reach = std::max(radius, kRockHoldReach);
    const auto holds = [&](Coord p) {
        return getMap().tileExists(p) && getMap().getTile(p)->isRock() && !getMap().getTile(p)->isMountain()
            && std::max(std::abs(p.x-anchor.x), std::abs(p.y-anchor.y)) <= reach;
    };
    if (!forced) {
        if (holds(unit->getLocation())) return false;
        // A queued path can exist before isMoving becomes true: leave a rock destination alone.
        const Coord destination = unit->getDestination();
        if (destination.isValid() && destination!=unit->getLocation() && holds(destination)) return false;
    }
    if ((orderBudget && *orderBudget<=0) || currentGame->getPathRequestQueueSize()>150) return false;
    Coord best = Coord::Invalid();
    int bestScore = std::numeric_limits<int>::max();
    for (int dy=-reach; dy<=reach; ++dy) for (int dx=-reach; dx<=reach; ++dx) {
        const Coord p = anchor+Coord(dx,dy);
        if (!holds(p) || p==unit->getLocation() || !armyPlanningPassable(unit,p) || dangerAt(p)!=0 || onPlannedSite(p)) continue;
        // Nearest free rock first; the object ID spreads troops ordered in the same pass.
        const int score = blockDistance(unit->getLocation(),p).lround()*4 + std::max(std::abs(dx),std::abs(dy))
            + static_cast<int>((static_cast<Uint32>(p.x*31+p.y*17)+unit->getObjectID())%4);
        if (score<bestScore) { bestScore=score; best=p; }
    }
    if (best.isInvalid()) return false;
    doMove2Pos(unit,best.x,best.y,forced);
    if (orderBudget) --*orderBudget;
    return true;
}

namespace {
// checkAllUnits() runs once per AI pass: AIUPDATEINTERVAL (QuantBot.cpp) game cycles.
constexpr Uint32 kHelperPassCycles = 50;
} // namespace

int QuantBot::campaignHelperStructureDistance(Coord at) const {
    int nearest = std::numeric_limits<int>::max();
    for (const auto* structure : getStructureList())
        if (structure->getOwner()==getHouse() && structure->getHealth()>0)
            nearest = std::min(nearest, int(blockDistance(at, structure->getClosestPoint(at)).lround()));
    return nearest;
}

Coord QuantBot::campaignHelperLeashAnchor() const {
    // The place the idle troops regroup on: the front post when that switch holds one, else the
    // assembly anchor (the harvest rally for a support house) unless that lies beyond the leash
    // itself, where a withdrawn troop would only be leashed again.
    if (botConfig().force.campaignHelperFrontPost > 0)
        if (const Coord post = campaignHelperFrontPost(); post.isValid()) return post;
    const Coord anchor = armyAssemblyAnchor();
    if (anchor.isValid() && campaignHelperStructureDistance(anchor) <= botConfig().force.campaignHelperDefenceLeash)
        return anchor;
    return findBaseCentre(getHouse()->getHouseID());
}

bool QuantBot::campaignHelperLeash(const UnitBase* unit, int radius, int& orderBudget) {
    // The caller has tested CampaignHelperDefenceLeash and campaignEconomySupport().
    if (unit->getOwner()!=getHouse() || !unit->isAGroundUnit() || !unit->isActive() || !unit->isRespondable()
        || !campaignCombatUnit(unit) || !mobileCombatItem(unit->getItemID())
        || unit->getAttackMode()==HUNT || unit->getAttackMode()==RETREAT
        || customWave.members.count(unit->getObjectID())
        || unitRole(unit, {UnitRole::Human, UnitRole::Repair}) != UnitRole::Free) return false;
    const bool honest = honestEnemyKnowledgeActive();
    if (honest && !defenceOrdersAllowed(unit)) return false;
    const int leash = botConfig().force.campaignHelperDefenceLeash;
    const int unitDistance = campaignHelperStructureDistance(unit->getLocation());
    // No building left to hold: the leash has nothing to measure from and must not pin the troops.
    if (unitDistance == std::numeric_limits<int>::max()) return false;
    const bool unitOut = unitDistance > leash;
    const auto* mission = honest ? currentGame->getQuantBotMissionAuthority().find(unit->getObjectID()) : nullptr;
    const auto assigned = defenceAssignments.find(unit->getObjectID());
    const auto* known = honest ? defenceContact(assigned != defenceAssignments.end() ? assigned->second
        : mission ? mission->target : Uint32(NONE_ID)) : nullptr;
    const auto* target = honest ? nullptr : unit->getTarget();
    const bool hostile = honest ? known != nullptr : target && target->getHealth()>0 && target->getOwner()
        && target->getOwner()->getTeamID()!=getHouse()->getTeamID();
    const bool worm = hostile && (honest ? known->item : target->getItemID()) == Unit_Sandworm;
    // Whatever stands inside weapon range may be shot without moving.
    const bool targetOut = hostile && !worm && (honest
        ? blockDistance(unit->getLocation(), known->location) > unit->getWeaponRange()
            && campaignHelperStructureDistance(known->location) > leash
        : !unit->isInWeaponRange(target) && campaignHelperStructureDistance(target->getLocation()) > leash);
    if (!unitOut && !worm && !targetOut) return false;
    const Coord anchor = campaignHelperLeashAnchor();
    // Already walking home: no new order.
    if (!worm && !targetOut && anchor.isValid() && unit->wasForced() && unit->getDestination().isValid()
        && blockDistance(unit->getDestination(), anchor).lround() <= std::max(1, radius)) return false;
    if (orderBudget<=0 || currentGame->getPathRequestQueueSize()>150) return false;
    defenceAssignments.erase(unit->getObjectID());
    bool ordered = false;
    if (anchor.isValid()) {
        const_cast<UnitBase*>(unit)->setGuardPoint(anchor);
        ordered = withdrawUnit(unit, anchor, radius);
    }
    if (!ordered) {
        // No free slot at home (or home already): a forced move still drops the chase.
        const Coord goal = unitOut && anchor.isValid() ? anchor : unit->getLocation();
        doSetAttackMode(unit, AREAGUARD);
        doMove2Pos(unit, goal.x, goal.y, true);
        ordered = true;
    }
    --orderBudget;
    traceDecision("helper_leash", AITelemetry::Record().set("unit", unit->getObjectID())
        .set("target", hostile ? (honest ? known->id : target->getObjectID()) : Uint32(NONE_ID))
        .set("worm", worm).set("unit_tiles", unitDistance).set("leash", leash)
        .set("anchor_x", anchor.isValid() ? anchor.x : -1).set("anchor_y", anchor.isValid() ? anchor.y : -1));
    return ordered;
}

Coord QuantBot::campaignHelperFrontPost() const {
    const int reach = botConfig().force.campaignHelperFrontPost;
    if (reach <= 0 || !campaignEconomySupport()) return Coord::Invalid();
    const Uint32 now = getGameCycleCount();
    if (helperFrontPostCycle == now) return helperFrontPost;
    helperFrontPostCycle = now;
    helperFrontPost = Coord::Invalid();
    const StructureBase* yard = nullptr;
    for (const auto* structure : getStructureList())
        if (structure->getOwner()==getHouse() && structure->getHealth()>0
            && structure->getItemID()==Structure_RepairYard
            && (!yard || structure->getObjectID()<yard->getObjectID())) yard = structure;
    if (!yard) return helperFrontPost;
    const Coord centre = yard->getLocation() + Coord(yard->getStructureSizeX()/2, yard->getStructureSizeY()/2);
    const int team = getHouse()->getTeamID();
    // Where the enemy comes from: the observed front, else the nearest visible hostile ground
    // fighter or building, else the nearest enemy building, else the map centre.
    Coord towards = observedFrontDirection(centre);
    if (towards.x==0 && towards.y==0) {
        Coord nearest = Coord::Invalid();
        int best = std::numeric_limits<int>::max();
        const auto consider = [&](Coord at) {
            const int d = blockDistance(centre, at).lround();
            if (d < best) { best = d; nearest = at; }
        };
        if (honestEnemyKnowledgeActive()) {
            for (const auto& [id, contact] : knownEnemyKnowledge().contacts)
                if ((contact.structure || contact.groundFighter)
                    && QuantBotKnowledge::retained(contact,now)
                    && QuantBotKnowledge::hostile(contact,*currentGame,team)
                    && !getHouse(contact.owner)->isNatives()) consider(knownObjectivePoint(contact,centre));
        } else {
        for (const auto* enemy : getUnitList())
            if (enemy->getOwner() && enemy->getOwner()->getTeamID()!=team && !enemy->getOwner()->isNatives()
                && enemy->getHealth()>0 && enemy->isActive() && enemy->isAGroundUnit() && enemy->canAttack()
                && enemy->isVisible(team)) consider(enemy->getLocation());
        for (const auto* building : getStructureList())
            if (building->getOwner() && building->getOwner()->getTeamID()!=team && !building->getOwner()->isNatives()
                && building->getHealth()>0 && building->isVisible(team)) consider(building->getClosestPoint(centre));
        if (nearest.isInvalid())
            for (const auto* building : getStructureList())
                if (building->getOwner() && building->getOwner()->getTeamID()!=team && !building->getOwner()->isNatives()
                    && building->getHealth()>0) consider(building->getClosestPoint(centre));
        }
        if (nearest.isInvalid()) nearest = Coord(getMap().getSizeX()/2, getMap().getSizeY()/2);
        towards = nearest - centre;
    }
    const int scale = std::max(1, std::max(std::abs(towards.x), std::abs(towards.y)));
    const Coord goal = centre + Coord(towards.x*reach/scale, towards.y*reach/scale);
    // The nearest standable rock or concrete to that point, never sand, never under a building,
    // and no farther than reach + 3 from the Repair Yard.
    const int bound = reach + 3;
    int bestScore = std::numeric_limits<int>::max();
    for (int dy=-bound; dy<=bound; ++dy) for (int dx=-bound; dx<=bound; ++dx) {
        const Coord p = centre + Coord(dx, dy);
        if (!getMap().tileExists(p) || blockDistance(centre, p).lround() > bound) continue;
        const auto* tile = getMap().getTile(p);
        if (!tile->isRock() || tile->isMountain()
            || (honestEnemyKnowledgeActive() ? planningHasStructure(tile) : tile->hasAStructure())) continue;
        const int score = (p.x-goal.x)*(p.x-goal.x) + (p.y-goal.y)*(p.y-goal.y);
        if (score < bestScore) { bestScore = score; helperFrontPost = p; }
    }
    return helperFrontPost;
}

int QuantBot::campaignHelperPriorityRank(Uint32 itemID) {
    switch (itemID) {
        case Unit_Deviator: return 3;
        case Unit_SonicTank: return 2;
        case Unit_Launcher: case Unit_EliteLauncher: return 1;
        default: return 0;
    }
}

const UnitBase* QuantBot::campaignHelperPriorityTarget(const UnitBase* unit, int aboveRank) const {
    if (honestEnemyKnowledgeActive()) {
        const QuantBotKnowledge::Contact* best = nullptr;
        int bestRank = 0;
        for (const auto& [id, contact] : knownEnemyKnowledge().contacts) {
            const int rank = campaignHelperPriorityRank(contact.item);
            if (contact.structure || isFlyingUnit(contact.item) || rank <= aboveRank || rank < bestRank
                || !QuantBotKnowledge::retained(contact, getGameCycleCount())
                || !QuantBotKnowledge::hostile(contact, *currentGame, getHouse()->getTeamID())
                || blockDistance(unit->getLocation(), contact.location) > unit->getWeaponRange() + 4) continue;
            if (best && rank == bestRank && std::tie(contact.health, contact.id) > std::tie(best->health, best->id)) continue;
            best = &contact; bestRank = rank;
        }
        return best ? dynamic_cast<const UnitBase*>(observedDefenceTarget(*best)) : nullptr;
    }
    const int team = getHouse()->getTeamID();
    const int reach = unit->getWeaponRange() + 4;
    const UnitBase* best = nullptr;
    int bestRank = 0;
    for (const auto* enemy : getUnitList()) {
        const int rank = campaignHelperPriorityRank(enemy->getItemID());
        if (rank <= aboveRank || rank < bestRank) continue;
        if (!enemy->getOwner() || enemy->getOwner()->getTeamID()==team || enemy->getHealth()<=0
            || !enemy->isActive() || !enemy->isVisible(team)
            || blockDistance(unit->getLocation(), enemy->getLocation()).lround() > reach
            || !unit->canAttack(enemy)) continue;
        // Lowest health, then lowest object ID: units choosing together pick the same victim.
        if (best && rank==bestRank && (enemy->getHealth()>best->getHealth()
            || (enemy->getHealth()==best->getHealth() && enemy->getObjectID()>best->getObjectID()))) continue;
        best = enemy;
        bestRank = rank;
    }
    return best;
}

bool QuantBot::campaignHelperOrderSlot(const UnitBase* unit, int periodMs) const {
    // Whole AI passes, so exactly one pass per period falls in the unit's window.
    const Uint32 passes = std::max<Uint32>(1,
        (static_cast<Uint32>(MILLI2CYCLES(periodMs)) + kHelperPassCycles - 1) / kHelperPassCycles);
    const Uint32 period = passes * kHelperPassCycles;
    return (getGameCycleCount() + unit->getObjectID() * kHelperPassCycles) % period < kHelperPassCycles;
}

bool QuantBot::campaignHelperCounterAttackReady(int militaryValue, int requiredMilitary) const {
    const Uint32 now = getGameCycleCount();
    // One counter-attack per three game minutes. A support house never tracks a Custom wave
    // (recoveryActive() is false), so customWave.lastActive is otherwise never written for it.
    if (customWave.lastActive != 0
        && ArmyPosturePolicy::elapsed(now, customWave.lastActive) < Uint32(MILLI2CYCLES(180000))) return false;
    if (int64_t(militaryValue) * 100 < int64_t(requiredMilitary) * botConfig().force.campaignHelperCounterAttack)
        return false;
    if (!customWave.members.empty()) return false;
    bool recentDefence = false;
    for (const auto& [key, cycle] : defenceResponseCycles)
        if (key % 2 == 0 && ArmyPosturePolicy::elapsed(now, cycle) <= Uint32(MILLI2CYCLES(90000))) {
            recentDefence = true;
            break;
        }
    if (!recentDefence) return false;
    const int team = getHouse()->getTeamID();
    if (honestEnemyKnowledgeActive()) {
        for (const auto& [id, contact] : knownEnemyKnowledge().contacts)
            if (contact.groundFighter && QuantBotKnowledge::retained(contact,now)
                && QuantBotKnowledge::hostile(contact,*currentGame,team))
                for (const auto* structure : getStructureList())
                    if (structure->getOwner()==getHouse() && structure->getHealth()>0
                        && blockDistance(contact.location,structure->getClosestPoint(contact.location)).lround()<=14) return false;
    }
    for (const auto* unit : getUnitList()) {
        if (honestEnemyKnowledgeActive() && unit->getOwner()!=getHouse()) continue;
        if (!unit->getOwner() || unit->getHealth()<=0 || !unit->isActive() || !unit->isAGroundUnit()) continue;
        // A ground wave of ours is already out: its troops hunt.
        if (unit->getOwner()==getHouse()) {
            if (unit->getAttackMode()==HUNT && campaignCombatUnit(unit)) return false;
            continue;
        }
        if (unit->getOwner()->getTeamID()==team || unit->getItemID()==Unit_Sandworm
            || !unit->canAttack() || !unit->isVisible(team)) continue;
        for (const auto* structure : getStructureList())
            if (structure->getOwner()==getHouse() && structure->getHealth()>0
                && blockDistance(unit->getLocation(), structure->getClosestPoint(unit->getLocation())).lround() <= 14)
                return false;
    }
    return true;
}

int QuantBot::campaignHelperTargetHouse(const UnitBase* unit) const {
    const int team = getHouse()->getTeamID();
    std::array<int64_t, NUM_HOUSES> value{};
    std::array<bool, NUM_HOUSES> reachable{};
    if (honestEnemyKnowledgeActive()) {
        for (const auto& [id, contact] : knownEnemyKnowledge().contacts)
            if (contact.structure && QuantBotKnowledge::hostile(contact,*currentGame,team)
                && !getHouse(contact.owner)->isNatives()) {
                value[contact.owner] += contact.value;
                if (knownObjectiveReachable(unit,contact)) reachable[contact.owner] = true;
            }
    } else for (const auto* building : getStructureList()) {
        const House* owner = building->getOwner();
        if (!owner || owner->getTeamID()==team || owner->isNatives() || building->getHealth()<=0
            || !building->isVisible(team)) continue;
        const int house = owner->getHouseID();
        if (house < 0 || house >= NUM_HOUSES) continue;
        const int price = currentGame->objectData.data[building->getItemID()][building->getProductionHouseID()].price;
        value[house] += (FixPoint(price)*building->getHealth()/building->getMaxHealth()).lround();
        if (!reachable[house] && (!unit || groundAttackReachable(unit, building))) reachable[house] = true;
    }
    int chosen = -1;
    for (int house = 0; house < NUM_HOUSES; ++house)
        if (reachable[house] && (chosen < 0 || value[house] < value[chosen])) chosen = house;
    return chosen;
}

const StructureBase* QuantBot::campaignHelperTargetStructure(const UnitBase* unit, int house) const {
    if (honestEnemyKnowledgeActive()) {
        const auto* contact = knownOffensiveObjective(unit,-1,house);
        return contact ? dynamic_cast<const StructureBase*>(observedDefenceTarget(*contact)) : nullptr;
    }
    const StructureBase* chosen = nullptr;
    int best = std::numeric_limits<int>::max();
    for (const auto* building : getStructureList()) {
        if (!building->getOwner() || building->getOwner()->getHouseID()!=house || building->getHealth()<=0
            || !building->isVisible(getHouse()->getTeamID())) continue;
        const int d = blockDistance(unit->getLocation(), building->getClosestPoint(unit->getLocation())).lround();
        if (d > best || (d == best && chosen && building->getObjectID() > chosen->getObjectID())) continue;
        if (!groundAttackReachable(unit, building)) continue;
        best = d;
        chosen = building;
    }
    return chosen;
}

void QuantBot::moveToOptimalSquadPosition(const UnitBase* unit, FixPoint radius, int* orderBudget) {
    if (honestEnemyKnowledgeActive() && !defenceOrdersAllowed(unit)) return;
    if (!unit || unit->getItemID()==Unit_Saboteur || !unit->isRespondable() || unit->hasATarget()
        || unitRole(unit, {UnitRole::Human, UnitRole::Defence}) != UnitRole::Free
        || unit->wasForced() || unit->isMoving() || unit->getAttackMode()==HUNT) return;
    // A unit that has just been stepped off the home rock stays off it for the
    // opening window, instead of being regrouped straight back onto the ground
    // the first buildings need.
    if (holdsOpeningPosition(unit)) return;
    // A committed attacker is never regrouped. Dispatched Custom Hard/Brutal
    // troops hunt, and the early return above already leaves every hunting unit
    // alone; a tracked member on Area Guard after a defence order or from an
    // older save is excluded here as well, because walking it
    // back to the house assembly point is exactly how a dispatched wave ended
    // up standing in its own base instead of attacking.
    const bool trackedMember = recoveryActive()
        && unitRole(unit, {UnitRole::Wave}) == UnitRole::Wave;
    if (trackedMember && !ArmyPosturePolicy::holdsReinforcementsAtHome(armyPosture)
        && !localSquadWithdraw) return;
    // A unit holding a threatened colony keeps holding it, and an escort
    // follows its colonist, not the house assembly. The guard set is derived
    // from current world state, so this is stable without remembering an
    // assignment across passes.
    if (unitRole(unit, {UnitRole::ColonyGuard, UnitRole::Escort}) != UnitRole::Free) return;
    // Easy keeps its reserve at home, as it always has.
    //
    // Custom Medium/Hard/Brutal anchors the uncommitted reserve: a freshly built tank
    // walking alone to the surviving attack centroid is the drip-feed this
    // replaces. Where "home" is depends on the posture - outside the staging
    // colony while offensive, the protected shelter while coming home.
    const bool recoveryHold = recoveryActive();
    const bool homeAnchored = recoveryHold || (!campaignPolicyApplies()
        && gameMode==GameMode::Custom && raidShareDifficulty());
    const Coord home = assemblyPoint();
    Coord regroup = (unit->getAttackMode()==RETREAT || homeAnchored)
        ? home : findSquadCenter(getHouse()->getHouseID());
    if (regroup.isInvalid()) regroup = homeAnchored
        ? findSquadCenter(getHouse()->getHouseID(),false) : home;
    // CampaignHelperFrontPost (default 0): with a Repair Yard, idle support troops wait on rock
    // between it and the side the enemy comes from instead of on their own centroid.
    const Coord frontPost = botConfig().force.campaignHelperFrontPost > 0 && unit->getAttackMode()!=RETREAT
        ? campaignHelperFrontPost() : Coord::Invalid();
    if (frontPost.isValid()) regroup = frontPost;
    // CampaignHelperDefenceLeash (default 14): a centroid beyond the leash (troops out with a
    // wave pull it into the field) is no regroup point; the leash would only send them back.
    else if (botConfig().force.campaignHelperDefenceLeash > 0 && campaignEconomySupport()
        && unit->getAttackMode()!=RETREAT && regroup.isValid()) {
        // With no building left (INT_MAX), or no anchor to offer, the centroid stays.
        const int regroupTiles = campaignHelperStructureDistance(regroup);
        if (regroupTiles > botConfig().force.campaignHelperDefenceLeash
            && regroupTiles != std::numeric_limits<int>::max())
            if (const Coord anchor = campaignHelperLeashAnchor(); anchor.isValid()) regroup = anchor;
    }
    // CampaignHelperRockHold (default 0, docs/campaign-support-research.md): idle campaign
    // support troops hold the rock around their own base. Their centroid can lie on open
    // sand, and Area Guard follows a sandworm out there; a unit on rock cannot be eaten.
    // The front post is rock already and takes precedence.
    if (!frontPost.isValid() && campaignRockHoldApplies(unit, false)) {
        const Coord anchor = findBaseCentre(getHouse()->getHouseID());
        if (anchor.isValid()) {
            const_cast<UnitBase*>(unit)->setGuardPoint(anchor);
            if (unit->getAttackMode()!=AREAGUARD) doSetAttackMode(unit,AREAGUARD);
            holdOnCampaignRock(unit, anchor, radius.lround(), orderBudget, false);
            return;
        }
    }
    if (regroup.isInvalid()) return;
    const_cast<UnitBase*>(unit)->setGuardPoint(regroup);
    if (unit->getAttackMode()!=RETREAT && unit->getAttackMode()!=AREAGUARD) doSetAttackMode(unit,AREAGUARD);
    if (blockDistance(unit->getLocation(),regroup)<=radius
        && (!recoveryHold || offensiveAssemblySlot(unit->getLocation()))
        && (!frontPost.isValid() || getMap().getTile(unit->getLocation())->isRock())) return;
    // A queued path can exist before isMoving becomes true. Leave its destination
    // alone as well, instead of submitting a different slot on the next AI tick.
    const Coord destination=unit->getDestination();
    if (destination.isValid() && destination!=unit->getLocation()
        && blockDistance(destination,regroup)<=radius*2
        && (!recoveryHold || offensiveAssemblySlot(destination))
        && (!frontPost.isValid() || (getMap().tileExists(destination) && getMap().getTile(destination)->isRock()))) return;
    int reactiveBudget=1;
    if (!orderBudget) orderBudget=&reactiveBudget;
    if (*orderBudget<=0 || currentGame->getPathRequestQueueSize()>150) return;
    const auto offset=SimpleArmyPolicy::rallyOffset(unit->getObjectID(),radius.lround(),[&](int x,int y) {
        const Coord p=regroup+Coord(x,y);
        return getMap().tileExists(p) && armyPlanningPassable(unit,p) && dangerAt(p)==0 && !onPlannedSite(p)
            && (!recoveryHold || offensiveAssemblySlot(p))
            && (!frontPost.isValid() || getMap().getTile(p)->isRock());
    });
    if (!offset) return;
    const Coord p=regroup+Coord(offset->first,offset->second);
    doMove2Pos(unit,p.x,p.y,false);
    --*orderBudget;
}

/**
	Set a rally / retreat location for all our military units.
	This should be near our base but within it
	The retreat mode causes all our military units to move
	to this squad rally location

*/
void QuantBot::retreatAllUnits() {

	// Set the new squad rally location
	squadRallyLocation = findSquadRallyLocation();
	squadRetreatLocation = findSquadRetreatLocation();

	// turning this off fow now
	//retreatTimer = MILLI2CYCLES(90000);

	// If no base exists yet, there is no retreat location
	if (squadRallyLocation.isValid() && squadRetreatLocation.isValid()) {
		for (const UnitBase* pUnit : getUnitList()) {
            if (honestEnemyKnowledgeActive() && !defenceOrdersAllowed(pUnit)) continue;
			if (pUnit->getOwner() == getHouse()
				&& pUnit->getItemID() != Unit_Carryall
				&& pUnit->getItemID() != Unit_Sandworm
				&& !QuantBotInternal::harvesterItem(pUnit->getItemID())
				&& pUnit->getItemID() != Unit_MCV
				&& pUnit->getItemID() != Unit_Frigate
                        && pUnit->getItemID() != Unit_Saboteur
                        && !humanControls(pUnit)) {

				doSetAttackMode(pUnit, RETREAT);
			}
		}
	}
}


/**
	In dune it is best to mass military units in one location.
	This function determines a squad leader by finding the unit with the most central location
	Amongst all of a players units.

	Rocket launchers and Ornithopters are excluded from having this role as on the
	battle field these units should always have other supporting units to work with

*/
    void QuantBot::checkAllUnits() {
    AITelemetry::PerformanceScope perfScope("ai.checkAllUnits", getGameCycleCount(), getHouse()->getHouseID());
        // Safety check: if our house is null (e.g., during game cleanup), don't check units
        if (getHouse() == nullptr) {
            return;
        }
        // Local to this invocation, built lazily by the first harvester that
        // actually reaches the candidate sweep, so the 22.6k calls that return
        // early add no work. Dies with this function; nothing persists.
        SpiceFieldCache spiceCache;

        refreshTacticalDanger();
        releaseLegacyGroundSquad();
        // The opening window is bounded: after it, ordinary regrouping owns
        // these units again.
        if (!openingDispersal.empty() && getGameCycleCount()>=openingDispersalUntil) openingDispersal.clear();
        if (!builderOnly()) squadRallyLocation = findSquadRallyLocation();
        const QuantBotConfig& config = botConfig();
        const QuantBotConfig::DifficultySettings& diffSettings = config.getSettings(static_cast<int>(difficulty));
        // Recheck active base attacks before regrouping, including units already
        // moving away. Damage callbacks alone miss newly arrived defenders.
        if (honestEnemyKnowledgeActive()) {
            for (const auto& [id, contact] : knownEnemyKnowledge().contacts)
                if (!isFlyingUnit(contact.item) && contact.armed
                    && QuantBotKnowledge::retained(contact, getGameCycleCount())
                    && QuantBotKnowledge::hostile(contact, *currentGame, getHouse()->getTeamID()))
                    if (const auto* asset = threatenedDefenceAsset(contact)) scrambleKnownContact(id, false, asset);
        } else {
        for (const auto* intruder : getUnitList()) {
            if (!intruder->isActive() || !intruder->isVisible(getHouse()->getTeamID())
                || intruder->getOwner()->getTeamID()==getHouse()->getTeamID()) continue;
            // Aircraft are handled by the rescue below instead, which does not
            // wait for them to close to weapon range first.
            if (intruder->isAFlyingUnit()) continue;
            const auto* victim=intruder->getTarget();
            // Workers count as well as buildings. A harvester being shot at
            // only reaches the damage callback while it is actually being hit;
            // this recheck answers an attacker that is still standing over it.
            const bool ownAsset=victim && victim->getOwner()==getHouse()
                && (victim->isAStructure() || QuantBotInternal::harvesterItem(victim->getItemID())
                    || victim->getItemID()==Unit_RebelHarvester);
            // The contact's own target is what scrambleUnitsAndDefend reads, so
            // this stays the same call it has always been: no extra protected
            // asset, and therefore no change to the air-strike planner.
            if (ownAsset && intruder->isInWeaponRange(victim)) scrambleUnitsAndDefend(intruder);
        }
        // A forward building can also be shelled by an enemy turret. Recheck
        // those real targets on the same cadence as mobile attackers.
        const bool campaignRefineryDefence = botConfig().force.campaignRefineryDefence && campaignEconomySupport();
        if (wholeArmyBaseDefence() || campaignRefineryDefence) for (const auto* intruder:getStructureList())
            if (intruder->isVisible(getHouse()->getTeamID()) && attackingOwnedBuilding(intruder)
                && (wholeArmyBaseDefence() || intruder->getTarget()->getItemID() == Structure_Refinery))
                scrambleUnitsAndDefend(intruder);
        }
        // Aircraft on any building we own, main base or outlying colony, on the
        // same cadence and before regrouping can claim the launchers again.
        defendStructuresFromAircraft();
        helpAttackedAlly();
        // Defence is sized on contact. No fixed reserve owns troops or prevents
        // the main body helping when a city/harvester is under attack.
        // Per building, once per pass: is any visible enemy fighter still at it?
        std::map<Uint32,bool> buildingContested;
        auto contested=[&](const ObjectBase* building) {
            const auto found=buildingContested.find(building->getObjectID());
            if (found!=buildingContested.end()) return found->second;
            const int myTeam=getHouse()->getTeamID();
            bool any=false;
            for (const auto* enemy : getUnitList()) {
                if (!enemy->getOwner() || enemy->getOwner()->getTeamID()==myTeam || enemy->getHealth()<=0
                    || !enemy->isActive() || !enemy->canAttack() || enemy->isAFlyingUnit()
                    || !enemy->isVisible(myTeam)) continue;
                if (blockDistance(enemy->getLocation(),building->getClosestPoint(enemy->getLocation())).lround()
                    <= kBaseScrambleContactTiles) { any=true; break; }
            }
            buildingContested[building->getObjectID()]=any;
            return any;
        };
        if (honestEnemyKnowledgeActive()) upkeepKnownDefence();
        else {
        for (auto it=defenceAssignments.begin();it!=defenceAssignments.end();) {
            const auto* unit=dynamic_cast<const UnitBase*>(getObject(it->first));
            const auto* target=getObject(it->second);
            // A flying contact is answered by the anti-air rescue and ends with
            // it: the engine releases any flying target beyond weapon range, so
            // the forced-transit handling below would only park the defender.
            const bool airborne=unit && target && !unit->isAFlyingUnit()
                && target->isAUnit() && target->isAFlyingUnit();
            if (unit && unit->getItemID()==Unit_Saboteur) {
                it=defenceAssignments.erase(it);
                continue;
            }
            // Scrambled to one of our buildings (scrambleWholeArmyToDefend). The
            // unit hunts; nothing here re-issues an order. It stays scrambled -
            // and so cannot be scrambled to another building - while it walks
            // there, during a launcher's spacing step, while it fights an enemy
            // it has met, and while enemies remain at that building. After that
            // it is an ordinary hunter, free to answer the next attack.
            if (target && target->isAStructure()
                && (target->getOwner()==getHouse() || alliedDefenceBuilding(target))) {
                // A VanillaCoreDefence standing post (Area Guard, not a scramble):
                // holdVanillaCoreDefence() below keeps or ends it this same pass.
                if (vanillaCoreGuardAssignment(unit) && unit->isActive() && unit->getHealth() > 0
                    && target->getHealth() > 0
                    && unitRole(unit, {UnitRole::Human, UnitRole::Repair}) == UnitRole::Free) {
                    ++it;
                    continue;
                }
                const auto* fighting=unit ? unit->getTarget() : nullptr;
                const bool onJob=unit && unit->getOwner()==getHouse() && unit->getHealth()>0
                    && baseDefenceAssignment(unit) && unit->getAttackMode()==HUNT
                    && target->getHealth()>0
                    && unitRole(unit, {UnitRole::Human, UnitRole::Repair}) == UnitRole::Free
                    && (unit->isHuntingToward() || unit->wasForced()
                        || (fighting && fighting->getHealth()>0
                            && blockDistance(unit->getLocation(),fighting->getClosestPoint(unit->getLocation())).lround()
                                <= unit->huntTowardRange())
                        || contested(target));
                if (onJob) ++it;
                else it=defenceAssignments.erase(it);
                continue;
            }
            if (!unit || unit->getOwner()!=getHouse() || unitRole(unit, {UnitRole::Human}) != UnitRole::Free
                || QuantBotInternal::ornithopterItem(unit->getItemID())
                || !target || target->getHealth()<=0 || !target->isActive()
                || target->getOwner()->getTeamID()==getHouse()->getTeamID()
                || unitRole(unit, {UnitRole::Repair}) != UnitRole::Free || unit->getAttackMode()==RETREAT
                || (airborne ? !airAttackContinues(unit,target->getObjectID())
                    : unit->getAttackMode()==HUNT || !campaignDefensiveContact(unit,target->getObjectID()))) {
                // A Hunt unit holding a hostile contact is a scramble recorded by
                // an earlier version; it is released to ordinary Hunt as well.
                if (unit && unit->getOwner()==getHouse() && unitRole(unit, {UnitRole::Human}) == UnitRole::Free
                    && unit->getAttackMode()==AREAGUARD) {
                    if (airborne && unitRole(unit, {UnitRole::Repair}) == UnitRole::Free
                        && unit->getAttackMode()==AREAGUARD)
                        doMove2Pos(unit,unit->getX(),unit->getY(),false);
                    // The emergency is over. Dropping the forced order hands
                    // target selection back to the engine.
                    else const_cast<UnitBase*>(unit)->setForced(false);
                    // A temporary post borrows an already-dispatched launcher.
                    // Restore that mission when the contact ends; newly produced
                    // home reserves still wait for the normal readiness gate.
                    if (wholeArmyBaseDefence() && unit->isActive() && unit->getHealth() > 0
                        && (unit->getItemID()==Unit_Launcher || unit->getItemID()==Unit_EliteLauncher)
                        && unit->getAttackMode()==AREAGUARD
                        && unitRole(unit, {UnitRole::Wave}) == UnitRole::Wave
                        && !ArmyPosturePolicy::holdsReinforcementsAtHome(armyPosture)
                        && !localSquadWithdraw && unitRole(unit, {UnitRole::Repair}) == UnitRole::Free) {
                        doSetAttackMode(unit,HUNT);
                        traceDecision("launcher_wave_resumed",AITelemetry::Record()
                            .set("unit",unit->getObjectID()).set("ended_contact",it->second));
                    }
                }
                it=defenceAssignments.erase(it);
            } else if (airborne) {
                // Fire whenever the aircraft comes inside weapon range, and
                // otherwise leave the approach chosen for this rescue running.
                if (unit->isInWeaponRange(target) && unit->getTarget()!=target)
                    doAttackObject(unit,target,true);
                ++it;
            } else {
                // Keep the original contact during travel. On arrival restore
                // ordinary target selection and kiting within this district.
                if (unit->isInAttackRange(target)) {
                    const_cast<UnitBase*>(unit)->setForced(false);
                    // Retain the anchored self-defense permission until the
                    // attacker dies or leaves; wave enforcement runs each tick.
                    if (unit->getTarget()!=target) doAttackObject(unit,target,false);
                    ++it;
                } else {
                    if (unit->getTarget()!=target || !unit->wasForced())
                        doAttackObject(unit,target,true);
                    ++it;
                }
            }
        }
        }
        if (config.force.vanillaCoreDefence) holdVanillaCoreDefence(surveyVanillaCoreDefence());
        releaseExhaustedArmyRepairs();
        // Recall the tracked wave before ordinary regrouping claims its members.
        // Its own budget, separate from the four reactive rally orders, because a
        // withdrawal that moves four units per pass cannot bring a large army
        // home: the configured budget plus the fair cursor is what bounds this.
        if (recoveryActive()) {
            int recallBudget = std::max(0, botConfig().recovery.recallOrdersPerPass);
            applyArmyPosture(recallBudget);
            // A threatened colony gets its finite reserve from what the recall
            // did not need, so colony defence can never outbid a withdrawal and
            // the two together stay inside one configured order budget.
            assignColonyGuards(recallBudget);
        }
        // Hunt parties (Blob waves) after the recall: a recall dissolves them.
        updateHuntParties();
        // Force concentration (test-only candidates, docs/formations.md "Concentrating force").
        concentrateForces();
        // Mass Carryall manoeuvres (default off; docs/formations.md, "Mass Carryall manoeuvres").
        updateAirlift();
        // Test-only harvester raids (docs/ai-play-styles.md; none in a real game).
        updateStyleRaiders();
        const bool preserving = retreatPreserveActive();
        int preserveOrdersRemaining = preserving ? std::max(0, config.recovery.recallOrdersPerPass) : 0;
        const HarvesterRaidPlan harvesterRaid = planHarvesterRaid();
        // SpiceBloomHarvest (default OFF; docs/ai-scenario-matrix.md, "Spice bloom harvest"): at
        // most one idle ranged unit sent to burst a useful bloom, before the rally claims it.
        updateSpiceBloomHarvest(harvesterRaid);
        int rallyOrdersRemaining=4;
        // Campaign helper tactics (default off, QuantBotConfig.h): each pass flag tests its
        // switch first, so with the switch off none of their functions runs.
        const bool helperLeash = config.force.campaignHelperDefenceLeash > 0 && campaignEconomySupport();
        const bool helperFocusFire = config.force.campaignHelperFocusFire && campaignEconomySupport();
        const bool helperSingleTarget = config.force.campaignHelperSingleTarget && campaignEconomySupport();
        int combatCount=0;
        for (const auto* unit:getUnitList()) if (unit->getOwner()==getHouse() && unit->isActive()
            && unit->isAGroundUnit() && unit->canAttack()) ++combatCount;
        int rallyRadius=3;
        if (recoveryActive()) rallyRadius=armyAssemblyRadius();
        else while (rallyRadius*rallyRadius*2<std::max(1,combatCount)) ++rallyRadius;
        for (auto it=defenceResponseCycles.begin();it!=defenceResponseCycles.end();)
            if (getGameCycleCount()-it->second>MILLI2CYCLES(config.force.campaignHelperCounterAttack > 0
                && campaignEconomySupport() ? 90000 : 30000)) it=defenceResponseCycles.erase(it); else ++it;
        // Use rally location instead of squad center to avoid constant destination changes
        Coord squadCenterLocation = squadRallyLocation;
        if(!builderOnly()) {
            tryLaunchOrnithopterStrike(diffSettings, config);
        }

        // Bundling (B, docs/formations.md "Concentrating force"; on by default): once the house
        // could attack, the idle reserve gathers at the forward rally (with O: or the army's
        // centre of mass, whichever is closer); below that it keeps to the home rally. With
        // StrikeStaging the reserve is the strike's pool: it gathers at the home staging point
        // from the first unit on, so new units join it as they are built.
        const bool bundling=forceVariant(kForceBundle) && (strikeStaging() || bundleArmyReady());
        int bundleTiles=0;
        std::vector<BundleWalker> bundleWalkers;
        if (bundling) {
            int64_t sx=0, sy=0, n=0, reserve=0;
            for (const auto* unit:getUnitList()) {
                if (unit->getOwner()!=getHouse() || !unit->isActive() || !unit->isAGroundUnit() || !unit->canAttack()
                    || !QuantBotInternal::mobileCombatItem(unit->getItemID())) continue;
                sx+=unit->getLocation().x; sy+=unit->getLocation().y; ++n;
                if (unit->getAttackMode()!=HUNT) ++reserve;
            }
            // A strike's pool gathers at home, never at the army's centre of mass out in the field.
            bundleCentre=forceVariant(kForceBundleOld) && !strikeStaging() && n>0 ? Coord(int(sx/n),int(sy/n)) : Coord::Invalid();
            bundleTiles=ForceConcentrationPolicy::bundleRadius(int(reserve));
            // The whole reserve stands beside the point, out of our own base (docs/formations.md,
            // "Free-for-all: the army deploys").
            forwardBundlePoint(ForceConcentrationPolicy::bundleClearance(bundleTiles));
        }
        for (const UnitBase* pUnit : getUnitList()) {
            // Safety check: skip null units (can happen during unit destruction)
            if (pUnit == nullptr) {
                continue;
            }
            if (honestEnemyKnowledgeActive()
                && (pUnit->getOwner()!=getHouse() || !defenceOrdersAllowed(pUnit))) continue;

            // Palace saboteurs already hunt autonomously. No tactical or army
            // controller may replace their orders, including forced orders.
            if (pUnit->getItemID()==Unit_Saboteur) continue;
            if (ModManager::instance().isTornieFamilyContentActive() && pUnit->getAttackMode() == SABOTAGE) continue;
            if (pUnit->getOwner()==getHouse() && unitRole(pUnit, {UnitRole::Human}) != UnitRole::Free) continue;
            // The Fremen Palace worm has a controller of its own; a wild worm has none here.
            if (pUnit->getItemID()==Unit_Sandworm) {
                if (pUnit->getOwner()==getHouse()) managePalaceWorm(static_cast<const Sandworm*>(pUnit));
                continue;
            }
            // A captured Devastator is worth exactly one thing, so arm it at the first scan
            // that sees it - ahead of kiting, campaign holds, rally, escort and every other
            // role early return that would otherwise keep deferring the order. Support mode
            // and campaign waves manage their own units the same way. Human-controlled units
            // were released on the line above and are never armed automatically.
            if (pUnit->getOwner() == getHouse() && pUnit->isActive()
                && pUnit->getItemID() == Unit_Devastator
                && pUnit->getDeviationEpisode().credits()) {
                const auto* pDevastator = static_cast<const Devastator*>(pUnit);
                // Re-ordering never restarts the running fuse; skip the order once it is lit.
                if (!pDevastator->isArmedToDevastate()) {
                    doStartDevastate(pDevastator);
                    doSetAttackMode(pDevastator, HUNT);
                    traceDecision("captured_devastator_armed", AITelemetry::Record()
                        .set("unit", pUnit->getObjectID())
                        .set("original_house", pUnit->getOriginalHouseID())
                        .set("support_mode", builderOnly())
                        .set("health", pUnit->getHealth().lround()));
                }
                continue;
            }
            // Preservation outranks launcher micro, raiders and engine Hunt.
            // Existing repair/withdrawal orders are retained without resubmission.
            if (preserving && preserveCombatUnit(pUnit, preserveOrdersRemaining, rallyRadius)) continue;
            // One exception for a hunting launcher: an enemy that is already
            // too close is backed away from, by one short step, so the launcher
            // fights at its own range again. Hunt, tracked membership and engine
            // target acquisition are all kept.
            if (escapeCloseThreatWhileHunting(pUnit)) continue;
            if ((styleRaiders.count(pUnit->getObjectID()) || duelOpeningRaider(pUnit)) && raidWithStyle(pUnit)) continue;
            if (harvesterRaid.ready() && harvesterRaid.contains(pUnit) && pUnit->getAttackMode() != RETREAT
                && unitRole(pUnit, {UnitRole::Repair, UnitRole::BaseDefence, UnitRole::LiveDefence,
                                   UnitRole::Defence}) == UnitRole::Free) {
                const bool honest = honestEnemyKnowledgeActive();
                const auto* target = getObject(harvesterRaid.target.id);
                // Only a fresh sighting authorizes an object attack. Otherwise
                // the remembered footprint directs a move/reconnaissance trip.
                if (target && (honest ? currentlyObserves(target, getHouse()->getTeamID())
                                      : target->isVisible(getHouse()->getTeamID()))) {
                    if (pUnit->getTarget() != target || !pUnit->wasForced()) {
                        doSetAttackMode(pUnit, AREAGUARD);
                        doAttackObject(pUnit, target, true);
                        ++forceStats.raidOrders;
                        traceDecision("harvester_raid_order", AITelemetry::Record()
                            .set("unit", pUnit->getObjectID()).set("target", harvesterRaid.target.id)
                            .set("target_house", harvesterRaid.target.owner).set("target_item", harvesterRaid.target.item)
                            .set("level", config.force.harvesterRaidLevel).set("members", harvesterRaid.count));
                    }
                } else {
                    const Coord destination = honest ? harvesterRaid.targetPoint(pUnit->getLocation())
                        : target->getClosestPoint(pUnit->getLocation());
                    if (pUnit->getDestination() != destination || !pUnit->wasForced()) {
                        doSetAttackMode(pUnit, AREAGUARD);
                        doMove2Pos(pUnit, destination.x, destination.y, true);
                    }
                }
                continue;
            }
            // CampaignHelperDefenceLeash: a home troop does not chase beyond the leash.
            if (helperLeash && campaignHelperLeash(pUnit, rallyRadius, rallyOrdersRemaining)) continue;
            // CampaignHelperFocusFire: a troop shooting at a hostile unit switches to a Deviator,
            // Sonic Tank or Launcher close by, at most once per 2 game seconds.
            if (helperFocusFire && pUnit->getOwner()==getHouse() && pUnit->isAGroundUnit() && pUnit->isActive()
                && pUnit->isRespondable() && rallyOrdersRemaining>0 && campaignCombatUnit(pUnit)
                && campaignHelperOrderSlot(pUnit, 2000)
                && unitRole(pUnit, {UnitRole::Human, UnitRole::Repair}) == UnitRole::Free) {
                const bool honest = honestEnemyKnowledgeActive();
                if (honest && !defenceOrdersAllowed(pUnit)) continue;
                const auto* mission = honest ? currentGame->getQuantBotMissionAuthority().find(pUnit->getObjectID()) : nullptr;
                const auto* known = mission ? defenceContact(mission->target) : nullptr;
                const auto* target = honest ? (known ? observedDefenceTarget(*known) : nullptr) : pUnit->getTarget();
                if (target && target->isAUnit() && !target->isAFlyingUnit() && target->getHealth()>0
                    && target->getOwner() && target->getOwner()->getTeamID()!=getHouse()->getTeamID())
                    if (const auto* victim = campaignHelperPriorityTarget(pUnit,
                            campaignHelperPriorityRank(target->getItemID()))) {
                        doAttackObject(pUnit, victim, !pUnit->isInWeaponRange(victim));
                        // A defender keeps the contact it was sent to; the new victim becomes it.
                        if (const auto assigned = defenceAssignments.find(pUnit->getObjectID());
                            assigned != defenceAssignments.end()) {
                            if (honest) {
                                if (const auto* contact = defenceContact(assigned->second); contact && !contact->structure)
                                    assigned->second = victim->getObjectID();
                            } else if (const auto* contact = getObject(assigned->second); contact && contact->isAUnit())
                                assigned->second = victim->getObjectID();
                        }
                        --rallyOrdersRemaining;
                        traceDecision("helper_focus_fire", AITelemetry::Record().set("unit", pUnit->getObjectID())
                            .set("target", victim->getObjectID()).set("target_item", victim->getItemID())
                            .set("replaced", target->getObjectID()).set("reason", "upkeep")
                            .set("hunting", pUnit->getAttackMode()==HUNT));
                        continue;
                    }
            }
            // CampaignHelperSingleTarget: a wave troop on another enemy house's building hunts its
            // way to the chosen house's nearest building, at most once per 5 game seconds, and
            // never while a hostile unit is in its weapon range or shooting at it.
            if (helperSingleTarget && pUnit->getOwner()==getHouse() && pUnit->getAttackMode()==HUNT
                && pUnit->isAGroundUnit() && pUnit->isActive() && pUnit->isRespondable() && rallyOrdersRemaining>0
                && campaignCombatUnit(pUnit) && campaignHelperOrderSlot(pUnit, 5000)
                && unitRole(pUnit, {UnitRole::Human, UnitRole::Repair}) == UnitRole::Free) {
                const bool honest = honestEnemyKnowledgeActive();
                const auto* target = honest ? observedArmyTarget(pUnit) : pUnit->getTarget();
                const int team = getHouse()->getTeamID();
                const int house = target && target->isAStructure() && target->getOwner()
                    && target->getOwner()->getTeamID()!=team ? campaignHelperTargetHouse(pUnit) : -1;
                if (house >= 0 && target->getOwner()->getHouseID()!=house) {
                    bool engaged = false;
                    for (const auto* enemy : getUnitList()) {
                        if (honest && !currentlyObserves(enemy,team)) continue;
                        if (!enemy->getOwner() || enemy->getOwner()->getTeamID()==team || enemy->getHealth()<=0
                            || !enemy->isActive()) continue;
                        if ((enemy->isVisible(team) && pUnit->isInWeaponRange(enemy))
                            || (honest ? enemy->canAttack() && enemy->isInWeaponRange(pUnit) : enemy->getTarget()==pUnit)) {
                            engaged = true;
                            break;
                        }
                    }
                    if (!engaged && honest) {
                        const auto* goal = knownOffensiveObjective(pUnit,-1,house);
                        if (goal && advanceKnownObjective(pUnit,goal)) { --rallyOrdersRemaining; continue; }
                    } else if (!engaged)
                        if (const auto* goal = campaignHelperTargetStructure(pUnit, house)) {
                            const Coord at = goal->getClosestPoint(pUnit->getLocation());
                            traceDecision("helper_single_target", AITelemetry::Record().set("unit", pUnit->getObjectID())
                                .set("from_house", target->getOwner()->getHouseID()).set("to_house", house)
                                .set("goal", goal->getObjectID()));
                            doHuntToward(pUnit, at.x, at.y);
                            --rallyOrdersRemaining;
                            continue;
                        }
                }
            }
            // Dispatched Custom attackers belong to engine Hunt. Ordinary
            // scans cannot kite them, assign prey, crush targets or regroup them.
            // Repair and emergency defence were handled before this point.
            if (engineHuntAttack(pUnit) && unitRole(pUnit, {UnitRole::Repair}) == UnitRole::Free) continue;
            // A hunt party's members belong to their party (gathering, waiting for the rear,
            // reforming or falling back): no rally, kiting or prey assignment re-orders them.
            if (pUnit->getOwner() == getHouse() && huntPartyOf(pUnit->getObjectID())
                && unitRole(pUnit, {UnitRole::Repair}) == UnitRole::Free) continue;
            // A defender mustering for a base attack belongs to its muster, a split wave's
            // group to its split.
            if (pUnit->getOwner() == getHouse() && forceHeld(pUnit->getObjectID())) continue;
            // Combat spacing applies to defenders and escorts too, before their
            // strategic-role early return. Guard orders already leave targets alone.
            if (!builderOnly() && pUnit->getOwner() == getHouse()
                && (pUnit->getItemID() == Unit_Launcher || pUnit->getItemID() == Unit_Deviator)) {
                const auto* target = honestEnemyKnowledgeActive() ? observedArmyTarget(pUnit) : pUnit->getTarget();
                const int range = currentGame->objectData.data[pUnit->getItemID()][getHouse()->getHouseID()].weaponrange;
                if (target && target->canAttack(pUnit) && QuantBotBuildPolicy::needsKiting(
                        blockDistance(pUnit->getLocation(), target->getLocation()).lround(), range,
                        difficulty == Difficulty::Easy, target->isAUnit() && !static_cast<const UnitBase*>(target)->isAFlyingUnit())) {
                    kiteAwayFromThreat(pUnit, target, range);
                    continue;
                }
            }
            // A saved stationary core post owns its local Area Guard attack and
            // movement, not a new formation. Emergency and repair ran first.
            if (vanillaCoreGuardAssignment(pUnit)) continue;

            // Colonist escorts stay beside their MCV, ahead of rally, raids,
            // prey assignment and every other role below.
            if (!builderOnly() && escortColonist(pUnit)) continue;

            if (campaignControlsUnit(pUnit)) continue;

            if (!builderOnly() && pUnit->getOwner() == getHouse() && pUnit->isAGroundUnit()
                && pUnit->isRespondable() && pUnit->isActive()
                && QuantBotBuildPolicy::isLightRaider(pUnit->getItemID())) {
                // Repair reservations and promised pickups keep their owner:
                // periodic raider micro must not cancel a service the damage
                // callback already leaves alone.
                if (config.force.respectServiceOwnership
                    && (unitRole(pUnit, {UnitRole::Repair}) != UnitRole::Free
                        || static_cast<const GroundUnit*>(pUnit)->isAwaitingPickup())) continue;
                if (const UnitBase* tank = findThreateningTank(pUnit)) {
                    // A short dodge does not release an offensive slot. Keep
                    // custom hunters in their wave just like artillery kiting.
                    if (campaignPolicyApplies() || pUnit->getAttackMode()!=HUNT)
                        doSetAttackMode(pUnit, AREAGUARD);
                    kiteAwayFromThreat(pUnit, tank, tank->getWeaponRange() + 2);
                    traceDecision("light_raider_evade", AITelemetry::Record().set("unit", pUnit->getObjectID())
                        .set("threat", tank->getObjectID()).set("reason", honestEnemyKnowledgeActive()
                            ? "observed_tank_in_range" : "tank_targeting_in_range")
                        .set("distance", blockDistance(pUnit->getLocation(), tank->getLocation()).lround())
                        .set("desired_range", tank->getWeaponRange() + 2));
                    continue;
                }
                if (!pUnit->wasForced() && pUnit->getAttackMode() == HUNT
                    && !(isCampaignEnemy() && difficulty<=Difficulty::Medium)) {
                    if (const UnitBase* prey = findLightRaiderTarget(pUnit);
                        prey && prey != pUnit->getTarget()) {
                        doAttackObject(pUnit, prey, false);
                        traceDecision("light_raider_target", AITelemetry::Record().set("unit", pUnit->getObjectID())
                            .set("target", prey->getObjectID()).set("target_item", prey->getItemID())
                            .set("distance", blockDistance(pUnit->getLocation(), prey->getLocation()).lround()));
                    }
                }
            }

            // CampaignHelperRockHold 2 and 3: a support troop whose Area Guard target is a sandworm
            // is called back to the rock instead of following the worm onto the sand.
            // The switch is tested first: getTarget() resolves the unit's target pointer and
            // clears one whose object is gone, which must not happen while the switch is off.
            const auto* rockTarget = pUnit->getOwner()==getHouse() && campaignRockHoldApplies(pUnit,true)
                ? (honestEnemyKnowledgeActive() ? observedArmyTarget(pUnit) : pUnit->getTarget()) : nullptr;
            if (rockTarget && rockTarget->getItemID() == Unit_Sandworm
                && pUnit->isRespondable() && pUnit->isActive() && pUnit->canAttack()
                && !QuantBotInternal::harvesterItem(pUnit->getItemID()) && pUnit->getItemID() != Unit_Saboteur
                && unitRole(pUnit, {UnitRole::Human, UnitRole::Repair}) == UnitRole::Free) {
                const Coord anchor = findBaseCentre(getHouse()->getHouseID());
                if (anchor.isValid()) {
                    holdOnCampaignRock(pUnit, anchor, rallyRadius, nullptr, true);
                    continue;
                }
            }
            if (bundling && pUnit->getOwner() == getHouse() && pUnit->isAGroundUnit()
                && pUnit->isRespondable() && pUnit->isActive() && pUnit->canAttack()
                && !QuantBotInternal::harvesterItem(pUnit->getItemID()) && pUnit->getItemID() != Unit_Saboteur
                && unitRole(pUnit, {UnitRole::Repair}) == UnitRole::Free && !pUnit->hasATarget() && !pUnit->wasForced()
                && pUnit->getAttackMode() != HUNT && pUnit->getAttackMode() != RETREAT
                && bundleUnit(pUnit,bundleTiles,bundleWalkers)) continue;
            if (!builderOnly() && pUnit->getOwner() == getHouse() && pUnit->isAGroundUnit()
                && pUnit->isRespondable() && pUnit->isActive() && pUnit->canAttack()
                && !QuantBotInternal::harvesterItem(pUnit->getItemID()) && pUnit->getItemID() != Unit_Saboteur
                && unitRole(pUnit, {UnitRole::Repair}) == UnitRole::Free && !pUnit->hasATarget() && !pUnit->wasForced()
                && pUnit->getAttackMode() != HUNT && pUnit->getAttackMode() != RETREAT
                && squadRallyLocation.isValid()) {
                moveToOptimalSquadPosition(pUnit,rallyRadius,&rallyOrdersRemaining);
                continue;
            }

            // Safety check: skip units with invalid owner
            if (pUnit->getOwner() == nullptr) {
                continue;
            }

		if (pUnit->getOwner() == getHouse()) {
                switch (pUnit->getItemID()) {
                case Unit_MCV: {
                    // A Fighter never deploys or relocates base vehicles.
                    if (fighterOnly() || !campaignPermitsStructure(Structure_ConstructionYard)) break;
                    const MCV* pMCV = static_cast<const MCV*>(pUnit);
                    if (pMCV != nullptr) manageMcv(pMCV);
                    // doDeploy() inside manageMcv() places a construction yard
                    // immediately, which can cover spice. Conservatively drop the
                    // shared membership list rather than reason about the
                    // footprint; deploys are rare and the rebuild is one scan.
                    if (spiceCache.valid) { spiceCache.valid = false; ++spiceCache.invalidations; }
                } break;

                case Unit_CapacityHarvester:
                case Unit_FastHarvester:
                case Unit_Harvester: {
                    const Harvester* pHarvester = static_cast<const Harvester*>(pUnit);
                    if(pHarvester != nullptr && pHarvester->isActive()) {
                        if (manageHarvesterSafety(pHarvester,&spiceCache)) break;
                        // A Fighter only keeps harvesters out of danger; their routine is the builder's.
                        if (fighterOnly()) break;
                        // Existing check for early return with half spice
						if(getAIRefineryBays() < 4
							&& getHouse()->getCredits() < 1000
                            && pHarvester->getAmountOfSpice() >= pHarvester->getSpiceCapacity()/2) {
                            doReturn(pHarvester);
                        }
                        // CampaignHelperEarlyUnload (default off): until its fourth refinery is
                        // built, the support house banks partial loads so the next refinery is
                        // funded sooner. Only a worker harvesting or standing idle in the field;
                        // returning, carried, awaiting pickup and human-ordered ones keep their
                        // orders. The switch is tested first, before any call.
                        if (botConfig().force.campaignHelperEarlyUnload > 0 && campaignEconomySupport()
                            && getHouse()->getNumItems(Structure_Refinery) > 0
                            && getHouse()->getNumItems(Structure_Refinery) < 4
                            && !pHarvester->isReturning() && !pHarvester->isPickedUp()
                            && !pHarvester->isAwaitingPickup() && !pHarvester->wasForced()
                            && (pHarvester->isHarvesting() || !pHarvester->isMoving())
                            && pHarvester->getAmountOfSpice() > 0
                            && pHarvester->getAmountOfSpice() * 100
                                >= pHarvester->getSpiceCapacity() * botConfig().force.campaignHelperEarlyUnload
                            && unitRole(pHarvester, {UnitRole::Human}) == UnitRole::Free) {
                            doReturn(pHarvester);
                        }

                        // Check if harvester is stuck: not moving for extended period
                        // (Regardless of what it THINKS it's doing - harvesting/returning/idle)
                        bool isMoving = pHarvester->isMoving();

                        if(!isMoving) {
                            // Harvester is not moving - increment stuck counter
                            idleHarvesterCounters[pHarvester->getObjectID()]++;
                            harvesterMovingCounters[pHarvester->getObjectID()] = 0; // Reset moving counter

                            // 10 seconds at 60 fps = 600 game cycles
                            if(idleHarvesterCounters[pHarvester->getObjectID()] >= 600) {
                                // Harvester has been stuck for 10 seconds - take action based on spice level
                                FixPoint spiceAmount = pHarvester->getAmountOfSpice();

                                // If harvester has significant spice (>300 or >40% full), tell it to return
                                if(spiceAmount > 300 || spiceAmount > (HARVESTERMAXSPICE * 2) / 5) {
                                    SDL_Log("RESETTING STUCK HARVESTER: id=%d stuck for 10s with spice=%.1f - forcing RETURN", 
                                        pHarvester->getObjectID(), spiceAmount.toFloat());
                                    doReturn(pHarvester);
                                } else {
                                    // Low/no spice - reset to harvest mode
                                    SDL_Log("RESETTING STUCK HARVESTER: id=%d stuck for 10s with spice=%.1f - resetting to HARVEST", 
                                        pHarvester->getObjectID(), spiceAmount.toFloat());
                                    doSetAttackMode(pHarvester, HARVEST);
                                }
                                idleHarvesterCounters[pHarvester->getObjectID()] = 0; // Reset counter
                            }
                        } else {
                            // Harvester is moving - increment moving counter
                            harvesterMovingCounters[pHarvester->getObjectID()]++;

                            // Only reset stuck counter if continuously moving for 30+ cycles (0.5 seconds)
                            // This ignores brief jitter/animation frames
                            if(harvesterMovingCounters[pHarvester->getObjectID()] >= 30) {
                                if(idleHarvesterCounters[pHarvester->getObjectID()] > 0) {
                                    idleHarvesterCounters[pHarvester->getObjectID()] = 0;
                                }
                            }
                        }
                    }
                } break;

                case Unit_Carryall: {
                } break;

                case Unit_Frigate: {
                } break;

                case Unit_Sandworm: {
                } break;

                case Unit_EliteOrnithopter:
                case Unit_Ornithopter: {
                    // Safe strike/defence planner owns targeting and patrol locations.
                } break;

                default: {
                    if (builderOnly()) {
                        break;
                    }

                    int squadRadius = lround(FixPoint::sqrt(getHouse()->getNumUnits()
                        - getAIHarvesterCount()
                        - getHouse()->getNumItems(Unit_Carryall)
                        - getHouse()->getNumItems(Unit_Ornithopter)
                        - (ModManager::instance().isTornieFamilyContentActive()
                            ? getHouse()->getNumItems(Unit_EliteOrnithopter) : 0)
                        - getHouse()->getNumItems(Unit_Sandworm)
                        - getHouse()->getNumItems(Unit_MCV))) + 1;

                    // Safety check: ensure owner is valid before comparing
                    if (pUnit->getOwner() != nullptr && pUnit->getOwner()->getHouseID() != pUnit->getOriginalHouseID()) {
                        // Captured Devastators are armed centrally above, before any role or
                        // rally early return can divert them, so they never reach this switch.
                        if (QuantBotInternal::harvesterItem(pUnit->getItemID())) {
                            const Harvester* pHarvester = static_cast<const Harvester*>(pUnit);
                            if (pHarvester->getAmountOfSpice() >= pHarvester->getSpiceCapacity() / 5) {
                                doReturn(pHarvester);
                            }
                            else {
                                    doMove2Pos(pUnit, squadCenterLocation.x, squadCenterLocation.y, true);
                            }
                        }
                        else {
                            // Send deviated unit to squad centre with tight radius (force movement)
                            if (pUnit->getAttackMode() != AREAGUARD) {
                                doSetAttackMode(pUnit, AREAGUARD);
                            }

                            // Use small radius (2 tiles) to ensure deviated units actually move to squad
                            moveToOptimalSquadPosition(pUnit, 2,&rallyOrdersRemaining);
                        }
                    }
                    else if (!QuantBotInternal::ornithopterItem(pUnit->getItemID()) && pUnit->getItemID() != Unit_Saboteur && pUnit->getAttackMode() != HUNT && !pUnit->hasATarget() && !pUnit->wasForced()) {
                        if (pUnit->getAttackMode() == AREAGUARD && squadCenterLocation.isValid() && (gameMode != GameMode::Campaign)) {
							if (!pUnit->hasATarget()) {
                                // Move to optimal position (closer of squad center or rally point, only if outside radius)
                                moveToOptimalSquadPosition(pUnit, squadRadius,&rallyOrdersRemaining);
                            }
                        }
                        else if (pUnit->getAttackMode() == RETREAT) {
                            if (!pUnit->wasForced()) {
                                if (pUnit->getHealth() < pUnit->getMaxHealth() && !declinesUnfundedRepair(pUnit)) {
                                    doRepair(pUnit);
                                }
                                // Move to optimal position (closer of squad center or rally point, only if outside radius)
                                moveToOptimalSquadPosition(pUnit, squadRadius + 2,&rallyOrdersRemaining);
                            }

                            // Check if we've reached the retreat position. An
                            // attack centroid is not a place to end a retreat.
                            Coord actualSquadCenter = findSquadCenter(getHouse()->getHouseID(),
                                campaignPolicyApplies() || gameMode!=GameMode::Custom
                                || !raidShareDifficulty());
                            FixPoint distToSquadCenter = actualSquadCenter.isValid() ? 
                                blockDistance(pUnit->getLocation(), actualSquadCenter) : FixPt_MAX;
                            FixPoint distToRallyPoint = squadRallyLocation.isValid() ? 
                                blockDistance(pUnit->getLocation(), squadRallyLocation) : FixPt_MAX;

                            // If within radius of either, we've finished retreating
                            if (distToSquadCenter <= squadRadius + 2 || distToRallyPoint <= squadRadius + 2) {
                                // We have finished retreating back to the rally point
                                doSetAttackMode(pUnit, AREAGUARD);
                            }
                        }
                        else if (pUnit->isActive() && pUnit->getAttackMode() == GUARD
                            && ((pUnit->getDestination() != squadRallyLocation) || (blockDistance(pUnit->getLocation(), squadRallyLocation) <= squadRadius))) {
                            // Hidden garrison/transport occupants cannot accept this order.
                            // Player rejects them without changing GUARD; retrying only floods
                            // the log. Keep all valid active-unit decisions unchanged.
                            logDebug("UNIT GUARD->AREAGUARD: %s at (%d,%d)", 
                                getItemNameByID(pUnit->getItemID()).c_str(), 
                                pUnit->getLocation().x, pUnit->getLocation().y);
                            doSetAttackMode(pUnit, AREAGUARD);
                        }
                    }
                } break;
            }
        }
    }
    // The pass's bundle orders, farthest first: the same units whatever the list order.
    if (bundling) orderBundleWalkers(bundleWalkers,bundleTiles);
    huntResidualAircraft();
    AITelemetry::log().performance(getGameCycleCount(),getHouse()->getHouseID(),
        "ai.spice_list.builds",static_cast<int64_t>(spiceCache.builds),-1,false);
    AITelemetry::log().performance(getGameCycleCount(),getHouse()->getHouseID(),
        "ai.spice_list.hits",static_cast<int64_t>(spiceCache.hits),-1,false);
    AITelemetry::log().performance(getGameCycleCount(),getHouse()->getHouseID(),
        "ai.spice_list.invalidations",static_cast<int64_t>(spiceCache.invalidations),-1,false);
}
