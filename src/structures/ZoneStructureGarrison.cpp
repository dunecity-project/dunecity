/*
 *  This file is part of Dune Legacy.
 *
 *  Dune Legacy is free software: you can redistribute it and/or modify
 *  it under the terms of the GNU General Public License as published by
 *  the Free Software Foundation, either version 2 of the License, or
 *  (at your option) any later version.
 */

// Zone Garrisons (docs/zone-garrisons.md): Soldiers and Troopers sent with the capture order
// occupy Residential, Commercial and Industrial zones. Inside they are hidden like a Carryall's
// cargo and fire out with their own weapons; an enemy zone they walk into becomes their house's.

#include <structures/ZoneStructure.h>

#include <globals.h>
#include <Game.h>
#include <House.h>
#include <Map.h>
#include <SpatialGrid.h>
#include <Tile.h>
#include <ScreenBorder.h>
#include <Achievements/AchievementEvents.h>
#include <dunecity/ZoneGarrisonPolicy.h>
#include <FileClasses/TextManager.h>
#include <FileClasses/GFXManager.h>
#include <HighResBuildingDamage.h>
#include <misc/MegaDriveGraphics.h>
#include <misc/SDL2pp.h>
#include <players/AIDecisionLog.h>
#include <units/UnitBase.h>

#include <algorithm>
#include <array>
#include <cmath>

namespace {

UnitBase* occupantUnit(Uint32 objectID) {
    return dynamic_cast<UnitBase*>(currentGame->getObjectManager().getObject(objectID));
}

bool canExitGarrisonAt(const UnitBase& unit, int x, int y) {
    if(!unit.canPathThrough(x, y) || !unit.canPass(x, y)) return false;
    const Tile* tile = currentGameMap->getTile(x, y);
    return !tile->isSpiceBloom() && !tile->isSpecialBloom();
}

/// The house of the first live soldier of OCCUPANTS, or -1.
int getGarrisonHouseID(const std::vector<Uint32>& occupants) {
    for(const Uint32 id : occupants) {
        if(const UnitBase* unit = occupantUnit(id)) return unit->getOwner()->getHouseID();
    }
    return -1;
}

} // namespace

bool ZoneStructure::garrisonsEnabled() {
    return currentGame != nullptr && currentGame->isCitySimEnabled()
        && currentGame->getGameInitSettings().getGameOptions().garrisoningAndCapturing;
}

bool ZoneStructure::garrisonOrderAvailable(const ObjectBase* unit) {
    return unit != nullptr && unit->isAUnit() && garrisonsEnabled()
        && static_cast<const UnitBase*>(unit)->canCaptureStructures();
}

int ZoneStructure::getGarrisonCapacity() const {
    if(civicOverlay_ == CivicOverlay::Hospital) return 0;
    if(currentGameMap == nullptr || !currentGameMap->tileExists(location)) return 0;
    return DuneCity::ZoneGarrison::capacityForDensity(
        currentGameMap->getTile(location)->getCityZoneDensity());
}


const House* ZoneStructure::getGarrisonHouse() const {
    for(const Uint32 id : garrison_) {
        if(const UnitBase* unit = occupantUnit(id)) return unit->getOwner();
    }
    return nullptr;
}

bool ZoneStructure::mayCaptureWithoutGarrison(const UnitBase* unit) const {
    return garrisonsEnabled() && unit != nullptr && owner != nullptr && isActive() && getHealth() > 0
        && currentGameMap != nullptr && currentGameMap->tileExists(location)
        && unit->isActive() && unit->getHealth() > 0 && unit->canCaptureStructures()
        && !isGarrisoned() && getGarrisonCapacity() == 0
        && owner->getTeamID() != unit->getOwner()->getTeamID();
}

bool ZoneStructure::captureWithoutGarrison(UnitBase* unit) {
    if(!mayCaptureWithoutGarrison(unit) || unit->getLocation().isInvalid()
       || blockDistance(unit->getLocation(), getClosestPoint(unit->getLocation()))
            > DuneCity::ZoneGarrison::kEntryDistance) return false;
    const int previousHouse = owner->getHouseID();
    transferOwnership(unit->getOwner());
    if(owner != unit->getOwner()) return false;
    // There is no occupying crew to return this permanent capture when a soldier leaves.
    garrisonOriginalOwner_ = -1;
    unit->doMove2Pos(unit->getLocation(), false);
    SDL_Log("ZONE_GARRISON: event=captured_outside house=%d unit=%u item=%d zone=%u previous_house=%d occupants=0 cycle=%u",
            owner->getHouseID(), unit->getObjectID(), unit->getItemID(), objectID, previousHouse,
            currentGame->getGameCycleCount());
    if(AITelemetry::log().enabled())
        AITelemetry::log().write(currentGame->getGameCycleCount(), owner->getHouseID(), -1,
            "zone_captured_outside", AITelemetry::Record().set("zone", objectID).set("unit", unit->getObjectID())
                .set("unit_item", unit->getItemID()).set("previous_house", previousHouse).set("occupants", 0));
    return true;
}

bool ZoneStructure::mayEnterGarrison(const UnitBase* unit) const {
    if(!garrisonsEnabled() || unit == nullptr || owner == nullptr || getHealth() <= 0
       || !unit->isActive() || unit->getHealth() <= 0 || !unit->canCaptureStructures()
       || getLocation().isInvalid()) return false;
    if(unit->getGarrisonRelocationTarget() == objectID || unit->getOwner() == owner)
        return mayReceiveGarrisonRelocation(unit);
    if(!hasGarrisonSpaceFor(unit)) return false;
    const House* garrisonHouse = getGarrisonHouse();
    if(isGarrisoned() && garrisonHouse != unit->getOwner()) return false;
    const auto entry = DuneCity::ZoneGarrison::entryFor(
        unit->getOwner()->getHouseID(), unit->getOwner()->getTeamID(),
        owner->getHouseID(), owner->getTeamID(), getGarrisonSize(),
        garrisonHouse ? garrisonHouse->getHouseID() : owner->getHouseID(), getGarrisonCapacity());
    return entry == DuneCity::ZoneGarrison::Entry::Enter
        || entry == DuneCity::ZoneGarrison::Entry::EnterAndTake;
}


void ZoneStructure::noteIncomingRelocation(const UnitBase* unit) const {
    // Before the first read the index is built from unitList, which already holds UNIT.
    if(!incomingRelocationsIndexed_) return;
    const Uint32 id = unit->getObjectID();
    if(std::find(incomingRelocations_.begin(), incomingRelocations_.end(), id) == incomingRelocations_.end())
        incomingRelocations_.push_back(id);
}

