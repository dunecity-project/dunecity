#include <players/AIDecisionLog.h>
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

#include <ObjectBase.h>
#include <Achievements/AchievementEvents.h>
#include <players/QuantBot.h>
#include <players/AgentSeat.h>
#include <players/QuantBotMissionAuthority.h>
#include <DynastyProjectile.h>

#include <globals.h>
#include <cstdlib>

#include <FileClasses/GFXManager.h>
#include <FileClasses/music/MusicPlayer.h>

#include <Game.h>
#include <SpatialGrid.h>
#include <House.h>
#include <SoundPlayer.h>
#include <Map.h>
#include <ScreenBorder.h>
#include <players/HumanPlayer.h>
#include <GUI/ObjectInterfaces/DefaultObjectInterface.h>

#include <SpecialVehicle.h>
#include <mod/ModManager.h>
#include <mod/RadarResearch.h>
#include <mod/HealingBalance.h>
#include <misc/RazorMissionRules.h>

//structures
#include <structures/Barracks.h>
#include <structures/ConstructionYard.h>
#include <structures/GunTurret.h>
#include <structures/HeavyFactory.h>
#include <structures/HighTechFactory.h>
#include <structures/IX.h>
#include <structures/LightFactory.h>
#include <structures/Palace.h>
#include <structures/Radar.h>
#include <structures/Refinery.h>
#include <structures/RepairYard.h>
#include <structures/RocketTurret.h>
#include <structures/Silo.h>
#include <structures/StarPort.h>
#include <structures/Wall.h>
#include <structures/WindTrap.h>
#include <structures/AdvancedWindTrap.h>
#include <structures/Worfinery.h>
#include <structures/TechCenter.h>
#include <structures/ResearchLab.h>
#include <structures/Scoutpost.h>
#include <structures/LoveFactory.h>
#include <structures/ChaosFactory.h>
#include <structures/NuclearPlant.h>
#include <structures/PoliceStation.h>
#include <structures/Stadium.h>
#include <structures/Park.h>
#include <structures/Airport.h>
#include <structures/WOR.h>
#include <structures/ZoneStructure.h>

//units
#include <units/Carryall.h>
#include <units/ChemicalCarryall.h>
#include <units/Devastator.h>
#include <units/Deviator.h>
#include <units/Frigate.h>
#include <units/Harvester.h>
#include <units/RebelHarvester.h>
#include <units/Launcher.h>
#include <units/MCV.h>
#include <units/Ornithopter.h>
#include <units/Quad.h>
#include <units/RaiderTrike.h>
#include <units/Saboteur.h>
#include <units/SandWorm.h>
#include <units/SiegeTank.h>
#include <units/Soldier.h>
#include <units/SonicTank.h>
#include <units/Tank.h>
#include <units/Trike.h>
#include <units/Trooper.h>
#include <units/AmbientAirplane.h>
#include <units/AmbientHelicopter.h>
#include <units/RazorVehicle.h>
#include <units/RocketTrike.h>
#include <units/FlameQuad.h>
#include <units/GasInfantry.h>
#include <units/SonicTrike.h>
#include <units/FlameTank.h>
#include <units/EliteLauncher.h>
#include <units/EliteSiegeTank.h>
#include <units/ChemicalSiegeTank.h>

#include <array>
#include <vector>

ObjectBase::ObjectBase(House* newOwner) : originalHouseID(newOwner->getHouseID()), owner(newOwner) {
    ObjectBase::init();

    objectID = NONE_ID;

    health = 0;
    badlyDamaged = false;

    location = Coord::Invalid();
    oldLocation = Coord::Invalid();
    destination = Coord::Invalid();
    realX = 0;
    realY = 0;

    drawnAngle = 0;
    angle = drawnAngle;

    active = false;
    respondable = true;
    byScenario = false;
    selected = false;
    selectedByOtherPlayer = false;

    forced = false;
    setTarget(nullptr);
    targetFriendly = false;
    attackMode = GUARD;

    setVisible(VIS_ALL, false);

    gridHandle.invalidate();
}

void ObjectBase::refreshGraphics() {
    if(owner != nullptr && graphicID >= 0 && pGFXManager != nullptr) {
        graphic = pGFXManager->getObjPic(graphicID, owner->getHouseID());
    }
}

ObjectBase::ObjectBase(InputStream& stream) {
    objectID = NONE_ID; // has to be set after loading
    originalHouseID = stream.readUint32();
    owner = currentGame->getHouse(stream.readUint32());

    ObjectBase::init();

    health = stream.readFixPoint();
    badlyDamaged = stream.readBool();

    location.x = stream.readSint32();
    location.y = stream.readSint32();
    oldLocation.x = stream.readSint32();
    oldLocation.y = stream.readSint32();
    destination.x = stream.readSint32();
    destination.y = stream.readSint32();
    realX = stream.readFixPoint();
    realY = stream.readFixPoint();

    angle = stream.readFixPoint();
    drawnAngle = stream.readSint8();

    active = stream.readBool();
    respondable = stream.readBool();
    byScenario = stream.readBool();

    if(!isNetworkGameType(currentGame->getGameInitSettings().getGameType())) {
        selected = stream.readBool();
        selectedByOtherPlayer = stream.readBool();
    } else {
        selected = false;
        selectedByOtherPlayer = false;
    }

    forced = stream.readBool();
    target.load(stream);
    targetFriendly = stream.readBool();
    attackMode = static_cast<ATTACKMODE>(stream.readUint32());

    // The packed save field contains 8 bits. Keep the ninth team-array slot
    // initialized instead of indexing past the old seven-element temporary.
    std::array<bool, NUM_TEAM_SLOTS> b{};

    stream.readBools(&b[0], &b[1], &b[2], &b[3], &b[4], &b[5], &b[6], &b[7]);
    if(currentGame && currentGame->getLoadedSavegameVersion() >= 9821) {
        // Since 9873 the third bit of this byte is NATIVES_TEAM's; older releases wrote it as 0.
        stream.readBools(&b[8], &b[9], &b[NATIVES_TEAM]);
    }
    if(!currentGame || currentGame->getLoadedSavegameVersion() < SAVEGAMEVERSION_NATIVES_TEAM) {
        // Before 9873 the Natives house saw with team 0; the slot it sees with now is that one.
        b[NATIVES_TEAM] = b[0];
    }

    for (decltype(visible.size()) i = 0; i < visible.size(); ++i)
        visible[i] = b[i];

    gridHandle.invalidate();
}

void ObjectBase::init() {
    itemID = ItemID_Invalid;

    aFlyingUnit = false;
    aGroundUnit = false;
    aStructure = false;
    aUnit = false;
    infantry = false;
    aBuilder = false;

    canAttackStuff = false;

    radius = TILESIZE/2;

    graphicID = -1;
    numImagesX = 0;
    numImagesY = 0;

}

ObjectBase::~ObjectBase() {
    AgentSeat::objectRemoved(this);
    if(currentGame != nullptr) currentGame->getQuantBotMissionAuthority().release(objectID);
    if(gridHandle.owner != nullptr) {
        gridHandle.owner->unregister(gridHandle);
    }
}

void ObjectBase::save(OutputStream& stream) const {
    stream.writeUint32(originalHouseID);
    stream.writeUint32(owner->getHouseID());

    stream.writeFixPoint(health);
    stream.writeBool(badlyDamaged);

    stream.writeSint32(location.x);
    stream.writeSint32(location.y);
    stream.writeSint32(oldLocation.x);
    stream.writeSint32(oldLocation.y);
    stream.writeSint32(destination.x);
    stream.writeSint32(destination.y);
    stream.writeFixPoint(realX);
    stream.writeFixPoint(realY);

    stream.writeFixPoint(angle);
    stream.writeSint8(drawnAngle);

    stream.writeBool(active);
    stream.writeBool(respondable);
    stream.writeBool(byScenario);

    if(!isNetworkGameType(currentGame->getGameInitSettings().getGameType())) {
        stream.writeBool(selected);
        stream.writeBool(selectedByOtherPlayer);
    }

    stream.writeBool(forced);
    target.save(stream);
    stream.writeBool(targetFriendly);
    stream.writeUint32(attackMode);

    stream.writeBools(visible[0], visible[1], visible[2], visible[3], visible[4], visible[5], visible[6], visible[7]);
    // NATIVES_TEAM shares the byte of teams 8 and 9, so the object record keeps its size and
    // tests that splice it into older records stay byte-exact.
    stream.writeBools(visible[8], visible[9], visible[NATIVES_TEAM]);
}


/**
    Returns the center point of this object
    \return the center point in world coordinates
*/
Coord ObjectBase::getCenterPoint() const {
    return Coord(lround(realX), lround(realY));
}

Coord ObjectBase::getClosestCenterPoint(const Coord& objectLocation) const {
    return getCenterPoint();
}


int ObjectBase::getProductionHouseID() const {
    return ModManager::instance().isTornieFamilyContentActive()
        ? House::factionForRuntimeHouse(originalHouseID) : originalHouseID;
}

int ObjectBase::getMaxHealth() const {
    const int base = currentGame->objectData.data[itemID][getProductionHouseID()].hitpoints;
    return ModManager::instance().isTornieFamilyContentActive() && owner
        && radar::aircraft(itemID) && owner->hasRadarSpecialization(HOUSE_WILDSPADE)
        ? base * 125 / 100 : base;
}

void ObjectBase::handleDamage(int damage, Uint32 damagerID, House* damagerOwner,
                              const DeviationReward::Provenance& provenance) {
    // Multi-impact missiles must not award repeated kills for the same dead object.
    if (damage >= 0 && getHealth() <= 0) return;
    if(damage > 0 && ModManager::instance().isTornieFamilyContentActive() && owner
       && owner->hasRadarSpecialization(HOUSE_CUSTOM) && radar::conventionalTank(itemID)) {
        damage = std::max(1, damage * 80 / 100);
    }
    // Immortality guard: Human-controlled houses are invulnerable in single-player modes when option is enabled
    // This applies when ANY human player controls the house (not just AI players)
    if(damage > 0) {
        // The option protects only a real, registered local human's house, never a faction
        // being watched by the detached, houseless observer.
        if(currentGame->localHumanImmortalityApplies() && getOwner() == pLocalHouse) {
            // Zero damage so human-controlled units/structures are invulnerable
            // Continue function execution so visibility/music/stats hooks still run
            damage = 0;
        }
    }
    
    // Resolve once for both diagnostics and the existing reward ledger. Projectile
    // snapshots outlive their shooter; legacy shots explicitly forbid a live guess.
    const auto credit = damagerOwner != nullptr && damage != 0
        && !provenance.known() && provenance.allowsLiveLookup()
        ? DeviationReward::liveProvenance(currentGame->getObjectManager().getObject(damagerID), damagerOwner)
        : provenance;
    // An ornithopter attack goes into the house's own air raid record, which its QuantBot answers
    // with a Rocket Turret beside the place that was hit (QuantBot::planOrnithopterDefence).
    if(damage > 0 && (credit.sourceItemID == Unit_Ornithopter || credit.sourceItemID == Unit_EliteOrnithopter)
       && owner != nullptr && damagerOwner != nullptr && damagerOwner->getTeamID() != owner->getTeamID()
       && currentGameMap != nullptr && currentGameMap->tileExists(location)) {
        owner->noteBombHit(location.x, location.y, currentGame->getGameCycleCount());
    }
    const FixPoint healthBefore = getHealth();
    if(damage >= 0) {
        FixPoint newHealth = getHealth();

        newHealth -= damage;

        if(newHealth <= 0) {
            if (getHealth() > 0 && AITelemetry::log().enabled())
                AITelemetry::log().write(currentGame->getGameCycleCount(), owner->getHouseID(), -1, "lethal_damage",
                    AITelemetry::Record().set("object", objectID).set("item", itemID)
                        .set("attacker", damagerID).set("attacker_house", damagerOwner ? damagerOwner->getHouseID() : -1)
                        .set("attacker_item", credit.sourceItemID != NONE_ID ? Sint32(credit.sourceItemID) : -1)
                        .set("attacker_source", credit.sourceObjectID)
                        .set("attacker_firing_house", credit.beneficiaryHouse)
                        .set("attacker_attribution", std::string(provenance.known() ? "snapshot"
                            : credit.known() ? "direct" : "unknown"))
                        .set("damage", damage).set("x", location.x).set("y", location.y));
            setHealth(0);

            if(damagerOwner != nullptr) {
                damagerOwner->informHasKilled(itemID);
            }
        } else {
            setHealth(newHealth);
        }
    }

    if(getOwner() == pLocalHouse) {
        musicPlayer->changeMusic(MUSIC_ATTACK);
    }

    if (damagerOwner != nullptr && damage != 0) {
        // The reward goes to the house that owned the shot when it was fired, which is not
        // always the house the engine damages on behalf of: an armed Devastator that reverts
        // mid-fuse explodes under its original owner but still pays its captor. Simulation
        // effects below stay with damagerOwner; only the ledger follows the snapshot.
        House* beneficiary = DeviationReward::beneficiaryOf(credit, damagerOwner);
        if (credit.known() && beneficiary != nullptr) {
            const int price = currentGame->objectData.data[itemID][originalHouseID].price;
            const bool hostile = damage > 0 && damagerID != objectID
                && beneficiary->getTeamID() != getOwner()->getTeamID();
            // Destroying a type that was performing well for its owner is worth more to
            // learn from than destroying one that was already losing. Only an actual
            // killing blow on a unit consults that record; every other hit keeps the
            // baseline and does no lookup at all.
            const bool lethalUnit = hostile && isAUnit() && healthBefore > 0 && getHealth() <= 0;
            const auto reward = CombatReward::hit(price,
                int64_t(getMaxHealth())*1000, (healthBefore*1000).lround(), (getHealth()*1000).lround(),
                hostile, isAUnit(),
                lethalUnit ? House::killBonusPermilleForVictim(itemID, originalHouseID, price)
                           : CombatReward::kBaselineBonusPermille);
            // Measurement only: no state, save or digest fields. Capture exact hit
            // destinations, wasted lethal HP and first-contact-to-death in the harness.
            if (hostile && healthBefore > 0 && AITelemetry::log().enabled())
                AITelemetry::log().write(currentGame->getGameCycleCount(), beneficiary->getHouseID(), -1,
                    "combat_target_hit", AITelemetry::Record()
                        .set("attacker", damagerID).set("attacker_item", credit.sourceItemID)
                        .set("target", objectID).set("target_item", itemID)
                        .set("target_house", getOwner()->getHouseID()).set("target_unit", isAUnit())
                        .set("target_value", price).set("damage", damage)
                        .set("hp_before_milli", (healthBefore*1000).lround())
                        .set("hp_after_milli", (getHealth()*1000).lround())
                        .set("killed", getHealth() <= 0));
            // A borrowed unit's damage pays its controller's Deviator and nothing else: the
            // natural type must not be credited a second time for the same hit.
            beneficiary->addCombatReward(credit.rewardItemID, reward);
            AgentSeat::combatReward(beneficiary, credit.rewardItemID, reward, this);
            DeviationReward::recordOutgoing(credit, *beneficiary, reward, this);
            // Recovery decisions need actual hostile fatalities, irrespective
            // of whether telemetry is enabled. Legacy kill counters also count
            // friendly fire, whereas hit() excludes it and repeated dead hits.
            if (reward.kills > 0)
                for (const auto& player : beneficiary->getPlayerList())
                    player->onHostileUnitKilled(itemID, originalHouseID);
            else if (hostile && !isAUnit() && healthBefore > 0 && getHealth() <= 0)
                for (const auto& player : beneficiary->getPlayerList())
                    player->onHostileStructureDestroyed(itemID, originalHouseID, damagerID);
            if (AITelemetry::log().enabled() && reward.hits > 0)
                for (const auto& player : beneficiary->getPlayerList())
                    player->onCombatReward(damagerID, objectID, reward);
            int appliedDamage = damage;
            if (beneficiary == getOwner()) {
                appliedDamage *= -1;
            }
            beneficiary->informHasDamaged(credit.rewardItemID, appliedDamage);
        }
    }

    // Hit points a borrowed unit soaked up for the house controlling it. The control
    // interval is still the one that was current when this hit was dispatched: a timer
    // exhausted by this very hit only reverts ownership on the next update.
    DeviationReward::recordAbsorbed(this, (healthBefore*1000).lround(), damage, damagerOwner, damagerID);
    if(damage > 0 && healthBefore > 0)
        AchievementEvents::damage(this, damagerID, damagerOwner, getHealth() <= 0);

    getOwner()->noteDamageLocation(this, damage, damagerID);
}

void ObjectBase::handleInterfaceEvent(SDL_Event* event) {
}

bool ObjectBase::mayShowOwnerInterface() const {
    return pLocalHouse == owner || debug
        || (currentGame && (currentGame->canControlHouse(owner) || currentGame->isObserving()));
}

ObjectInterface* ObjectBase::getInterfaceContainer() {
    return DefaultObjectInterface::create(objectID);
}

void ObjectBase::removeFromSelectionLists() {
    currentGame->getSelectedList().erase(getObjectID());
    currentGame->selectionChanged();
    currentGame->getSelectedByOtherPlayerList().erase(getObjectID());
    selected = false;
}