bool ZoneStructure::hasGarrisonSpaceFor(const UnitBase* unit) const {
    int occupied = getGarrisonSize();
    const int capacity = getGarrisonCapacity();
    if(occupied >= capacity) return false;
    if(!incomingRelocationsIndexed_) {
        incomingRelocationsIndexed_ = true;
        for(const UnitBase* incoming : unitList)
            if(incoming->getGarrisonRelocationTarget() == objectID)
                incomingRelocations_.push_back(incoming->getObjectID());
    }
    // Exactly the units in unitList relocating here (a unit leaves the object manager together
    // with unitList, and object IDs are never reused); counting order cannot change the answer.
    for(size_t i = 0; i < incomingRelocations_.size();) {
        const ObjectBase* object = currentGame->getObjectManager().getObject(incomingRelocations_[i]);
        const auto* incoming = object != nullptr && object->isAUnit() ? static_cast<const UnitBase*>(object) : nullptr;
        if(incoming == nullptr || incoming->getGarrisonRelocationTarget() != objectID) {
            incomingRelocations_[i] = incomingRelocations_.back();
            incomingRelocations_.pop_back();
            continue;
        }
        ++i;
        if(incoming != unit && incoming->isActive() && incoming->getHealth() > 0
           && incoming->getOwner()->getTeamID() == owner->getTeamID()) {
            if(++occupied >= capacity) return false;
        }
    }
    return true;
}

bool ZoneStructure::mayReceiveGarrisonRelocation(const UnitBase* unit) const {
    if(unit == nullptr || owner == nullptr || !isActive() || getHealth() <= 0
       || getLocation().isInvalid()
       || owner->getTeamID() != unit->getOwner()->getTeamID()
       || !hasGarrisonSpaceFor(unit)) return false;
    for(const Uint32 id : garrison_) {
        const UnitBase* occupant = occupantUnit(id);
        if(occupant && occupant->getHealth() > 0
           && occupant->getOwner()->getTeamID() != unit->getOwner()->getTeamID()) return false;
    }
    return true;
}

void ZoneStructure::reconcileGarrisonOverflow() {
    if(currentGameMap == nullptr) return;
    ZoneStructure* oldest = nullptr;
    for(StructureBase* structure : structureList) {
        auto* zone = dynamic_cast<ZoneStructure*>(structure);
        if(zone == nullptr || zone->garrison_.empty()
           || (oldest && zone->getObjectID() >= oldest->getObjectID())
           || zone->owner == nullptr || zone->getHealth() <= 0 || zone->getLocation().isInvalid()
           || zone->getGarrisonSize() <= zone->getGarrisonCapacity()) continue;
        const UnitBase* newest = occupantUnit(zone->garrison_.back());
        if(newest == nullptr || newest->getHealth() <= 0) continue;
        const Coord at = zone->getLocation();
        const Coord size = zone->getStructureSize();
        bool safe = false;
        for(int y = at.y - 1; y <= at.y + size.y && !safe; ++y) {
            for(int x = at.x - 1; x <= at.x + size.x; ++x) {
                if(x >= at.x && x < at.x + size.x && y >= at.y && y < at.y + size.y) continue;
                if(canExitGarrisonAt(*newest, x, y)) {
                    safe = true;
                    break;
                }
            }
        }
        if(safe) oldest = zone;
    }
    // One potentially map-wide search per cycle. Blocked sources spend no slot; new object IDs
    // only increase, so structure churn cannot preempt older finite overflow. No saved cursor.
    if(oldest) oldest->relocateGarrison();
}

void ZoneStructure::relocateGarrison() {
    const int holderHouse = owner->getHouseID();
    const int64_t healthRaw = getHealth().getRawValue();
    const int maxHealth = getMaxHealth();
    const int occupants = getGarrisonSize();
    UnitBase* unit = occupantUnit(garrison_.back());
    int moving = 0;
    const int width = currentGameMap->getSizeX();
    const size_t tileCount = static_cast<size_t>(width) * currentGameMap->getSizeY();
    std::vector<int> exitOrigins;
    std::vector<Coord> frontier;
    static const std::array<Coord, 8> neighbours = {{
        Coord(-1, -1), Coord(0, -1), Coord(1, -1), Coord(-1, 0),
        Coord(1, 0), Coord(-1, 1), Coord(0, 1), Coord(1, 1)
    }};
    bool hasCandidate = false;
    for(StructureBase* structure : structureList) {
        const auto* zone = dynamic_cast<const ZoneStructure*>(structure);
        if(zone && zone != this && zone->mayReceiveGarrisonRelocation(unit)) {
            hasCandidate = true;
            break;
        }
    }
    // One newest surplus occupant per cycle. A multi-source flood retains the safe source
    // exit for each reachable tile, using the same eight-neighbour canPathThrough policy as A*.
    int fallbackExit = -1;
    for(int y = location.y - 1; y <= location.y + structureSize.y; ++y) {
        for(int x = location.x - 1; x <= location.x + structureSize.x; ++x) {
            if(x >= location.x && x < location.x + structureSize.x
               && y >= location.y && y < location.y + structureSize.y) continue;
            if(!canExitGarrisonAt(*unit, x, y)) continue;
            const int index = y * width + x;
            if(fallbackExit < 0) fallbackExit = index;
            if(!hasCandidate) continue;
            if(frontier.empty()) {
                exitOrigins.assign(tileCount, -1);
                frontier.reserve(tileCount);
            }
            exitOrigins[index] = index;
            frontier.emplace_back(x, y);
        }
    }
    for(size_t head = 0; head < frontier.size(); ++head) {
        const Coord at = frontier[head];
        for(const Coord& offset : neighbours) {
            const Coord next = at + offset;
            if(!currentGameMap->tileExists(next)) continue;
            const int index = next.y * width + next.x;
            if(exitOrigins[index] >= 0 || !unit->canPathThrough(next.x, next.y)) continue;
            exitOrigins[index] = exitOrigins[at.y * width + at.x];
            frontier.push_back(next);
        }
    }
    ZoneStructure* best = nullptr;
    FixPoint bestDistance = FixPt_MAX;
    int bestExit = -1;
    if(!frontier.empty()) for(StructureBase* structure : structureList) {
        auto* zone = dynamic_cast<ZoneStructure*>(structure);
        if(!zone || zone == this || !zone->mayReceiveGarrisonRelocation(unit)) continue;
        const Coord targetAt = zone->getLocation();
        const FixPoint distance = blockDistance(getClosestPoint(targetAt), zone->getClosestPoint(location));
        if(distance > bestDistance || (distance == bestDistance && best
           && zone->getObjectID() > best->getObjectID())) continue;
        int exit = -1;
        for(int y = targetAt.y - 1; y <= targetAt.y + zone->structureSize.y && exit < 0; ++y) {
            for(int x = targetAt.x - 1; x <= targetAt.x + zone->structureSize.x; ++x) {
                const Coord approach(x, y);
                if(!currentGameMap->tileExists(approach)) continue;
                if(x >= targetAt.x && x < targetAt.x + zone->structureSize.x
                   && y >= targetAt.y && y < targetAt.y + zone->structureSize.y) continue;
                exit = exitOrigins[y * width + x];
                if(exit >= 0) break;
            }
        }
        if(exit < 0) continue;
        best = zone;
        bestDistance = distance;
        bestExit = exit;
    }
    if(best == nullptr) bestExit = fallbackExit;
    // A completely blocked perimeter waits rather than injuring or deleting a crew.
    if(bestExit < 0) return;
    garrison_.pop_back();
    garrisonTargetID_ = NONE_ID;
    const Coord spot(bestExit % width, bestExit / width);
    unit->setGuardPoint(spot);
    unit->setForced(false);
    unit->deploy(spot);
    if(best && unit->isActive() && unit->getHealth() > 0) {
        unit->doGarrisonRelocation(best);
        if(unit->getGarrisonRelocationTarget() == best->getObjectID()) {
            moving = 1;
            SDL_Log("ZONE_GARRISON: event=relocation_departure house=%d holder_house=%d unit=%u source=%u destination=%u cycle=%u",
                    unit->getOwner()->getHouseID(), holderHouse, unit->getObjectID(), objectID,
                    best->getObjectID(), currentGame->getGameCycleCount());
        }
    }
    SDL_Log("ZONE_GARRISON: event=capacity_exit house=%d unit=%u source=%u destination=%u capacity=%d remaining=%d cycle=%u",
            unit->getOwner()->getHouseID(), unit->getObjectID(), objectID,
            best ? best->getObjectID() : NONE_ID, getGarrisonCapacity(), getGarrisonSize(),
            currentGame->getGameCycleCount());
    SDL_Log("ZONE_GARRISON: event=relocation_attempt house=%d source=%u health_raw=%lld max_health=%d occupants=%d moving=%d stayed=%d cycle=%u",
            holderHouse, objectID, static_cast<long long>(healthRaw), maxHealth, occupants, moving,
            getGarrisonSize(), currentGame->getGameCycleCount());
    if(garrison_.empty()) {
        garrisonShots_ = garrisonAirShots_ = 0;
        if(getHealth() > 0) returnCapturedZone();
    }
}