void ObjectBase::setDestination(int newX, int newY) {
    if(currentGameMap->tileExists(newX, newY) || ((newX == INVALID_POS) && (newY == INVALID_POS))) {
        destination.x = newX;
        destination.y = newY;
    }
}

void ObjectBase::setHealth(FixPoint newHealth) {
    // An object above its maximum (multiplyHealth) only ever goes down.
    if((newHealth >= 0) && (newHealth <= getMaxHealth() || newHealth <= health)) {
        health = newHealth;
        badlyDamaged = health < BADLYDAMAGEDRATIO * getMaxHealth();
    }
}

void ObjectBase::setLocation(int xPos, int yPos) {
    SpatialGrid* spatialGrid = (currentGame != nullptr) ? currentGame->getSpatialGrid() : nullptr;
    const Coord previousLocation = location;

    if((xPos == INVALID_POS) && (yPos == INVALID_POS)) {
        if(spatialGrid != nullptr && gridHandle.isValid()) {
            spatialGrid->unregister(gridHandle);
        }
        location.invalidate();
    } else if (currentGameMap->tileExists(xPos, yPos))  {
        location.x = xPos;
        location.y = yPos;
        realX = location.x*TILESIZE;
        realY = location.y*TILESIZE;

        assignToMap(location);

        if(spatialGrid != nullptr) {
            spatialGrid->move(*this, gridHandle, previousLocation, location);
        }
    }
}

void ObjectBase::setObjectID(int newObjectID) {
    if(newObjectID >= 0) {
        objectID = newObjectID;
        if (itemID == Unit_MCV) {
            static const bool trace = [] {
                const char* value=std::getenv("DUNECITY_TEST_ECONOMY_LOG");
                return value && value[0]=='1';
            }();
            if (trace && currentGame && owner)
                SDL_Log("MCV_LIFECYCLE: house=%d event=born mcv=%u cycle=%u",
                    owner->getHouseID(),objectID,currentGame->getGameCycleCount());
        }
    }
}

void ObjectBase::setVisible(int teamID, bool status) {
    if(teamID == VIS_ALL) {
        if (status)
            visible.set();
        else
            visible.reset();
    } else if ((teamID >= 0) && (teamID < NUM_TEAM_SLOTS)) {
        visible[teamID] = status;
    }
}

void ObjectBase::setTarget(const ObjectBase* newTarget) {
    if(newTarget != nullptr && !allowsMissionTarget(*newTarget)) return;
    target.pointTo(const_cast<ObjectBase*>(newTarget));

    // ObjectPointer::operator bool() only reports whether an ID is set. Resolve
    // it once because a target destroyed earlier in the cycle can be stale.
    const ObjectBase* pTarget = target.getObjPointer();
    targetFriendly = (pTarget != nullptr)
                     && (pTarget->getOwner()->getTeamID() == owner->getTeamID())
                     && !isWildSandworm()
                     && !pTarget->isWildSandworm();
    if(pTarget != nullptr) currentGame->getQuantBotMissionAuthority().rememberTarget(*currentGame, *this, *pTarget);
}

bool ObjectBase::allowsMissionTarget(const ObjectBase& candidate, int explicitTeam) const {
    return currentGame->getQuantBotMissionAuthority().allowsTarget(*currentGame, *this, candidate, explicitTeam);
}

bool ObjectBase::missionTargetSearchScoped(int explicitTeam) const {
    return currentGame->getQuantBotMissionAuthority().scopes(*currentGame, *this, explicitTeam);
}

void ObjectBase::revalidateMissionTarget() {
    if(currentGame == nullptr) return;
    const Uint32 rawID = target.getObjectID();
    if(rawID == NONE_ID) return;
    QuantBotMissionAuthority::IssuerScope continuation(*currentGame, QuantBotMissionAuthority::NoScope);
    auto& authority = currentGame->getQuantBotMissionAuthority();
    QuantBotMissionAuthority::TargetQueryScope query(*currentGame, *this);
    if(!authority.controls(*currentGame, *this)) return;
    // ObjectPointer resolution erases a dead ID. Keep it until loss-of-sight fallback is chosen.
    const ObjectBase* candidate = currentGame->getObjectManager().getObject(rawID);
    if(candidate != nullptr && allowsMissionTarget(*candidate)) {
        authority.rememberTarget(*currentGame, *this, *candidate);
    } else {
        setTarget(nullptr);
    }
}

void ObjectBase::unassignFromMap(const Coord& location) const {
    if(currentGameMap->tileExists(location)) {
        currentGameMap->getTile(location)->unassignObject(getObjectID());
    }
}


bool ObjectBase::canAttack(const ObjectBase* object) const {
    return canAttack()
        && (object != nullptr)
        && allowsMissionTarget(*object)
        && (object->isAStructure() || !object->isAFlyingUnit())
        && (((object->getOwner()->getTeamID() != owner->getTeamID()) && object->isVisible(getOwner()->getTeamID())) || object->isWildSandworm());
}

bool ObjectBase::isWildSandworm() const {
    // Every Unit_Sandworm belongs to the Natives (createObject) except the Fremen Palace worm,
    // which belongs to the house whose Palace called it and is anyone else's enemy as usual.
    return itemID == Unit_Sandworm && owner != nullptr && owner->isNatives();
}

bool ObjectBase::isOnScreen() const {
    const Coord position{ lround(getRealX()), lround(getRealY()) };
    const Coord size{ getWidth(graphic[currentZoomlevel]) / numImagesX, getHeight(graphic[currentZoomlevel]) / numImagesY };

    return screenborder->isInsideScreen(position,size);
}

bool ObjectBase::isVisible(int teamID) const {
    if((teamID >= 0) && (teamID < NUM_TEAM_SLOTS)) {
        return visible[teamID];
    } else {
        return false;
    }
}

bool ObjectBase::isVisible() const {
    return visible.any();
}

Uint32 ObjectBase::getHealthColor() const {
    const FixPoint healthPercent = health/getMaxHealth();

    if(healthPercent >= BADLYDAMAGEDRATIO) {
        return COLOR_LIGHTGREEN;
    } else if(healthPercent >= HEAVILYDAMAGEDRATIO) {
        return COLOR_YELLOW;
    } else {
        return COLOR_RED;
    }
}

ObjectBase::TargetSearchStats ObjectBase::targetSearchStats{};

namespace {

// Ordered ring walk. Every search below used to loop the whole (2r+1)^2 square
// and discard the interior with a max(|dx|,|dy|)!=r test, which made a pure
// perimeter traversal cubic in the search radius: a Hunt across a 256x256 map
// is 64 grid rings, so 349504 cell tests to inspect 16129 cells. This visits
// exactly the same cells in exactly the same x-then-y order in O(r) per ring,
// so candidate order - and therefore every tie - is unchanged.
template<typename Visit>
void forEachRingOffset(int ring, Visit visit) {
    if(ring <= 0) {
        visit(0, 0);
        return;
    }

    for(int dx = -ring; dx <= ring; ++dx) {
        if(dx == -ring || dx == ring) {
            // The two end columns are solid: every dy is on the perimeter.
            for(int dy = -ring; dy <= ring; ++dy) {
                visit(dx, dy);
            }
        } else {
            visit(dx, -ring);
            visit(dx, ring);
        }
    }
}

// Workers are never prey for an autonomous aircraft search. Enforced at the
// search, which is the autonomous source: an explicit attack order does not
// come through here, so manual control keeps targeting whatever it likes.
// The QuantBot flying this hull autonomously, if any. Resolved once per search
// like managedRocketHunt() below, never per candidate: the player-list walk and
// the dynamic casts must not enter the ring loop.
const QuantBot* managedAutonomousAircraft(const ObjectBase& seeker) {
    if(seeker.getItemID() != Unit_Ornithopter || seeker.getOwner() == nullptr) {
        return nullptr;
    }

    const auto* aircraft = dynamic_cast<const UnitBase*>(&seeker);
    if(aircraft == nullptr) {
        return nullptr;
    }

    for(const auto& player : seeker.getOwner()->getPlayerList()) {
        if(const auto* bot = dynamic_cast<const QuantBot*>(player.get());
            bot != nullptr && bot->managesAutonomousOrnithopter(aircraft)) {
            return bot;
        }
    }

    return nullptr;
}

bool isAutonomousTargetVetoed(const ObjectBase& seeker, const ObjectBase& candidate,
                              const QuantBot* autonomousAircraft) {
    if(currentGame->usesRazorUnitRules() && isCarryallUnit(candidate.getItemID())) return true;
    // A turret leaves a building its own house or an ally is capturing to the capturer.
    if(seeker.isAStructure()) return seeker.getOwner()->spareForCapture(&candidate);
    if(seeker.getItemID() != Unit_Ornithopter) {
        return false;
    }

    const int item = candidate.getItemID();
    if(item == Unit_Harvester || item == Unit_RebelHarvester) {
        return true;
    }

    // An engine search is the autonomous source of a target, so the difficulty
    // policy applies to it: a restricted house may only acquire what its air
    // planner authorized, or a contact that is itself attacking one of its own
    // assets. One map lookup and the candidate's own target; no scan is added.
    return autonomousAircraft != nullptr
        && !autonomousAircraft->authorizesAircraftTarget(
               static_cast<const UnitBase*>(&seeker), &candidate);
}

// 0 = normal, 1 = walls (slightly deprioritized), 2 = carryalls (heavily deprioritized)
int getTargetDeprioritizationLevel(const ObjectBase& candidate) {
    if(isCarryallUnit(candidate.getItemID())) return 2;
    if(candidate.getItemID() == Structure_Wall || candidate.getItemID() == Structure_Park) return 1;
    return 0;
}

bool isDeprioritizedTarget(const ObjectBase& candidate) {
    return getTargetDeprioritizationLevel(candidate) > 0;
}

bool isTileVisibleToSeeker(const ObjectBase& seeker, const Coord& tileCoord) {
    if(!currentGameMap->tileExists(tileCoord)) {
        return false;
    }

    const Tile* tile = currentGameMap->getTile(tileCoord);
    const int teamId = seeker.getOwner()->getTeamID();

    return tile->isExploredByTeam(teamId) && !tile->isFoggedByTeam(teamId);
}

const UnitBase* managedRocketHunt(const ObjectBase& seeker) {
    if (seeker.getItemID()!=Unit_Launcher && seeker.getItemID()!=Unit_EliteLauncher
        && seeker.getItemID()!=Unit_Trooper && seeker.getItemID()!=Unit_Troopers) return nullptr;
    const auto* unit=dynamic_cast<const UnitBase*>(&seeker);
    if (!unit || unit->getAttackMode()!=HUNT || !seeker.getOwner()) return nullptr;
    for (const auto& player : seeker.getOwner()->getPlayerList())
        if (const auto* bot=dynamic_cast<const QuantBot*>(player.get()))
            if (bot->managesAutonomousRocketHunt(unit)) return unit;
    return nullptr;
}

const ObjectBase* findClosestTargetLegacy(const ObjectBase& seeker, int explicitTeam) {
    const Coord seekerLocation = seeker.getLocation();
    if(!seekerLocation.isValid()) {
        return nullptr;
    }

    const auto* rocketHunt = managedRocketHunt(seeker);
    const auto* autonomousAircraft = managedAutonomousAircraft(seeker);
    // A clear bit in the map's object-tile set means hasAnObject() is false on that tile:
    // such tiles return below without reading the tile.
    const Uint64* occupied = currentGameMap->objectTileBits();
    const int maxRadiusX = std::max(seekerLocation.x, currentGameMap->getSizeX() - 1 - seekerLocation.x);
    const int maxRadiusY = std::max(seekerLocation.y, currentGameMap->getSizeY() - 1 - seekerLocation.y);
    const int maxRadius = std::max(maxRadiusX, maxRadiusY);

    const ObjectBase* bestTarget = nullptr;
    int bestDeprio = 3; // worse than carryall
    FixPoint bestDistance = FixPt_MAX;

    for(int radius = 1; radius <= maxRadius; ++radius) {
        forEachRingOffset(radius, [&](int dx, int dy) {
            const Coord checkCoord(seekerLocation.x + dx, seekerLocation.y + dy);
            ++ObjectBase::targetSearchStats.cellsVisited;
            if(!currentGameMap->tileExists(checkCoord)) {
                return;
            }
            if(occupied && !Map::tileBit(occupied, currentGameMap->tileIndex(checkCoord.x, checkCoord.y))) {
                return;
            }

            Tile* tile = currentGameMap->getTile(checkCoord);
            if(!tile->hasAnObject()) {
                return;
            }

            ObjectBase* candidate = tile->getObject();
            if(candidate == nullptr || candidate->getItemID() == Structure_Wall) return;
            if(!seeker.allowsMissionTarget(*candidate, explicitTeam)) return;
            // A remote aircraft is immediately released by the engine, which
            // resets Hunt's destination and cooldown. Let this AI rocket unit find
            // reachable ground prey; keep every aircraft it can actually shoot.
            if(rocketHunt && candidate && candidate->isAFlyingUnit()
                && !rocketHunt->isInWeaponRange(candidate)) return;
            if(candidate != nullptr && !isAutonomousTargetVetoed(seeker, *candidate, autonomousAircraft)
                && seeker.canAttack(candidate)
                && currentGameMap->terrainAttackReachable(seeker,*candidate)) {
                ++ObjectBase::targetSearchStats.candidatesTested;
                const int deprio = getTargetDeprioritizationLevel(*candidate);
                const FixPoint dist = blockDistance(seekerLocation, checkCoord);

                // Prefer lower deprioritization; same tier -> prefer closer
                if(deprio < bestDeprio || (deprio == bestDeprio && dist < bestDistance)) {
                    bestTarget = candidate;
                    bestDeprio = deprio;
                    bestDistance = dist;
                }
            }
        });

        // Early exit: if we found a non-deprioritized target this ring, stop
        if(bestTarget != nullptr && bestDeprio == 0) {
            break;
        }
        // If we found a wall but no carryall-free target yet, keep searching one more ring
        // Give buildings a fair chance at being found before giving up
        if(bestTarget != nullptr && bestDeprio <= 1 && radius > 5) {
            break;
        }
        if(bestTarget != nullptr && bestDeprio == 2 && radius > 10) {
            break;
        }
    }

    return bestTarget;
}

const ObjectBase* findTargetLegacy(const ObjectBase& seeker, int checkRange, int explicitTeam) {
    const Coord seekerLocation = seeker.getLocation();
    if(!seekerLocation.isValid()) {
        return nullptr;
    }

    const auto* autonomousAircraft = managedAutonomousAircraft(seeker);
    // As in findClosestTargetLegacy(): tiles the object-tile set marks empty hold no object
    // and would return at the hasAnObject() test (or earlier), so they return first.
    const Uint64* occupied = currentGameMap->objectTileBits();
    ObjectBase* closestTarget = nullptr;
    auto closestDistance = FixPt_MAX;

    for(int ring = 0; ring <= checkRange; ++ring) {
        forEachRingOffset(ring, [&](int dx, int dy) {
            const Coord checkCoord(seekerLocation.x + dx, seekerLocation.y + dy);
            ++ObjectBase::targetSearchStats.cellsVisited;
            if(!currentGameMap->tileExists(checkCoord)) {
                return;
            }
            if(occupied && !Map::tileBit(occupied, currentGameMap->tileIndex(checkCoord.x, checkCoord.y))) {
                return;
            }

            const FixPoint distance = blockDistance(seekerLocation, checkCoord);
            if(distance > FixPoint(checkRange)) {
                return;
            }

            Tile* tile = currentGameMap->getTile(checkCoord);
            if(tile->hasAnObject() == false) {
                return;
            }

            ObjectBase* candidate = tile->getObject();
            if(candidate == nullptr || candidate->getItemID() == Structure_Wall) {
                return;
            }
            if(!seeker.allowsMissionTarget(*candidate, explicitTeam)) return;

            if(!isTileVisibleToSeeker(seeker, checkCoord) && !seeker.targetsWithoutGroundSight(*candidate)) {
                return;
            }

            if(isAutonomousTargetVetoed(seeker, *candidate, autonomousAircraft)) {
                return;
            }

            if(isDeprioritizedTarget(*candidate) && closestTarget != nullptr) {
                return;
            }

            ++ObjectBase::targetSearchStats.candidatesTested;
            if(seeker.canAttack(candidate) && distance < closestDistance) {
                closestTarget = candidate;
                closestDistance = distance;
            }
        });

        if(closestTarget != nullptr && !isDeprioritizedTarget(*closestTarget)) {
            break;
        }
    }

    return closestTarget;
}

const ObjectBase* findTargetViaGrid(const ObjectBase& seeker,
                                    const SpatialGrid& grid,
                                    int checkRange,
                                    bool huntMode, int explicitTeam, bool* terrainRejected = nullptr) {
    // Units that reach farther against aircraft than checkRange look that far, and take only aircraft beyond it.
    const int groundRange = checkRange;
    checkRange = std::max(checkRange, seeker.antiAircraftRange());
    const Coord seekerLocation = seeker.getLocation();
    if(!seekerLocation.isValid()) {
        return nullptr;
    }

    const auto* rocketHunt = huntMode ? managedRocketHunt(seeker) : nullptr;
    const auto* autonomousAircraft = managedAutonomousAircraft(seeker);
    const Coord centerCell = grid.clampToCell(seekerLocation);
    if(!centerCell.isValid()) {
        return nullptr;
    }

    const int cellSize = grid.getCellSize();
    const int gridWidth = grid.getGridWidth();
    const int gridHeight = grid.getGridHeight();

    const int maxRadiusX = std::max(centerCell.x, gridWidth - 1 - centerCell.x);
    const int maxRadiusY = std::max(centerCell.y, gridHeight - 1 - centerCell.y);
    const int maxReachableRadius = std::max(maxRadiusX, maxRadiusY);

    int searchRadius = 0;
    if(huntMode) {
        searchRadius = maxReachableRadius;
    } else {
        searchRadius = std::min((checkRange + cellSize - 1) / cellSize, maxReachableRadius);
    }

    std::vector<SpatialGridEntry> entries;
    entries.reserve(16);

    const ObjectBase* bestTarget = nullptr;
    auto bestDistance = FixPt_MAX;

    for(int ring = 0; ring <= searchRadius; ++ring) {
        bool ringProducedCandidate = false;

        forEachRingOffset(ring, [&](int dx, int dy) {
            Coord cell(centerCell.x + dx, centerCell.y + dy);
            ++ObjectBase::targetSearchStats.cellsVisited;
            if(!grid.isCellCoordValid(cell)) {
                return;
            }

            entries.clear();
            if(!grid.collectEntries(cell, entries)) {
                return;
            }

            for(const SpatialGridEntry& entry : entries) {
                ObjectBase* candidate = entry.object;
                if(candidate == nullptr || candidate == &seeker || candidate->getItemID() == Structure_Wall) {
                    continue;
                }

                const SpatialGridHandle& candidateHandle = candidate->getGridHandle();
                if(!candidateHandle.matches(entry.key.objectId, entry.key.generation)) {
                    continue;
                }

                if(!seeker.allowsMissionTarget(*candidate, explicitTeam)) {
                    continue;
                }

                if(isAutonomousTargetVetoed(seeker, *candidate, autonomousAircraft)) {
                    continue;
                }

                ++ObjectBase::targetSearchStats.candidatesTested;
                if(!seeker.canAttack(candidate)) {
                    continue;
                }
                if(huntMode && !currentGameMap->terrainAttackReachable(seeker,*candidate)) {
                    if(terrainRejected) *terrainRejected=true;
                    continue;
                }
                if(rocketHunt && candidate->isAFlyingUnit()
                    && !rocketHunt->isInWeaponRange(candidate)) continue;

                const Coord candidatePoint = candidate->getClosestPoint(seekerLocation);
                if(!isTileVisibleToSeeker(seeker, candidatePoint) && !seeker.targetsWithoutGroundSight(*candidate)) {
                    continue;
                }

                const FixPoint distance = blockDistance(seekerLocation, candidatePoint);
                if(!huntMode && distance > FixPoint(candidate->isAFlyingUnit() ? checkRange : groundRange)) {
                    continue;
                }

                const bool candidateDeprioritized = isDeprioritizedTarget(*candidate);
                if(candidateDeprioritized && bestTarget != nullptr) {
                    continue;
                }

                const bool bestIsDeprioritized = (bestTarget != nullptr) && isDeprioritizedTarget(*bestTarget);

                if(distance < bestDistance ||
                   (bestIsDeprioritized && !candidateDeprioritized)) {
                    bestTarget = candidate;
                    bestDistance = distance;
                    ringProducedCandidate = true;
                }
            }
        });

        if(bestTarget != nullptr) {
            const FixPoint nextRingLowerBound = FixPoint((ring + 1) * cellSize);
            // Don't break early if best target is deprioritized — keep searching for buildings
            const int bestDeprio = getTargetDeprioritizationLevel(*bestTarget);
            if(bestDeprio == 0 && (bestDistance <= nextRingLowerBound || ring == searchRadius)) {
                break;
            }
            if(bestDeprio > 0 && ring == searchRadius) {
                break;
            }
        } else if(!huntMode) {
            const int ringOuterBound = (ring + 1) * cellSize;
            if(ringOuterBound > checkRange) {
                break;
            }
        }

        if(!ringProducedCandidate && !huntMode) {
            const int ringOuterBound = (ring + 1) * cellSize;
            if(ringOuterBound > checkRange) {
                break;
            }
        }
    }

    return bestTarget;
}

} // namespace