bool ZoneStructure::heldAgainst(const UnitBase* unit) const {
    if(unit == nullptr) return false;
    const House* actor = unit->getOwner();
    for(const Uint32 id : garrison_) {
        const UnitBase* occupant = occupantUnit(id);
        if(occupant == nullptr) continue;
        const House* crew = occupant->getOwner();
        // An owner's reinforcement of its friendly allied crew is not an ownership capture.
        if(crew != actor && (owner != actor || crew->getTeamID() != actor->getTeamID())) return true;
    }
    return false;
}

bool ZoneStructure::enterGarrison(UnitBase* unit) {
    if(!mayEnterGarrison(unit)) return false;
    // Automatic friendly relocation shares shelter, never ownership. Manual ally entry
    // still follows entryFor() and is refused.
    House* house = unit->getOwner();
    const bool taken = house->getTeamID() != owner->getTeamID();
    const int previousHouse = owner->getHouseID();
    const bool relocating = unit->getGarrisonRelocationTarget() == objectID;
    if(taken) {
        // An empty zone is never a captured one (it went back when its garrison left), so the
        // house it is taken from is the one it returns to.
        garrisonOriginalOwner_ = previousHouse;
        transferOwnership(house);
    }
    unit->enterGarrison();
    garrison_.push_back(unit->getObjectID());
    garrisonSearchTimer_ = 0;
    SDL_Log("ZONE_GARRISON: event=entered house=%d unit=%u item=%d zone=%u taken=%d previous_house=%d occupants=%d cycle=%u",
            house->getHouseID(), unit->getObjectID(), unit->getItemID(), objectID, taken ? 1 : 0, previousHouse,
            getGarrisonSize(), currentGame->getGameCycleCount());
    if(relocating) {
        SDL_Log("ZONE_GARRISON: event=relocation_arrival house=%d unit=%u destination=%u occupants=%d cycle=%u",
                house->getHouseID(), unit->getObjectID(), objectID, getGarrisonSize(),
                currentGame->getGameCycleCount());
    }
    if(AITelemetry::log().enabled()) {
        const Coord pos = getLocation();
        AITelemetry::log().write(currentGame->getGameCycleCount(), house->getHouseID(), -1,
            taken ? "zone_garrison_taken" : "zone_garrison_enter",
            AITelemetry::Record().set("zone", objectID).set("item", itemID).set("unit", unit->getObjectID())
                .set("unit_item", unit->getItemID()).set("previous_house", previousHouse)
                .set("occupants", getGarrisonSize()).set("x", pos.x).set("y", pos.y));
    }
    return true;
}

int ZoneStructure::evacuateGarrison(bool destroying, int keep) {
    if(garrison_.empty()) return 0;
    int deployed = 0;
    int hurt = 0;
    int killed = 0;
    int localKilled = 0;
    const int houseID = getGarrisonHouseID(garrison_);
    const size_t count = garrison_.size();
    std::array<Uint32, DuneCity::ZoneGarrison::kMaxCapacity> occupants;
    int initialLive = 0;
    for(size_t i = 0; i < count; ++i) {
        occupants[i] = garrison_[i];
        const UnitBase* unit = occupantUnit(occupants[i]);
        if(unit && unit->getHealth() > 0) ++initialLive;
    }
    std::array<bool, DuneCity::ZoneGarrison::kMaxCapacity> retained{};
    if(!destroying && keep > 0) {
        // A Soldier courier relieves rear Troopers without dropping captured ownership.
        for(const bool preferSoldier : {true, false}) {
            for(size_t i = 0; i < count && keep > 0; ++i) {
                const UnitBase* unit = occupantUnit(occupants[i]);
                if(unit == nullptr || unit->getHealth() <= 0
                   || (unit->getItemID() == Unit_Soldier) != preferSoldier) continue;
                retained[i] = true;
                --keep;
            }
        }
    }
    garrison_.clear();
    garrisonTargetID_ = NONE_ID;
    // A collapsed footprint is available even when every surrounding tile is blocked.
    // Free it before deployment so an ejected casualty follows the ordinary on-map death path.
    if(destroying && currentGameMap != nullptr && getLocation().isValid()) {
        for(int y = 0; y < structureSize.y; ++y)
            for(int x = 0; x < structureSize.x; ++x)
                if(Tile* tile = currentGameMap->getTile(location.x + x, location.y + y))
                    tile->unassignObject(objectID);
    }
    for(size_t i = 0; i < count; ++i) {
        const Uint32 id = occupants[i];
        UnitBase* unit = occupantUnit(id);
        if(unit == nullptr) continue;
        if(retained[i]) {
            garrison_.push_back(id);
            continue;
        }
        Coord spot = Coord::Invalid();
        if(currentGameMap != nullptr && getLocation().isValid()) {
            spot = currentGameMap->findDeploySpot(unit, getLocation(), currentGame->randomGen,
                                                  Coord::Invalid(), structureSize);
            if(destroying && spot.isInvalid() && currentGameMap->tileExists(getLocation()))
                spot = getLocation();
        }
        if(spot.isValid() && currentGameMap->tileExists(spot)) {
            unit->setGuardPoint(spot);
            unit->setForced(false);
            unit->deploy(spot);
            const bool hazard = unit->getHealth() <= 0;
            if(destroying && !hazard) {
                const FixPoint before = unit->getHealth();
                const int damage = static_cast<int>((int64_t{unit->getMaxHealth()}
                    * currentGame->objectData.garrisonCollapseDamagePercent + 99) / 100);
                unit->handleDamage(damage, NONE_ID, nullptr);
                hurt += (before - unit->getHealth()).lround();
            }
            if(unit->getHealth() > 0) {
                ++deployed;
            } else {
                // deploy() hides bloom victims. Reveal the corpse, never restore its health,
                // so the unit's normal destruction creates the visible falling-infantry animation.
                unit->setVisible(VIS_ALL, true);
                ++killed;
                if(unit->getOwner() == pLocalHouse) ++localKilled;
                SDL_Log("ZONE_GARRISON: event=casualty house=%d zone=%u unit=%u cause=%s cycle=%u",
                        unit->getOwner()->getHouseID(), objectID, id,
                        hazard ? "ejection_hazard" : "collapse", currentGame->getGameCycleCount());
            }
        } else {
            garrison_.push_back(id);
        }
    }
    if(localKilled > 0)
        currentGame->addUrgentMessageToNewsTicker(_("Garrison casualties") + ": " + std::to_string(localKilled));
    if(owner != nullptr) {
        SDL_Log("ZONE_GARRISON: event=exit house=%d zone=%u occupants=%d deployed=%d remaining=%d destroyed=%d hurt=%d killed=%d health=%d max_health=%d shots=%d air_shots=%d cycle=%u",
                houseID, objectID, initialLive, deployed, getGarrisonSize(), destroying ? 1 : 0,
                hurt, killed, getHealth().lround(), getMaxHealth(), garrisonShots_, garrisonAirShots_, currentGame->getGameCycleCount());
    }
    if(garrison_.empty()) garrisonShots_ = garrisonAirShots_ = 0;
    if(AITelemetry::log().enabled() && owner != nullptr) {
        AITelemetry::log().write(currentGame->getGameCycleCount(), owner->getHouseID(), -1, "zone_garrison_exit",
            AITelemetry::Record().set("zone", objectID).set("occupants", initialLive).set("deployed", deployed)
                .set("remaining", getGarrisonSize()).set("destroyed", destroying).set("killed", killed)
                .set("health", getHealth().lround()).set("max_health", getMaxHealth()));
    }
    if(!destroying && garrison_.empty()) returnCapturedZone();
    return deployed;
}

void ZoneStructure::returnCapturedZone() {
    if(garrisonOriginalOwner_ < 0 || owner == nullptr) return;
    House* original = currentGame->getHouse(garrisonOriginalOwner_);
    garrisonOriginalOwner_ = -1;
    // A house the capture defeated gets nothing back: the zone stays with the house that took it.
    if(original == nullptr || original == owner || !original->isAlive()) return;
    const int holder = owner->getHouseID();
    transferOwnership(original, false);
    SDL_Log("ZONE_GARRISON: event=returned house=%d holder=%d zone=%u health=%d cycle=%u",
            original->getHouseID(), holder, objectID, getHealth().lround(), currentGame->getGameCycleCount());
    if(AITelemetry::log().enabled()) {
        const Coord pos = getLocation();
        AITelemetry::log().write(currentGame->getGameCycleCount(), original->getHouseID(), -1,
            "zone_garrison_returned", AITelemetry::Record().set("zone", objectID).set("item", itemID)
                .set("holder", holder).set("health", getHealth().lround()).set("x", pos.x).set("y", pos.y));
    }
}

void ZoneStructure::transferOwnership(House* newOwner, bool capture) {
    if(newOwner == nullptr || newOwner == owner || owner == nullptr) return;
    if(capture) {
        if(currentGame->isCitySimEnabled() && !garrisonsEnabled()) return;
        for(const Uint32 id : garrison_)
            if(const UnitBase* occupant = occupantUnit(id); occupant && occupant->getOwner() != newOwner) return;
    }
    House* previous = owner;
    // The zone's live power draw belongs to whoever owns it.
    if(registeredZonePower_ != 0) {
        previous->adjustPowerRequirement(-registeredZonePower_);
        registeredZonePower_ = 0;
    }
    owner = newOwner;
    newOwner->incrementStructures(itemID);
    // Last, so a house that loses its last building here is defeated with the zone already gone.
    previous->decrementStructures(itemID, location, true);
    graphic = pGFXManager->getObjPic(graphicID, newOwner->getHouseID());
    if(currentGameMap != nullptr && location.isValid()) {
        for(int dy = 0; dy < structureSize.y; ++dy) {
            for(int dx = 0; dx < structureSize.x; ++dx) {
                if(Tile* tile = currentGameMap->getTile(location.x + dx, location.y + dy))
                    tile->setOwner(newOwner->getHouseID());
            }
        }
        currentGameMap->viewMap(newOwner->getHouseID(), location, getViewRange());
    }
    refreshZonePowerDraw();
    garrisonTargetID_ = NONE_ID;
    if(capture) AchievementEvents::captured(newOwner, previous);
}