Coord ObjectBase::getClosestPoint(const Coord& point) const {
    return location;
}

const StructureBase* ObjectBase::findClosestTargetStructure() const {
    return findClosestTargetStructureForTeam(-1);
}

const StructureBase* ObjectBase::findClosestTargetStructureForTeam(int team) const {
    QuantBotMissionAuthority::TargetQueryScope query(*currentGame, *this, team);
    const StructureBase *pClosestStructure = nullptr;
    auto closestDistance = FixPt_MAX;
    for(const StructureBase* pStructure : structureList) {
        if(allowsMissionTarget(*pStructure, team) && canAttack(pStructure)) {
            const auto closestPoint = pStructure->getClosestPoint(getLocation());
            auto structureDistance = blockDistance(getLocation(), closestPoint);

            if(pStructure->getItemID() == Structure_Wall || pStructure->getItemID() == Structure_Park) {
                structureDistance += 20000000; //so that walls (and parks) are targeted very last
            }

            if(structureDistance < closestDistance) {
                closestDistance = structureDistance;
                pClosestStructure = pStructure;
            }
        }
    }

    return pClosestStructure;
}

const UnitBase* ObjectBase::findClosestTargetUnit() const {
    return findClosestTargetUnitForTeam(-1);
}

const UnitBase* ObjectBase::findClosestTargetUnitForTeam(int team) const {
    QuantBotMissionAuthority::TargetQueryScope query(*currentGame, *this, team);
    const UnitBase *pClosestUnit = nullptr;
    auto closestDistance = FixPt_MAX;
    for(const UnitBase* pUnit : unitList) {
        if(allowsMissionTarget(*pUnit, team) && canAttack(pUnit)
           && !(currentGame->usesRazorUnitRules() && isCarryallUnit(pUnit->getItemID()))) {
            const auto closestPoint = pUnit->getClosestPoint(getLocation());
            const auto unitDistance = blockDistance(getLocation(), closestPoint);

            if(unitDistance < closestDistance) {
                closestDistance = unitDistance;
                pClosestUnit = pUnit;
            }
        }
    }

    return pClosestUnit;
}

const ObjectBase* ObjectBase::findClosestTarget() const {
    return findClosestTargetForTeam(-1);
}

const ObjectBase* ObjectBase::findClosestTargetForTeam(int team) const {
    ++targetSearchStats.searches;
    QuantBotMissionAuthority::TargetQueryScope query(*currentGame, *this, team);
    if(const SpatialGrid* grid = currentGame->getSpatialGrid()) {
        bool terrainRejected=false;
        if(const ObjectBase* target = findTargetViaGrid(*this, *grid, 0, true, team, &terrainRejected)) {
            return target;
        }
        if(terrainRejected) return nullptr; // Do not rescan every tile for the same unreachable enemies.
    }

    return findClosestTargetLegacy(*this, team);
}

const ObjectBase* ObjectBase::findTarget() const {
    return findTargetForTeam(-1);
}