void ZoneStructure::dropDeadOccupants() {
    if(garrison_.empty()) return;
    size_t live = 0;
    int localKilled = 0;
    for(size_t i = 0; i < garrison_.size(); ++i) {
        const Uint32 id = garrison_[i];
        UnitBase* unit = occupantUnit(id);
        if(unit && unit->getHealth() > 0) {
            garrison_[live++] = id;
        } else {
            if(unit != nullptr) {
                if(unit->getOwner() == pLocalHouse) ++localKilled;
                if(currentGameMap != nullptr && getLocation().isValid()) {
                    const Coord spot = currentGameMap->findDeploySpot(
                        unit, getLocation(), currentGame->randomGen, Coord::Invalid(), structureSize);
                    if(spot.isValid() && currentGameMap->tileExists(spot)) {
                        unit->setGuardPoint(spot);
                        unit->deploy(spot);
                        unit->setVisible(VIS_ALL, true);
                    }
                }
            }
            SDL_Log("ZONE_GARRISON: event=casualty house=%d unit=%u item=%d zone=%u health=%d max_health=%d missing=%d cycle=%u",
                    unit ? unit->getOwner()->getHouseID() : -1, id, unit ? unit->getItemID() : -1, objectID,
                    getHealth().lround(), getMaxHealth(), unit ? 0 : 1, currentGame->getGameCycleCount());
        }
    }
    garrison_.resize(live);
    if(localKilled > 0)
        currentGame->addUrgentMessageToNewsTicker(_("Garrison casualties") + ": " + std::to_string(localKilled));
    if(garrison_.empty()) {
        garrisonTargetID_ = NONE_ID;
        SDL_Log("ZONE_GARRISON: event=killed_out house=%d zone=%u health=%d max_health=%d shots=%d air_shots=%d cycle=%u",
                owner != nullptr ? owner->getHouseID() : -1, objectID, getHealth().lround(), getMaxHealth(),
                garrisonShots_, garrisonAirShots_, currentGame->getGameCycleCount());
        garrisonShots_ = garrisonAirShots_ = 0;
        // The last soldier inside was killed: a captured zone is held only while occupied.
        if(getHealth() > 0) returnCapturedZone();
    }
}

const ObjectBase* ZoneStructure::findGarrisonTarget(int range, bool includeBuildings) const {
    const ObjectBase* best = nullptr;
    FixPoint bestDistance = FixPt_MAX;
    const bool fireOnBuildings = includeBuildings
        && currentGame->getGameInitSettings().getGameOptions().turretsFireOnBuildings;
    // Each occupant owns its allegiance and visibility, including after deviation ends inside.
    const auto allowed = [&](const ObjectBase& candidate) {
        return std::any_of(garrison_.begin(), garrison_.end(), [&](Uint32 id) {
            const UnitBase* unit = occupantUnit(id);
            return unit != nullptr && unit->allowsMissionTarget(candidate);
        });
    };
    auto consider = [&](const ObjectBase* candidate) {
        if(candidate == nullptr || !allowed(*candidate) || !candidate->isActive() || candidate->getHealth() <= 0) return;
        const Coord at = candidate->getClosestPoint(getLocation());
        const FixPoint distance = blockDistance(getClosestPoint(at), at);
        if(distance > range) return;
        bool someoneCan = false;
        for(const Uint32 id : garrison_) {
            const UnitBase* unit = occupantUnit(id);
            if(unit != nullptr && unit->allowsMissionTarget(*candidate)
               && unit->canAttack(candidate) && distance <= unit->getWeaponRange()) {
                someoneCan = true;
                break;
            }
        }
        if(!someoneCan) return;
        // The lower object ID decides a tie, so every peer picks the same target.
        if(distance < bestDistance || (distance == bestDistance && candidate->getObjectID() < best->getObjectID())) {
            best = candidate;
            bestDistance = distance;
        }
    };
    const Coord pos = getLocation();
    if(const SpatialGrid* grid = currentGame->getSpatialGrid()) {
        const Coord low = grid->clampToCell(Coord(std::max(0, pos.x - range), std::max(0, pos.y - range)));
        const Coord high = grid->clampToCell(Coord(
            std::min(currentGameMap->getSizeX() - 1, pos.x + structureSize.x - 1 + range),
            std::min(currentGameMap->getSizeY() - 1, pos.y + structureSize.y - 1 + range)));
        std::vector<SpatialGridEntry> entries;
        for(int y = low.y; y <= high.y; ++y) {
            for(int x = low.x; x <= high.x; ++x) {
                const Coord cell(x, y);
                entries.clear();
                if(!grid->isCellCoordValid(cell) || !grid->collectEntries(cell, entries)) continue;
                for(const SpatialGridEntry& entry : entries) {
                    if(entry.object != nullptr && entry.object->isAUnit()
                       && entry.object->getGridHandle().matches(entry.key.objectId, entry.key.generation))
                        consider(entry.object);
                }
            }
        }
    } else {
        for(const UnitBase* unit : unitList) consider(unit);
    }
    // Keep units first. Building origins can lie outside the range although their footprint
    // touches it; inspect the bounded tile window, once at each building's nearest tile.
    // This needs neither a citywide structure scan nor a per-search deduplication allocation.
    if(best == nullptr && fireOnBuildings) {
        // A building our side is capturing is left to the capturer.
        const House* side = getGarrisonHouse() != nullptr ? getGarrisonHouse() : owner;
        for(int y = std::max(0, pos.y - range);
            y <= std::min(currentGameMap->getSizeY() - 1, pos.y + structureSize.y - 1 + range); ++y) {
            for(int x = std::max(0, pos.x - range);
                x <= std::min(currentGameMap->getSizeX() - 1, pos.x + structureSize.x - 1 + range); ++x) {
                const ObjectBase* building = currentGameMap->getTile(x, y)->getGroundObject();
                if(building != nullptr && allowed(*building) && building->isAStructure()
                   && building->getClosestPoint(pos) == Coord(x, y) && !side->spareForCapture(building))
                    consider(building);
            }
        }
    }
    return best;
}

void ZoneStructure::updateGarrison() {
    dropDeadOccupants();
    if(garrison_.empty() || owner == nullptr || currentGameMap == nullptr || getLocation().isInvalid()
       || civicOverlay_ == CivicOverlay::Hospital) return;
    // Only destruction ejects because of building damage. Explicit orders and capacity recovery
    // remain independent; a legal garrison stays even at one HP.
    if(getHealth() <= 0) return;

    bool anyReady = false;
    int range = 0;
    // Hidden units still run their ordinary reload countdown in UnitBase::update().
    for(const Uint32 id : garrison_) {
        const UnitBase* unit = occupantUnit(id);
        anyReady = anyReady || unit->garrisonWeaponReady();
        range = std::max(range, unit->getWeaponRange());
    }
    if(!anyReady || range <= 0) return;

    const bool fireOnBuildings = currentGame->getGameInitSettings().getGameOptions().turretsFireOnBuildings;
    const ObjectBase* target = currentGame->getObjectManager().getObject(garrisonTargetID_);
    if(target != nullptr && std::none_of(garrison_.begin(), garrison_.end(), [&](Uint32 id) {
        const UnitBase* unit = occupantUnit(id);
        return unit != nullptr && unit->allowsMissionTarget(*target);
    })) target = nullptr;
    if(target != nullptr) {
        const Coord at = target->getClosestPoint(getLocation());
        if(!target->isActive() || target->getHealth() <= 0
           || (!target->isAUnit() && !(fireOnBuildings && target->isAStructure()))
           || getGarrisonHouse()->spareForCapture(target)
           || blockDistance(getClosestPoint(at), at) > range
           || std::none_of(garrison_.begin(), garrison_.end(), [&](Uint32 id) {
                  const UnitBase* unit = occupantUnit(id);
                  return unit != nullptr && unit->allowsMissionTarget(*target) && unit->canAttack(target);
              })) {
            target = nullptr;
        }
    }
    // An arriving unit preempts a cached building before the next volley. Keep a valid
    // building if no unit qualifies; do not rescan its footprint window unnecessarily.
    if(target != nullptr && target->isAStructure()) {
        if(const ObjectBase* unit = findGarrisonTarget(range, false)) {
            target = unit;
            garrisonTargetID_ = unit->getObjectID();
        }
    }
    if(target == nullptr) {
        garrisonTargetID_ = NONE_ID;
        if(garrisonSearchTimer_ > 0) {
            --garrisonSearchTimer_;
            return;
        }
        target = findGarrisonTarget(range, true);
        if(target == nullptr) {
            garrisonSearchTimer_ = DuneCity::ZoneGarrison::kIdleSearchCycles;
            return;
        }
        garrisonTargetID_ = target->getObjectID();
    }

    const Coord fromTile = getClosestPoint(target->getClosestPoint(getLocation()));
    Coord muzzle(fromTile.x * TILESIZE + TILESIZE / 2, fromTile.y * TILESIZE + TILESIZE / 2);
    // A gun moves only 20 pixels before testing structure collisions, less
    // than half a tile: launching at the tile centre hits our own cover.
    // Start just beyond its edge along the firing ray, including diagonals.
    const Coord aim = target->getClosestCenterPoint(fromTile);
    const int dx = aim.x - muzzle.x, dy = aim.y - muzzle.y;
    const int extent = std::max(std::abs(dx), std::abs(dy));
    if(extent > 0) {
        const int offset = std::min(TILESIZE / 2 + 1, extent);
        muzzle.x += dx * offset / extent;
        muzzle.y += dy * offset / extent;
    }
    const FixPoint distance = blockDistance(fromTile, target->getClosestPoint(fromTile));
    for(const Uint32 id : garrison_) {
        UnitBase* unit = occupantUnit(id);
        if(unit->garrisonWeaponReady() && unit->allowsMissionTarget(*target)
           && unit->canAttack(target) && distance <= unit->getWeaponRange()
           && unit->fireFromGarrison(target, muzzle, fromTile) && (++garrisonShots_, target->isAFlyingUnit())) {
            ++garrisonAirShots_;
            SDL_Log("ZONE_GARRISON: event=fired_air house=%d unit=%u item=%d zone=%u target=%u target_item=%d cycle=%u",
                    unit->getOwner()->getHouseID(), unit->getObjectID(), unit->getItemID(), objectID,
                    target->getObjectID(), target->getItemID(), currentGame->getGameCycleCount());
        }
    }
}

namespace {
SDL_Renderer* gGarrisonBagRenderer = nullptr;
sdl2::texture_ptr gGarrisonBagH;
sdl2::texture_ptr gGarrisonBagV;
sdl2::texture_ptr gGarrisonHelmet;
} // namespace

namespace HighResBuildingDamage {
void resetGarrisonTextures() {
    gGarrisonBagH.reset();
    gGarrisonBagV.reset();
    gGarrisonHelmet.reset();
    gGarrisonBagRenderer = nullptr;
}
} // namespace HighResBuildingDamage