const ObjectBase* ObjectBase::findTargetForTeam(int team) const {
    ++targetSearchStats.searches;
    int checkRange = 0;
    bool huntMode = false;

    switch(attackMode) {
        case GUARD:
        case HOLD: {
            checkRange = getWeaponRange();
        } break;

        case AREAGUARD: {
            // Launchers get extended area guard range due to long weapon range
            checkRange = (getItemID() == Unit_Launcher || getItemID() == Unit_EliteLauncher) ? 12 : 10;
        } break;

        case AMBUSH: {
            checkRange = getViewRange();
        } break;

        case HUNT: {
            huntMode = true;
        } break;

        case STOP:
        default: {
            return nullptr;
        } break;
    }

    if(!huntMode && getItemID() == Unit_Sandworm) {
        checkRange = getViewRange();
    }

    QuantBotMissionAuthority::TargetQueryScope query(*currentGame, *this, team);
    const auto preferEffectiveWeapon = [&](const ObjectBase* initial) -> const ObjectBase* {
        if(!currentGame->usesRazorUnitRules() || initial == nullptr || getItemID() == Unit_Saboteur) return initial;
        const auto* shooter = dynamic_cast<const UnitBase*>(this);
        const int projectile = shooter ? shooter->getBulletType()
            : getItemID() == Structure_RocketTurret ? Bullet_TurretRocket : Bullet_ShellTurret;
        const auto tier = [&](const ObjectBase* candidate) {
            const auto* unit = dynamic_cast<const UnitBase*>(candidate);
            if(!unit) return 1;
            int bullet = projectile;
            if((getItemID() == Unit_Trooper || getItemID() == Unit_Troopers || getItemID() == Unit_RocketTrike
                || getItemID() == Unit_EliteSiegeTank) && getWeaponDistanceTo(*candidate) <= 2)
                bullet = getItemID() == Unit_EliteSiegeTank ? Bullet_ShellLarge : Bullet_ShellSmall;
            const int multiplier = RazorMissionRules::scaleUnitDamage(256, bullet, getItemID(), *unit, false);
            if(const auto* victim = candidate->getTarget(); victim && victim->getOwner()->getTeamID() == owner->getTeamID())
                return 2;
            return multiplier < 256 ? 0 : multiplier > 256 ? 2 : 1;
        };
        const ObjectBase* best = initial;
        int bestTier = tier(initial);
        if(bestTier == 2) return initial;
        FixPoint bestDistance = getWeaponDistanceTo(*initial);
        const auto* aircraft = managedAutonomousAircraft(*this);
        for(const UnitBase* candidate : unitList) {
            if(candidate == this || !allowsMissionTarget(*candidate, team) || !canAttack(candidate)
               || isAutonomousTargetVetoed(*this, *candidate, aircraft)) continue;
            const FixPoint distance = getWeaponDistanceTo(*candidate);
            if(distance > (huntMode ? getWeaponRangeAgainst(candidate) : std::max(checkRange, getWeaponRangeAgainst(candidate)))) continue;
            if(!candidate->isVisible(owner->getTeamID()) || !currentGameMap->terrainAttackReachable(*this, *candidate)) continue;
            const int candidateTier = tier(candidate);
            if(candidateTier > bestTier || (candidateTier == bestTier && distance < bestDistance)) {
                best = candidate;
                bestTier = candidateTier;
                bestDistance = distance;
            }
        }
        return best;
    };
    // Special handling for Ornithopter: check if this is an Ornithopter and if so,
    // skip the spatial grid to let Ornithopter::findTarget() handle QuantBot-style scoring
    if(!isOrnithopterUnit(getItemID())) {
        if(const SpatialGrid* grid = currentGame->getSpatialGrid()) {
            bool terrainRejected=false;
            if(const ObjectBase* target = findTargetViaGrid(*this, *grid, checkRange, huntMode, team, &terrainRejected)) {
                return preferEffectiveWeapon(target);
            }
            if(terrainRejected) return nullptr;
        }
    }

    return preferEffectiveWeapon(huntMode ? findClosestTargetLegacy(*this, team) : findTargetLegacy(*this, checkRange, team));
}

int ObjectBase::getViewRange() const {
    const int base = currentGame->objectData.data[itemID][getProductionHouseID()].viewrange;
    return base + (ModManager::instance().isTornieFamilyContentActive() && owner
        ? owner->radarSightBonus(itemID) : 0);
}

int ObjectBase::getAreaGuardRange() const {
    return 2*getWeaponRange();
}

int ObjectBase::getWeaponRange() const {
    const int base = currentGame->objectData.data[itemID][getProductionHouseID()].weaponrange;
    return base + (ModManager::instance().isTornieFamilyContentActive() && owner
        ? owner->radarWeaponRangeBonus(itemID, base) : 0);
}

int ObjectBase::getWeaponRangeAgainst(const ObjectBase* object) const {
    const int range = getWeaponRange();
    if(object == nullptr || !isAUnit() || !currentGame->usesRazorUnitRules()) return range;
    if(object->isAFlyingUnit() && !isAFlyingUnit()) return 3*range;
    return itemID == Unit_Saboteur && object->isAStructure() ? 0 : range;
}

FixPoint ObjectBase::getWeaponDistanceTo(const ObjectBase& object) const {
    if(currentGame->usesRazorUnitRules()) {
        // ROM 0x9DA, used by the firing gate at 0x1AF42: positions, not rounded tile locations,
        // and max(dx,dy) + min(dx,dy)/2, not the engine's octile/Euclidean distances.
        return FixPoint(DynastyProjectile::distance(getCenterPoint()*4, object.getClosestCenterPoint(location)*4))
            / (TILESIZE*4);
    }
    return blockDistance(location, object.getClosestPoint(location));
}

int ObjectBase::antiAircraftRange() const {
    if(!currentGame->usesRazorUnitRules() || !hackUnitHitsAircraft(ModManager::instance().getMegaDriveHack(), itemID)) return 0;
    return 3*getWeaponRange();
}

int ObjectBase::getWeaponReloadTime() const {
    const int base = currentGame->objectData.data[itemID][getProductionHouseID()].weaponreloadtime;
    return itemID == Structure_Chemipost && ModManager::instance().isTornieFamilyContentActive()
        ? healing::reload(base, static_cast<const StructureBase*>(this)->getTechnologyHouseID()) : base;
}

int ObjectBase::getInfSpawnProp() const {
    return currentGame->objectData.data[itemID][getProductionHouseID()].infspawnprop;
}