void ZoneStructure::drawGarrisonSandbags() const {
    const int x0 = screenborder->world2screenX(lround(realX));
    const int y0 = screenborder->world2screenY(lround(realY));
    const int w = screenborder->world2screenX(lround(realX) + structureSize.x * TILESIZE) - x0;
    const int h = screenborder->world2screenY(lround(realY) + structureSize.y * TILESIZE) - y0;
    const House* house = getGarrisonHouse();
    const int houseColor = house ? house->getHouseID() : owner->getHouseID();
    const int colorSlot = getHouseVisualHouse(houseColor);

    if(GFXManager::isHighResStyle() && w >= 16 && h >= 16) {
        // High Res woven burlap sandbag fortifications with stitched seams, soft drop shadows,
        // timber firing slits, house-coloured tactical pennant trim, and 3D-shaded helmets.
        auto& sBagRenderer = gGarrisonBagRenderer;
        auto& sBagH = gGarrisonBagH;
        auto& sBagV = gGarrisonBagV;
        auto& sHelmet = gGarrisonHelmet;

        auto buildBagTex = [](SDL_Renderer* r, int bw, int bh, bool horiz) -> sdl2::texture_ptr {
            sdl2::surface_ptr s{SDL_CreateRGBSurfaceWithFormat(0, bw, bh, 32, SDL_PIXELFORMAT_RGBA32)};
            if(!s) return nullptr;
            SDL_LockSurface(s.get());
            const SDL_PixelFormat* fmt = s->format;
            auto* px = static_cast<Uint8*>(s->pixels);
            for(int y = 0; y < bh; ++y) {
                auto* row = reinterpret_cast<Uint32*>(px + y * s->pitch);
                for(int x = 0; x < bw; ++x) {
                    const float u = (static_cast<float>(x) + 0.5f) / static_cast<float>(bw) * 2.0f - 1.0f;
                    const float v = (static_cast<float>(y) + 0.5f) / static_cast<float>(bh) * 2.0f - 1.0f;
                    const float lu = horiz ? u : v; // along bag length [-1..1]
                    const float tv = horiz ? v : u; // across bag thickness [-1..1]
                    // Plump pillow superellipse silhouette with slight pinch at center tie
                    const float pinch = 1.0f - 0.14f * std::exp(-lu * lu * 22.0f);
                    const float dist = std::pow(std::abs(lu), 3.4f) + std::pow(std::abs(tv) / pinch, 2.4f);
                    if(dist > 1.08f) {
                        row[x] = SDL_MapRGBA(fmt, 0, 0, 0, 0);
                        continue;
                    }
                    // Soft outer shadow fringe vs opaque burlap sack
                    if(dist > 0.94f) {
                        const float fa = std::clamp((1.08f - dist) / 0.14f, 0.0f, 1.0f);
                        row[x] = SDL_MapRGBA(fmt, 24, 18, 12, static_cast<Uint8>(fa * 165.0f));
                        continue;
                    }
                    // 3D cylindrical normal lit from top-left + woven burlap fiber texture
                    const float height = std::sqrt(std::max(0.0f, 1.0f - dist));
                    const float nx = -u * 0.65f;
                    const float ny = -v * 0.78f;
                    const float nz = std::max(0.15f, height);
                    const float ndotl = std::clamp((nx * -0.55f + ny * -0.62f + nz * 0.75f), 0.0f, 1.25f);
                    // Burlap cross-weave micro-texture
                    const float weave = (((x / 2 + y / 2) & 1) ? 0.05f : -0.05f)
                                      + std::sin(x * 1.9f + y * 0.7f) * 0.025f;
                    // Center cord tie crease + end seam pleats
                    const float tieGroove = std::exp(-lu * lu * 60.0f) * 0.34f;
                    const float endPleat = std::exp(-(1.0f - std::abs(lu)) * 12.0f) * 0.14f;
                    const float shade = std::clamp(0.46f + 0.58f * ndotl + weave - tieGroove - endPleat, 0.20f, 1.12f);

                    const Uint8 cr = static_cast<Uint8>(std::clamp(204.0f * shade, 0.0f, 255.0f));
                    const Uint8 cg = static_cast<Uint8>(std::clamp(176.0f * shade, 0.0f, 255.0f));
                    const Uint8 cb = static_cast<Uint8>(std::clamp(124.0f * shade, 0.0f, 255.0f));
                    row[x] = SDL_MapRGBA(fmt, cr, cg, cb, 255);
                }
            }
            SDL_UnlockSurface(s.get());
            sdl2::texture_ptr tex{SDL_CreateTextureFromSurface(r, s.get())};
            if(tex) {
                SDL_SetTextureBlendMode(tex.get(), SDL_BLENDMODE_BLEND);
                SDL_SetTextureScaleMode(tex.get(), SDL_ScaleModeLinear);
            }
            return tex;
        };

        auto buildHelmetTex = [](SDL_Renderer* r, int sz) -> sdl2::texture_ptr {
            sdl2::surface_ptr s{SDL_CreateRGBSurfaceWithFormat(0, sz, sz, 32, SDL_PIXELFORMAT_RGBA32)};
            if(!s) return nullptr;
            SDL_LockSurface(s.get());
            const SDL_PixelFormat* fmt = s->format;
            auto* px = static_cast<Uint8*>(s->pixels);
            for(int y = 0; y < sz; ++y) {
                auto* row = reinterpret_cast<Uint32*>(px + y * s->pitch);
                const float ny = (static_cast<float>(y) + 0.5f) / static_cast<float>(sz) * 2.0f - 1.0f;
                for(int x = 0; x < sz; ++x) {
                    const float nx = (static_cast<float>(x) + 0.5f) / static_cast<float>(sz) * 2.0f - 1.0f;
                    const float d = std::sqrt(nx * nx + ny * ny);
                    if(d > 0.96f) {
                        row[x] = SDL_MapRGBA(fmt, 0, 0, 0, 0);
                        continue;
                    }
                    if(d > 0.80f) {
                        const float fa = std::clamp((0.96f - d) / 0.16f, 0.0f, 1.0f);
                        row[x] = SDL_MapRGBA(fmt, 20, 20, 24, static_cast<Uint8>(fa * 220.0f));
                        continue;
                    }
                    const float nz = std::sqrt(std::max(0.0f, 1.0f - (d / 0.82f) * (d / 0.82f)));
                    const float lit = std::clamp(0.45f + (-nx * 0.45f - ny * 0.55f + nz * 0.72f) * 0.65f, 0.25f, 1.15f);
                    // Specular dome glint + visor dark band near bottom
                    const float spec = std::pow(std::max(0.0f, -nx * 0.45f - ny * 0.55f + nz * 0.70f), 8.0f) * 0.45f;
                    const float visor = (ny > 0.30f && ny < 0.60f && std::abs(nx) < 0.58f) ? 0.35f : 1.0f;
                    const Uint8 c = static_cast<Uint8>(std::clamp((lit * visor + spec) * 235.0f, 0.0f, 255.0f));
                    row[x] = SDL_MapRGBA(fmt, c, c, c, 255);
                }
            }
            SDL_UnlockSurface(s.get());
            sdl2::texture_ptr tex{SDL_CreateTextureFromSurface(r, s.get())};
            if(tex) {
                SDL_SetTextureBlendMode(tex.get(), SDL_BLENDMODE_BLEND);
                SDL_SetTextureScaleMode(tex.get(), SDL_ScaleModeLinear);
            }
            return tex;
        };

        if(sBagRenderer != renderer) {
            sBagH.reset();
            sBagV.reset();
            sHelmet.reset();
            sBagRenderer = renderer;
        }
        if(!sBagH) sBagH = buildBagTex(renderer, 48, 22, true);
        if(!sBagV) sBagV = buildBagTex(renderer, 22, 48, false);
        if(!sHelmet) sHelmet = buildHelmetTex(renderer, 28);

        if(sBagH && sBagV && sHelmet) {
            const int bagL = std::max(8, w / 6);
            const int bagS = std::max(5, h / 10);
            const SDL_Color factionCol = GFXManager::getStyleHouseColor(colorSlot, 1);
            const SDL_Color factionDark = GFXManager::getStyleHouseColor(colorSlot, 5);

            // Subtle grounded drop shadow beneath perimeter parapet
            SDL_SetRenderDrawBlendMode(renderer, SDL_BLENDMODE_BLEND);
            SDL_SetRenderDrawColor(renderer, 16, 14, 12, 95);
            const int pad = std::max(2, bagS + 2);
            SDL_Rect shTop{x0 + 2, y0 + bagS + 1, w - 2, pad};
            SDL_Rect shBot{x0 + 2, y0 + h - 2, w - 2, std::max(2, bagS / 2)};
            SDL_Rect shLeft{x0 + bagS + 1, y0 + 2, pad, h - 2};
            SDL_Rect shRight{x0 + w - 2, y0 + 2, std::max(2, bagS / 2), h - 2};
            SDL_RenderFillRect(renderer, &shTop);
            SDL_RenderFillRect(renderer, &shBot);
            SDL_RenderFillRect(renderer, &shLeft);
            SDL_RenderFillRect(renderer, &shRight);

            auto drawBag = [&](int bx, int by, int bw, int bh, bool horiz) {
                SDL_Rect dst{bx, by, bw, bh};
                SDL_RenderCopy(renderer, horiz ? sBagH.get() : sBagV.get(), nullptr, &dst);
            };
            auto wallH = [&](int y, bool outerBelow) {
                for(int course = 0; course < 2; ++course) {
                    const int offset = (course == 0) ? 0 : bagL / 2;
                    const int cy = outerBelow ? y + (1 - course) * (bagS - 2) : y + course * (bagS - 2);
                    const int count = std::max(1, (w - offset) / bagL);
                    for(int i = 0; i < count; ++i) {
                        if(course == 0 && i == count / 2) continue; // firing slit
                        drawBag(x0 + offset + i * bagL, cy, bagL + 1, bagS + 1, true);
                    }
                }
            };
            auto wallV = [&](int x, bool outerRight) {
                for(int course = 0; course < 2; ++course) {
                    const int offset = bagS + (course == 0 ? 0 : bagL / 2);
                    const int cx = outerRight ? x + (1 - course) * (bagS - 2) : x + course * (bagS - 2);
                    const int count = std::max(1, (h - 2 * offset) / bagL);
                    for(int i = 0; i < count; ++i) {
                        if(course == 0 && i == count / 2) continue; // firing slit
                        drawBag(cx, y0 + offset + i * bagL, bagS + 1, bagL + 1, false);
                    }
                }
            };

            wallV(x0, false);
            wallV(x0 + w - 2 * bagS + 2, true);
            wallH(y0, false);
            wallH(y0 + h - 2 * bagS + 2, true);

            // Crisp house-coloured tactical pennant banner strip draped along front parapet
            const int bannerH = std::max(3, bagS / 2);
            SDL_Rect bannerBorder{x0 + bagL - 1, y0 + h - 2 * bagS - 1, std::max(4, w - 2 * bagL + 2), bannerH + 2};
            SDL_Rect bannerFill{x0 + bagL, y0 + h - 2 * bagS, std::max(2, w - 2 * bagL), bannerH};
            SDL_SetRenderDrawColor(renderer, factionDark.r, factionDark.g, factionDark.b, 235);
            SDL_RenderFillRect(renderer, &bannerBorder);
            SDL_SetRenderDrawColor(renderer, factionCol.r, factionCol.g, factionCol.b, 245);
            SDL_RenderFillRect(renderer, &bannerFill);

            // 3D-shaded house-coloured tactical soldier helmets behind the top parapet
            const int helmetSz = std::max(5, std::min(bagS + 3, (w - 6) / DuneCity::ZoneGarrison::kMaxCapacity - 1));
            const int firstHelmet = x0 + (w - getGarrisonSize() * (helmetSz + 2) + 2) / 2;
            SDL_SetTextureColorMod(sHelmet.get(), factionCol.r, factionCol.g, factionCol.b);
            for(int i = 0; i < getGarrisonSize(); ++i) {
                SDL_Rect hDst{firstHelmet + i * (helmetSz + 2), y0 + bagS + 2, helmetSz, helmetSz};
                SDL_RenderCopy(renderer, sHelmet.get(), nullptr, &hDst);
            }
            SDL_SetTextureColorMod(sHelmet.get(), 255, 255, 255);
            return;
        }
    }

    // Original pixel art, drawn rather than loaded: a ring of stacked sandbags hugging the lot's
    // edge, two staggered courses on every side with a gap in the middle of each side as a firing
    // slit and a helmet per soldier. Every surface uses the occupying house's
    // remapped palette ramp, as unit and building owner colours do.
    const int bagL = std::max(5, w / 7);        // a bag's long side
    const int bagS = std::max(3, h / 10);       // its short side
    const SDL_Color highlight = GFXManager::getStyleHouseColor(colorSlot, 0);
    const SDL_Color body = GFXManager::getStyleHouseColor(colorSlot, 3);
    const SDL_Color tie = GFXManager::getStyleHouseColor(colorSlot, 5);
    const SDL_Color outline = GFXManager::getStyleHouseColor(colorSlot, 7);

    auto fill = [](int x, int y, int bw, int bh, Uint8 r, Uint8 g, Uint8 b) {
        SDL_Rect rect{x, y, std::max(1, bw), std::max(1, bh)};
        SDL_SetRenderDrawColor(renderer, r, g, b, 255);
        SDL_RenderFillRect(renderer, &rect);
    };
    // One bag: dark outline, sacking body, sunlit face on its top or left side, a tie in the middle.
    auto bag = [&](int x, int y, int bw, int bh, bool horizontal) {
        fill(x, y, bw, bh, outline.r, outline.g, outline.b);
        fill(x + 1, y + 1, bw - 2, bh - 2, body.r, body.g, body.b);
        if(horizontal) {
            fill(x + 1, y + 1, bw - 2, std::max(1, (bh - 2) / 3), highlight.r, highlight.g, highlight.b);
            fill(x + bw / 2, y + 1, 1, bh - 2, tie.r, tie.g, tie.b);
        } else {
            fill(x + 1, y + 1, std::max(1, (bw - 2) / 3), bh - 2, highlight.r, highlight.g, highlight.b);
            fill(x + 1, y + bh / 2, bw - 2, 1, tie.r, tie.g, tie.b);
        }
    };
    // A wall of two staggered courses along one side; the middle bag of the outer course is left
    // out as a firing slit.
    auto wallH = [&](int y, bool outerBelow) {
        for(int course = 0; course < 2; ++course) {
            const int offset = course == 0 ? 0 : bagL / 2;
            const int cy = outerBelow ? y + (1 - course) * (bagS - 1) : y + course * (bagS - 1);
            const int count = (w - offset) / bagL;
            for(int i = 0; i < count; ++i) {
                if(course == 0 && i == count / 2) continue;
                bag(x0 + offset + i * bagL, cy, bagL, bagS, true);
            }
        }
    };
    auto wallV = [&](int x, bool outerRight) {
        for(int course = 0; course < 2; ++course) {
            const int offset = bagS * 2 + (course == 0 ? 0 : bagL / 2);
            const int cx = outerRight ? x + (1 - course) * (bagS - 1) : x + course * (bagS - 1);
            const int count = (h - 2 * offset) / bagL;
            for(int i = 0; i < count; ++i) {
                if(course == 0 && i == count / 2) continue;
                bag(cx, y0 + offset + i * bagL, bagS, bagL, false);
            }
        }
    };
    wallV(x0, false);
    wallV(x0 + w - 2 * bagS + 1, true);
    wallH(y0, false);
    wallH(y0 + h - 2 * bagS + 1, true);
    // The garrison house's colour along the front course, as a pennant line over the bags.
    fill(x0 + bagL, y0 + h - 2 * bagS, w - 2 * bagL, std::max(2, bagS / 2), body.r, body.g, body.b);

    // A house-coloured helmet per soldier inside, along the top wall.
    const int helmet = std::max(1, std::min(bagS + 1, (w - 4) / DuneCity::ZoneGarrison::kMaxCapacity - 2));
    const int firstHelmet = x0 + (w - getGarrisonSize() * (helmet + 2) + 2) / 2;
    for(int i = 0; i < getGarrisonSize(); ++i) {
        const int hx = firstHelmet + i * (helmet + 2);
        const int hy = y0 + 2 * bagS;
        fill(hx, hy, helmet, helmet, outline.r, outline.g, outline.b);
        fill(hx + 1, hy + 1, helmet - 2, helmet - 2, body.r, body.g, body.b);
        fill(hx + 1, hy + 1, std::max(1, (helmet - 2) / 2), 1, highlight.r, highlight.g, highlight.b);
        fill(hx, hy + helmet - 1, helmet, 1, tie.r, tie.g, tie.b);
    }
}