ObjectBase* ObjectBase::createObject(int itemID, House* Owner, bool byScenario, int productionHouseID) {
    if(!ModManager::instance().supportsItem(itemID)) {
        SDL_Log("ObjectBase::createObject(): rejected ItemID %d: the active mod does not have it", itemID);
        return nullptr;
    }

    const bool razor = ModManager::instance().isMegaDriveContentActive();
    // Full Version puts the turret on the other one of these two (units/RazorVehicle.h).
    const bool fullVersion = ModManager::instance().getMegaDriveHack() == MegaDriveHack::FullVersion;
    ObjectBase* newObject = nullptr;
    switch(itemID) {
        case Structure_Barracks:            newObject = new Barracks(Owner); break;
        case Structure_ConstructionYard:    newObject = new ConstructionYard(Owner); break;
        case Structure_GunTurret:           newObject = new GunTurret(Owner); break;
        case Structure_Slowpost:            newObject = new Scoutpost(Owner, Structure_Slowpost); break;
        case Structure_HeavyFactory:        newObject = new HeavyFactory(Owner); break;
        case Structure_HighTechFactory:     newObject = new HighTechFactory(Owner); break;
        case Structure_IX:                  if(razor && currentGame->megaDriveRules().ownFactoryLists) newObject = new IXFactory(Owner);
                                            else newObject = new IX(Owner);
                                            break;
        case Structure_LightFactory:        newObject = new LightFactory(Owner); break;
        case Structure_Palace:              newObject = new Palace(Owner); break;
        case Structure_Radar:               newObject = new Radar(Owner); break;
        case Structure_Refinery:            newObject = new Refinery(Owner); break;
        case Structure_Doublefinery:        newObject = new Refinery(Owner, Structure_Doublefinery); break;
        case Structure_RepairYard:          newObject = new RepairYard(Owner); break;
        case Structure_RocketTurret:        newObject = new RocketTurret(Owner); break;
        case Structure_Silo:                newObject = new Silo(Owner); break;
        case Structure_StarPort:            newObject = new StarPort(Owner); break;
        case Structure_Wall:                newObject = new Wall(Owner); break;
        case Structure_WindTrap:            newObject = new WindTrap(Owner); break;
        case Structure_AdvancedWindTrap:    newObject = new AdvancedWindTrap(Owner); break;
        case Structure_AdvancedWindTrapMK2: newObject = new AdvancedWindTrap(Owner, Structure_AdvancedWindTrapMK2); break;
        case Structure_AdvancedWindTrapMK3: newObject = new AdvancedWindTrap(Owner, Structure_AdvancedWindTrapMK3); break;
        case Structure_Worfinery:           newObject = new Worfinery(Owner); break;
        case Structure_TechCenter:          newObject = new TechCenter(Owner); break;
        case Structure_ResearchLab:         newObject = new ResearchLab(Owner); break;
        case Structure_Scoutpost:           newObject = new Scoutpost(Owner); break;
        case Structure_Flamepost:           newObject = new Scoutpost(Owner, Structure_Flamepost); break;
        case Structure_Chemipost:           newObject = new Scoutpost(Owner, Structure_Chemipost); break;
        case Structure_LoveFactory:         newObject = new LoveFactory(Owner); break;
        case Structure_ChaosFactory:        newObject = new ChaosFactory(Owner); break;
        case Structure_WOR:                 newObject = new WOR(Owner); break;
        case Structure_NuclearPlant:        newObject = new NuclearPlant(Owner); break;
        case Structure_PoliceStation:       newObject = new PoliceStation(Owner); break;
        case Structure_ZoneResidential:     newObject = new ResidentialZone(Owner); break;
        case Structure_ZoneCommercial:      newObject = new CommercialZone(Owner); break;
        case Structure_ZoneIndustrial:      newObject = new IndustrialZone(Owner); break;
        case Structure_Stadium:             newObject = new Stadium(Owner); break;
        case Structure_Park:                newObject = new Park(Owner); break;
        case Structure_Airport:             newObject = new Airport(Owner); break;

        case Unit_Carryall:                 newObject = new Carryall(Owner); break;
        case Unit_ChemicalCarryall:         newObject = new ChemicalCarryall(Owner); break;
        case Unit_Devastator:               newObject = new Devastator(Owner); break;
        case Unit_Deviator:                 newObject = new Deviator(Owner); break;
        case Unit_Frigate:                  newObject = new Frigate(Owner); break;
        case Unit_Harvester:                newObject = new Harvester(Owner); break;
        case Unit_CapacityHarvester:        newObject = new Harvester(Owner, Unit_CapacityHarvester); break;
        case Unit_FastHarvester:            newObject = new Harvester(Owner, Unit_FastHarvester); break;
        case Unit_RebelHarvester:           newObject = new RebelHarvester(Owner); break;
        case Unit_Soldier:                  newObject = new Soldier(Owner); break;
        // Squads are units of their own only where Game::fieldsSquads() says so.
        case Unit_Infantry:                 if(currentGame->fieldsSquads()) newObject = new Soldier(Owner, Unit_Infantry); break;
        case Unit_Troopers:                 if(currentGame->fieldsSquads()) newObject = new Trooper(Owner, Unit_Troopers); break;
        case Unit_Launcher:                 newObject = new Launcher(Owner); break;
        case Unit_MCV:                      newObject = new MCV(Owner); break;
        case Unit_Ornithopter:              newObject = new Ornithopter(Owner); break;
        case Unit_EliteOrnithopter:         newObject = new Ornithopter(Owner, Unit_EliteOrnithopter); break;
        case Unit_Quad:                     newObject = new Quad(Owner); break;
        case Unit_RaiderQuad:               newObject = new Quad(Owner, Unit_RaiderQuad); break;
        case Unit_Saboteur:                 newObject = new Saboteur(Owner); break;
        // Every sandworm belongs to the Natives house, whoever asked for it (a map, a
        // reinforcement, a mod): worms must never show up as some player's unit.
        case Unit_Sandworm:                 newObject = new Sandworm(currentGame->getOrCreateNativesHouse()); break;
        case Unit_TameSandworm:             newObject = new Sandworm(Owner, Unit_TameSandworm); break;
        case Unit_SiegeTank:                newObject = new SiegeTank(Owner); break;
        case Unit_SonicTank:                newObject = new SonicTank(Owner); break;
        case Unit_Tank:                     newObject = new Tank(Owner); break;
        case Unit_RangedTank:              newObject = new Tank(Owner, Unit_RangedTank); break;
        case Unit_SlowTank:                newObject = new Tank(Owner, Unit_SlowTank); break;
        case Unit_Trike:                    newObject = new Trike(Owner); break;
        case Unit_RaiderTrike:              newObject = new RaiderTrike(Owner); break;
        case Unit_Trooper:                  newObject = new Trooper(Owner); break;
        case Unit_AmbientAirplane:          newObject = new AmbientAirplane(Owner); break;
        case Unit_AmbientHelicopter:        newObject = new AmbientHelicopter(Owner); break;
        case Unit_RocketTrike:              if(razor) newObject = new RazorVehicle(Owner, Unit_RocketTrike); else newObject = new RocketTrike(Owner); break;
        case Unit_FlameQuad:                newObject = new FlameQuad(Owner); break;
        case Unit_GasInfantry:              if(razor) newObject = new Soldier(Owner, Unit_GasInfantry); else newObject = new GasInfantry(Owner); break;
        case Unit_FlameTrooper:             newObject = new Trooper(Owner, Unit_FlameTrooper); break;
        case Unit_SonicTrike:               if(razor) newObject = new RazorVehicle(Owner, Unit_SonicTrike); else newObject = new SonicTrike(Owner); break;
        case Unit_FlameTank:                if(razor) newObject = new RazorTank(Owner, Unit_FlameTank); else newObject = new FlameTank(Owner); break;
        case Unit_EliteLauncher:            if(fullVersion) newObject = new RazorTank(Owner, Unit_EliteLauncher); else if(razor) newObject = new RazorVehicle(Owner, Unit_EliteLauncher); else newObject = new EliteLauncher(Owner); break;
        case Unit_EliteSiegeTank:           if(razor) newObject = new RazorTank(Owner, Unit_EliteSiegeTank); else newObject = new EliteSiegeTank(Owner); break;
        case Unit_ChemicalSiegeTank:        if(fullVersion) newObject = new RazorVehicle(Owner, Unit_ChemicalSiegeTank); else if(razor) newObject = new RazorTank(Owner, Unit_ChemicalSiegeTank); else newObject = new ChemicalSiegeTank(Owner); break;
        case Unit_Special: {
            const bool modInitialized = ModManager::instance().isInitialized();
            const bool tornieActive = modInitialized && ModManager::instance().isTornieFamilyContentActive();
            const int houseID = tornieActive
                ? (productionHouseID >= 0 && productionHouseID < NUM_HOUSES
                    ? productionHouseID : Owner->getFactionID())
                : Owner->getHouseID();
            const auto objectDataIxCandidates = discoverHouseSpecialVehicleCandidates([&](int candidate) {
                const auto& data = currentGame->objectData.data[candidate][houseID];
                return HouseSpecialVehicleCandidateData{
                    data.enabled,
                    data.builder,
                    data.prerequisiteStructuresSet[Structure_IX]
                };
            });

            const auto pool = resolveSpecialVehiclePoolForHouse(
                houseID, tornieActive, objectDataIxCandidates);
            std::vector<int> enabledPool;
            for(const int candidate : pool) {
                if(isSpecialVehicleSelectionCandidate(candidate) && currentGame->objectData.data[candidate][houseID].enabled) {
                    enabledPool.push_back(candidate);
                }
            }

            if(!enabledPool.empty()) {
                const int selected = enabledPool.size() == 1
                    ? enabledPool.front()
                    : enabledPool[currentGame->randomGen.rand(
                          static_cast<Sint32>(0), static_cast<Sint32>(enabledPool.size() - 1))];
                if(razor) return createObject(selected, Owner, byScenario, productionHouseID);
                switch(selected) {
                    case Unit_Devastator:      newObject = new Devastator(Owner); break;
                    case Unit_Deviator:        newObject = new Deviator(Owner); break;
                    case Unit_SonicTank:       newObject = new SonicTank(Owner); break;
                    case Unit_FlameTank:       newObject = new FlameTank(Owner); break;
                    case Unit_EliteLauncher:   newObject = new EliteLauncher(Owner); break;
                    case Unit_EliteSiegeTank:  newObject = new EliteSiegeTank(Owner); break;
                    case Unit_ChemicalSiegeTank: newObject = new ChemicalSiegeTank(Owner); break;
                    default: break;
                }
            }
        } break;

        default:                            newObject = nullptr;
                                            SDL_Log("ObjectBase::createObject(): %d is no valid ItemID!",itemID);
                                            break;
    }

    if(newObject == nullptr) {
        return nullptr;
    }

    newObject->byScenario = byScenario;
    if(newObject->isAUnit() && ModManager::instance().isTornieFamilyContentActive()) {
        static_cast<UnitBase*>(newObject)->setProductionHouseID(
            productionHouseID >= 0 && productionHouseID < NUM_HOUSES
                ? productionHouseID : Owner->getFactionID());
        newObject->setHealth(newObject->getMaxHealth());
    }
    if(newObject->isABuilder()) static_cast<BuilderBase*>(newObject)->applyStartUpgradeLevel();

    Uint32 objectID = currentGame->getObjectManager().addObject(newObject);
    newObject->setObjectID(objectID);

    return newObject;
}

ObjectBase* ObjectBase::loadObject(InputStream& stream, int itemID, Uint32 objectID) {
    if(!ModManager::instance().supportsItem(itemID)) {
        SDL_Log("ObjectBase::loadObject(): rejected ItemID %d: the active mod does not have it", itemID);
        return nullptr;
    }
    const bool razor = ModManager::instance().isMegaDriveContentActive();
    // Full Version puts the turret on the other one of these two (units/RazorVehicle.h).
    const bool fullVersion = ModManager::instance().getMegaDriveHack() == MegaDriveHack::FullVersion;
    ObjectBase* newObject = nullptr;
    switch(itemID) {
        case Structure_Barracks:            newObject = new Barracks(stream); break;
        case Structure_ConstructionYard:    newObject = new ConstructionYard(stream); break;
        case Structure_GunTurret:           newObject = new GunTurret(stream); break;
        case Structure_Slowpost:            newObject = new Scoutpost(stream, Structure_Slowpost); break;
        case Structure_HeavyFactory:        newObject = new HeavyFactory(stream); break;
        case Structure_HighTechFactory:     newObject = new HighTechFactory(stream); break;
        case Structure_IX:                  if(ModManager::instance().isMegaDriveContentActive() && currentGame->megaDriveRules().ownFactoryLists) newObject = new IXFactory(stream);
                                            else newObject = new IX(stream);
                                            break;
        case Structure_LightFactory:        newObject = new LightFactory(stream); break;
        case Structure_Palace:              newObject = new Palace(stream); break;
        case Structure_Radar:               newObject = new Radar(stream); break;
        case Structure_Refinery:            newObject = new Refinery(stream); break;
        case Structure_Doublefinery:        newObject = new Refinery(stream, Structure_Doublefinery); break;
        case Structure_RepairYard:          newObject = new RepairYard(stream); break;
        case Structure_RocketTurret:        newObject = new RocketTurret(stream); break;
        case Structure_Silo:                newObject = new Silo(stream); break;
        case Structure_StarPort:            newObject = new StarPort(stream); break;
        case Structure_Wall:                newObject = new Wall(stream); break;
        case Structure_WindTrap:            newObject = new WindTrap(stream); break;
        case Structure_AdvancedWindTrap:    newObject = new AdvancedWindTrap(stream); break;
        case Structure_AdvancedWindTrapMK2: newObject = new AdvancedWindTrap(stream, Structure_AdvancedWindTrapMK2); break;
        case Structure_AdvancedWindTrapMK3: newObject = new AdvancedWindTrap(stream, Structure_AdvancedWindTrapMK3); break;
        case Structure_Worfinery:           newObject = new Worfinery(stream); break;
        case Structure_TechCenter:          newObject = new TechCenter(stream); break;
        case Structure_ResearchLab:         newObject = new ResearchLab(stream); break;
        case Structure_Scoutpost:           newObject = new Scoutpost(stream); break;
        case Structure_Flamepost:           newObject = new Scoutpost(stream, Structure_Flamepost); break;
        case Structure_Chemipost:           newObject = new Scoutpost(stream, Structure_Chemipost); break;
        case Structure_LoveFactory:         newObject = new LoveFactory(stream); break;
        case Structure_ChaosFactory:        newObject = new ChaosFactory(stream); break;
        case Structure_WOR:                 newObject = new WOR(stream); break;
        case Structure_NuclearPlant:        newObject = new NuclearPlant(stream); break;
        case Structure_PoliceStation:       newObject = new PoliceStation(stream); break;
        case Structure_ZoneResidential:     newObject = new ResidentialZone(stream); break;
        case Structure_ZoneCommercial:      newObject = new CommercialZone(stream); break;
        case Structure_ZoneIndustrial:      newObject = new IndustrialZone(stream); break;
        case Structure_Stadium:             newObject = new Stadium(stream); break;
        case Structure_Park:                newObject = new Park(stream); break;
        case Structure_Airport:             newObject = new Airport(stream); break;

        case Unit_Carryall:                 newObject = new Carryall(stream); break;
        case Unit_ChemicalCarryall:         newObject = new ChemicalCarryall(stream); break;
        case Unit_Devastator:               newObject = new Devastator(stream); break;
        case Unit_Deviator:                 newObject = new Deviator(stream); break;
        case Unit_Frigate:                  newObject = new Frigate(stream); break;
        case Unit_Harvester:                newObject = new Harvester(stream); break;
        case Unit_CapacityHarvester:        newObject = new Harvester(stream, Unit_CapacityHarvester); break;
        case Unit_FastHarvester:            newObject = new Harvester(stream, Unit_FastHarvester); break;
        case Unit_RebelHarvester:           newObject = new RebelHarvester(stream); break;
        case Unit_Soldier:                  newObject = new Soldier(stream); break;
        case Unit_Infantry:                 if(currentGame->fieldsSquads()) newObject = new Soldier(stream, Unit_Infantry); break;
        case Unit_Troopers:                 if(currentGame->fieldsSquads()) newObject = new Trooper(stream, Unit_Troopers); break;
        case Unit_Launcher:                 newObject = new Launcher(stream); break;
        case Unit_MCV:                      newObject = new MCV(stream); break;
        case Unit_Ornithopter:              newObject = new Ornithopter(stream); break;
        case Unit_EliteOrnithopter:         newObject = new Ornithopter(stream, Unit_EliteOrnithopter); break;
        case Unit_Quad:                     newObject = new Quad(stream); break;
        case Unit_RaiderQuad:               newObject = new Quad(stream, Unit_RaiderQuad); break;
        case Unit_Saboteur:                 newObject = new Saboteur(stream); break;
        case Unit_Sandworm:                 newObject = new Sandworm(stream); break;
        case Unit_TameSandworm:             newObject = new Sandworm(stream, Unit_TameSandworm); break;
        case Unit_SiegeTank:                newObject = new SiegeTank(stream); break;
        case Unit_SonicTank:                newObject = new SonicTank(stream); break;
        case Unit_Tank:                     newObject = new Tank(stream); break;
        case Unit_RangedTank:               newObject = new Tank(stream, Unit_RangedTank); break;
        case Unit_SlowTank:                 newObject = new Tank(stream, Unit_SlowTank); break;
        case Unit_Trike:                    newObject = new Trike(stream); break;
        case Unit_RaiderTrike:              newObject = new RaiderTrike(stream); break;
        case Unit_Trooper:                  newObject = new Trooper(stream); break;
        case Unit_AmbientAirplane:          newObject = new AmbientAirplane(stream); break;
        case Unit_AmbientHelicopter:        newObject = new AmbientHelicopter(stream); break;
        case Unit_RocketTrike:              if(razor) newObject = new RazorVehicle(stream, Unit_RocketTrike); else newObject = new RocketTrike(stream); break;
        case Unit_FlameQuad:                newObject = new FlameQuad(stream); break;
        case Unit_GasInfantry:              if(razor) newObject = new Soldier(stream, Unit_GasInfantry); else newObject = new GasInfantry(stream); break;
        case Unit_FlameTrooper:             newObject = new Trooper(stream, Unit_FlameTrooper); break;
        case Unit_SonicTrike:               if(razor) newObject = new RazorVehicle(stream, Unit_SonicTrike); else newObject = new SonicTrike(stream); break;
        case Unit_FlameTank:                if(razor) newObject = new RazorTank(stream, Unit_FlameTank); else newObject = new FlameTank(stream); break;
        case Unit_EliteLauncher:            if(fullVersion) newObject = new RazorTank(stream, Unit_EliteLauncher); else if(razor) newObject = new RazorVehicle(stream, Unit_EliteLauncher); else newObject = new EliteLauncher(stream); break;
        case Unit_EliteSiegeTank:           if(razor) newObject = new RazorTank(stream, Unit_EliteSiegeTank); else newObject = new EliteSiegeTank(stream); break;
        case Unit_ChemicalSiegeTank:        if(fullVersion) newObject = new RazorVehicle(stream, Unit_ChemicalSiegeTank); else if(razor) newObject = new RazorTank(stream, Unit_ChemicalSiegeTank); else newObject = new ChemicalSiegeTank(stream); break;

        default:                            newObject = nullptr;
                                            SDL_Log("ObjectBase::loadObject(): %d is no valid ItemID!",itemID);
                                            break;
    }

    if(newObject == nullptr) {
        return nullptr;
    }

    newObject->setObjectID(objectID);

    return newObject;
}

bool ObjectBase::targetInWeaponRange() const {
    const auto* object = target.getObjPointer();
    if(!object) return false;
    // City Plane Defence gives the city airplane the Ornithopter's triple range.
    if(itemID == Structure_RocketTurret
       && (isOrnithopterUnit(object->getItemID())
           || (object->getItemID() == Unit_AmbientAirplane
               && currentGame->getGameInitSettings().getGameOptions().cityPlaneDefence)))
        return DynastyProjectile::distance(getCenterPoint()*4, object->getCenterPoint()*4)
            <= getWeaponRange()*(object->getItemID() == Unit_AmbientAirplane ? AmbientAirplane::turretReachFactor() : 3)*TILESIZE*4;
    return getWeaponDistanceTo(*object) <= getWeaponRangeAgainst(object);
}
