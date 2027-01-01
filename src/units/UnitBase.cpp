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

#include <units/UnitBase.h>
#include <DynastyProjectile.h>
#include <dunecity/HospitalCare.h>
#include <units/SandWorm.h>
#include <units/Trooper.h>
#include <structures/ZoneStructure.h>
#include <dunecity/ZoneGarrisonPolicy.h>
#include <Achievements/AchievementEvents.h>
#include <mod/ModManager.h>
#include <mod/RadarResearch.h>
#include <misc/exceptions.h>
#include <units/DynastyMovement.h>
#include <units/RazorMovement.h>
#include <misc/MegaDriveGraphics.h>
#include <misc/RazorMissionRules.h>
#include <FormationOrders.h>

#include <globals.h>

#include <FileClasses/GFXManager.h>

#include <SoundPlayer.h>
#include <Map.h>
#include <SpatialGrid.h>
#include <Bullet.h>
#include <ScreenBorder.h>
#include <House.h>
#include <audio/sounds.h>

#include <players/HumanPlayer.h>
#include <players/CampaignAIPlayer.h>
#include <players/RazorAIPlayer.h>
#include <players/OriginalCampaignPolicy.h>
#include <players/QuantBotMissionAuthority.h>
#include <players/QuantBotKnowledge.h>

#include <misc/draw_util.h>

#include <AStarSearch.h>

#include <GUI/ObjectInterfaces/UnitInterface.h>

#include <structures/Refinery.h>
#include <structures/HarvesterDropoff.h>
#include <structures/RepairYard.h>
#include <units/Harvester.h>
#include <units/HarvesterHelpers.h>
#include <units/GroundUnit.h>
#include <units/InfantryBase.h>

#define SMOKEDELAY 30
#define UNITIDLETIMER (GAMESPEED_DEFAULT *  160)  // about every 2.5s

UnitBase::UnitBase(House* newOwner) : ObjectBase(newOwner) {

    UnitBase::init();

    drawnAngle = currentGame->randomGen.rand(0, 7);
    angle = drawnAngle;

    goingToRepairYard = false;
    pickedUp = false;
    bFollow = false;
    huntTowardGoal = Coord::Invalid();
    huntTowardRetries = 0;
    guardPoint = Coord::Invalid();
    attackPos = Coord::Invalid();

    moving = false;
    turning = false;
    justStoppedMoving = false;
    xSpeed = 0;
    ySpeed = 0;
    bumpyOffsetX = 0;
    bumpyOffsetY = 0;

    targetDistance = 0;
    targetAngle = INVALID;

    noCloserPointCount = 0;
    nextSpotFound = false;
    nextSpotAngle = drawnAngle;
    recalculatePathTimer = 0;
    nextSpot = Coord::Invalid();
    cachedPathDestination.invalidate();
    cachedPathRevision = 0;

    findTargetTimer = 0;
    primaryWeaponTimer = 0;
    secondaryWeaponTimer = INVALID;

    deviationTimer = INVALID;
    deviationEpisode = DeviationReward::Episode();
}

UnitBase::UnitBase(InputStream& stream) : ObjectBase(stream) {
    restoredFromSave = true;

    UnitBase::init();

    stream.readBools(&goingToRepairYard, &pickedUp, &bFollow);
    guardPoint.x = stream.readSint32();
    guardPoint.y = stream.readSint32();
    attackPos.x = stream.readSint32();
    attackPos.y = stream.readSint32();

    stream.readBools(&moving, &turning, &justStoppedMoving);
    xSpeed = stream.readFixPoint();
    ySpeed = stream.readFixPoint();
    bumpyOffsetX = stream.readFixPoint();
    bumpyOffsetY = stream.readFixPoint();

    targetDistance = stream.readFixPoint();
    targetAngle = stream.readSint8();

    noCloserPointCount = stream.readUint8();
    nextSpotFound = stream.readBool();
    nextSpotAngle = stream.readSint8();
    recalculatePathTimer = stream.readSint32();
    nextSpot.x = stream.readSint32();
    nextSpot.y = stream.readSint32();
    int numPathNodes = stream.readUint32();
    for(int i=0;i<numPathNodes; i++) {
        Sint32 x = stream.readSint32();
        Sint32 y = stream.readSint32();
        pathList.emplace_back(x,y);
    }
    // Objects load in ID order. Resolving a forward target here would clear
    // its ObjectPointer before that target has been constructed.
    cachedPathDestination = destination;
    if(currentGame->getObjectManager().getObject(target.getObjectID()) != nullptr)
        cachedPathDestination = resolvePathDestination();
    cachedPathRevision = (currentGameMap != nullptr) ? currentGameMap->getPathingRevision() : 0;
    
    // Stuck detection fields are transient (not saved) - they reset on load

    findTargetTimer = stream.readSint32();
    primaryWeaponTimer = stream.readSint32();
    secondaryWeaponTimer = stream.readSint32();

    deviationTimer = stream.readSint32();
    if(currentGame->getLoadedSavegameVersion() >= 9849) {
        deviationEpisode.load(stream);
    } else if(owner != nullptr && owner->getHouseID() != originalHouseID) {
        // Older saves record no control interval. The learning ledger is reset on the same
        // load, so a unit that is already borrowed is bootstrapped into a fresh interval:
        // measured coverage then starts immediately instead of waiting for a new capture.
        // The Deviator that took it is not recoverable and is left unknown.
        deviationEpisode.id = currentGame->allocateDeviationEpisode();
        deviationEpisode.startCycle = currentGame->getGameCycleCount();
        deviationEpisode.controllerHouse = owner->getHouseID();
        deviationEpisode.deviatorObjectID = NONE_ID;
        deviationEpisode.rewarded =
            currentGame->getHouse(originalHouseID)->getTeamID() != owner->getTeamID();
    }
    if(currentGame->getLoadedSavegameVersion() >= 9844) {
        dynastyRouteTick=stream.readUint64();
        dynastyStepStart=stream.readUint64(); dynastyStepEnd=stream.readUint64();
        dynastyStartX=stream.readFixPoint(); dynastyStartY=stream.readFixPoint();
        dynastyEndpoint.x=stream.readSint32(); dynastyEndpoint.y=stream.readSint32();
    }
    if(currentGame->getLoadedSavegameVersion() >= 9854) {
        huntTowardGoal.x = stream.readSint32();
        huntTowardGoal.y = stream.readSint32();
        huntTowardRetries = stream.readUint8();
    }
    if(currentGame->getLoadedSavegameVersion() >= 9855) {
        orderQueue.load(stream);
        orderDispatched = stream.readBool();
        orderWalkRetries = stream.readUint8();
        attackMoveBreakOff.x = stream.readSint32();
        attackMoveBreakOff.y = stream.readSint32();
    }
    if(currentGame->getLoadedSavegameVersion() >= 9857) {
        formationGroup = stream.readUint32();
        formationSlot.x = stream.readSint32();
        formationSlot.y = stream.readSint32();
        formationSpeedCap = stream.readFixPoint();
    }
    if(currentGame->getLoadedSavegameVersion() >= 9859) {
        formationHunt = stream.readBool();
        formationFacing = stream.readUint8();
    }
    if(currentGame->getLoadedSavegameVersion() >= 9860) {
        formationFormUp.x = stream.readSint32();
        formationFormUp.y = stream.readSint32();
        formationResume = stream.readUint8();
        formationPaceItem = stream.readUint32();
    }
    if(currentGame->getLoadedSavegameVersion() >= SAVEGAMEVERSION_TORNIE546) {
        const auto savedProductionHouse = stream.readUint32();
        if(savedProductionHouse >= NUM_HOUSES) {
            THROW(std::runtime_error, "Invalid unit production house %u", savedProductionHouse);
        }
        productionHouseID = static_cast<int>(savedProductionHouse);
        slowTimer = std::max(0, stream.readSint32());
        dynastyStepTimeOffset = stream.readFixPoint();
    }
    if(currentGame->getLoadedSavegameVersion() >= SAVEGAMEVERSION_ZONE_GARRISON_SHELTER)
        garrisonRelocationTarget_ = stream.readUint32();

    // A spectator restores the pending work queues as well as the saved
    // units. Keep their negative queued-work sentinels until that work runs.
    if(findTargetTimer < 0 && !currentGame->isSpectating()) {
        findTargetTimer = 0;
    }
    if(recalculatePathTimer < 0 && !currentGame->isSpectating()) {
        recalculatePathTimer = 0;
    }
    syncCaptureClaim();
}

void UnitBase::registerUnit() {
    currentGame->getHouse(originalHouseID)->incrementUnits(itemID, !restoredFromSave);
}

void UnitBase::init() {
    productionHouseID = ModManager::instance().isTornieFamilyContentActive()
        ? House::factionForRuntimeHouse(originalHouseID) : originalHouseID;
    aUnit = true;
    canAttackStuff = true;

    tracked = false;
    turreted = false;
    numWeapons = 0;
    bulletType = Bullet_DRocket;
    lastFiredBulletType = Bullet_DRocket;

    drawnFrame = 0;

    pendingTargetRequest = TargetRequestKind::None;
    pathRequestQueued = false;

    unitList.push_back(this);
    currentGame->invalidateCarryallCandidateIds();
}

int UnitBase::getProductionHouseID() const {
    return ModManager::instance().isTornieFamilyContentActive()
        ? productionHouseID : originalHouseID;
}

void UnitBase::setProductionHouseID(int houseID) {
    // Explicit technology columns are factions, not runtime co-op house slots.
    productionHouseID = (houseID >= 0 && houseID < NUM_HOUSES) ? houseID
        : (ModManager::instance().isTornieFamilyContentActive()
            ? House::factionForRuntimeHouse(originalHouseID) : originalHouseID);
}

bool UnitBase::canCaptureStructures() const {
    return itemID == Unit_Soldier || itemID == Unit_Trooper || itemID == Unit_Infantry || itemID == Unit_Troopers
        || (ModManager::instance().isTornieFamilyContentActive() && itemID == Unit_FlameTrooper)
        || (itemID == Unit_GasInfantry && ModManager::instance().isMegaDriveContentActive());
}

UnitBase::~UnitBase() {
    if(captureClaimHouse_ != nullptr) captureClaimHouse_->releaseCaptureClaim(captureClaim_);
    pathList.clear();
    removeFromSelectionLists();

    // An observed game has no local player while INIMapLoader places scenario
    // units, and a unit that cannot stand where the map puts it is destroyed
    // right there. Group lists only exist for a local player.
    if(pLocalPlayer != nullptr) {
        for(int i=0; i < NUMSELECTEDLISTS; i++) {
            pLocalPlayer->getGroupList(i).erase(objectID);
        }
    }

    currentGame->getObjectManager().removeObject(objectID);
    unitList.remove(this);
    currentGame->invalidateCarryallCandidateIds();
}


void UnitBase::save(OutputStream& stream) const {

    ObjectBase::save(stream);

    stream.writeBools(goingToRepairYard, pickedUp, bFollow);
    stream.writeSint32(guardPoint.x);
    stream.writeSint32(guardPoint.y);
    stream.writeSint32(attackPos.x);
    stream.writeSint32(attackPos.y);

    stream.writeBools(moving, turning, justStoppedMoving);
    stream.writeFixPoint(xSpeed);
    stream.writeFixPoint(ySpeed);
    stream.writeFixPoint(bumpyOffsetX);
    stream.writeFixPoint(bumpyOffsetY);

    stream.writeFixPoint(targetDistance);
    stream.writeSint8(targetAngle);

    stream.writeUint8(noCloserPointCount);
    stream.writeBool(nextSpotFound);
    stream.writeSint8(nextSpotAngle);
    stream.writeSint32(recalculatePathTimer);
    stream.writeSint32(nextSpot.x);
    stream.writeSint32(nextSpot.y);
    stream.writeUint32(pathList.size());
    for(const Coord& coord : pathList) {
        stream.writeSint32(coord.x);
        stream.writeSint32(coord.y);
    }
    
    // Stuck detection fields are transient (not saved)

    stream.writeSint32(findTargetTimer);
    stream.writeSint32(primaryWeaponTimer);
    stream.writeSint32(secondaryWeaponTimer);

    stream.writeSint32(deviationTimer);
    deviationEpisode.save(stream);
    stream.writeUint64(dynastyRouteTick);
    stream.writeUint64(dynastyStepStart); stream.writeUint64(dynastyStepEnd);
    stream.writeFixPoint(dynastyStartX); stream.writeFixPoint(dynastyStartY);
    stream.writeSint32(dynastyEndpoint.x); stream.writeSint32(dynastyEndpoint.y);
    stream.writeSint32(huntTowardGoal.x);
    stream.writeSint32(huntTowardGoal.y);
    stream.writeUint8(huntTowardRetries);
    orderQueue.save(stream);
    stream.writeBool(orderDispatched);
    stream.writeUint8(orderWalkRetries);
    stream.writeSint32(attackMoveBreakOff.x);
    stream.writeSint32(attackMoveBreakOff.y);
    stream.writeUint32(formationGroup);
    stream.writeSint32(formationSlot.x);
    stream.writeSint32(formationSlot.y);
    stream.writeFixPoint(formationSpeedCap);
    stream.writeBool(formationHunt);
    stream.writeUint8(formationFacing);
    stream.writeSint32(formationFormUp.x);
    stream.writeSint32(formationFormUp.y);
    stream.writeUint8(formationResume);
    stream.writeUint32(formationPaceItem);
    stream.writeUint32(productionHouseID);
    stream.writeSint32(slowTimer);
    stream.writeFixPoint(dynastyStepTimeOffset);
    stream.writeUint32(garrisonRelocationTarget_);
}

// Network-only continuation state. Ordinary saved games deliberately reset this.
void UnitBase::saveObserverRuntime(OutputStream& s) const {
    s.writeUint8(static_cast<Uint8>(pendingTargetRequest)); s.writeBool(pathRequestQueued);
    s.writeSint32(cachedPathDestination.x); s.writeSint32(cachedPathDestination.y);
    s.writeUint32(cachedPathRevision); s.writeFixPoint(lastDistanceToDestination);
    s.writeUint8(noProgressCount); s.writeSint32(carryallRequestCooldown);
    // Observer runtime 7: the long-stall rescue clock. A spectator that restarted these would
    // grant every stalled unit a fresh thirty seconds the host is not giving it, and would then
    // book transport on a different cycle than the host did.
    s.writeUint32(lastProgressCycle);
    s.writeSint32(stallAnchor.x); s.writeSint32(stallAnchor.y);
    s.writeUint32(stallIntentTarget);
    s.writeSint32(stallIntentDestination.x); s.writeSint32(stallIntentDestination.y);
}
void UnitBase::loadObserverRuntime(InputStream& s) {
    const auto kind=s.readUint8();
    if(kind>static_cast<Uint8>(TargetRequestKind::Acquire)) throw std::runtime_error("Invalid target request");
    pendingTargetRequest=static_cast<TargetRequestKind>(kind); pathRequestQueued=s.readBool();
    cachedPathDestination.x=s.readSint32(); cachedPathDestination.y=s.readSint32();
    cachedPathRevision=s.readUint32(); lastDistanceToDestination=s.readFixPoint();
    noProgressCount=s.readUint8(); carryallRequestCooldown=s.readSint32();
    lastProgressCycle=s.readUint32();
    stallAnchor.x=s.readSint32(); stallAnchor.y=s.readSint32();
    stallIntentTarget=s.readUint32();
    stallIntentDestination.x=s.readSint32(); stallIntentDestination.y=s.readSint32();
    // A clock stamped in the future would never expire, so a malformed stream is rejected here
    // rather than silently disabling the rescue for the whole spectated match.
    if(currentGame!=nullptr && lastProgressCycle>currentGame->getGameCycleCount())
        throw std::runtime_error("Invalid spectator stall clock");
}

bool UnitBase::usesLauncherRocketPair() const {
    // In the Razor mod every unit that fires twice does it like the launchers (ROM 0x25DC8).
    return itemID == Unit_Launcher || itemID == Unit_EliteLauncher || currentGame->usesRazorUnitRules();
}

bool UnitBase::firesTwice() const {
    if(numWeapons > 0 && currentGame->usesRazorUnitRules()) {
        if(const auto* rom = RazorMovement::unit(itemID)) return rom->firesTwice;
    }
    return numWeapons == 2;
}

bool UnitBase::canFireSecondaryWeapon() const {
    if(usesLauncherRocketPair()) {
        // Dynasty fires the second rocket only above half health, so a launcher at
        // exactly 50% already fires singles. isBadlyDamaged() is strictly below half
        // and keeps that meaning everywhere else in the engine.
        return getHealth()*2 > getMaxHealth();
    }
    return !isBadlyDamaged();
}

namespace {
/// The Razor mod's Trooper and Wolverine have two weapons: a gun up close and mini-rockets, which hit as hard, beyond
/// 2 tiles and 6 tiles. Distance alone decides, for aircraft as well (ROM 0x1B00A, table 0x25DD8). In the other hacks
/// the Troopers have them, squad and single man; Full Version's Fremen carry a cannon and the anti-aircraft rocket.
/// \return the projectile, or -1 for every other unit and mod
int razorBulletByDistance(int itemID, int houseID, const Coord& from, const Coord& to) {
    const MegaDriveHack hack = ModManager::instance().getMegaDriveHack();
    if(hack == MegaDriveHack::None) return -1;
    // The same position-distance as the ROM's firing gate (0x9DA), also used for the
    // weapon switch at 0x1B04A. Euclidean distance kept the weak gun out past two tiles on diagonals.
    const FixPoint distance = FixPoint(DynastyProjectile::distance(from*4, to*4))/4;
    const bool trooper = itemID == Unit_Trooper;
    if(hack != MegaDriveHack::Razor) {
        if(!trooper && itemID != Unit_Troopers) return -1;
        const bool fullVersion = hack == MegaDriveHack::FullVersion;
        if(fullVersion && houseID == HOUSE_FREMEN) return distance > 2*TILESIZE ? Bullet_TurretRocket : Bullet_ShellMedium;
        return distance > (fullVersion ? 3 : 2)*TILESIZE ? Bullet_SmallRocket : Bullet_ShellSmall;
    }
    if(!trooper && itemID != Unit_EliteSiegeTank) return -1;
    if(distance > (trooper ? 2 : 6)*TILESIZE) return Bullet_SmallRocket;
    return trooper ? Bullet_ShellSmall : Bullet_ShellLarge;
}
}

bool UnitBase::attack() {

    if(numWeapons) {
        if((primaryWeaponTimer == 0) || (firesTwice() && (secondaryWeaponTimer == 0) && canFireSecondaryWeapon())) {

            Coord targetCenterPoint;
            Coord centerPoint = getCenterPoint();
            bool bAirBullet;

            ObjectBase* pObject = target.getObjPointer();
            if(pObject != nullptr) {
                // Launcher and Deviator rockets aim at a building's centre and scatter from there, as Dune
                // Dynasty and OpenDUNE aim (Tools_Index_GetTile); every other weapon keeps Dune Legacy's
                // nearest footprint tile (docs/handover/2026-11-30-launcher-accuracy.md).
                const bool rocketAtBuilding = pObject->isAStructure()
                    && (bulletType == Bullet_Rocket || bulletType == Bullet_DRocket);
                targetCenterPoint = rocketAtBuilding ? pObject->getCenterPoint() : pObject->getClosestCenterPoint(location);
                bAirBullet = pObject->isAFlyingUnit();
            } else {
                targetCenterPoint = currentGameMap->getTile(attackPos)->getCenterPoint();
                bAirBullet = false;
            }

            int currentBulletType = bulletType;
            Sint32 currentWeaponDamage = currentGame->objectData.data[itemID][getProductionHouseID()].weapondamage;
            if(ModManager::instance().isTornieFamilyContentActive()) {
                currentWeaponDamage = owner->radarAttackDamage(itemID, currentWeaponDamage);
            }

            if(const int razorBullet = razorBulletByDistance(itemID, getProductionHouseID(), centerPoint, targetCenterPoint); razorBullet >= 0) {
                currentBulletType = razorBullet;
            } else if(getItemID() == Unit_Trooper && !bAirBullet
               && (!ModManager::instance().isTornieFamilyContentActive() || currentBulletType != Bullet_Flame)) {
                // Troopers change weapon type depending on distance

                FixPoint distance = distanceFrom(centerPoint, targetCenterPoint);
                if(distance <= 2*TILESIZE) {
                    currentBulletType = Bullet_ShellSmall;
                } else {
                    currentWeaponDamage -= currentWeaponDamage/4;
                }
            }
            // Dynasty: Launchers and Deviators use same rocket type for both ground and air
            // Air targets double the arming/steering counter; the impact destination stays fixed.

            if(primaryWeaponTimer == 0) {
                // MULTIPLAYER-SAFE: Track launcher unit firing at ornithopters
                if((getItemID() == Unit_Launcher || getItemID() == Unit_Deviator) && 
                   pObject && isOrnithopterUnit(pObject->getItemID())) {
                    currentGame->combatStats.launcherFiresOnOrni++;
                    currentGame->combatStats.launcherRocketsSpawned++;
                }
                if(ModManager::instance().isTornieFamilyContentActive()
                   && (getItemID() == Unit_Trooper || getItemID() == Unit_FlameTrooper)
                   && currentBulletType == Bullet_Flame) {
                    currentWeaponDamage = static_cast<Trooper*>(this)->flameWeaponDamage(currentWeaponDamage);
                }
                
                bulletList.push_back( new Bullet( objectID, &centerPoint, &targetCenterPoint, currentBulletType, currentWeaponDamage, bAirBullet, pObject) );
                if(pObject != nullptr) {
                    currentGameMap->viewMap(pObject->getOwner()->getHouseID(), location, 2);
                }
                lastFiredBulletType = currentBulletType;
                enhancedCombatAnimationStartMs = currentGame->getGameTime();
                enhancedRenderInteractionKey = -1;
                if(!soundPlayer->playModAttackSoundAt(itemID, location, currentBulletType)) playAttackSound();
                // A launcher restarts this timer on its second rocket; arming it here
                // too means an interrupted pair still reloads instead of stalling.
                primaryWeaponTimer = getWeaponReloadTime();

                secondaryWeaponTimer = usesLauncherRocketPair() ? launcherBurstGapCycles
                                                                : defaultSecondaryWeaponCycles;
                // The hack's second shot follows 15 to 30 frames after the first, never at a fixed beat.
                if(firesTwice() && currentGame->usesRazorUnitRules())
                    secondaryWeaponTimer = currentGame->randomGen.rand(16, 31);

                if(attackPos && getItemID() != Unit_SonicTank && currentGameMap->getTile(attackPos)->isSpiceBloom()) {
                    setDestination(location);
                    forced = false;
                    attackPos.invalidate();
                }

                // shorten deviation time
                if(deviationTimer > 0) {
                    deviationTimer = std::max(0, deviationTimer
                        - MILLI2CYCLES(currentGame->usesRazorUnitRules() ? 1000 : 20*1000));
                }
            }

            if(firesTwice() && (secondaryWeaponTimer == 0) && canFireSecondaryWeapon()) {
                // MULTIPLAYER-SAFE: Track launcher unit secondary weapon firing at ornithopters
                if((getItemID() == Unit_Launcher || getItemID() == Unit_Deviator) && 
                   pObject && isOrnithopterUnit(pObject->getItemID())) {
                    currentGame->combatStats.launcherFiresOnOrni++;
                    currentGame->combatStats.launcherRocketsSpawned++;
                }
                
                bulletList.push_back( new Bullet( objectID, &centerPoint, &targetCenterPoint, currentBulletType, currentWeaponDamage, bAirBullet, pObject) );
                if(pObject != nullptr) {
                    currentGameMap->viewMap(pObject->getOwner()->getHouseID(), location, 2);
                }
                lastFiredBulletType = currentBulletType;
                enhancedCombatAnimationStartMs = currentGame->getGameTime();
                enhancedRenderInteractionKey = -1;
                if(!soundPlayer->playModAttackSoundAt(itemID, location, currentBulletType)) playAttackSound();
                secondaryWeaponTimer = INVALID;

                if(usesLauncherRocketPair()) {
                    // Dynasty's long launcher delay starts on the second rocket of the
                    // pair, not the first, so the next pair is a full reload away.
                    primaryWeaponTimer = getWeaponReloadTime();
                }

                if(attackPos && getItemID() != Unit_SonicTank && currentGameMap->getTile(attackPos)->isSpiceBloom()) {
                    setDestination(location);
                    forced = false;
                    attackPos.invalidate();
                }

                // shorten deviation time
                if(deviationTimer > 0) {
                    deviationTimer = std::max(0, deviationTimer
                        - MILLI2CYCLES(currentGame->usesRazorUnitRules() ? 1000 : 20*1000));
                }
            }

            return true;
        }
    }
    return false;
}

bool UnitBase::drawEnhancedUnitSprite(int x, int y, int idleDirection,
                                      int combatDirection) {
    const Uint32 nowMs = currentGame->getGameTime();
    auto state = (moving || turning)
        ? GFXManager::EnhancedUnitState::Movement
        : GFXManager::EnhancedUnitState::Idle;
    int renderDirection = drawnAngle;
    if(state == GFXManager::EnhancedUnitState::Idle
       && idleDirection >= 0 && idleDirection < NUM_ANGLES) {
        renderDirection = idleDirection;
    }
    Uint32 elapsedMs = nowMs + getObjectID() * 97u;

    if(getItemID() == Unit_Soldier && (moving || turning)) {
        // Starting to move resumes the gait, never a stationary recovery pose.
        enhancedCombatAnimationStartMs = std::numeric_limits<Uint32>::max();
    }
    if(enhancedCombatAnimationStartMs != std::numeric_limits<Uint32>::max()) {
        const int firingDirection = combatDirection >= 0 && combatDirection < NUM_ANGLES
            ? combatDirection
            : renderDirection;
        const Uint32 combatDuration = pGFXManager->getEnhancedUnitAnimationDuration(
            getItemID(), getOwner()->getHouseID(), GFXManager::EnhancedUnitState::Combat,
            firingDirection);
        const Uint32 combatElapsed = nowMs - enhancedCombatAnimationStartMs;
        const Uint32 recoveryDuration = pGFXManager->getEnhancedUnitAnimationDuration(
            getItemID(), getOwner()->getHouseID(), GFXManager::EnhancedUnitState::CombatReturn,
            firingDirection);
        if(combatDuration > 0 && combatElapsed < combatDuration) {
            state = GFXManager::EnhancedUnitState::Combat;
            renderDirection = firingDirection;
            elapsedMs = combatElapsed;
        } else if(combatDuration > 0 && recoveryDuration > 0
                  && combatElapsed - combatDuration < recoveryDuration) {
            state = GFXManager::EnhancedUnitState::CombatReturn;
            renderDirection = firingDirection;
            elapsedMs = combatElapsed - combatDuration;
        } else {
            enhancedCombatAnimationStartMs = std::numeric_limits<Uint32>::max();
        }
    }

    if(!pGFXManager->hasEnhancedUnitAnimation(getItemID(), getOwner()->getHouseID(),
                                              state, renderDirection)) {
        return false;
    }

    const auto renderMode = pGFXManager->getEnhancedUnitRenderMode(
        getItemID(), getOwner()->getHouseID(), state, renderDirection);
    if(renderMode == GFXManager::EnhancedRenderMode::Layered) {
        return false;
    }

    if(renderMode == GFXManager::EnhancedRenderMode::Random) {
        const int interactionKey = static_cast<int>(state) * NUM_ANGLES + renderDirection;
        if(interactionKey != enhancedRenderInteractionKey) {
            enhancedRenderInteractionKey = interactionKey;
            ++enhancedRenderInteractionSequence;
            Uint32 hash = getObjectID() * 2654435761u;
            hash ^= enhancedRenderInteractionSequence * 2246822519u;
            hash ^= static_cast<Uint32>(interactionKey + 1) * 3266489917u;
            hash ^= hash >> 16;
            enhancedRenderInteractionUsesFull = (hash & 1u) != 0;
        }
        if(!enhancedRenderInteractionUsesFull) {
            return false;
        }
    } else {
        enhancedRenderInteractionKey = -1;
    }

    return pGFXManager->drawEnhancedUnit(getItemID(), getOwner()->getHouseID(),
                                         currentZoomlevel, state, renderDirection,
                                         elapsedMs, x, y);
}

void UnitBase::blitToScreen() {
    int x = screenborder->world2screenX(realX);
    int y = screenborder->world2screenY(realY);

    // Sprite textures are invalidated when a game or mod is loaded. The Sonic
    // Trike may already exist at that point (notably on loaded custom maps), so
    // refresh its cached raw pointers before drawing it.
    if(getItemID() == Unit_SonicTrike) {
        graphic = pGFXManager->getObjPic(graphicID, getOwner()->getHouseID());
    }

    SDL_Texture* pUnitGraphic = graphic[currentZoomlevel];
    if(pUnitGraphic == nullptr) {
        return;
    }
    SDL_Rect source = calcSpriteSourceRect(pUnitGraphic, drawnAngle, numImagesX, drawnFrame, numImagesY);
    SDL_Rect dest = calcSpriteDrawingRect( pUnitGraphic, x, y, numImagesX, numImagesY, HAlign::Center, VAlign::Center);

    const Uint8 dune2rBlend = pGFXManager->getDune2RVisualBlend();
    bool classicDrawn = false;
    if(dune2rBlend > 0 && dune2rBlend < SDL_ALPHA_OPAQUE) {
        SDL_RenderCopy(renderer, pUnitGraphic, &source, &dest);
        classicDrawn = true;
    }

    if(!drawEnhancedUnitSprite(x, y)
       && !pGFXManager->drawHDObjPic(graphicID, getOwner()->getHouseID(), currentZoomlevel,
                                  drawnAngle, numImagesX, drawnFrame, numImagesY, x, y)
       && !classicDrawn) {
        SDL_RenderCopy(renderer, pUnitGraphic, &source, &dest);
    }

    if(isBadlyDamaged()) {
        drawSmoke(x, y);
    }
}

void UnitBase::blitCarried(FixPoint x, FixPoint y, int angle) {
    // Every unit class knows how to draw itself, so the load is drawn by its own code from a
    // borrowed position. Drawing runs between simulation steps; both are put back before return.
    const FixPoint ownX = realX, ownY = realY;
    const auto ownAngle = drawnAngle;
    const auto ownRotation = this->angle;
    realX = x;
    realY = y;
    drawnAngle = angle;
    this->angle = angle;
    blitToScreen();
    realX = ownX;
    realY = ownY;
    drawnAngle = ownAngle;
    this->angle = ownRotation;
}

ObjectInterface* UnitBase::getInterfaceContainer() {
    // isRespondable() still gates the owner's own panel (a unit inside a carryall has no
    // action bar), but an observer inspects any unit's real state regardless.
    if((currentGame->canControlHouse(owner) && isRespondable()) || debug
       || (currentGame != nullptr && currentGame->isObserving())) {
        return UnitInterface::create(objectID);
    } else {
        return DefaultObjectInterface::create(objectID);
    }
}

int UnitBase::getCurrentAttackAngle() const {
    return drawnAngle;
}

void UnitBase::deploy(const Coord& newLocation) {
    QuantBotMissionAuthority::IssuerScope continuation(*currentGame, QuantBotMissionAuthority::NoScope);

    if(currentGameMap->tileExists(newLocation)) {
        setLocation(newLocation);

        if (guardPoint.isInvalid())
            guardPoint = location;
        setDestination(guardPoint);
        pickedUp = false;
        setRespondable(true);
        setActive(true);
        setVisible(VIS_ALL, true);
        setForced(false);

        // Deployment logic to hopefully stop units freezing
        if (getAttackMode() == CARRYALLREQUESTED || getAttackMode() == HUNT) {
            if(isHarvesterLikeUnit(getItemID())) {
                doSetAttackMode(HARVEST);
            } else {
                doSetAttackMode(GUARD);
            }
        }

        // A unit the map starts with did not drive onto its tile, so the bloom under it waits
        // for a unit that does. Setting it off here killed the unit, and the health from its
        // [UNITS] line then revived it without its visibility: a unit nobody could see or
        // target, whose house could never be defeated (reworked Atreides mission 13).
        if(isAGroundUnit() && !isSandwormUnit(getItemID()) && !deployingAtMapStart) {
            if(currentGameMap->getTile(location)->isSpiceBloom()) {
                currentGameMap->getTile(location)->triggerSpiceBloom(getOwner());
                
                // Check if unit should be destroyed by the bloom. Same authority as
                // ObjectBase::handleDamage: an observer's view anchor is an AI faction, and
                // watching must not make its units survive a bloom they would have died in.
                const bool isImmortal = currentGame->localHumanImmortalityApplies()
                                        && getOwner() == pLocalHouse;

                if(!isImmortal) {
                    setHealth(0);
                    setVisible(VIS_ALL, false);
                }
            } else if(currentGameMap->getTile(location)->isSpecialBloom()){
                currentGameMap->getTile(location)->triggerSpecialBloom(getOwner());
            }
        }
        if(AITelemetry::log().repairActive())
            AITelemetry::log().repairDelivered(currentGame->getGameCycleCount(), owner->getHouseID(),
                getObjectID(), isActive() && getHealth() > 0);

        // Offline observation has no controlling player: Game::setupSpectatorView()
        // only builds the detached view object after the map has been loaded, so
        // units pre-placed by INIMapLoader deploy while pLocalPlayer is still null.
        // The owner can still match the anchor house, which crashed an observed
        // start on a map with pre-placed units. A real human player is unaffected.
        if(pLocalPlayer != nullptr && pLocalHouse == getOwner()) {
            pLocalPlayer->onUnitDeployed(this);
        }
    }
}

void UnitBase::deployAtMapStart(const Coord& newLocation) {
    deployingAtMapStart = true;
    deploy(newLocation);
    deployingAtMapStart = false;
}

void UnitBase::cancelDeployment() {
    if(currentGame) AITelemetry::log().repairReturnAborted(currentGame->getGameCycleCount(), getObjectID(), "deployment_cancelled");
    setTarget(nullptr);

    if(currentGameMap != nullptr) {
        currentGameMap->removeObjectFromMap(getObjectID());
    }
    currentGame->getObjectManager().removeObject(objectID);
    currentGame->getHouse(originalHouseID)->cancelCreatedUnit(itemID);
    unitList.remove(this);
    currentGame->invalidateCarryallCandidateIds();

    delete this;
}

void UnitBase::destroy() {
    if(currentGame) AITelemetry::log().repairReturnAborted(currentGame->getGameCycleCount(), getObjectID(), "unit_destroyed");
    AchievementEvents::lost(this);
    if (currentGame && owner) AITelemetry::log().write(currentGame->getGameCycleCount(), owner->getHouseID(), -1,
        "object_destroyed", AITelemetry::Record().set("object", objectID).set("item", itemID)
            .set("x", location.x).set("y", location.y).set("health", getHealth().lround()));

    setTarget(nullptr);
    currentGameMap->removeObjectFromMap(getObjectID()); //no map point will reference now
    currentGame->getObjectManager().removeObject(objectID);

    currentGame->getHouse(originalHouseID)->decrementUnits(itemID, lostWhenDestroyed());

    unitList.remove(this);
    currentGame->invalidateCarryallCandidateIds();

    if(ModManager::instance().isTornieFamilyContentActive() && getHealth() <= 0
       && owner->hasRadarSpecialization(HOUSE_SARDAUKAR) && radar::tank(itemID)) {
        if(currentGame->randomGen.rand(1, 100) <= 35 && currentGameMap->tileExists(location)) {
            if(auto* crew = owner->createUnit(Unit_Trooper, false, owner->getFactionID())) {
                const Coord spot = currentGameMap->findDeploySpot(crew, location, currentGame->randomGen, location);
                if(spot.isValid() && currentGameMap->tileExists(spot)) crew->deploy(spot);
                else crew->cancelDeployment();
            }
        }
    } else if(isVisible()) {
        if(currentGame->randomGen.rand(1,100) <= getInfSpawnProp()) {
            // The Mega Drive hacks say who gets out; in Razor only the MCV leaves its crew, a whole squad of Rocket Troopers.
            const bool crew = currentGame->usesRazorUnitRules();
            UnitBase* pNewUnit = currentGame->getHouse(originalHouseID)->createUnit(
                crew ? hackWreckLeaves(ModManager::instance().getMegaDriveHack(), itemID) : Unit_Soldier, false, getProductionHouseID());
            if(!crew) pNewUnit->setHealth(pNewUnit->getMaxHealth()/2);
            pNewUnit->deploy(location);

            if(owner->getHouseID() != originalHouseID) {
                // deviation is inherited
                pNewUnit->owner = owner;
                pNewUnit->graphic = pGFXManager->getObjPic(pNewUnit->graphicID,owner->getHouseID());
                pNewUnit->deviationTimer = deviationTimer;
                // The survivor continues the same control interval, so its damage keeps
                // paying the same house's Deviator instead of starting a second capture.
                pNewUnit->deviationEpisode = deviationEpisode;
            }
        }
    }

    delete this;
}

void UnitBase::deviate(House* newOwner, Uint32 deviatorObjectID,
                       const QuantBotMissionAuthority::Origin& captureOrigin) {
    if(currentGame->usesRazorUnitRules() && newOwner->getHouseID() != originalHouseID
       && !RazorMissionRules::gasCanConvert(*this)) return;
    const bool ownershipChanged = owner != newOwner;
    QuantBotMissionAuthority::IssuerScope continuation(*currentGame, QuantBotMissionAuthority::NoScope);
    revalidateMissionTarget();
    const bool family = ModManager::instance().isTornieFamilyContentActive();
    const FixPoint healthRatio = family ? getHealth() / getMaxHealth() : 0;
    // A unit changing hands leaves its old house's formation either way.
    leaveFormation();
    if(newOwner->getHouseID() == originalHouseID) {
        quitDeviation();
        if(ownershipChanged) currentGame->getQuantBotMissionAuthority().created(*currentGame, *this, captureOrigin);
        return;
    } else {
        removeFromSelectionLists();
        if(attackMode == CAPTURE)
            noteZoneCaptureEnded(dynamic_cast<const ZoneStructure*>(target.getObjPointer()), "owner_changed");
        clearOrderQueue();      // orders from the old owner do not carry over
        currentGame->getQuantBotMissionAuthority().release(objectID);
        setTarget(nullptr);
        setGuardPoint(location);
        setDestination(location);
        clearPath();
        doSetAttackMode(GUARD);
        AITelemetry::log().repairReturnAborted(currentGame->getGameCycleCount(), getObjectID(), "owner_changed");
        owner = newOwner;

        refreshGraphics();
        deviationTimer = DEVIATIONTIME;

        // The interrupted repair trip does not survive the conversion. setTarget(nullptr) above
        // already released the repair-yard booking; the carryall booked for the same trip has to
        // go with it, otherwise the unit waits for a lift its old owner will never send and
        // GroundUnit::navigate() keeps it parked for the whole deviation.
        if(isAGroundUnit()) {
            static_cast<GroundUnit*>(this)->cancelCarryallPickup();
        }
    }
    if(family) {
        setHealth(getMaxHealth() * healthRatio);
        refreshRadarResearch();
    }

    // A capture pays nothing by itself. What this unit then does under the new house is
    // measured shot by shot and booked to that house's Deviator, so the control interval
    // only has to record who is credited.
    const bool refresh = deviationEpisode.active()
        && deviationEpisode.controllerHouse == newOwner->getHouseID();
    if(!refresh) {
        if(deviationEpisode.active()) DeviationReward::recordRelease(*this, deviationEpisode);
        deviationEpisode.id = currentGame->allocateDeviationEpisode();
        deviationEpisode.startCycle = currentGame->getGameCycleCount();
        deviationEpisode.controllerHouse = newOwner->getHouseID();
        // Borrowing an allied unit earns nothing: only a hostile original owner's asset does.
        deviationEpisode.rewarded =
            currentGame->getHouse(originalHouseID)->getTeamID() != newOwner->getTeamID();
    }
    deviationEpisode.deviatorObjectID = deviatorObjectID;
    DeviationReward::recordCapture(*this, deviationEpisode, refresh);
    // Never ask the (possibly dead, recaptured or Human-controlled) shooter at impact.
    if(ownershipChanged) currentGame->getQuantBotMissionAuthority().created(*currentGame, *this, captureOrigin);
}

void UnitBase::transferOwnership(House* newOwner) {
    if(newOwner == nullptr || (owner == newOwner && originalHouseID == newOwner->getHouseID())) return;
    currentGame->getQuantBotMissionAuthority().release(objectID);
    AITelemetry::log().repairReturnAborted(currentGame->getGameCycleCount(), getObjectID(), "owner_changed");
    leaveFormation();
    removeFromSelectionLists();
    // The counts follow the original house (registerUnit); move them without a loss or a build.
    if(House* previous = currentGame->getHouse(originalHouseID)) previous->cancelCreatedUnit(itemID);
    owner = newOwner;
    originalHouseID = newOwner->getHouseID();
    newOwner->incrementUnits(itemID, false);
    graphic = pGFXManager->getObjPic(graphicID, newOwner->getHouseID());
    syncCaptureClaim();
}

void UnitBase::drawSelectionBox() {

    SDL_Texture* selectionBox = nullptr;

    switch(currentZoomlevel) {
        case 0:     selectionBox = pGFXManager->getUIGraphic(UI_SelectionBox_Zoomlevel0);   break;
        case 1:     selectionBox = pGFXManager->getUIGraphic(UI_SelectionBox_Zoomlevel1);   break;
        case 2:
        default:    selectionBox = pGFXManager->getUIGraphic(UI_SelectionBox_Zoomlevel2);   break;
    }

    SDL_Rect dest = calcDrawingRect(selectionBox, screenborder->world2screenX(realX), screenborder->world2screenY(realY), HAlign::Center, VAlign::Center);
    SDL_RenderCopy(renderer, selectionBox, nullptr, &dest);

    int x = dest.x;
    int y = dest.y;
    for(int i=1;i<=currentZoomlevel+1;i++) {
        renderDrawHLine(renderer, x+1, y-i, x+1 + (lround(std::min(FixPoint(1), getHealth()/getMaxHealth())*(dest.w-3))), getHealthColor());
    }
}

void UnitBase::drawOtherPlayerSelectionBox() {
    SDL_Texture* selectionBox = nullptr;

    switch(currentZoomlevel) {
        case 0:     selectionBox = pGFXManager->getUIGraphic(UI_OtherPlayerSelectionBox_Zoomlevel0);   break;
        case 1:     selectionBox = pGFXManager->getUIGraphic(UI_OtherPlayerSelectionBox_Zoomlevel1);   break;
        case 2:
        default:    selectionBox = pGFXManager->getUIGraphic(UI_OtherPlayerSelectionBox_Zoomlevel2);   break;
    }

    SDL_Rect dest = calcDrawingRect(selectionBox, screenborder->world2screenX(realX), screenborder->world2screenY(realY), HAlign::Center, VAlign::Center);
    SDL_RenderCopy(renderer, selectionBox, nullptr, &dest);
}


void UnitBase::releaseTarget() {
    if(forced == true) {
        guardPoint = location;
    }
    setDestination(guardPoint);

    findTargetTimer = 0;
    setForced(false);
    setTarget(nullptr);
}

void UnitBase::noteZoneCaptureEnded(const ZoneStructure* zone, const char* reason) const {
    if(zone == nullptr) return;
    SDL_Log("ZONE_GARRISON: event=order_ended house=%d why=%s unit=%u item=%d zone=%u zone_house=%d occupants=%d cycle=%u",
            owner->getHouseID(), reason, objectID, itemID, zone->getObjectID(),
            zone->getOwner()->getHouseID(), zone->getGarrisonSize(), currentGame->getGameCycleCount());
}

void UnitBase::syncCaptureClaim() {
    const Uint32 claim = attackMode == CAPTURE ? target.getObjectID() : NONE_ID;
    House* house = claim != NONE_ID ? owner : nullptr;
    if(claim == captureClaim_ && house == captureClaimHouse_) return;
    if(captureClaimHouse_ != nullptr) captureClaimHouse_->releaseCaptureClaim(captureClaim_);
    captureClaim_ = claim;
    captureClaimHouse_ = house;
    if(house != nullptr) house->addCaptureClaim(claim);
}

void UnitBase::engageTarget() {
    revalidateMissionTarget();
    if(currentGame->usesRazorUnitRules() && target.getObjPointer() != nullptr && isCarryallUnit(target.getObjPointer()->getItemID()) && !forced)
        releaseTarget();
    // Permission and occupancy are live: saved/dispatched Capture cannot outlive either.
    // Resolve the zone once; rejected Capture is cancelled, never converted into Attack.
    const auto* captureZone = attackMode == CAPTURE
        ? dynamic_cast<const ZoneStructure*>(target.getObjPointer()) : nullptr;
    if(captureZone != nullptr) {
        const bool enabled = ZoneStructure::garrisonsEnabled();
        // Reserved friendly shelter relocation never transfers ownership.
        const bool held = captureZone->heldAgainst(this)
            && (garrisonRelocationTarget_ != captureZone->getObjectID()
                || captureZone->getOwner()->getTeamID() != owner->getTeamID());
        if(held || (currentGame->isCitySimEnabled() && !enabled)) {
            noteZoneCaptureEnded(captureZone, held ? "held_by_other" : "permission_disabled");
            doSetAttackMode(GUARD);
            return;
        }
        // A comrade can take an empty zone while this soldier is on its way to reinforce it.
        if(enabled) targetFriendly = captureZone->getOwner()->getTeamID() == owner->getTeamID();
        else captureZone = nullptr;
    }

    if(target && (target.getObjPointer() == nullptr)) {
        // the target does not exist anymore
        releaseTarget();
        return;
    }

    if(target && (target.getObjPointer()->isActive() == false)) {
        // the target changed its state to inactive
        releaseTarget();
        return;
    }

    if(target && !targetFriendly && !canAttack(target.getObjPointer())) {
        // the (non-friendly) target cannot be attacked anymore
        releaseTarget();
        return;
    }

    if (target && attackMode==HUNT && !forced && findTargetTimer==0
        && !currentGameMap->terrainAttackReachable(*this,*target.getObjPointer())) {
        // Drop an old hunt when its target moves behind an impassable ridge.
        // Explicit player orders and booked transport are not autonomous hunts.
        setGuardPoint(location);
        releaseTarget();
        clearPath();
        return;
    }

    if(target && !targetFriendly && !forced && !isInAttackRange(target.getObjPointer())) {
        // the (non-friendly) target left the attack mode range (and we were not forced to attack it)
        releaseTarget();
        return;
    }

    if(target) {
        // we have a target unit or structure

        Coord targetLocation = target.getObjPointer()->getClosestPoint(location);

        if(destination != targetLocation) {
            FixPoint movementDistance = blockDistance(destination, targetLocation);
            FixPoint distanceToTarget = blockDistance(location, targetLocation);
            
            if(movementDistance > 1) {
                // Target moved more than 1 tile
                if(distanceToTarget > 10) {
                    // Target is far away (>10 tiles) - don't repath yet
                    // Update destination AND cached path metadata to keep path valid
                    destination = targetLocation;
                    cachedPathDestination = targetLocation;
                } else {
                    // Target is close (<= 10 tiles) and moved significantly - repath now
                    clearPath();
                }
            } else {
                // Minor movement (<= 1 tile), update destination and cached metadata
                destination = targetLocation;
                cachedPathDestination = targetLocation;
            }
        }

        targetDistance = getWeaponDistanceTo(*target.getObjPointer());

        Sint8 newTargetAngle = destinationDrawnAngle(location, targetLocation);

        if(bFollow) {
            // we are following someone
            setDestination(targetLocation);
            return;
        }

        if(isAFlyingUnit() && currentGame->usesRazorUnitRules()) {
            // The hack's planes fire from 5.8 tiles (ROM: 5.4 to 6.2), measured between the two units and not between tiles.
            const Coord aim = target.getObjPointer()->getClosestCenterPoint(location);
            targetDistance = FixPoint(DynastyProjectile::distance(getCenterPoint()*4, aim*4))/(TILESIZE*4) - 0.8_fix;
        }

        if(targetDistance > getWeaponRangeAgainst(target.getObjPointer())) {
            // we are not in attack range: nobody follows an air unit, and a holding unit
            // follows nothing
            if(UnitOrderPolicy::outOfRangeResponse(attackMode, target.getObjPointer()->isAFlyingUnit())
               == UnitOrderPolicy::OutOfRange::Release) {
                releaseTarget();
                return;
            } else {
                // follow the target
                setDestination(targetLocation);
                return;
            }
        }

        // Dynasty launchers/deviators need no facing check for flying targets.
        // Finish an existing body turn, but do not chase the aircraft with the hull.
        const bool airMissile = (itemID == Unit_Launcher || itemID == Unit_Deviator)
            && target.getObjPointer()->isAFlyingUnit();
        const bool bodyTurnComplete = targetAngle == INVALID || angle == FixPoint(targetAngle);
        // An Ornithopter is in a Trooper's range for a fraction of a second per pass, less than
        // the turn takes: the Trooper keeps turning towards it but fires without waiting.
        const bool unfacedShot = !airMissile && target.getObjPointer()->isAFlyingUnit()
            && firesAtAircraftUnfaced(*target.getObjPointer());

        if(targetFriendly && !forced) {
            // the target is friendly and we only attack these if were forced to do so
            return;
        }

        if(goingToRepairYard) {
            // we are going to the repair yard
            // => we do not need to change the destination
            targetAngle = INVALID;
        } else if(attackMode == CAPTURE
                  || ((ModManager::instance().isTornieFamilyContentActive() || currentGame->usesRazorUnitRules()) && attackMode == SABOTAGE)) {
            // we want to capture the target building
            setDestination(targetLocation);
            targetAngle = INVALID;
            // A soldier walks into an empty zone or reinforces its own house's garrison;
            // it never shoots as part of Capture. Ordinary Attack uses the firing path.
            // The Mega Drive hacks' infantry holds its fire on any building it is to enter.
            if(attackMode == SABOTAGE || captureZone != nullptr || currentGame->usesRazorUnitRules()) return;
        } else if(isTracked() && target.getObjPointer()->isInfantry() && !targetFriendly && currentGameMap->tileExists(targetLocation) && !currentGameMap->getTile(targetLocation)->isMountain() && forced
                  && !currentGame->usesRazorUnitRules()) {
            // we squash the infantry unit because we are forced to (a tank of the Razor hack stops and fires)
            setDestination(targetLocation);
            targetAngle = INVALID;
        } else if(!isAFlyingUnit()) {
            // we decide to fire on the target thus we can stop moving
            setDestination(location);
            if(!airMissile) targetAngle = newTargetAngle;
            else if(bodyTurnComplete) targetAngle = INVALID;
        }

        if(airMissile ? !moving && bodyTurnComplete
                      : (getCurrentAttackAngle() == newTargetAngle || (unfacedShot && !moving))) {
            attack();
        }

    } else if(attackPos) {
        // we attack a position

        targetDistance = blockDistance(location, attackPos);

        Sint8 newTargetAngle = destinationDrawnAngle(location, attackPos);

        if(targetDistance <= getWeaponRange()) {
            if(!isAFlyingUnit()) {
            // we are in weapon range thus we can stop moving
                setDestination(location);
                targetAngle = newTargetAngle;
            }

            if(getCurrentAttackAngle() == newTargetAngle) {
                attack();
            }
        } else {
            targetAngle = INVALID;
        }
    }
}

bool UnitBase::standsInFiringPosition() const {
    const ObjectBase* enemy = target.getObjPointer();
    return enemy != nullptr && currentGame->usesRazorUnitRules() && isAGroundUnit()
        && !isSandwormUnit(itemID) && itemID != Unit_Saboteur
        && !bFollow && !goingToRepairYard && (!targetFriendly || forced)
        && attackMode != CAPTURE && attackMode != SABOTAGE
        && canAttack(enemy) && isInWeaponRange(enemy);
}

namespace {
/// The Razor mod's ground units take the hack's own time for each tile (units/RazorMovement.h).
bool usesRazorGroundTiming(int itemID) {
    return ModManager::instance().isMegaDriveContentActive() && RazorMovement::timed(itemID);
}

/// The match's movement rule (GameOptionsClass::continuousGroundSteps): every peer runs the same.
/// The Razor mod's tiles always follow each other without a pause.
bool continuousGroundSteps() {
    return currentGame->getGameInitSettings().getGameOptions().continuousGroundSteps
        || ModManager::instance().isMegaDriveContentActive();
}
}

bool UnitBase::drivesWithoutPause() const {
    return isAGroundUnit() && usesRazorGroundTiming(itemID);
}

bool UnitBase::usesDynastyGroundTiming() const {
    return isAGroundUnit() && (usesRazorGroundTiming(itemID)
        || (!isSandwormUnit(itemID) && DynastyMovement::factor(itemID) != 0));
}

Coord UnitBase::movementEndpoint() const {
    return Coord(nextSpot.x*TILESIZE+TILESIZE/2, nextSpot.y*TILESIZE+TILESIZE/2);
}

bool UnitBase::beginDynastyStep(Uint64 routeTick) {
    const auto* tile=currentGameMap->getTile(nextSpot);
    const bool standardHarvester = itemID == Unit_Harvester
        || itemID == Unit_CapacityHarvester || itemID == Unit_FastHarvester;
    const int cargo = standardHarvester
        ? std::clamp((static_cast<Harvester*>(this)->getAmountOfSpice()*100
            / static_cast<Harvester*>(this)->getSpiceCapacity()).floor(), 0, 100) : 0;
    const auto terrain=static_cast<TERRAINTYPE>(tile->getType());
    const bool damaged=getHealth()<getMaxHealth()/2;
    const bool diagonal=location.x!=nextSpot.x && location.y!=nextSpot.y;
    const bool razor=usesRazorGroundTiming(itemID);
    const int frames=razor ? RazorMovement::tileFrames(itemID,terrain,diagonal,damaged) : 0;
    const int step=razor ? 0 : DynastyMovement::step(itemID,DynastyMovement::throttle(itemID,terrain),damaged,cargo);
    const int ticks=razor ? 0 : DynastyMovement::movementTicks(step, diagonal);
    if((ticks==0 && frames==0) || getMaxSpeed()<=0) return false;
    // One Dynasty coordinate unit per20Hz movement tick is0.08 world
    // units per16ms cycle (64/256 *20 *0.016). INI caps remain configurable.
    const FixPoint referenceCap=razor ? RazorMovement::speed(RazorMovement::referenceFrames(itemID))
        : DynastyMovement::step(itemID,255,false,0)*0.08_fix;
    // Apply family research and slowing on every cycle, including mid-step impacts.
    const FixPoint stepSpeed = ModManager::instance().isTornieFamilyContentActive()
        ? currentGame->objectData.data[itemID][getProductionHouseID()].maxspeed : getMaxSpeed();
    FixPoint scale=stepSpeed/referenceCap;
    if(tile->isRoad()) scale*=ROADSPEEDMULTIPLIER;
    // Formation pace (docs/formations.md): a member crosses this tile no faster than the
    // group's pace unit would - the same step time for every member, so the block moves at one
    // speed whatever each unit's own speed is.
    const Uint64 paceLength=formationPaceStepLength(routeTick, terrain, tile->isRoad(), diagonal);
    if(paceLength==0) {
        // No Dynasty pace unit: hold the realized speed of this step, step*0.08*scale world
        // units per cycle, to the group's speed cap.
        const FixPoint realized=(razor ? RazorMovement::speed(frames) : FixPoint(step)*0.08_fix)*scale;
        const FixPoint capped=applyFormationSpeedCap(realized);
        if(capped<realized) scale=scale*capped/realized;
    }
    dynastyStepStart=routeTick*50;
    // Movement precedes scripting: the first movement tick is strictly after
    // the route call, then every3 ticks, independently of rendering cadence.
    const Uint64 duration=razor ? static_cast<Uint64>(frames)*50 : (routeTick/3*3+ticks*3-routeTick)*50;
    const Uint64 length=std::max<Uint64>(1,lround(FixPoint(static_cast<int>(duration))/scale));
    dynastyStepEnd=dynastyStepStart+std::max(length,paceLength);
    dynastyStepTimeOffset = 0;
    // The hack's wait for the next script call is part of tileFrames, so the next tile follows at once.
    if(razor) dynastyRouteTick=routeTick+(dynastyStepEnd-dynastyStepStart+49)/50;
    dynastyStartX=realX-bumpyOffsetX; dynastyStartY=realY-bumpyOffsetY;
    return true;
}

Uint64 UnitBase::formationPaceStepLength(Uint64 routeTick, TERRAINTYPE terrain, bool road, bool diagonal) const {
    if(formationGroup==0 || formationMarch==FormationPlanner::March::Recover || formationPaceItem==ItemID_Invalid
       || (DynastyMovement::factor(formationPaceItem)==0 && !usesRazorGroundTiming(formationPaceItem))) return 0;
    if(usesRazorGroundTiming(formationPaceItem)) {
        const FixPoint paceSpeed=currentGame->objectData.data[formationPaceItem][getProductionHouseID()].maxspeed;
        if(paceSpeed<=0) return 0;
        FixPoint paceScale=paceSpeed/RazorMovement::speed(RazorMovement::referenceFrames(formationPaceItem));
        if(road) paceScale*=ROADSPEEDMULTIPLIER;
        const int frames=RazorMovement::tileFrames(formationPaceItem, terrain, diagonal, false);
        return std::max<Uint64>(1,lround(FixPoint(frames*50)/paceScale));
    }
    const int paceStep=DynastyMovement::step(formationPaceItem, DynastyMovement::throttle(formationPaceItem, terrain), false, 0);
    const int paceTicks=DynastyMovement::movementTicks(paceStep, diagonal);
    const FixPoint paceMax=currentGame->objectData.data[formationPaceItem][getProductionHouseID()].maxspeed;
    if(paceTicks==0 || paceMax<=0) return 0;
    FixPoint paceScale=paceMax/(DynastyMovement::step(formationPaceItem,255,false,0)*0.08_fix);
    if(road) paceScale*=ROADSPEEDMULTIPLIER;
    const Uint64 duration=(routeTick/3*3+paceTicks*3-routeTick)*50;
    return std::max<Uint64>(1,lround(FixPoint(static_cast<int>(duration))/paceScale));
}

bool UnitBase::moveDynastyStep() {
    if(!moving || !usesDynastyGroundTiming()) { dynastyStepEnd=0; return false; }
    if(dynastyStepEnd==0) return false; // Pre-9844 save: finish its existing step.
    // The previous step's stop was handled on the cycle it ended (checkPos snapped the unit to its
    // tile centre, a tracked unit squashed that tile). A step chained onto it on that same cycle is
    // moving: a stale flag made GroundUnit::checkPos snap realX/realY to the tile centre on every
    // cycle of the step, so the unit sat still for half a step and jumped a whole tile when its
    // location changed, and a tracked unit squashed its tile every cycle. Cleared only under the
    // continuous-ground-steps rule; off keeps the 1.0.852 simulation (DrawnStepScope draws it).
    if(continuousGroundSteps()) justStoppedMoving=false;
    const Uint64 now=static_cast<Uint64>(currentGame->getGameCycleCount())*(GAMESPEED_DEFAULT*3);
    const auto elapsed=now>dynastyStepStart ? now-dynastyStepStart : 0;
    const auto duration=dynastyStepEnd-dynastyStepStart;
    FixPoint progress;
    const bool family = ModManager::instance().isTornieFamilyContentActive();
    if(family) {
        const FixPoint speedFactor = getMovementSpeedFactor() * owner->radarSpeedFactor(itemID);
        dynastyStepTimeOffset += FixPoint(static_cast<int>(std::min<Uint64>(elapsed, GAMESPEED_DEFAULT*3))) * (speedFactor - 1);
        const FixPoint effectiveElapsed = FixPoint(static_cast<int>(elapsed)) + dynastyStepTimeOffset;
        progress = std::clamp(effectiveElapsed / static_cast<int>(duration), 0.0_fix, 1.0_fix);
    } else {
        progress = FixPoint(static_cast<int>(std::min(elapsed,duration)))/static_cast<int>(duration);
    }
    realX=dynastyStartX+(dynastyEndpoint.x-dynastyStartX)*progress+bumpyOffsetX;
    realY=dynastyStartY+(dynastyEndpoint.y-dynastyStartY)*progress+bumpyOffsetY;
    if(location!=nextSpot && progress>=0.5_fix) {
        unassignFromMap(location); oldLocation=location; location=nextSpot;
        if(auto* grid=currentGame->getSpatialGrid()) grid->move(*this,getGridHandle(),oldLocation,location);
        if(!isSandwormUnit(itemID) || static_cast<const Sandworm*>(this)->revealsMap()) {
            currentGameMap->viewMap(owner->getHouseID(),location,getViewRange());
        }
        if(isAGroundUnit() && !isInfantry() && itemID != Unit_Sandworm && pGFXManager) pGFXManager->notifyVehicleOnGravel(location);
    }
    if(family ? progress >= 1 : now >= dynastyStepEnd) {
        realX=dynastyEndpoint.x; realY=dynastyEndpoint.y;
        bumpyOffsetX=0; bumpyOffsetY=0;
        moving=false; justStoppedMoving=true; dynastyStepEnd=0;
        oldLocation.invalidate();
        // A Human harvester Stop keeps its saved intent after finishing the current step.
        if(forced && location==destination && !target && (attackMode!=STOP || getItemID()!=Unit_Harvester)) {
            setForced(false);
            if(getAttackMode()==CARRYALLREQUESTED) doSetAttackMode(GUARD);
        }
    }
    if(moving) bumpyMovementOnRock(FixPoint::abs(realX-bumpyOffsetX-dynastyStartX),
        FixPoint::abs(realY-bumpyOffsetY-dynastyStartY),
        FixPoint::abs(dynastyEndpoint.x-realX+bumpyOffsetX),
        FixPoint::abs(dynastyEndpoint.y-realY+bumpyOffsetY));
    checkPos();
    return true;
}

namespace {
struct DrawnStepSwap { UnitBase* unit; FixPoint x, y; };
std::vector<DrawnStepSwap> drawnStepSwaps;   // reused every frame
}

UnitBase::DrawnStepScope::DrawnStepScope() {
    drawnStepSwaps.clear();
    if(currentGame==nullptr || currentGame->getGameCycleCount()==0) return;
    const Uint32 cycle = currentGame->getGameCycleCount();
    const bool applyDynastyInterp = !continuousGroundSteps();
    // realX/realY hold the last cycle run; this is moveDynastyStep's position for that cycle,
    // before GroundUnit::checkPos snapped it (rock bumps included: they are in bumpyOffset).
    const Uint64 now=static_cast<Uint64>(cycle-1)*(GAMESPEED_DEFAULT*3);
    static constexpr double kDirX[8] = { 1.0,  0.7071,  0.0, -0.7071, -1.0, -0.7071,  0.0,  0.7071 };
    static constexpr double kDirY[8] = { 0.0, -0.7071, -1.0, -0.7071,  0.0,  0.7071,  1.0,  0.7071 };
    for(UnitBase* unit : unitList) {
        if(applyDynastyInterp && unit->moving && unit->justStoppedMoving && unit->dynastyStepEnd>unit->dynastyStepStart
           && unit->usesDynastyGroundTiming()) {
            const auto elapsed=now>unit->dynastyStepStart ? now-unit->dynastyStepStart : 0;
            const auto duration=unit->dynastyStepEnd-unit->dynastyStepStart;
            const FixPoint progress = ModManager::instance().isTornieFamilyContentActive()
                ? std::clamp((FixPoint(static_cast<int>(elapsed)) + unit->dynastyStepTimeOffset) / static_cast<int>(duration), 0.0_fix, 1.0_fix)
                : FixPoint(static_cast<int>(std::min(elapsed,duration)))/static_cast<int>(duration);
            drawnStepSwaps.push_back({unit, unit->realX, unit->realY});
            unit->realX=unit->dynastyStartX+(unit->dynastyEndpoint.x-unit->dynastyStartX)*progress+unit->bumpyOffsetX;
            unit->realY=unit->dynastyStartY+(unit->dynastyEndpoint.y-unit->dynastyStartY)*progress+unit->bumpyOffsetY;
            continue;
        }
        // Subtle visual-only idle creep/settle along the vehicle's current track heading (never leaves
        // its tile and restored in ~DrawnStepScope so simulation and lockstep are completely untouched).
        if(!unit->isInfantry() && unit->canIdleFidget()) {
            const Uint32 id = unit->getObjectID();
            const Uint32 h0 = UnitBase::idleFidgetHash(id, 0x51A7u);
            const Uint32 period = 540u + (h0 % 360u); // ~9..15 seconds per idle nudge cycle
            const Uint32 phase = (cycle + (h0 >> 8)) % period;
            const Uint32 epoch = (cycle + (h0 >> 8)) / period;
            constexpr Uint32 kActiveWindow = 210u; // ~3.5s smooth forward-hold-return creep
            if(phase < kActiveWindow) {
                const Uint32 he = UnitBase::idleFidgetHash(id, epoch ^ 0x9E3779B9u);
                if((he & 3u) != 0u) { // 75% of epochs do a gentle track adjustment
                    double env = 0.0;
                    if(phase < 60u) {
                        const double t = static_cast<double>(phase) / 60.0;
                        env = t * t * (3.0 - 2.0 * t);
                    } else if(phase < 140u) {
                        env = 1.0;
                    } else {
                        const double t = static_cast<double>(kActiveWindow - phase) / 70.0;
                        env = t * t * (3.0 - 2.0 * t);
                    }
                    const double sign = ((he >> 4) & 1u) ? 1.0 : -0.75;
                    const double amp = (4.8 + static_cast<double>((he >> 8) & 7u) * 0.38) * sign * env;
                    const int ang = ((unit->drawnAngle % NUM_ANGLES) + NUM_ANGLES) % NUM_ANGLES;
                    const FixPoint dx = FixPoint::FromRawValue(fix32_from_dbl(kDirX[ang] * amp));
                    const FixPoint dy = FixPoint::FromRawValue(fix32_from_dbl(kDirY[ang] * amp));
                    if(dx != 0 || dy != 0) {
                        drawnStepSwaps.push_back({unit, unit->realX, unit->realY});
                        unit->realX += dx;
                        unit->realY += dy;
                    }
                }
            }
        }
    }
}

UnitBase::DrawnStepScope::~DrawnStepScope() {
    for(const DrawnStepSwap& swap : drawnStepSwaps) { swap.unit->realX=swap.x; swap.unit->realY=swap.y; }
    drawnStepSwaps.clear();
}

void UnitBase::move() {
    if(moveDynastyStep()) return;

    if(moving && !justStoppedMoving) {
        const int legacyDamageDivisor = DynastyMovement::factor(itemID)==0 && !isAFlyingUnit() && isBadlyDamaged() ? 2 : 1;
        realX += xSpeed/legacyDamageDivisor;
        realY += ySpeed/legacyDamageDivisor;

        // check if vehicle is on the first half of the way
        FixPoint fromDistanceX;
        FixPoint fromDistanceY;
        FixPoint toDistanceX;
        FixPoint toDistanceY;
        if(location != nextSpot) {
            // check if vehicle is half way out of old tile

            fromDistanceX = FixPoint::abs(location.x*TILESIZE - (realX-bumpyOffsetX) + TILESIZE/2);
            fromDistanceY = FixPoint::abs(location.y*TILESIZE - (realY-bumpyOffsetY) + TILESIZE/2);
            toDistanceX = FixPoint::abs(nextSpot.x*TILESIZE - (realX-bumpyOffsetX) + TILESIZE/2);
            toDistanceY = FixPoint::abs(nextSpot.y*TILESIZE - (realY-bumpyOffsetY) + TILESIZE/2);

            if((fromDistanceX >= TILESIZE/2) || (fromDistanceY >= TILESIZE/2)) {
                // let something else go in
                unassignFromMap(location);
                oldLocation = location;
                location = nextSpot;

                if(auto* spatialGrid = currentGame->getSpatialGrid()) {
                    spatialGrid->move(*this, getGridHandle(), oldLocation, location);
                }

                if(isAFlyingUnit() == false
                   && (!isSandwormUnit(itemID) || static_cast<const Sandworm*>(this)->revealsMap())) {
                    currentGameMap->viewMap(owner->getHouseID(), location, getViewRange());
                }
                if(isAGroundUnit() && !isInfantry() && itemID != Unit_Sandworm && pGFXManager) {
                    pGFXManager->notifyVehicleOnGravel(location);
                }
            }

        } else {
            // if vehicle is out of old tile

            fromDistanceX = FixPoint::abs(oldLocation.x*TILESIZE - (realX-bumpyOffsetX) + TILESIZE/2);
            fromDistanceY = FixPoint::abs(oldLocation.y*TILESIZE - (realY-bumpyOffsetY) + TILESIZE/2);
            toDistanceX = FixPoint::abs(location.x*TILESIZE - (realX-bumpyOffsetX) + TILESIZE/2);
            toDistanceY = FixPoint::abs(location.y*TILESIZE - (realY-bumpyOffsetY) + TILESIZE/2);

            if ((fromDistanceX >= TILESIZE) || (fromDistanceY >= TILESIZE)) {

                if(forced && (location == destination) && !target && (attackMode != STOP || getItemID() != Unit_Harvester)) {
                    setForced(false);
                    if(getAttackMode() == CARRYALLREQUESTED) {
                        doSetAttackMode(GUARD);
                    }
                }

                moving = false;
                justStoppedMoving = true;
                realX = location.x * TILESIZE + TILESIZE/2;
                realY = location.y * TILESIZE + TILESIZE/2;
                bumpyOffsetX = 0;
                bumpyOffsetY = 0;

                oldLocation.invalidate();
            }

        }

        bumpyMovementOnRock(fromDistanceX, fromDistanceY, toDistanceX, toDistanceY);

    } else {
        justStoppedMoving = false;
    }

    checkPos();
}

namespace {
constexpr int kPathValidationProbeCount = 6;
}

void UnitBase::bumpyMovementOnRock(FixPoint fromDistanceX, FixPoint fromDistanceY, FixPoint toDistanceX, FixPoint toDistanceY) {

    const Tile* tile = currentGameMap->getTile(location);
    const bool segaGround = currentGame->usesRazorUnitRules() && isAGroundUnit();
    const bool segaRough = segaGround && (tile->isDunes() || tile->hasLargeCrater()
        || tile->getDestroyedStructureTile() != DestroyedStructure_None
        || currentGameMap->getMegaDriveMetatile(location.x, location.y, tile->getType()) == 33);
    if(segaRough || ((hasBumpyMovementOnRock()
                         || (segaGround && itemID == Unit_RocketTrike))
                    && (tile->getType() == Terrain_Rock
                        || tile->getType() == Terrain_Mountain || tile->isThickSpice()))) {
        // bumping effect

        const FixPoint epsilon = 0.005_fix;
        const FixPoint bumpyOffset = 2.5_fix;
        const FixPoint absXSpeed = FixPoint::abs(xSpeed);
        const FixPoint absYSpeed = FixPoint::abs(ySpeed);


        if((FixPoint::abs(xSpeed) >= epsilon) && (FixPoint::abs(fromDistanceX - absXSpeed) < absXSpeed/2)) { realY -= bumpyOffset; bumpyOffsetY -= bumpyOffset; }
        if((FixPoint::abs(ySpeed) >= epsilon) && (FixPoint::abs(fromDistanceY - absYSpeed) < absYSpeed/2)) { realX += bumpyOffset; bumpyOffsetX += bumpyOffset; }

        if((FixPoint::abs(xSpeed) >= epsilon) && (FixPoint::abs(fromDistanceX - 4*absXSpeed) < absXSpeed/2)) { realY += bumpyOffset; bumpyOffsetY += bumpyOffset; }
        if((FixPoint::abs(ySpeed) >= epsilon) && (FixPoint::abs(fromDistanceY - 4*absYSpeed) < absYSpeed/2)) { realX -= bumpyOffset; bumpyOffsetX -= bumpyOffset; }


        if((FixPoint::abs(xSpeed) >= epsilon) && (FixPoint::abs(fromDistanceX - 10*absXSpeed) < absXSpeed/2)) { realY -= bumpyOffset; bumpyOffsetY -= bumpyOffset; }
        if((FixPoint::abs(ySpeed) >= epsilon) && (FixPoint::abs(fromDistanceY - 20*absYSpeed) < absYSpeed/2)) { realX += bumpyOffset; bumpyOffsetX += bumpyOffset; }

        if((FixPoint::abs(xSpeed) >= epsilon) && (FixPoint::abs(fromDistanceX - 14*absXSpeed) < absXSpeed/2)) { realY += bumpyOffset; bumpyOffsetY += bumpyOffset; }
        if((FixPoint::abs(ySpeed) >= epsilon) && (FixPoint::abs(fromDistanceY - 14*absYSpeed) < absYSpeed/2)) { realX -= bumpyOffset; bumpyOffsetX -= bumpyOffset; }


        if((FixPoint::abs(xSpeed) >= epsilon) && (FixPoint::abs(toDistanceX - absXSpeed) < absXSpeed/2)) { realY -= bumpyOffset; bumpyOffsetY -= bumpyOffset; }
        if((FixPoint::abs(ySpeed) >= epsilon) && (FixPoint::abs(toDistanceY - absYSpeed) < absYSpeed/2)) { realX += bumpyOffset; bumpyOffsetX += bumpyOffset; }

        if((FixPoint::abs(xSpeed) >= epsilon) && (FixPoint::abs(toDistanceX - 4*absXSpeed) < absXSpeed/2)) { realY += bumpyOffset; bumpyOffsetY += bumpyOffset; }
        if((FixPoint::abs(ySpeed) >= epsilon) && (FixPoint::abs(toDistanceY - 4*absYSpeed) < absYSpeed/2)) { realX -= bumpyOffset; bumpyOffsetX -= bumpyOffset; }

        if((FixPoint::abs(xSpeed) >= epsilon) && (FixPoint::abs(toDistanceX - 10*absXSpeed) < absXSpeed/2)) { realY -= bumpyOffset; bumpyOffsetY -= bumpyOffset; }
        if((FixPoint::abs(ySpeed) >= epsilon) && (FixPoint::abs(toDistanceY - 10*absYSpeed) < absYSpeed/2)) { realX += bumpyOffset; bumpyOffsetX += bumpyOffset; }

        if((FixPoint::abs(xSpeed) >= epsilon) && (FixPoint::abs(toDistanceX - 14*absXSpeed) < absXSpeed/2)) { realY += bumpyOffset; bumpyOffsetY += bumpyOffset; }
        if((FixPoint::abs(ySpeed) >= epsilon) && (FixPoint::abs(toDistanceY - 14*absYSpeed) < absYSpeed/2)) { realX -= bumpyOffset; bumpyOffsetX -= bumpyOffset; }

    }
}

void UnitBase::navigate() {

    const bool dynasty=usesDynastyGroundTiming();
    const Uint64 now=static_cast<Uint64>(currentGame->getGameCycleCount())*(GAMESPEED_DEFAULT*3);
    Uint64 routeTick=0;
    bool routeDue=false;
    if(dynasty) {
        if(!moving && location==destination) {
            dynastyRouteTick=0;
            routeDue=((currentGame->getGameCycleCount()+getObjectID()*1337)%5)==0;
        }
        else {
            if(dynastyRouteTick==0) {
                // UNIT.EMC enters the move loop on its first script update
                // for harvesters/MCVs and the following update for combat units.
                dynastyRouteTick=((now+249)/250)*5 + ((itemID==Unit_Harvester
                    || itemID==Unit_CapacityHarvester || itemID==Unit_FastHarvester || itemID==Unit_MCV) ? 0 : 5);
                if(dynastyRouteTick==0) dynastyRouteTick=5;
            } else if(continuousGroundSteps() && now>=(dynastyRouteTick+1)*50) {
                // Navigating every cycle, a route tick is seen on the cycle it falls due (a cycle is
                // 48 of these units, a tick 50). Older means this unit did not navigate for a while
                // (GroundUnit::navigate skips a unit awaiting a carryall). Steps begun from those
                // missed ticks would start in the past and finish at once, a tile per cycle until the
                // ticks caught up; it resumes at its cadence's next tick instead (continuous-ground-steps rule).
                dynastyRouteTick+=(now/50-dynastyRouteTick+14)/15*15;
            }
            routeTick=dynastyRouteTick;
            if(now>=routeTick*50) { routeDue=true; dynastyRouteTick+=15; }
            // Resolve the async path before the next script opportunity.
            if(!moving && !nextSpotFound && pathList.empty() && recalculatePathTimer==0 && !pathRequestQueued)
                enqueuePathRequest();
        }
    }
    if((dynasty && routeDue) || (!dynasty && (isAFlyingUnit() || (((currentGame->getGameCycleCount() + getObjectID()*1337) % 5) == 0)))) {
        // Standard ground routes use the15-tick script loop; extensions retain
        // the Legacy navigation cadence.

        if(!moving && (dynasty || !justStoppedMoving)) {
            if(!pathList.empty() && !isCachedPathStillValid()) {
                clearPath();
            }

            // Tiles follow each other without a pause in the hacks, so a unit would be on its way to
            // the next one before targeting stops it for a target that has just come into range.
            if(location != destination && standsInFiringPosition()) setDestination(location);

            if(location != destination) {
                const bool hadNextSpot=nextSpotFound;
                if(nextSpotFound == false)  {

                    if(pathList.empty() && (recalculatePathTimer == 0) && !pathRequestQueued) {
                        enqueuePathRequest();
                    }

                    if(!pathList.empty()) {
                        nextSpot = pathList.front();
                        pathList.pop_front();
                        nextSpotFound = true;
                        recalculatePathTimer = 0;
                        noCloserPointCount = 0;
                    } else {
                        // Unit is paused - track why
                        if(pathRequestQueued) {
                            currentGame->frameTiming.pauseWaitingForPath++;
                        } else if(recalculatePathTimer > 0) {
                            currentGame->frameTiming.pauseRecalcCooldown++;
                        }
                    }
                }
                if(nextSpotFound && (dynasty || hadNextSpot)) {
                    int tempAngle = currentGameMap->getPosAngle(location, nextSpot);
                    if(tempAngle != INVALID) {
                        nextSpotAngle = tempAngle;
                        // The hack's worm does not turn before it goes on.
                        if(dynasty && isSandwormUnit(itemID)) angle = drawnAngle = tempAngle;
                    }

                    if(!canPass(nextSpot.x, nextSpot.y)) {
                        // Check if blockage is temporary (another moving unit)
                        // First verify nextSpot is on the map (canPass returns false for out-of-bounds)
                        if(currentGameMap->tileExists(nextSpot)) {
                            Tile* nextTile = currentGameMap->getTile(nextSpot);
                            if(nextTile && nextTile->hasAnObject()) {
                                ObjectBase* blocker = nextTile->getObject();
                                if(blocker && blocker->isAUnit()) {
                                    UnitBase* blockingUnit = static_cast<UnitBase*>(blocker);
                                    if(blockingUnit->isMoving() || marchesWith(blockingUnit)) {
                                        // Both units are moving - wait a cycle for blocker to move
                                        // Don't clear path, blocker will likely move soon. A
                                        // marching member of this unit's formation moves on at
                                        // the same pace: the block keeps its shape behind it.
                                        currentGame->frameTiming.pauseWaitingForBlocker++;
                                        return;
                                    }
                                }
                            }
                        }
                        
                        // Static blocker, structure, or out-of-bounds - clear path and reroute
                        clearPath();
                    } else if(formationGroup != 0 && formationMarch == FormationPlanner::March::Hold) {
                        // One speed (docs/formations.md): ahead of a member that fell behind,
                        // wait for it before the next step.
                        currentGame->frameTiming.pauseWaitingForBlocker++;
                        return;
                    } else if(FormationOrders::stepEntersSonicLane(this, nextSpot)) {
                        // A formation keeps its sonic lanes clear on the march (docs/formations.md):
                        // wait, as for a moving blocker, until the step no longer enters one.
                        currentGame->frameTiming.pauseWaitingForBlocker++;
                        return;
                    } else {
                        if (dynasty ? angle==FixPoint(nextSpotAngle) : drawnAngle==nextSpotAngle) {
                            if(dynasty && !beginDynastyStep(routeTick)) return;
                            moving = true;
                            nextSpotFound = false;

                            if(isAGroundUnit() && !isInfantry() && !isSandwormUnit(itemID) && RazorMovement::leavesTracks(itemID)) {
                                if(Tile* pStartTile = currentGameMap->getTile(location);
                                   pStartTile != nullptr && !pStartTile->hasActiveTrack(currentGame->getGameCycleCount())) {
                                    pStartTile->setTrack(drawnAngle);
                                }
                            }

                            assignToMap(nextSpot);
                            angle = drawnAngle;
                            setSpeeds();
                            if(dynasty) dynastyEndpoint=movementEndpoint();
                        } else {
                            // Unit needs to turn to face next waypoint
                            currentGame->frameTiming.pauseTurningToFace++;
                        }
                    }
                }
            } else if(!target && attackPos.isInvalid()) {
                if(((currentGame->getGameCycleCount() + getObjectID()*1337) % MILLI2CYCLES(UNITIDLETIMER)) == 0) {
                    idleAction();
                }
            }
        }
    }
}

bool UnitBase::canIdleFidget() const {
    if(ModManager::instance().isMegaDriveContentActive()
       || GFXManager::usesMegaDriveSprites()) {
        return false;
    }
    return isActive() && isAGroundUnit() && !moving && !justStoppedMoving
        && !target && attackPos.isInvalid()
        && !isHarvesterLikeUnit(itemID) && !isSandwormUnit(itemID) && itemID != Unit_MCV
        && (attackMode == GUARD || attackMode == AREAGUARD || attackMode == AMBUSH);
}

Uint32 UnitBase::idleFidgetHash(Uint32 objectID, Uint32 salt) {
    Uint32 x = (objectID * 0x9E3779B1u) ^ (salt * 0x85EBCA6Bu) ^ 0xC2B2AE35u;
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

void UnitBase::idleAction() {
    // Not moving and not wanting to go anywhere: natural C&C-style idle scanning and track pivoting.
    // Uses a deterministic hash of (objectID, cycle) so multiplayer stays in lockstep without
    // perturbing currentGame->randomGen for combat or AI rolls.
    if(!canIdleFidget()) return;
    const Uint32 h = idleFidgetHash(getObjectID(), currentGame->getGameCycleCount() / 128u);
    const Uint32 roll = h % 100u;
    if(isInfantry()) {
        if(roll < 28u) {
            nextSpotAngle = static_cast<Sint8>((h >> 8) % NUM_ANGLES);
        }
    } else if(roll < 22u) {
        const int step = ((h >> 8) & 1u) ? 1 : -1;
        nextSpotAngle = static_cast<Sint8>((drawnAngle + step + NUM_ANGLES) % NUM_ANGLES);
    }
}

ObjectBase* UnitBase::getActionClickTarget(int xPos, int yPos) const {
    const auto* tile=currentGameMap->tileExists(xPos,yPos) ? currentGameMap->getTile(xPos,yPos) : nullptr;
    if(!tile || !tile->isExploredByTeam(owner->getTeamID()) || tile->isFoggedByTeam(owner->getTeamID())) return nullptr;
    auto* object=tile->getObject();
    return object && object->isVisible(owner->getTeamID()) ? object : nullptr;
}

void UnitBase::handleActionClick(int xPos, int yPos) {
    if(respondable) {
        if(currentGameMap->tileExists(xPos, yPos)) {
            if(ObjectBase* tempTarget = getActionClickTarget(xPos,yPos)) {
                // Attack/follow only a visible target, as shown by the cursor.

                if(tempTarget->getOwner()->getTeamID() != getOwner()->getTeamID()) {
                    // attack
                    currentGame->getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(), CMD_UNIT_ATTACKOBJECT,objectID,tempTarget->getObjectID()));
                } else {
                    // move to object/structure
                    currentGame->getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(), CMD_UNIT_MOVE2OBJECT,objectID,tempTarget->getObjectID()));
                }
            } else {
                // move this unit
                currentGame->getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(), CMD_UNIT_MOVE2POS,objectID,(Uint32) xPos, (Uint32) yPos, (Uint32) true));
            }
        }
    }
}

void UnitBase::handleAttackClick(int xPos, int yPos) {
    if(respondable) {
        if(currentGameMap->tileExists(xPos, yPos)) {
            if(currentGameMap->getTile(xPos,yPos)->hasAnObject()) {
                // attack unit/structure or move to structure
                ObjectBase* tempTarget = currentGameMap->getTile(xPos,yPos)->getObject();

                currentGame->getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(), CMD_UNIT_ATTACKOBJECT,objectID,tempTarget->getObjectID()));
            } else {
                // attack pos
                currentGame->getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(), CMD_UNIT_ATTACKPOS,objectID,(Uint32) xPos, (Uint32) yPos, (Uint32) true));
            }
        }
    }

}

void UnitBase::handleHealClick(int xPos, int yPos) {
    if(respondable && canHeal() && currentGameMap->tileExists(xPos, yPos)
            && currentGameMap->getTile(xPos, yPos)->hasAnObject()) {
        ObjectBase* tempTarget = currentGameMap->getTile(xPos, yPos)->getObject();
        if(tempTarget->isAUnit()
                && tempTarget->getOwner()->getTeamID() == getOwner()->getTeamID()
                && tempTarget->getHealth() < tempTarget->getMaxHealth()) {
            currentGame->getCommandManager().addCommand(
                Command(pLocalPlayer->getPlayerID(), CMD_UNIT_HEAL, objectID, tempTarget->getObjectID()));
        }
    }
}
void UnitBase::handleMoveClick(int xPos, int yPos) {
    if(respondable) {
        if(currentGameMap->tileExists(xPos, yPos)) {
            // move to pos
            currentGame->getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(), CMD_UNIT_MOVE2POS,objectID,(Uint32) xPos, (Uint32) yPos, (Uint32) true));
        }
    }
}

void UnitBase::handleSetAttackModeClick(ATTACKMODE newAttackMode) {
    currentGame->getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(), CMD_UNIT_SETMODE,objectID,(Uint32) newAttackMode));
}

/**
    User action
    Request a Carryall to drop at target location
**/
void UnitBase::handleRequestCarryallDropClick(int xPos, int yPos) {
    if(respondable) {
        if(currentGameMap->tileExists(xPos, yPos)) {
            currentGame->getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(), CMD_UNIT_REQUESTCARRYALLDROP, objectID, (Uint32) xPos, (Uint32) yPos));
        }
    }
}



void UnitBase::doMove2Pos(int xPos, int yPos, bool bForced) {
    cancelPendingDeployment();
    const bool validOrder = currentGameMap->tileExists(xPos, yPos);
    if(validOrder && currentGame->usesRazorUnitRules() && wasDeviated())
        deviationTimer = std::max(0, deviationTimer - MILLI2CYCLES(1000));
    huntTowardGoal.invalidate();
    if(attackMode == CAPTURE || attackMode == HUNT
       || ((ModManager::instance().isTornieFamilyContentActive() || currentGame->usesRazorUnitRules()) && attackMode == SABOTAGE)) {
        QuantBotMissionAuthority::IssuerScope continuation(*currentGame, QuantBotMissionAuthority::NoScope);
        doSetAttackMode(GUARD);
    }

    if(currentGameMap->tileExists(xPos, yPos)) {
        if((xPos != destination.x) || (yPos != destination.y)) {
            clearPath();
            findTargetTimer = 0;
        }

        setTarget(nullptr);
        setDestination(xPos,yPos);
        setForced(bForced);
        setGuardPoint(xPos,yPos);
    } else {
        setTarget(nullptr);
        setDestination(location);
        setForced(bForced);
        setGuardPoint(location);
    }
    if(validOrder) currentGame->getQuantBotMissionAuthority().accepted(*currentGame, *this);
}

void UnitBase::doMove2Pos(const Coord& coord, bool bForced) {
    doMove2Pos(coord.x, coord.y, bForced);
}

void UnitBase::doHuntToward(int xPos, int yPos) {
    doMove2Pos(xPos, yPos, false);
    // Hunt without doSetAttackMode(): that queues a map-wide target search, and
    // the nearest enemy anywhere would replace the walk to this destination.
    // targeting() picks up enemies met on the way instead.
    attackMode = HUNT;
    if(currentGameMap->tileExists(xPos, yPos)) huntTowardGoal = Coord(xPos, yPos);
    huntTowardRetries = 0;
    findTargetTimer = 0;
    if(currentGameMap->tileExists(xPos, yPos))
        currentGame->getQuantBotMissionAuthority().accepted(*currentGame, *this);
}

int UnitBase::huntTowardRange() const {
    return std::max(getWeaponRange(), getViewRange());
}

// ---- Player order queue (docs/rts-controls.md) -------------------------------------------

bool UnitBase::fightsOnAttackMove() const {
    if(!canAttack() || isHarvesterLikeUnit(itemID)) {
        return false;
    }
    switch(itemID) {
        case Unit_MCV:
        case Unit_Carryall:
        case Unit_ChemicalCarryall:
        case Unit_Frigate:
        case Unit_Saboteur:     // keeps its own demolition rules
        case Unit_Sandworm:
            return false;
        default:
            return true;
    }
}

bool UnitBase::isAttackMoving() const {
    if(orderQueue.empty() || !orderDispatched) {
        return false;
    }
    const UnitOrderType type = orderQueue.front().type;
    return (type == UnitOrderType::AttackMove || type == UnitOrderType::Patrol) && fightsOnAttackMove();
}

void UnitBase::leaveHoldForOrder() {
    QuantBotMissionAuthority::IssuerScope continuation(*currentGame, QuantBotMissionAuthority::NoScope);
    if(attackMode == HOLD) {
        doSetAttackMode(AREAGUARD);
    }
}

void UnitBase::clearOrderQueue() {
    garrisonRelocationTarget_ = NONE_ID;
    currentGame->getQuantBotMissionAuthority().clearQueued(objectID);
    orderQueue.clear();
    orderDispatched = false;
    orderWalkRetries = 0;
    attackMoveBreakOff.invalidate();
}

void UnitBase::recordPlayerOrder(const UnitOrder& order) {
    garrisonRelocationTarget_ = NONE_ID;
    orderQueue.replace(order);
    auto& authority = currentGame->getQuantBotMissionAuthority();
    authority.clearQueued(objectID);
    authority.queued(*currentGame, *this, 1);
    auto issuer = authority.dispatchQueued(*currentGame, *this);
    orderDispatched = true;
    orderWalkRetries = 0;
    attackMoveBreakOff.invalidate();
}

void UnitBase::doIssueOrder(const UnitOrder& order, bool queued) {
    if(order.type == UnitOrderType::Patrol || order.type >= UnitOrderType::Count) {
        return;
    }
    if(order.type == UnitOrderType::Capture) {
        const auto* object = currentGame->getObjectManager().getObject(order.targetID);
        if(object != nullptr && !allowsMissionTarget(*object)) return;
        if(const auto* zone = dynamic_cast<const ZoneStructure*>(object);
           zone != nullptr && (zone->heldAgainst(this)
               || (currentGame->isCitySimEnabled() && !ZoneStructure::garrisonsEnabled()))) return;
    }
    // Queue acceptance records only its issuer. It does not take over the active mission.
    auto& authority = currentGame->getQuantBotMissionAuthority();
    if(!queued || orderQueue.empty()) {
        orderQueue.replace(order);
        authority.clearQueued(objectID);
        authority.queued(*currentGame, *this, 1);
        dispatchFrontOrder();
    } else if(orderQueue.append(order)) {
        authority.queued(*currentGame, *this, orderQueue.size());
    }
}

void UnitBase::doIssuePatrol(const Coord& point, bool queued) {
    if(!currentGameMap->tileExists(point)) {
        return;
    }
    auto& authority = currentGame->getQuantBotMissionAuthority();
    if(!queued || orderQueue.empty()) {
        if(orderQueue.startPatrol(point, location)) {
            authority.clearQueued(objectID);
            authority.queued(*currentGame, *this, 1);
            authority.queued(*currentGame, *this, 2);
            dispatchFrontOrder();
        }
    } else {
        const std::size_t oldSize = orderQueue.size();
        std::size_t insertAt = oldSize;
        for(std::size_t i = 1; i < oldSize; ++i) {
            if(orderQueue[i].type == UnitOrderType::Patrol && orderQueue[i].patrolAnchor) {
                insertAt = i;
                break;
            }
        }
        if(orderQueue.extendPatrol(point, location)) {
            if(orderQueue.size() == oldSize + 2) {
                authority.queued(*currentGame, *this, oldSize + 1);
                authority.queued(*currentGame, *this, oldSize + 2);
            } else {
                authority.queueInserted(*currentGame, *this, insertAt, orderQueue.size());
            }
        }
    }
}

bool UnitBase::isOrderExecutable(const UnitOrder& order) const {
    switch(order.type) {
        case UnitOrderType::Move:
        case UnitOrderType::AttackMove:
        case UnitOrderType::Patrol:
            return currentGameMap->tileExists(order.pos);

        case UnitOrderType::MoveToObject: {
            const ObjectBase* pObject = currentGame->getObjectManager().getObject(order.targetID);
            return pObject != nullptr && pObject != this && allowsMissionTarget(*pObject);
        }

        case UnitOrderType::AttackObject: {
            const ObjectBase* pObject = currentGame->getObjectManager().getObject(order.targetID);
            if(pObject == nullptr || pObject == this || !allowsMissionTarget(*pObject)
               || (!canAttack() && !isHarvesterLikeUnit(itemID))) return false;
            if(currentGame->usesRazorUnitRules() && isOrnithopterUnit(itemID) && !pObject->isAStructure()) return false;
            return true;
        }

        case UnitOrderType::Capture: {
            const auto* pStructure = dynamic_cast<const StructureBase*>(currentGame->getObjectManager().getObject(order.targetID));
            if(pStructure == nullptr || !allowsMissionTarget(*pStructure)) return false;
            const auto* zone = dynamic_cast<const ZoneStructure*>(pStructure);
            if(zone != nullptr && zone->heldAgainst(this)) return false;
            if(zone != nullptr && currentGame->isCitySimEnabled()) {
                return ZoneStructure::garrisonsEnabled()
                    && dynamic_cast<const InfantryBase*>(this) != nullptr && canCaptureStructures()
                    && (zone->getOwner()->getTeamID() != owner->getTeamID() || zone->mayEnterGarrison(this));
            }
            return dynamic_cast<const InfantryBase*>(this) != nullptr
                && (!ModManager::instance().isTornieFamilyContentActive() || canCaptureStructures())
                && pStructure != nullptr
                && pStructure->canBeCaptured() && pStructure->getOwner()->getTeamID() != owner->getTeamID();
        }

        case UnitOrderType::HarvesterReturn:
            return isHarvesterLikeUnit(itemID);

        case UnitOrderType::Count:
        default:
            return false;
    }
}

bool UnitBase::isIdleForOrders() const {
    if(target || attackPos.isValid()) {
        return false;
    }
    if(isAFlyingUnit()) {
        // Aircraft never stop moving; an Ornithopter drops its destination two tiles out.
        return destination.isInvalid() || blockDistance(location, destination) <= 2;
    }
    return !moving && !justStoppedMoving && (destination.isInvalid() || destination == location);
}

void UnitBase::dispatchFrontOrder() {
    orderDispatched = false;
    orderWalkRetries = 0;
    attackMoveBreakOff.invalidate();
    auto& authority = currentGame->getQuantBotMissionAuthority();
    while(!orderQueue.empty()) {
        // The queued issuer governs validation too. A queued human takeover is not a bot order.
        auto issuer = authority.dispatchQueued(*currentGame, *this);
        const UnitOrder order = orderQueue.front();
        if(!isOrderExecutable(order)) {
            orderQueue.discardFront();
            authority.queueAdvanced(*currentGame, *this, false);
            continue;
        }
        leaveHoldForOrder();
        if(order.type != UnitOrderType::HarvesterReturn) cancelCarryallPickup();

        switch(order.type) {
            case UnitOrderType::Move:
                doMove2Pos(order.pos.x, order.pos.y, true);
                break;
            case UnitOrderType::MoveToObject:
                doMove2Object(order.targetID);
                break;
            case UnitOrderType::AttackObject:
                doAttackObject(order.targetID, true);
                break;
            case UnitOrderType::AttackMove:
            case UnitOrderType::Patrol:
                if(fightsOnAttackMove()) {
                    doMove2Pos(order.pos.x, order.pos.y, false);
                    attackMode = AREAGUARD;
                } else {
                    doMove2Pos(order.pos.x, order.pos.y, true);
                }
                authority.accepted(*currentGame, *this);
                break;
            case UnitOrderType::Capture:
                static_cast<InfantryBase*>(this)->doCaptureStructure(order.targetID);
                break;
            case UnitOrderType::HarvesterReturn:
                harvesterDoReturn(this);
                break;
            case UnitOrderType::Count:
                break;
        }
        orderDispatched = true;
        noteExplicitPlayerOrder();
        return;
    }
}

void UnitBase::finishFrontOrder() {
    const UnitOrderType done = orderQueue.front().type;
    const bool walkedAttackMove = (done == UnitOrderType::AttackMove || done == UnitOrderType::Patrol)
        && fightsOnAttackMove();
    orderQueue.advance();
    currentGame->getQuantBotMissionAuthority().queueAdvanced(*currentGame, *this, done == UnitOrderType::Patrol);
    orderDispatched = false;
    orderWalkRetries = 0;
    attackMoveBreakOff.invalidate();
    if(!orderQueue.empty()) {
        dispatchFrontOrder();
    } else if(walkedAttackMove) {
        // Arrived: guard the destination in Area Guard (not Hunt).
        setGuardPoint(location);
        attackMode = AREAGUARD;
    }
}

void UnitBase::updateOrderQueue() {
    if(!orderDispatched) {
        dispatchFrontOrder();
        return;
    }

    const UnitOrder order = orderQueue.front();
    switch(order.type) {
        case UnitOrderType::AttackMove:
        case UnitOrderType::Patrol: {
            if(goingToRepairYard) {
                // The engine sent the unit for repairs; the walk does not survive that trip.
                clearOrderQueue();
                return;
            }
            const bool fights = fightsOnAttackMove();
            if(fights && target) {
                if(attackMoveBreakOff.isInvalid()) {
                    attackMoveBreakOff = location;
                }
                if(UnitOrderPolicy::attackMoveLeashBroken(attackMoveBreakOff, location)) {
                    // Chased too far from the route: drop the target and walk on.
                    attackMoveBreakOff.invalidate();
                    doMove2Pos(order.pos.x, order.pos.y, false);
                }
                return;
            }
            if(fights && attackMoveBreakOff.isValid()) {
                // The fight is over: back onto the walk.
                attackMoveBreakOff.invalidate();
                doMove2Pos(order.pos.x, order.pos.y, false);
                return;
            }
            switch(UnitOrderPolicy::walkProgress(isIdleForOrders(), location, order.pos, orderWalkRetries)) {
                case UnitOrderPolicy::WalkProgress::Walking:
                    return;
                case UnitOrderPolicy::WalkProgress::Resume:
                    // The engine dropped the walk (no path); a blocked route usually clears.
                    ++orderWalkRetries;
                    doMove2Pos(order.pos.x, order.pos.y, !fights);
                    return;
                case UnitOrderPolicy::WalkProgress::Arrived:
                case UnitOrderPolicy::WalkProgress::GiveUp:
                    break;
            }
        } break;

        case UnitOrderType::Move: {
            if(!isIdleForOrders()) {
                return;
            }
        } break;

        case UnitOrderType::MoveToObject:
        case UnitOrderType::AttackObject:
        case UnitOrderType::Capture: {
            // Done once the target is gone (or captured), or the engine let go of it.
            if(target.getObjectID() == order.targetID && isOrderExecutable(order)) {
                return;
            }
        } break;

        case UnitOrderType::HarvesterReturn: {
            if(harvesterIsReturning(this)) {
                return;
            }
        } break;

        case UnitOrderType::Count:
        default:
            break;
    }

    finishFrontOrder();
}

void UnitBase::doMove2Object(const ObjectBase* pTargetObject) {
    cancelPendingDeployment();
    if(pTargetObject == nullptr || pTargetObject->getObjectID() == getObjectID()
       || !allowsMissionTarget(*pTargetObject)) {
        return;
    }
    huntTowardGoal.invalidate();
    if(currentGame->usesRazorUnitRules() && wasDeviated())
        deviationTimer = std::max(0, deviationTimer - MILLI2CYCLES(1000));

    if(attackMode == CAPTURE || attackMode == HUNT
       || ((ModManager::instance().isTornieFamilyContentActive() || currentGame->usesRazorUnitRules()) && attackMode == SABOTAGE)) {
        QuantBotMissionAuthority::IssuerScope continuation(*currentGame, QuantBotMissionAuthority::NoScope);
        doSetAttackMode(GUARD);
    }

    setDestination(INVALID_POS,INVALID_POS);
    setTarget(pTargetObject);
    setForced(true);

    bFollow = true;

    clearPath();
    findTargetTimer = 0;
    currentGame->getQuantBotMissionAuthority().accepted(*currentGame, *this);
}

void UnitBase::doMove2Object(Uint32 targetObjectID) {
    ObjectBase* pObject = currentGame->getObjectManager().getObject(targetObjectID);

    if(pObject == nullptr) {
        return;
    }

    doMove2Object(pObject);
}

void UnitBase::doAttackPos(int xPos, int yPos, bool bForced) {
    cancelPendingDeployment();
    if(!currentGameMap->tileExists(xPos, yPos)) {
        return;
    }
    huntTowardGoal.invalidate();

    if(attackMode == CAPTURE || ((ModManager::instance().isTornieFamilyContentActive() || currentGame->usesRazorUnitRules()) && attackMode == SABOTAGE)) {
        QuantBotMissionAuthority::IssuerScope continuation(*currentGame, QuantBotMissionAuthority::NoScope);
        doSetAttackMode(GUARD);
    }

    setDestination(xPos,yPos);
    setTarget(nullptr);
    setForced(bForced);
    attackPos.x = xPos;
    attackPos.y = yPos;

    clearPath();
    findTargetTimer = 0;
    currentGame->getQuantBotMissionAuthority().accepted(*currentGame, *this);
}

void UnitBase::doAttackObject(const ObjectBase* pTargetObject, bool bForced) {
    cancelPendingDeployment();
    if(pTargetObject == nullptr || pTargetObject->getObjectID() == getObjectID()
       || (currentGame->usesRazorUnitRules() && owner->isAI() && isCarryallUnit(pTargetObject->getItemID()))
       || (!canAttack() && !isHarvesterLikeUnit(getItemID())) || !allowsMissionTarget(*pTargetObject)) {
        return;
    }
    huntTowardGoal.invalidate();

    // In the hacks an enemy building given to a soldier in Sabotage is the one to sabotage, not to shoot at.
    const bool sabotagesIt = attackMode == SABOTAGE && currentGame->usesRazorUnitRules() && canCaptureStructures()
        && pTargetObject->isAStructure() && static_cast<const StructureBase*>(pTargetObject)->canBeCaptured()
        && pTargetObject->getOwner()->getTeamID() != owner->getTeamID();
    if(!sabotagesIt && (attackMode == CAPTURE || ((ModManager::instance().isTornieFamilyContentActive() || currentGame->usesRazorUnitRules()) && attackMode == SABOTAGE))) {
        QuantBotMissionAuthority::IssuerScope continuation(*currentGame, QuantBotMissionAuthority::NoScope);
        doSetAttackMode(GUARD);
    }

    setDestination(INVALID_POS,INVALID_POS);

    setTarget(pTargetObject);
    // hack to make it possible to attack own repair yard
    if(goingToRepairYard && target && (target.getObjPointer()->getItemID() == Structure_RepairYard)) {
        static_cast<RepairYard*>(target.getObjPointer())->unBook();
        goingToRepairYard = false;
    }


    setForced(bForced || sabotagesIt);

    clearPath();
    findTargetTimer = 0;
    currentGame->getQuantBotMissionAuthority().accepted(*currentGame, *this);
}

void UnitBase::doAttackObject(Uint32 TargetObjectID, bool bForced) {
    ObjectBase* pObject = currentGame->getObjectManager().getObject(TargetObjectID);

    if(pObject == nullptr) {
        return;
    }

    doAttackObject(pObject, bForced);
}

void UnitBase::doAutoAttackObject(const ObjectBase* object, bool bForced) {
    if(currentGame->usesRazorUnitRules() && object && isCarryallUnit(object->getItemID())) return;
    QuantBotMissionAuthority::IssuerScope continuation(*currentGame, QuantBotMissionAuthority::NoScope);
    doAttackObject(object, bForced);
    if(!canCaptureStructures()) return;
    if(attackMode != HUNT) {
        // A co-op house may contain both controllers; House::isAI() depends on roster order.
        // Human Guard/attack-move keeps ordinary combat, while human Hunt opts into capture.
        for(const auto& player : owner->getPlayerList())
            if(dynamic_cast<const HumanPlayer*>(player.get()) != nullptr) return;
    }
    tryCaptureZoneTarget();
}

bool UnitBase::tryCaptureZoneTarget() {
    QuantBotMissionAuthority::IssuerScope continuation(*currentGame, QuantBotMissionAuthority::NoScope);
    revalidateMissionTarget();
    if(!ZoneStructure::garrisonsEnabled() || !canCaptureStructures()
       || attackMode == CAPTURE || attackMode == CARRYALLREQUESTED || bFollow
       || location.isInvalid()) return false;
    const auto* infantry = dynamic_cast<const InfantryBase*>(this);
    if(infantry == nullptr || infantry->hasBookedCarrier()) return false;
    if(attackMode == HUNT && getHealth() * 2 < FixPoint(getMaxHealth())) return false;
    const auto* zone = dynamic_cast<const ZoneStructure*>(target.getObjPointer());
    if(zone == nullptr || !zone->isActive()
       || zone->getOwner()->getTeamID() == owner->getTeamID()
       || (!zone->mayEnterGarrison(this) && !zone->mayCaptureWithoutGarrison(this))) return false;

    const Coord entryGoal = zone->getClosestPoint(location);
    std::list<Coord> entryPath;
    if(blockDistance(location, entryGoal) > DuneCity::ZoneGarrison::kEntryDistance) {
        // Use native passability, not weapon-range terrain connectivity. A* may return a
        // partial approach: only an endpoint from which the soldier can enter counts.
        // This runs at acquisition/order time, never on every combat update.
        AStarSearch pathfinder(currentGameMap, this, location, entryGoal);
        entryPath = pathfinder.getFoundPath();
        if(entryPath.empty()
           || blockDistance(entryPath.back(), zone->getClosestPoint(entryPath.back()))
                > DuneCity::ZoneGarrison::kEntryDistance) return false;
    }

    // No doCaptureStructure/doAttackObject recursion. The attack already supplied the target;
    // accept the capture now and retain its successful route rather than searching it twice.
    doSetAttackMode(CAPTURE);
    setForced(true);
    targetFriendly = false;
    setDestination(entryGoal);
    if(!entryPath.empty()) {
        pathList = std::move(entryPath);
        updateCachedPathMetadata(entryGoal);
    }
    return true;
}

void UnitBase::doSetAttackMode(ATTACKMODE newAttackMode) {
    cancelPendingDeployment();
    if(newAttackMode < 0 || newAttackMode >= ATTACKMODE_MAX) return;
    garrisonRelocationTarget_ = NONE_ID;
    if(ModManager::instance().isTornieFamilyContentActive() || currentGame->usesRazorUnitRules()) {
        if(newAttackMode == SABOTAGE && !canCaptureStructures()) return;
        if(newAttackMode == SABOTAGE || (attackMode == SABOTAGE && newAttackMode != SABOTAGE)) {
            setTarget(nullptr);
            setForced(false);
            setDestination(moving && !justStoppedMoving ? nextSpot : location);
            clearPath();
            findTargetTimer = 0;
        }
    }
    attackMode = newAttackMode;
    huntTowardGoal.invalidate();

    if(attackMode == STOP) {
        QuantBotMissionAuthority::IssuerScope continuation(*currentGame, QuantBotMissionAuthority::NoScope);
        // Stop means stop, including an outstanding transport booking: previously the implied
        // doMove2Pos below was unforced, so shouldCancelPickupOnMove() kept the booking and the
        // carryall still arrived, lifted the unit and put it back down where it stood.
        // attackMode is already STOP at this point, and attackModeAfterCancellingPickup() only
        // rewrites a CARRYALLREQUESTED mode, so this cannot recurse back into doSetAttackMode.
        cancelCarryallPickup();
    }

    if(attackMode == GUARD || attackMode == STOP || attackMode == HOLD) {
        QuantBotMissionAuthority::IssuerScope continuation(*currentGame, QuantBotMissionAuthority::NoScope);
        if(moving && !justStoppedMoving) {
            doMove2Pos(nextSpot, false);
        } else {
            doMove2Pos(location, false);
        }
        // setGuardPoint derives a harvester mode from terrain; an explicit Stop still wins.
        if(newAttackMode == STOP) attackMode = STOP;
    }
    
    // When setting HUNT mode, immediately trigger target search
    if((attackMode == HUNT || ((ModManager::instance().isTornieFamilyContentActive() || currentGame->usesRazorUnitRules()) && attackMode == SABOTAGE))
       && !target && pendingTargetRequest == TargetRequestKind::None) {
        enqueueTargetRequest(TargetRequestKind::Acquire);
    }
    syncCaptureClaim();
    currentGame->getQuantBotMissionAuthority().accepted(*currentGame, *this);
}


void UnitBase::handleDamage(int damage, Uint32 damagerID, House* damagerOwner,
                               const DeviationReward::Provenance& provenance) {
    QuantBotMissionAuthority::IssuerScope continuation(*currentGame, QuantBotMissionAuthority::NoScope);
    revalidateMissionTarget();
    // shorten deviation time
    if(deviationTimer > 0) {
        // ROM 0x1CC1A/0x25DCE: one hit wears off 50 seconds, independent of its damage.
        deviationTimer = std::max(0, deviationTimer - MILLI2CYCLES(
            currentGame->usesRazorUnitRules() ? (damage > 0 ? 50000 : 0) : damage*20*1000));
    }

    ObjectBase::handleDamage(damage, damagerID, damagerOwner, provenance);

    const ObjectBase* pDamager = currentGame->getObjectManager().getObject(damagerID);

    if(pDamager != nullptr && allowsMissionTarget(*pDamager)){

        // A hunting formation that is shot at has met the enemy: the whole group breaks
        // into a fight (docs/formations.md).
        if(damage > 0 && isFormationHunt() && pDamager->getOwner() != nullptr
           && pDamager->getOwner()->getTeamID() != owner->getTeamID()) {
            FormationOrders::breakHunt(formationGroup, pDamager);
        }

        // Keep damage/kill credit on the occupant; retaliation targets its physical cover.
        if(!missionTargetSearchScoped()) {
            if(const auto* shooter = dynamic_cast<const UnitBase*>(pDamager))
                if(const auto* host = shooter->getGarrisonHost()) pDamager = host;
        }
        if(attackMode == HUNT && !forced) {
            if(allowsMissionTarget(*pDamager) && canAttack(pDamager)) {
                if(!target || target.getObjPointer() == nullptr || !isInWeaponRange(target.getObjPointer())) {
                    // no target or target not on weapon range => switch target
                    doAutoAttackObject(pDamager, false);
                }

            }
        }
        
        // CRITICAL FIX: AMBUSH units switch to HUNT when damaged (Dynasty behavior, line 1930-1933)
        // This allows them to pursue and counter-attack instead of sitting in their 1-tile view range
        if(damage > 0 && attackMode == AMBUSH && !isHarvesterLikeUnit(getItemID())) {
            doSetAttackMode(HUNT);
            findTargetTimer = 0;  // Allow immediate target search
        }
        
        // Reset target timer when damaged so units can immediately look for their attacker
        // Without this, GUARD units wait up to 2 seconds before noticing they're being shot
        if(damage > 0 && allowsMissionTarget(*pDamager) && canAttack(pDamager)
           && (attackMode == GUARD || attackMode == AREAGUARD || attackMode == HUNT || attackMode == HOLD)) {
            findTargetTimer = 0;  // Allow immediate target search on next update
        }
    }
}

bool UnitBase::isInGuardRange(const ObjectBase* pObject) const  {
    int checkRange;
    Coord checkFrom;
    
    switch(attackMode) {
        case GUARD: {
            checkRange = getWeaponRange();
            checkFrom = guardPoint*TILESIZE + Coord(TILESIZE/2, TILESIZE/2);
        } break;

        case AREAGUARD: {
            // Launchers get extended area guard range due to long weapon range
            checkRange = (getItemID() == Unit_Launcher) ? 12 : 10;
            checkFrom = getCenterPoint();  // Check from current location
        } break;

        case AMBUSH: {
            checkRange = getViewRange();
            checkFrom = guardPoint*TILESIZE + Coord(TILESIZE/2, TILESIZE/2);
        } break;

        case HUNT: {
            return true;
        } break;

        case CARRYALLREQUESTED: {
            return false;
        } break;

        case RETREAT: {
            return false;
        } break;

        case HOLD: {
            // Only what the weapon reaches from where the unit stands.
            return isInWeaponRange(pObject);
        } break;

        case STOP:
        default: {
            return false;
        } break;
    }

    if(isSandwormUnit(getItemID())) {
        checkRange = getViewRange();
    }

    if(pObject->isAFlyingUnit()) checkRange = std::max(checkRange, antiAircraftRange());

    return blockDistance(checkFrom, pObject->getClosestCenterPoint(checkFrom / TILESIZE)) <= checkRange*TILESIZE;
}

bool UnitBase::isInAttackRange(const ObjectBase* pObject) const {
    int checkRange;
    Coord checkFrom;
    
    switch(attackMode) {
        case GUARD: {
            checkRange = getWeaponRange();
            checkFrom = guardPoint*TILESIZE + Coord(TILESIZE/2, TILESIZE/2);
        } break;

        case AREAGUARD: {
            // Launchers get extended area guard range due to long weapon range
            checkRange = (getItemID() == Unit_Launcher) ? 12 : 10;
            checkFrom = getCenterPoint();  // Check from current location
        } break;

        case AMBUSH: {
            checkRange = getViewRange() + 1;
            checkFrom = guardPoint*TILESIZE + Coord(TILESIZE/2, TILESIZE/2);
        } break;

        case HUNT: {
            return true;
        } break;

        case CARRYALLREQUESTED: {
            return false;
        } break;

        case RETREAT: {
            return false;
        } break;

        case HOLD: {
            return isInWeaponRange(pObject);
        } break;

        case STOP:
        default: {
            return false;
        } break;
    }

    if(isSandwormUnit(getItemID())) {
        checkRange = getViewRange() + 1;
    }

    if(pObject->isAFlyingUnit()) checkRange = std::max(checkRange, antiAircraftRange());

    return blockDistance(checkFrom, pObject->getClosestCenterPoint(checkFrom / TILESIZE)) <= checkRange*TILESIZE;
}

bool UnitBase::isInWeaponRange(const ObjectBase* object) const {
    if(object == nullptr) {
        return false;
    }

    return getWeaponDistanceTo(*object) <= getWeaponRangeAgainst(object);
}


void UnitBase::setAngle(int newAngle) {
    if(!moving && !justStoppedMoving) {
        newAngle = newAngle % NUM_ANGLES;
        angle = drawnAngle = newAngle;
        clearPath();
    }
}

void UnitBase::setGettingRepaired() {
    if(!isEligibleForRepair()) {
        // Last line of defence for a deviated unit. Callers keep it on the map: the two that
        // exist check the same condition first, so nothing is left removed from the map here.
        return;
    }

    if(target.getObjPointer() != nullptr && (target.getObjPointer()->getItemID() == Structure_RepairYard)) {
        if(selected) {
            removeFromSelectionLists();
        }

        currentGameMap->removeObjectFromMap(getObjectID());

        if(auto* spatialGrid = currentGame->getSpatialGrid()) {
            spatialGrid->unregister(getGridHandle());
        }

        static_cast<RepairYard*>(target.getObjPointer())->assignUnit(this);

        respondable = false;
        setActive(false);
        setVisible(VIS_ALL, false);
        goingToRepairYard = false;
        badlyDamaged = false;

        setTarget(nullptr);
        //setLocation(INVALID_POS, INVALID_POS);
        setDestination(location);
        nextSpotAngle = DOWN;
    }
}

void UnitBase::setGuardPoint(int newX, int newY) {
    if(currentGameMap->tileExists(newX, newY) || ((newX == INVALID_POS) && (newY == INVALID_POS))) {
        guardPoint.x = newX;
        guardPoint.y = newY;

        if(isHarvesterLikeUnit(getItemID()) && guardPoint.isValid()) {
            bool hasSpice;
            if (currentGame->getQuantBotMissionAuthority().scopes(*currentGame, *this)) {
                const auto* view = currentGame->getQuantBotKnowledge().find(owner->getTeamID());
                if (!view) return;
                const auto amount = view->spiceAmount(guardPoint, currentGame->getGameCycleCount());
                if (!amount) return; // Unknown terrain cannot change an accepted controller intent.
                hasSpice = *amount > 0;
            } else {
                hasSpice = currentGameMap->getTile(newX, newY)->hasSpice();
            }
            if(hasSpice) {
                if(attackMode == STOP) {
                    attackMode = GUARD;
                }
            } else {
                if(attackMode != STOP) {
                    attackMode = STOP;
                }
            }
        }
    }
}

void UnitBase::setLocation(int xPos, int yPos) {

    if((xPos == INVALID_POS) && (yPos == INVALID_POS)) {
        ObjectBase::setLocation(xPos, yPos);
    } else if (currentGameMap->tileExists(xPos, yPos)) {
        ObjectBase::setLocation(xPos, yPos);
        realX += TILESIZE/2;
        realY += TILESIZE/2;
        bumpyOffsetX = 0;
        bumpyOffsetY = 0;
    }

    moving = false;
    dynastyRouteTick=0; dynastyStepEnd=0;
    pickedUp = false;
    setTarget(nullptr);

    clearPath();
}

void UnitBase::setPickedUp(UnitBase* newCarrier) {
    garrisonRelocationTarget_ = NONE_ID;
    if(selected) {
        removeFromSelectionLists();
    }

    currentGameMap->removeObjectFromMap(getObjectID());

    if(goingToRepairYard && target.getObjPointer() != nullptr) {
        static_cast<RepairYard*>(target.getObjPointer())->unBook();
    }

    if(auto* spatialGrid = currentGame->getSpatialGrid()) {
        spatialGrid->unregister(getGridHandle());
    }

    if(isHarvesterLikeUnit(getItemID())) {
        if(harvesterIsReturning(this) && target) {
            if(StructureBase* dropoff = getHarvesterDropoff(target.getObjPointer())) {
                dropoff->unbookHarvesterDropoff();
            }
        }
    }

    target.pointTo(newCarrier);
    syncCaptureClaim();

    goingToRepairYard = false;
    forced = false;
    moving = false;
    dynastyRouteTick=0; dynastyStepEnd=0;
    pickedUp = true;
    // A carried unit is out of its formation; the drop is a new start.
    leaveFormation();
    respondable = false;
    setActive(false);
    setVisible(VIS_ALL, false);

    clearPath();
}

void UnitBase::enterGarrison() {
    clearOrderQueue();
    cancelCarryallPickup();
    // The same hiding a Carryall's lift does; no carrier, so no target is kept.
    setPickedUp(nullptr);
    setTarget(nullptr);
    attackPos.invalidate();
    attackMode = GUARD;
    destination.invalidate();
}

const ZoneStructure* UnitBase::getGarrisonHost() const {
    if(active || !pickedUp || currentGameMap == nullptr || location.isInvalid()) return nullptr;
    // enterGarrison keeps the last on-map ingress tile. A host touches that tile within the
    // entry distance; check only that bounded neighbourhood, not every city's structure list.
    const int radius = DuneCity::ZoneGarrison::kEntryDistance.lround();
    for(int y = std::max(0, location.y - radius);
        y <= std::min(currentGameMap->getSizeY() - 1, location.y + radius); ++y) {
        for(int x = std::max(0, location.x - radius);
            x <= std::min(currentGameMap->getSizeX() - 1, location.x + radius); ++x) {
            const auto* zone = dynamic_cast<const ZoneStructure*>(currentGameMap->getTile(x, y)->getGroundObject());
            if(zone != nullptr && std::find(zone->getGarrison().begin(), zone->getGarrison().end(), objectID)
                                    != zone->getGarrison().end()) return zone;
        }
    }
    return nullptr;
}

void UnitBase::doGarrisonRelocation(const ZoneStructure* zone) {
    if(zone == nullptr || !ZoneStructure::garrisonsEnabled() || !isActive() || getHealth() <= 0
       || !canCaptureStructures() || zone->getOwner()->getTeamID() != owner->getTeamID()) return;
    clearOrderQueue();
    cancelCarryallPickup();
    doMove2Object(zone);
    doSetAttackMode(CAPTURE);
    // Set last: the ordinary order primitives deliberately revoke old relocation permission.
    garrisonRelocationTarget_ = zone->getObjectID();
    zone->noteIncomingRelocation(this);
    if(!zone->mayEnterGarrison(this)) doSetAttackMode(GUARD);
}

bool UnitBase::fireFromGarrison(const ObjectBase* pObject, const Coord& muzzle, const Coord& fromTile) {
    if(pObject == nullptr || !allowsMissionTarget(*pObject) || !garrisonWeaponReady()) return false;
    Coord centerPoint = muzzle;
    Coord targetCenterPoint = pObject->getClosestCenterPoint(fromTile);
    const bool bAirBullet = pObject->isAFlyingUnit();
    int currentBulletType = bulletType;
    Sint32 currentWeaponDamage = currentGame->objectData.data[itemID][getProductionHouseID()].weapondamage;
    if(ModManager::instance().isTornieFamilyContentActive()) {
        currentWeaponDamage = owner->radarAttackDamage(itemID, currentWeaponDamage);
    }
    // As attack(): a Trooper uses its gun up close and loses a quarter of its rocket's damage further out.
    if(const int razorBullet = razorBulletByDistance(itemID, getProductionHouseID(), centerPoint, targetCenterPoint); razorBullet >= 0) {
        currentBulletType = razorBullet;
    } else if(getItemID() == Unit_Trooper && !bAirBullet
       && (!ModManager::instance().isTornieFamilyContentActive() || currentBulletType != Bullet_Flame)) {
        if(distanceFrom(centerPoint, targetCenterPoint) <= 2*TILESIZE) {
            currentBulletType = Bullet_ShellSmall;
        } else {
            currentWeaponDamage -= currentWeaponDamage/4;
        }
    }
    if(ModManager::instance().isTornieFamilyContentActive()
       && (getItemID() == Unit_Trooper || getItemID() == Unit_FlameTrooper)
       && currentBulletType == Bullet_Flame) {
        currentWeaponDamage = static_cast<Trooper*>(this)->flameWeaponDamage(currentWeaponDamage);
    }
    bulletList.push_back(new Bullet(objectID, &centerPoint, &targetCenterPoint, currentBulletType,
                                    currentWeaponDamage, bAirBullet, pObject));
    currentGameMap->viewMap(pObject->getOwner()->getHouseID(), fromTile, 2);
    lastFiredBulletType = currentBulletType;
    if(currentGameMap->tileExists(fromTile)) {
        // playAttackSound() plays at the unit's own (hidden) location.
        if(!soundPlayer->playModAttackSoundAt(itemID, fromTile, currentBulletType)) {
            soundPlayer->playSoundAt(lastFiredBulletType == Bullet_ShellSmall || getItemID() == Unit_Soldier
                                         ? Sound_Gun : Sound_RocketSmall, fromTile);
        }
    }
    primaryWeaponTimer = getWeaponReloadTime();
    return true;
}

FixPoint UnitBase::getMovementSpeedFactor() const {
    if(!ModManager::instance().isTornieFamilyContentActive() || slowTimer <= 0
       || isHouseFaction(static_cast<HOUSETYPE>(owner->getFactionID()), HOUSE_KLESHMERSH)) {
        return 1.0_fix;
    }
    return isHouseFaction(static_cast<HOUSETYPE>(owner->getFactionID()), HOUSE_REBELS) ? 0.25_fix : 0.5_fix;
}

void UnitBase::applySlow() {
    if(!ModManager::instance().isTornieFamilyContentActive()
       || isHouseFaction(static_cast<HOUSETYPE>(owner->getFactionID()), HOUSE_KLESHMERSH)) return;
    const bool rebels = isHouseFaction(static_cast<HOUSETYPE>(owner->getFactionID()), HOUSE_REBELS);
    slowTimer = std::max(slowTimer, MILLI2CYCLES(rebels ? 8000 : 4000));
    // Recompute only an active step: stationary infantry have no previous tile slot.
    // A later step reads the current slow/research modifiers when it starts.
    if(moving && currentGameMap->tileExists(location)) setSpeeds();
}

void UnitBase::refreshRadarResearch() {
    if(moving && ModManager::instance().isTornieFamilyContentActive()
       && currentGameMap->tileExists(location)) setSpeeds();
}

FixPoint UnitBase::getMaxSpeed() const {
    const FixPoint speed = currentGame->objectData.data[itemID][getProductionHouseID()].maxspeed;
    return ModManager::instance().isTornieFamilyContentActive() ? speed * owner->radarSpeedFactor(itemID) : speed;
}

FixPoint UnitBase::getTerrainAdjustedSpeed(int cargoPercent) const {
    FixPoint speed = getMaxSpeed() * getMovementSpeedFactor();
    if(isAFlyingUnit()) return speed;
    // Dynasty selects the terrain of the tile being entered.
    const bool razorUnit = usesRazorGroundTiming(itemID);
    const bool dynastyUnit = razorUnit || DynastyMovement::factor(itemID) != 0;
    const Coord speedTile = dynastyUnit && nextSpot.isValid() && currentGameMap->tileExists(nextSpot) ? nextSpot : location;
    const Tile* tile = currentGameMap->getTile(speedTile);
    if(razorUnit) {
        speed = speed * RazorMovement::referenceFrames(itemID)
            / RazorMovement::tileFrames(itemID, static_cast<TERRAINTYPE>(tile->getType()), false, getHealth() < getMaxHealth()/2);
    } else if(dynastyUnit) {
        const int base = DynastyMovement::step(itemID,255,false,0);
        const int step = DynastyMovement::step(itemID,
            DynastyMovement::throttle(itemID,static_cast<TERRAINTYPE>(tile->getType())),
            getHealth() < getMaxHealth()/2,cargoPercent);
        speed = speed * step / base;
    } else {
        speed *= 2-getTerrainDifficulty(static_cast<TERRAINTYPE>(currentGameMap->getTile(location)->getType()));
        if(isBadlyDamaged()) speed *= HEAVILYDAMAGEDSPEEDMULTIPLIER;
    }
    // City roads are an intentional extension; Dynasty has no equivalent.
    if(tile->isRoad()) speed *= ROADSPEEDMULTIPLIER;
    return applyFormationSpeedCap(speed);
}

FixPoint UnitBase::applyFormationSpeedCap(FixPoint speed) const {
    if(formationGroup == 0 || formationMarch == FormationPlanner::March::Recover || formationSpeedCap <= 0) return speed;
    return std::min(speed, formationSpeedCap);
}

void UnitBase::joinFormation(Uint32 groupID, const Coord& slot, bool hunt, Uint8 facing, FormationOrders::Resume resume) {
    formationGroup = groupID;
    formationSlot = slot;
    formationSpeedCap = getFormationReferenceSpeed();
    formationHunt = hunt;
    formationFacing = facing;
    formationFormUp.invalidate();
    formationResume = static_cast<Uint8>(resume);
    formationPaceItem = itemID;
    formationMarch = FormationPlanner::March::Pace;
    formationPending = slot.isValid();
}

void UnitBase::leaveFormation() {
    formationGroup = 0;
    formationSlot.invalidate();
    formationSpeedCap = 0;
    formationHunt = false;
    formationFacing = 0;
    formationFormUp.invalidate();
    formationResume = 0;
    formationPaceItem = ItemID_Invalid;
    formationMarch = FormationPlanner::March::Pace;
    formationPending = false;
}

void UnitBase::startFormUp(const Coord& tile) {
    formationFormUp = tile;
    // An AI hunting formation (Resume::HuntToward) forms up in Hunt, hunting its way to the
    // form-up tile: a plain move would drop Hunt, and the AI would then take its wave members
    // for idle troops at home and give them other orders, ending their membership.
    if(formationResume == static_cast<Uint8>(FormationOrders::Resume::HuntToward)) {
        doHuntToward(tile.x, tile.y);
        return;
    }
    // Every other order kind walks to the form-up tile the same way; a forced order stays forced.
    // An attack-move or patrol keeps its queued walk, which takes the unit on towards the
    // slot once it stands on the form-up tile (it waits there: FormationOrders::update()).
    doMove2Pos(tile.x, tile.y, formationResume == static_cast<Uint8>(FormationOrders::Resume::ForcedMove));
}

bool UnitBase::formUpReady() const {
    return formationFormUp.isValid()
        && (location == formationFormUp || destination != formationFormUp || (!moving && !hasMovementIntent()));
}

void UnitBase::endFormUp() {
    formationFormUp.invalidate();
    switch(static_cast<FormationOrders::Resume>(formationResume)) {
        case FormationOrders::Resume::ForcedMove: doMove2Pos(formationSlot.x, formationSlot.y, true); break;
        case FormationOrders::Resume::HuntToward: doHuntToward(formationSlot.x, formationSlot.y); break;
        case FormationOrders::Resume::Walk:
            if(destination != formationSlot) doMove2Pos(formationSlot.x, formationSlot.y, false);
            break;
        case FormationOrders::Resume::Move:
        default: doMove2Pos(formationSlot.x, formationSlot.y, false); break;
    }
}

FixPoint UnitBase::getFormationReferenceSpeed() const {
    const FixPoint speed = getMaxSpeed();
    if(usesRazorGroundTiming(itemID)) {
        return speed * RazorMovement::referenceFrames(itemID) / RazorMovement::tileFrames(itemID, Terrain_Sand, false, false);
    }
    if(DynastyMovement::factor(itemID) != 0) {
        const int base = DynastyMovement::step(itemID,255,false,0);
        if(base <= 0) return speed;
        return speed * DynastyMovement::step(itemID, DynastyMovement::throttle(itemID,Terrain_Sand), false, 0) / base;
    }
    return speed * (2-getTerrainDifficulty(Terrain_Sand));
}

const ObjectBase* UnitBase::formationContact() const {
    const ObjectBase* pTarget = missionTargetSearchScoped()
        ? currentGame->getObjectManager().getObject(target.getObjectID()) : target.getObjPointer();
    if(pTarget != nullptr && allowsMissionTarget(*pTarget)
       && pTarget->getOwner() != nullptr && pTarget->getOwner()->getTeamID() != owner->getTeamID()
       && blockDistance(location, pTarget->getClosestPoint(location)) <= huntTowardRange()) {
        return pTarget;
    }
    return nullptr;
}

void UnitBase::engageFormationContact(const ObjectBase* enemy, bool hunter) {
    QuantBotMissionAuthority::IssuerScope continuation(*currentGame, QuantBotMissionAuthority::NoScope);
    revalidateMissionTarget();
    if(enemy != nullptr && !allowsMissionTarget(*enemy)) enemy = nullptr;
    if(hunter) {
        // An AI hunting formation (Resume::HuntToward) breaks into Hunt, the mode its members
        // marched in. The form-up walk and a plain close-in move both leave Hunt, and a wave
        // member left in Guard stops attacking once this fight is over.
        if(!fightsOnAttackMove()) return;
        // Contact may already have converted this member's acquired target to a capture.
        if(target && attackMode == CAPTURE) return;
        if(target || enemy == nullptr || !canAttack(enemy)) {
            if(attackMode != HUNT) { attackMode = HUNT; findTargetTimer = 0; }
            return;
        }
        if(isInAttackRange(enemy)) {
            attackMode = HUNT;
            doAutoAttackObject(enemy, false);
            return;
        }
        const Coord at = enemy->getClosestPoint(location);
        doHuntToward(at.x, at.y);
        return;
    }
    if(enemy == nullptr || target || !fightsOnAttackMove() || !canAttack(enemy)) return;
    if(isInAttackRange(enemy)) {
        doAutoAttackObject(enemy, false);
        return;
    }
    doMove2Pos(enemy->getClosestPoint(location), false);
}

bool UnitBase::formationMarchEnded() const {
    if(!active || pickedUp || getHealth() <= 0) return true;
    // Contact: an enemy within hunt-toward reach turns the march into a fight.
    if(formationContact() != nullptr) return true;
    // A hunting member's walk may go on beyond its slot (a patrol's next leg); the
    // formation ends where the slot is reached.
    if(formationHunt && formationSlot.isValid() && location == formationSlot) return true;
    // A member that has formed up waits for its group: not an arrival.
    if(formationFormUp.isValid()) return false;
    // Arrived or idle: nothing left to travel to and nothing about to start.
    return !moving && !hasMovementIntent() && !target && attackPos.isInvalid()
        && pendingTargetRequest == TargetRequestKind::None && !pathRequestQueued;
}

int UnitBase::formationRemainingTiles() const {
    const Coord& goal = formationSlot.isValid() ? formationSlot : destination;
    if(goal.isInvalid() || location.isInvalid()) return 0;
    return std::max(std::abs(goal.x - location.x), std::abs(goal.y - location.y));
}

void UnitBase::setSpeeds() {
    const FixPoint speed = getTerrainAdjustedSpeed();

    switch(drawnAngle){
        case LEFT:      xSpeed = -speed;                    ySpeed = 0;         break;
        case LEFTUP:    xSpeed = -speed*DIAGONALSPEEDCONST; ySpeed = xSpeed;    break;
        case UP:        xSpeed = 0;                         ySpeed = -speed;    break;
        case RIGHTUP:   xSpeed = speed*DIAGONALSPEEDCONST;  ySpeed = -xSpeed;   break;
        case RIGHT:     xSpeed = speed;                     ySpeed = 0;         break;
        case RIGHTDOWN: xSpeed = speed*DIAGONALSPEEDCONST;  ySpeed = xSpeed;    break;
        case DOWN:      xSpeed = 0;                         ySpeed = speed;     break;
        case LEFTDOWN:  xSpeed = -speed*DIAGONALSPEEDCONST; ySpeed = -xSpeed;   break;
    }
}

void UnitBase::setTarget(const ObjectBase* newTarget) {
    if(newTarget != nullptr && !allowsMissionTarget(*newTarget)) return;
    garrisonRelocationTarget_ = NONE_ID;
    attackPos.invalidate();
    bFollow = false;
    targetAngle = INVALID;

    if(goingToRepairYard) {
        ObjectBase* pOldTarget = target.getObjPointer();
        if(pOldTarget != nullptr && pOldTarget->getItemID() == Structure_RepairYard) {
            static_cast<RepairYard*>(pOldTarget)->unBook();
        }
        // Repair yard may have been destroyed while we were en route;
        // clear the flag either way — we are no longer booked/headed there.
        goingToRepairYard = false;
    }

    ObjectBase::setTarget(newTarget);

    ObjectBase* pNewTarget = target.getObjPointer();
    if(pNewTarget != nullptr
        && (pNewTarget->getOwner() == getOwner())
        && (pNewTarget->getItemID() == Structure_RepairYard)
        // An explicit move onto the captor's repair yard must not turn into a repair trip
        // for a deviated unit: without the booking it never reaches setGettingRepaired().
        && isEligibleForRepair()
        // Infantry under Hospital Care are healed at Hospitals; a yard never repairs them.
        && !DuneCity::HospitalCare::replacesRepairYard(this)) {
        static_cast<RepairYard*>(pNewTarget)->book();
        goingToRepairYard = true;
    }
    syncCaptureClaim();
}

void UnitBase::revalidateMissionTarget() {
    if(currentGame == nullptr) return;
    const Uint32 rawID = target.getObjectID();
    if(rawID == NONE_ID) return;
    QuantBotMissionAuthority::IssuerScope continuation(*currentGame, QuantBotMissionAuthority::NoScope);
    auto& authority = currentGame->getQuantBotMissionAuthority();
    QuantBotMissionAuthority::TargetQueryScope query(*currentGame, *this);
    if(!authority.controls(*currentGame, *this)) return;
    const ObjectBase* candidate = currentGame->getObjectManager().getObject(rawID);
    if(candidate != nullptr && allowsMissionTarget(*candidate)) {
        authority.rememberTarget(*currentGame, *this, *candidate);
        return;
    }
    const Coord goal = authority.fallbackGoal(*currentGame, *this, rawID);
    setTarget(nullptr);
    setForced(false);
    clearPath();
    if(attackMode == CAPTURE || attackMode == SABOTAGE) attackMode = HUNT;
    if(goal.isValid()) {
        setDestination(goal);
        setGuardPoint(goal);
        if(attackMode == HUNT) {
            huntTowardGoal = goal;
            huntTowardRetries = 0;
        }
    } else {
        setDestination(location);
    }
    findTargetTimer = 0;
    syncCaptureClaim();
}

bool UnitBase::continueMissionRecon() {
    QuantBotMissionAuthority::IssuerScope continuation(*currentGame, QuantBotMissionAuthority::NoScope);
    auto& authority = currentGame->getQuantBotMissionAuthority();
    if(!authority.controls(*currentGame, *this)) return false;
    const Coord goal = authority.fallbackGoal(*currentGame, *this);
    if(goal.isValid() && goal != location) {
        setDestination(goal);
        huntTowardGoal = goal;
        huntTowardRetries = 0;
    }
    return true;
}

void UnitBase::enqueueTargetRequest(TargetRequestKind kind) {
    if(currentGame == nullptr || location.isInvalid()) {
        return;
    }

    if(pendingTargetRequest == TargetRequestKind::None) {
        pendingTargetRequest = kind;
    } else {
        if(pendingTargetRequest == TargetRequestKind::Refresh && kind == TargetRequestKind::Acquire) {
            pendingTargetRequest = kind;
        } else {
            return;
        }
    }

    findTargetTimer = -1;
    currentGame->queueTargetRequest(getObjectID());
}

void UnitBase::enqueuePathRequest() {
    if(currentGame == nullptr || pathRequestQueued || location.isInvalid() || destination.isInvalid()) {
        return;
    }

    pathRequestQueued = true;
    recalculatePathTimer = -1;
    currentGame->queuePathRequest(getObjectID());
}

void UnitBase::retarget(const ObjectBase* newTarget) {
    // Saboteurs need forced=true to pathfind onto occupied tiles (structures/vehicles)
    const bool forceAttack = getItemID() == Unit_Saboteur;
    if(!currentGame->usesRazorUnitRules()) {
        doAutoAttackObject(newTarget, forceAttack);
        findTargetTimer = 500;
        return;
    }
    // The hacks' long-range units must notice an enemy that comes near while they drive to a distant
    // one. The order clears the path, so it is given only for a new target.
    if(newTarget != target.getObjPointer()) doAutoAttackObject(newTarget, forceAttack);
    findTargetTimer = MILLI2CYCLES(500);
}

void UnitBase::targeting() {
    QuantBotMissionAuthority::IssuerScope continuation(*currentGame, QuantBotMissionAuthority::NoScope);
    revalidateMissionTarget();
    if(findTargetTimer == 0) {
        if(attackMode != STOP && attackMode != CARRYALLREQUESTED) {
            // Hunting on the way somewhere (doHuntToward): Hunt takes over from
            // the walk for any enemy the unit meets, but a map-wide Hunt search
            // must not replace the walk with the nearest enemy anywhere. The
            // ordinary acquisition below cannot be used for this: it only runs
            // between path steps, and then accepts any Hunt target on the map.
            if(huntTowardGoal.isValid()) {
                if(attackMode != HUNT || target || attackPos || forced) {
                    huntTowardGoal.invalidate();
                } else if(blockDistance(location, huntTowardGoal) <= huntTowardRange() && !isFormationForming()) {
                    // Arrived: an ordinary hunter from here on. A member forming up keeps its
                    // walk to (and wait on) the form-up tile; contact breaks the form-up.
                    huntTowardGoal.invalidate();
                } else if(!(destination == huntTowardGoal) && ++huntTowardRetries > kHuntTowardRetries) {
                    huntTowardGoal.invalidate();    // No way there: an ordinary hunter.
                } else {
                    if(!(destination == huntTowardGoal)) {
                        // The engine dropped the walk after failing to find a path.
                        // Resume it: a blocked route usually clears.
                        setDestination(huntTowardGoal);
                        clearPath();
                        noCloserPointCount = 0;
                    }
                    const ObjectBase* pNewTarget = findTarget();
                    if(pNewTarget != nullptr
                       && blockDistance(location, pNewTarget->getClosestPoint(location)) <= huntTowardRange()) {
                        // Saboteurs need forced=true to pathfind onto occupied tiles
                        doAutoAttackObject(pNewTarget, getItemID() == Unit_Saboteur);
                    }
                    findTargetTimer = MILLI2CYCLES(1*1000);
                    engageTarget();
                    return;
                }
            }

            // Attack-move/patrol walk: stop only for an enemy within max(weapon, view) range
            // of the unit, never for the nearest enemy anywhere (the Area Guard acquisition
            // below would). The fight itself runs on the ordinary targeting rules; the order
            // queue resumes the walk afterwards and enforces the leash.
            if(isAttackMoving() && !target && !attackPos && !forced) {
                const ObjectBase* pNewTarget = findTarget();
                if(pNewTarget != nullptr
                   && UnitOrderPolicy::attackMoveEngages(
                        blockDistance(location, pNewTarget->getClosestPoint(location)).lround(),
                        getWeaponRangeAgainst(pNewTarget), getViewRange())) {
                    attackMoveBreakOff = location;
                    doAutoAttackObject(pNewTarget, false);
                }
                findTargetTimer = MILLI2CYCLES(500);
                engageTarget();
                return;
            }

            // Refresh target if current one is out of weapon range
            if(target && !attackPos && !forced && 
               (attackMode == GUARD || attackMode == AREAGUARD || attackMode == AMBUSH || attackMode == HUNT)) {
                bool scriptedTeamTarget = false;
                if(attackMode == HUNT && (isByScenario() || ModManager::instance().isSegaOriginalContentActive())) {
                    for(const auto& player : owner->getPlayerList())
                        if(const auto* campaign = dynamic_cast<const CampaignAIPlayer*>(player.get()))
                            scriptedTeamTarget |= campaign->keepsScenarioTeamTarget(this);
                }
                if(scriptedTeamTarget) findTargetTimer = MILLI2CYCLES(1*1000);
                else if(!isInWeaponRange(target.getObjPointer())) {
                    const ObjectBase* pNewTarget = findTarget();

                    if(pNewTarget != nullptr) {
                        retarget(pNewTarget);
                    } else {
                        // A unit closing on a distant target it keeps - no closer
                        // option exists, or Hunt rejected the whole reachable set -
                        // left the timer at zero and re-ran the entire search on
                        // every single cycle for as long as it kept flying. That is
                        // the same whole-map scan the acquisition path below runs at
                        // most once a second, so it gets the same cadence; nothing
                        // about which target is chosen changes.
                        findTargetTimer = MILLI2CYCLES(1*1000);
                    }
                }
            }
            
            // Acquire new target if we don't have one
            if(!target && !attackPos && ((!moving && !justStoppedMoving) || drivesWithoutPause()
               || (attackMode == HUNT && missionTargetSearchScoped())
               || (ModManager::instance().usesExtendedUnits() && isOrnithopterUnit(getItemID()))) && !forced) {
                const ObjectBase* pNewTarget = findTarget();
                
                if(pNewTarget != nullptr) {
                    bool inRange = isInGuardRange(pNewTarget);
                    
                    // Dynasty behavior: AMBUSH units switch to HUNT when they SEE an enemy
                    // Check if enemy is within view range (not just guard/weapon range)
                    if(attackMode == AMBUSH) {
                        FixPoint distanceToTarget = blockDistance(location*TILESIZE + Coord(TILESIZE/2, TILESIZE/2), 
                                                                   pNewTarget->getCenterPoint());
                        if(distanceToTarget <= getViewRange()*TILESIZE) {
                            doSetAttackMode(HUNT);
                            inRange = true;  // Force acquisition after switching to HUNT
                        }
                    }
                    
                    if(inRange) {
                        // Saboteurs need forced=true to pathfind onto occupied tiles; a holding
                        // Saboteur waits for a target to come to it instead.
                        bool forceAttack = (getItemID() == Unit_Saboteur) && attackMode != HOLD;
                        doAutoAttackObject(pNewTarget, forceAttack);
                        
                        // Sandworms switch to HUNT after acquiring target
                        if(isSandwormUnit(getItemID())) {
                            doSetAttackMode(HUNT);
                        }
                    }
                } else if(attackMode == HUNT
                          && (missionTargetSearchScoped() || !ModManager::instance().isTornieFamilyContentActive()
                              || !isOrnithopterUnit(getItemID()))) {
                    if(!continueMissionRecon()) {
                        setGuardPoint(location);
                        doSetAttackMode(GUARD);
                    }
                }
                
                // 1 second for normal targeting (balance of performance and responsiveness)
                // Units reset to 0 when damaged for instant response
                findTargetTimer = MILLI2CYCLES(1*1000);
            }
        }
    }

    engageTarget();
}

void UnitBase::resolvePendingTargetRequest() {
    revalidateMissionTarget();
    TargetRequestKind request = pendingTargetRequest;
    pendingTargetRequest = TargetRequestKind::None;

    if(findTargetTimer < 0) {
        findTargetTimer = 0;
    }

    if(request == TargetRequestKind::None || currentGame == nullptr) {
        return;
    }

    // A search queued before a doHuntToward() order would pick the nearest enemy
    // on the whole map. targeting() applies the hunt-toward rule instead.
    if(huntTowardGoal.isValid()) {
        return;
    }

    if(location.isInvalid()) {
        findTargetTimer = MILLI2CYCLES(2*1000);
        return;
    }

    if(attackMode == STOP || attackMode == CARRYALLREQUESTED) {
        findTargetTimer = MILLI2CYCLES(2*1000);
        return;
    }

    if((ModManager::instance().isTornieFamilyContentActive() || currentGame->usesRazorUnitRules())
       && attackMode == SABOTAGE && canCaptureStructures()) {
        if(!target) {
            if(const auto* building = findTarget()) {
                setTarget(building);
                setForced(true);
                setDestination(building->getClosestPoint(location));
                clearPath();
            }
        }
        findTargetTimer = MILLI2CYCLES(1000);
        return;
    }

    if(request == TargetRequestKind::Refresh) {
        if(target && !attackPos && !forced &&
           (attackMode == GUARD || attackMode == AREAGUARD || attackMode == HUNT) &&
           !isInWeaponRange(target.getObjPointer())) {
            const ObjectBase* pNewTarget = findTarget();

            if(pNewTarget != nullptr) {
                retarget(pNewTarget);
                return;
            }
        }

        request = TargetRequestKind::Acquire;
    }

    if(request == TargetRequestKind::Acquire) {
        // By the time we're resolving, targeting() already decided this request was appropriate
        // Just execute it without re-checking queue stress or movement state
        if(!target && !attackPos && !forced) {
            const ObjectBase* pNewTarget = findTarget();

            if(pNewTarget != nullptr) {
                // MULTIPLAYER-SAFE: Track launcher units acquiring ornithopter targets
                if((getItemID() == Unit_Launcher || getItemID() == Unit_Deviator) && 
                   isOrnithopterUnit(pNewTarget->getItemID())) {
                    currentGame->combatStats.launcherTargetsOrni++;
                }
                
                // In HUNT mode, attack targets regardless of guard range
                // Exception: Sandworms only hunt within view range
                // For other modes, only attack if in guard range
                bool shouldAttack = false;
                
                if(isSandwormUnit(getItemID())) {
                    // Sandworms: Only hunt within view range, don't chase across map
                    shouldAttack = isInGuardRange(pNewTarget);
                    
                    // If sandworm is in HUNT mode but target is out of range, switch to AMBUSH
                    // This prevents sandworms from being too aggressive when targets are far away
                    if(!shouldAttack && attackMode == HUNT) {
                        doSetAttackMode(AMBUSH);
                    }
                } else {
                    // Regular units: HUNT attacks anything, other modes need target in range
                    shouldAttack = (attackMode == HUNT || isInGuardRange(pNewTarget));
                }
                
                if(shouldAttack) {
                    // Switch from AMBUSH to HUNT when attacking (except sandworms - keep them less aggressive)
                    if(attackMode == AMBUSH && !isSandwormUnit(getItemID())) {
                        doSetAttackMode(HUNT);
                    }
                    // Saboteurs need forced=true to pathfind onto occupied tiles (structures/vehicles)
                    bool forceAttack = (getItemID() == Unit_Saboteur);
                    doAutoAttackObject(pNewTarget, forceAttack);
                }
            }

            if(pNewTarget==nullptr && attackMode==HUNT
               && (missionTargetSearchScoped() || !ModManager::instance().isTornieFamilyContentActive()
                   || !isOrnithopterUnit(getItemID()))) {
                if(!continueMissionRecon()) {
                    setGuardPoint(location);
                    doSetAttackMode(GUARD);
                }
            }
            findTargetTimer = MILLI2CYCLES(1*1000);
        } else {
            findTargetTimer = MILLI2CYCLES(1*1000);
        }
    }
}

bool UnitBase::beginPathRequest(PathRequestStats& stats, Coord& destinationCoord) {
    revalidateMissionTarget();
    // pathRequestQueued deliberately stays true here. The request is not finished
    // when its search starts, and clearing the flag at that point let update()
    // enqueue a second request for a unit that already had one in flight. The
    // scheduler clears it on completion or cancellation instead.
    if(currentGame == nullptr) {
        recalculatePathTimer = 0;
        stats.invalidDestination = true;
        return false;
    }

    if(location.isInvalid() || destination.isInvalid()) {
        recalculatePathTimer = 0;
        stats.invalidDestination = true;
        return false;
    }

    if (target && attackMode==HUNT && !forced) {
        const ObjectBase* huntTarget=target.getObjPointer();
        if (!huntTarget || !currentGameMap->terrainAttackReachable(*this,*huntTarget)) {
            setGuardPoint(location);
            releaseTarget();
            clearPath();
            return false; // No A* budget spent on a missing or disconnected target.
        }
    }

    destinationCoord = resolvePathDestination();
    return true;
}

void UnitBase::applyPathResult(std::list<Coord> path, const Coord& destinationCoord,
                               Uint32 searchStartRevision, PathRequestStats& stats) {
    pathRequestQueued = false;   // The request is finished here, not when it started.
    // Jitter the cooldown by objectID to stagger re-requests across units,
    // preventing multiple units from hitting the pathfinder on the same cycle.
    // Applied on completion, not when the search starts: a suspended search must
    // leave no countdown that would defer its own resumption or a requeue after
    // an ordinary load.
    recalculatePathTimer = 500 + static_cast<int>(getObjectID() % 100);

    pathList = std::move(path);
    if(pathList.empty()) {
        cachedPathDestination.invalidate();
        cachedPathRevision = 0;
        nextSpotFound = false;
        stats.pathFound = false;
    } else {
        // Stamp the geometry revision the search actually observed, not the
        // current one. A plan that spanned world updates must not be recorded as
        // already validated against the latest geometry: leaving the revision
        // behind is what makes isCachedPathStillValid() probe the route before the
        // unit commits to it. That probe checks a bounded near-prefix of the route
        // (kPathValidationProbeCount tiles), not the whole route; the rest is
        // covered by the canPass check update() performs before every single step.
        updateCachedPathMetadata(destinationCoord, searchStartRevision);
        stats.pathFound = true;
    }

    finishPathRequest(stats);
}

UnitBase::PathRequestStats UnitBase::resolvePendingPathRequest() {
    PathRequestStats stats;
    Coord destinationCoord;

    if(!beginPathRequest(stats, destinationCoord)) {
        return stats;
    }

    recalculatePathTimer = 500 + static_cast<int>(getObjectID() % 100);

    std::size_t nodesExpanded = 0;
    bool invalidDestination = false;
    const bool pathFound = SearchPathWithAStar(nodesExpanded, invalidDestination);

    stats.nodesExpanded = nodesExpanded;
    stats.pathFound = pathFound;
    stats.invalidDestination = invalidDestination;

    // Don't count invalid destinations as pathfinding failures
    if(invalidDestination) {
        return stats;
    }

    finishPathRequest(stats);
    return stats;
}

// Stefan's carryall rule (2026-11-30): "if units get stuck trying to move to a location, they can
// call in a carryall". It holds for every house that owns a free Carryall, player or bot, whatever
// the Manual Carryall Drops game rule says. A bot, or a player who ticked that rule, waits for a busy
// fleet in CARRYALLREQUESTED as before; anyone else only takes a carrier that is free now and
// otherwise carries on exactly as before, so a house with no free Carryall sees no change.
static bool waitsForCarryall(const House* owner) {
    return currentGame->getGameInitSettings().getGameOptions().manualCarryallDrops || owner->isAI();
}

void UnitBase::finishPathRequest(PathRequestStats& stats) {
    QuantBotMissionAuthority::IssuerScope continuation(*currentGame, QuantBotMissionAuthority::NoScope);
    revalidateMissionTarget();
    const bool pathFound = stats.pathFound;

    // Simple stuck detection: track if we're making progress toward destination
    const FixPoint currentDistance = blockDistance(location, destination);
    
    // Check on EVERY path attempt (success or failure): did we get closer?
    if(lastDistanceToDestination >= 0) {
        if(currentDistance < lastDistanceToDestination - 0.5_fix) {
            // Made progress, reset counter
            noProgressCount = 0;
        } else {
            // No progress, increment counter
            noProgressCount++;
            
            // After 3 attempts without progress, request carryall (if cooldown expired)
            // Removed (location != oldLocation) requirement - freshly deployed units should also get help
            // A formation member makes no progress while it waits for its group on purpose
            // (form-up, Hold); an airlift would take it out of the formation.
            if(noProgressCount >= 3 && carryallRequestCooldown <= 0 && !isInFormation()) {
                if(getOwner()->hasCarryalls()
                   && this->isAGroundUnit()
                   && !static_cast<GroundUnit*>(this)->hasBookedCarrier()
                   && currentDistance >= MIN_CARRYALL_LIFT_DISTANCE) {
                    auto* ground = static_cast<GroundUnit*>(this);
                    if(waitsForCarryall(getOwner())) {
                        ground->requestCarryall();
                    } else {
                        ground->requestCarryallRescue();
                    }
                    noProgressCount = 0;
                    carryallRequestCooldown = MILLI2CYCLES(2000); // 2 second cooldown (reduced from 5s)
                }
            }
        }
    }
    
    lastDistanceToDestination = currentDistance;

    if(!pathFound) {
        // Removed (location != oldLocation) requirement - freshly deployed units should also get help
        if(++noCloserPointCount >= 3) {
            if(target.getObjPointer() != nullptr && targetFriendly
               && (target.getObjPointer()->getItemID() != Structure_RepairYard)
               && ((getHarvesterDropoff(target.getObjPointer()) == nullptr)
                   || !isHarvesterLikeUnit(getItemID()))) {
                setTarget(nullptr);
            }

            auto* ground = this->isAGroundUnit() ? static_cast<GroundUnit*>(this) : nullptr;
            const bool liftable = ground != nullptr && getOwner()->hasCarryalls()
                && !ground->hasBookedCarrier()
                && blockDistance(location, destination) >= MIN_CARRYALL_LIFT_DISTANCE;
            if(liftable && waitsForCarryall(getOwner())) {
                ground->requestCarryall();
            } else if(liftable && ground->requestCarryallRescue()) {
                // A free carrier is on its way: the order stands, and the carrier puts the unit down
                // at its destination or the nearest free spot to it (Carryall::deployUnit).
            } else if(getOwner()->isAI()
                      && isHarvesterLikeUnit(getItemID())
                      && !harvesterIsReturning(this)
                      && blockDistance(location, destination) >= 2) {
                harvesterDoReturn(this);
            } else if(isHarvesterLikeUnit(getItemID())
                      && harvesterIsReturning(this)) {
                // Returning harvester - don't give up, blocker will move eventually
                noCloserPointCount = 0;
            } else {
                setDestination(location);
                forced = false;
            }
        }
    }
}

bool UnitBase::hasMovementIntent() const {
    // A stopped unit wants nothing, and a unit whose destination is its own tile has either
    // arrived or deliberately parked. engageTarget() parks destination on the current tile the
    // moment it decides to fire instead of close in (see the combat branch above), so a unit
    // holding its ground in a firefight is excluded by exactly the same test.
    if(attackMode == STOP) {
        return false;
    }
    return destination.isValid() && destination != location;
}

void UnitBase::stampStallProgress() {
    lastProgressCycle = (currentGame != nullptr) ? currentGame->getGameCycleCount() : 0;
    stallAnchor = location;
    stallIntentTarget = target.getObjectID();
    stallIntentDestination = destination;
}

void UnitBase::noteExplicitPlayerOrder() {
    garrisonRelocationTarget_ = NONE_ID;
    stampStallProgress();
}

void UnitBase::updateStallTracking() {
    if(currentGame == nullptr) {
        return;
    }

    const Uint32 targetId = target.getObjectID();

    // Occupying a different tile than when the clock was stamped is the only movement signal
    // used. It is what makes the clock immune to pathfinding churn: clearPath(), a cache miss, a
    // request still queued behind three thousand others and a requeued search all leave the unit
    // on the same tile, so none of them look like progress. It also covers legacy and Dynasty
    // stepping without either having to report anything, and a unit lifted off the map or
    // redeployed elsewhere arrives with a different location and restarts the clock.
    bool progressed = (location != stallAnchor);

    // A different job. Target identity is compared first because engageTarget() rewrites
    // destination every time a chased target moves, which is the same job continuing; only a
    // different target id is a new one. Destination is compared when there is no target, which
    // is where real move orders and AI route changes land.
    if(targetId != stallIntentTarget) {
        progressed = true;
    } else if(targetId == NONE_ID && destination != stallIntentDestination) {
        progressed = true;
    }

    // Nothing left to wait for: hold the clock at "now" so arriving, stopping or being parked
    // never leaves a stale stall behind for the next order to inherit.
    if(!hasMovementIntent()) {
        progressed = true;
    }

    if(progressed) {
        stampStallProgress();
    }
}

Uint32 UnitBase::getStalledCycleCount() const {
    if(currentGame == nullptr || stallAnchor.isInvalid() || !active || pickedUp
            || !hasMovementIntent()) {
        return 0;
    }
    const Uint32 cycle = currentGame->getGameCycleCount();
    return (cycle > lastProgressCycle) ? (cycle - lastProgressCycle) : 0;
}

bool UnitBase::isLongStalled() const {
    return getStalledCycleCount() >= static_cast<Uint32>(longStallRescueCycles);
}

void UnitBase::tryLongStallCarryallRescue() {
    // A unit in the middle of a step, or still turning towards one, is inside an ordinary
    // movement delay. Only a unit that has been standing on the same tile for the whole
    // threshold is a candidate.
    if(!active || pickedUp || moving || !isAGroundUnit() || getHealth() <= 0) {
        return;
    }
    if(carryallRequestCooldown > 0 || !isLongStalled()) {
        return;
    }
    // STOP is an order to stay put; CARRYALLREQUESTED already has transport intent of its own,
    // which GroundUnit::checkPos() owns.
    if(attackMode == STOP || attackMode == CARRYALLREQUESTED) {
        return;
    }
    if(currentGameMap == nullptr || !currentGameMap->tileExists(location)) {
        return;
    }

    auto* ground = static_cast<GroundUnit*>(this);
    if(ground->isAwaitingPickup() || ground->hasBookedCarrier()) {
        return;  // At most one booking per unit.
    }
    if(getOwner() == nullptr || !getOwner()->hasCarryalls()) {
        return;
    }
    // No Manual Carryall Drops check: Stefan's carryall rule (waitsForCarryall above) holds for every
    // house, and this request is the polite one that only ever takes a carrier that is free.

    // Spread simultaneous stalls over at most one second of simulation time, including
    // the first attempt. The phase uses synchronized state, so worker timing cannot affect it.
    if((currentGame->getGameCycleCount() + getObjectID()) % carryallRescueJitterCycles != 0) {
        return;
    }

    // Deliberately no MIN_CARRYALL_LIFT_DISTANCE floor. That six-tile floor exists so the legacy
    // distance heuristics do not call a carryall for a trip the unit could just drive; it is kept
    // intact for those. A unit that has not moved a single tile in thirty seconds is not making
    // that trip either way, however short it is, so the floor would only exclude the shortest
    // permanent deadlocks. The drop lands on a normal legal nearby spot (Carryall::deployUnit ->
    // findDeploySpot) when the exact goal is occupied; no exact arrival is promised.
    ground->requestCarryallRescue();
}

bool UnitBase::turnDynastyBody(int wantedAngle) {
    if(!usesDynastyGroundTiming() || dynastyRouteTick==0) return false;
    const Uint64 now=static_cast<Uint64>(currentGame->getGameCycleCount())*(GAMESPEED_DEFAULT*3);
    if(now>0 && now/200==(now-GAMESPEED_DEFAULT*3)/200) return true;
    FixPoint difference=FixPoint(wantedAngle)-angle;
    while(difference>4) difference-=8;
    while(difference< -4) difference+=8;
    const FixPoint step=currentGame->objectData.data[itemID][getProductionHouseID()].turnspeed*25/6;
    if(FixPoint::abs(difference)<=step+0.00001_fix) angle=wantedAngle;
    else angle += difference>0 ? step : -step;
    while(angle<0) angle+=8;
    while(angle>=8) angle-=8;
    drawnAngle=lround(angle)%8;
    return true;
}

void UnitBase::turn() {
    if(!moving && (usesDynastyGroundTiming() || !justStoppedMoving)) {
        int wantedAngle = INVALID;

        // if we have to decide between moving and shooting we opt for moving
        if(nextSpotAngle != INVALID) {
            wantedAngle = nextSpotAngle;
        } else if(targetAngle != INVALID) {
            wantedAngle = targetAngle;
        }

        if(wantedAngle != INVALID) {
            if(turnDynastyBody(wantedAngle)) return;
            FixPoint angleLeft = 0;
            FixPoint angleRight = 0;

            if(angle > wantedAngle) {
                angleRight = angle - wantedAngle;
                angleLeft = FixPoint::abs(8-angle)+wantedAngle;
            } else if (angle < wantedAngle) {
                angleRight = FixPoint::abs(8-wantedAngle) + angle;
                angleLeft = wantedAngle - angle;
            }

            const FixPoint speed=currentGame->objectData.data[itemID][getProductionHouseID()].turnspeed;
            if(usesDynastyGroundTiming() && std::min(angleLeft,angleRight)<=speed) {
                angle=wantedAngle; drawnAngle=wantedAngle;
            } else if(angleLeft <= angleRight) {
                turnLeft();
            } else {
                turnRight();
            }
        }
    }
}

void UnitBase::turnLeft() {
    angle += currentGame->objectData.data[itemID][getProductionHouseID()].turnspeed;
    if(angle >= 7.5_fix) {
        drawnAngle = lround(angle) - NUM_ANGLES;
        angle -= NUM_ANGLES;
    } else {
        drawnAngle = lround(angle);
    }
}

void UnitBase::turnRight() {
    angle -= currentGame->objectData.data[itemID][getProductionHouseID()].turnspeed;
    if(angle <= -0.5_fix) {
        drawnAngle = lround(angle) + NUM_ANGLES;
        angle += NUM_ANGLES;
    } else {
        // Movement rotation uses [0,8). Its route clock can clear with the body
        // still between 7.5 and 8, so combat rotation must wrap the rounded 8.
        drawnAngle = lround(angle) % NUM_ANGLES;
    }
}

void UnitBase::quitDeviation() {
    QuantBotMissionAuthority::IssuerScope continuation(*currentGame, QuantBotMissionAuthority::NoScope);
    revalidateMissionTarget();
    if(wasDeviated()) {
        currentGame->getQuantBotMissionAuthority().release(objectID);
        const bool family = ModManager::instance().isTornieFamilyContentActive();
        const FixPoint healthRatio = family ? getHealth() / getMaxHealth() : 0;
        // revert back to real owner
        removeFromSelectionLists();
        if(attackMode == CAPTURE)
            noteZoneCaptureEnded(dynamic_cast<const ZoneStructure*>(target.getObjPointer()), "owner_changed");
        clearOrderQueue();      // the borrowing house's orders end with its control
        leaveFormation();
        setTarget(nullptr);
        setGuardPoint(location);
        setDestination(location);
        AITelemetry::log().repairReturnAborted(currentGame->getGameCycleCount(), getObjectID(), "owner_changed");
        owner = currentGame->getHouse(originalHouseID);
        refreshGraphics();
        deviationTimer = INVALID;
        if(family) {
            setHealth(getMaxHealth() * healthRatio);
            refreshRadarResearch();
        }
    }
    // Damage from here on is ordinary combat between the original houses again.
    if(deviationEpisode.active()) {
        DeviationReward::recordRelease(*this, deviationEpisode);
        deviationEpisode = DeviationReward::Episode();
    }
    // A capture that runs out inside a zone of the deviating team can leave the original
    // house with nothing that counts: decide that now, as a lost unit would.
    if(!active && pickedUp && !owner->isAlive()) owner->lose();
}

bool UnitBase::update() {
    QuantBotMissionAuthority::IssuerScope continuation(*currentGame, QuantBotMissionAuthority::NoScope);
    revalidateMissionTarget();
    // Direct attack-mode and owner assignments (deviation, carryall drop, order queue) skip
    // setTarget/doSetAttackMode; catch them here once a cycle. Unchanged, this is one compare.
    syncCaptureClaim();
    if(active) {
        // Player orders first, so a finished order hands over to the next one before this
        // cycle's targeting decides what the unit does.
        if(!orderQueue.empty() && !pickedUp) updateOrderQueue();

        // Phase timing for DuneCity-Performance.log only; never read by a decision. One clock
        // read per phase boundary, and none at all when FrameTiming::unitPhases is off.
        auto& timing = currentGame->frameTiming;
        const bool timed = timing.unitPhases;
        Uint64 lapStart = timed ? SDL_GetPerformanceCounter() : 0;
        const auto lap = [&](double& total, double& thisFrame) {
            if(!timed) return;
            const Uint64 now = SDL_GetPerformanceCounter();
            const double ms = currentGame->getElapsedMs(lapStart, now);
            total += ms;
            thisFrame += ms;
            lapStart = now;
        };

        targeting();
        lap(timing.unitTargetingMs, timing.unitTargetingMsThisFrame);

        // Dynasty updates movement and body rotation before its route script.
        // In particular, a tile arrival can start the next step on this tick.
        const bool dynastyTiming=usesDynastyGroundTiming();
        if(dynastyTiming) {
            move();
            lap(timing.unitMoveMs, timing.unitMoveMsThisFrame);
            if(active) turn();
            lap(timing.unitTurnMs, timing.unitTurnMsThisFrame);
        }
        if(active) navigate();
        lap(timing.unitNavigateMs, timing.unitNavigateMsThisFrame);

        if(!dynastyTiming) {
            move();
            lap(timing.unitMoveMs, timing.unitMoveMsThisFrame);
        }

        if(active) {
            if(!dynastyTiming) {
                turn();
                lap(timing.unitTurnMs, timing.unitTurnMsThisFrame);
            }
            updateVisibleUnits();
            lap(timing.unitVisibilityMs, timing.unitVisibilityMsThisFrame);
        }
    }

    if(getHealth() <= 0) {
        destroy();
        return false;
    }

    if(active) {
        // After movement, so a tile reached this cycle counts as progress immediately.
        updateStallTracking();
        tryLongStallCarryallRescue();
    }

    if(ModManager::instance().isTornieFamilyContentActive() && slowTimer > 0 && --slowTimer == 0
       && moving && currentGameMap->tileExists(location)) setSpeeds();
    if(recalculatePathTimer > 0) recalculatePathTimer--;
    if(findTargetTimer > 0) findTargetTimer--;
    if(primaryWeaponTimer > 0) primaryWeaponTimer--;
    if(carryallRequestCooldown > 0) carryallRequestCooldown--;
    if(secondaryWeaponTimer > 0) {
        secondaryWeaponTimer--;
    } else if(secondaryWeaponTimer == 0 && usesLauncherRocketPair()) {
        // Targeting had this tick to fire the due second rocket. If it could not
        // (health, lost target, range or a new order), discard the interrupted pair
        // instead of retaining a late follow-up until a future attack.
        secondaryWeaponTimer = INVALID;
    }
    if(deviationTimer != INVALID) {
        if(--deviationTimer <= 0) {
            quitDeviation();
        }
    }

    return true;
}

namespace {

bool usesCampaignSight(const House* house) {
    for(const auto& player : house->getPlayerList()) {
        // Razor 0xE990 checks the player's unveiled tile before 0x12E38
        // wakes a house. Deployed units have VIS_ALL even under shroud.
        if(dynamic_cast<const RazorAIPlayer*>(player.get()) && ModManager::instance().isRazorContentActive()
           && currentGame->getGameInitSettings().isRazorMissionsCampaign()) return true;
        if(const auto* campaign = dynamic_cast<const CampaignAIPlayer*>(player.get()))
            if(campaign->usesOriginalRules()) return true;
    }
    return false;
}

// Dune II "unveiled to the player": a house of this team has had the tile in sight. "Start
// with Explored Map" marks every tile explored for everyone, so there only recorded sight counts.
bool tileSeenByTeam(const Tile& tile, int teamID) {
    const bool preExplored = currentGame->getGameInitSettings().getGameOptions().startWithExploredMap;
    for(int h = 0; h < NUM_HOUSES; ++h) {
        const auto* house = currentGame->getHouse(h);
        if(house != nullptr && house->getTeamID() == teamID && tile.isExploredByHouse(h)
           && (!preExplored || tile.getLastAccess(h) != 0)) return true;
    }
    return false;
}

} // namespace

void UnitBase::updateVisibleUnits() {
    if(isAFlyingUnit()) {
        return;
    }

    if(!currentGameMap->tileExists(location)) {
        return;
    }

    auto* pTile = currentGameMap->getTile(location);
    for (auto h = 0; h < NUM_HOUSES; h++) {
        auto* pHouse = currentGame->getHouse(h);
        if(!pHouse) {
            continue;
        }

        // Check if this unit is currently VISIBLE to this house (fog of war, not just explored).
        // Natives (worms, crime troopers) are no opponent: neither seeing one nor being seen by
        // one activates a campaign AI.
        if(isVisible(pHouse->getTeamID()) && (pHouse->getTeamID() != getOwner()->getTeamID()) && (pHouse != getOwner())
           && !pHouse->isNatives() && !getOwner()->isNatives()) {
            pHouse->informDirectContactWithEnemy();
            getOwner()->informDirectContactWithEnemy();
            
            // TODO: Dynasty behavior (line 3188-3189): AMBUSH units switch to HUNT when spotted by enemy
            // Disabled for now - visibility system triggers too early (units switch even in shroud)
            // Damage-based AMBUSH->HUNT switching in handleDamage() is sufficient
            /*
            if(attackMode == AMBUSH) {
                SDL_Log("Unit %d (%s) in AMBUSH spotted by enemy house %d - switching to HUNT",
                        getObjectID(), resolveItemName(getItemID()).c_str(), h);
                doSetAttackMode(HUNT);
                findTargetTimer = 0;  // Allow immediate target search
            }
            */
            
            // ORIGINAL AI: Ground-only contact triggers mutual activation (unit.c:3111-3116)
            // Only ground units (not wingers/carryalls/ornithopters) activate AI
            if(isAGroundUnit() && !isAFlyingUnit() && (!pHouse->isAIActivated() || !getOwner()->isAIActivated())) {
                const bool ownerWaits = usesCampaignSight(getOwner());
                const bool observerWaits = usesCampaignSight(pHouse);
                // The player discovering a ground unit wakes its house. Preserve
                // mutual sight for AI-only opponents and immediate skirmish starts.
                if((!ownerWaits && !observerWaits)
                   || OriginalCampaignPolicy::sightActivates(observerWaits && !ownerWaits, false, false,
                                                             tileSeenByTeam(*pTile, pHouse->getTeamID()))) {
                    pHouse->activateAI();        // Observing house activates
                    getOwner()->activateAI();    // Unit's house also activates (mutual)
                }
            }
        }

        if(pTile->isExploredByTeam(pHouse->getTeamID())) {
            if(pHouse->getTeamID() == getOwner()->getTeamID()) {
                pHouse->informVisibleFriendlyUnit();
            } else {
                pHouse->informVisibleEnemyUnit();
                if(pHouse == pLocalHouse && !isSandwormUnit(itemID)) {
                    soundPlayer->playVoice(EnemyUnitsDetected, pHouse->getHouseID());
                }
                pHouse->informContactWithEnemy();
                getOwner()->informContactWithEnemy();
            }
        }
    }
}

bool UnitBase::marchesWith(const UnitBase* other) const {
    // Both members of one formation on its march (not forming up): the other one moves on, so it
    // is no obstacle - this unit waits behind it and plans its routes through it. A member holding
    // for one that fell behind counts while it has a next step: FormationOrders::update() makes it
    // give way to a mate stepping onto its tile. But a unit that fell behind its place (Recover)
    // routes round a member keeping the pace: following it, it could never close the gap.
    if(other == nullptr || other == this || formationGroup == 0 || formationFormUp.isValid()
       || other->formationGroup != formationGroup || other->owner != owner || other->formationFormUp.isValid())
        return false;
    switch(other->formationMarch) {
        case FormationPlanner::March::Hold: return other->nextSpotFound;
        case FormationPlanner::March::Pace: return formationMarch != FormationPlanner::March::Recover;
        case FormationPlanner::March::Recover:
        default: return true;
    }
}

bool UnitBase::canPathThrough(int xPos, int yPos) const {
    if(canPass(xPos, yPos)) return true;
    if(formationGroup == 0 || !currentGameMap->tileExists(xPos, yPos)) return false;
    // A marching formation plans its routes through its own marching members, not closed terrain.
    Tile* pTile = currentGameMap->getTile(xPos, yPos);
    if((pTile->isMountain() && !crossesMountains())
       || (Coord(xPos, yPos) != location
           && !RazorMovement::canEnter(getItemID(), static_cast<TERRAINTYPE>(pTile->getType())))) return false;
    const auto* occupant = dynamic_cast<const UnitBase*>(pTile->getGroundObject());
    return occupant != nullptr && marchesWith(occupant);
}

bool UnitBase::canPass(int xPos, int yPos) const {
    if(!currentGameMap->tileExists(xPos, yPos)) {
        return false;
    }

    Tile* pTile = currentGameMap->getTile(xPos, yPos);

    if((pTile->isMountain() && !crossesMountains())
       || (Coord(xPos, yPos) != location
           && !RazorMovement::canEnter(getItemID(), static_cast<TERRAINTYPE>(pTile->getType())))) {
        return false;
    }

    if(pTile->hasAGroundObject()) {
        ObjectBase *pObject = pTile->getGroundObject();

        if( (pObject != nullptr)
            && (pObject->getObjectID() == target.getObjectID())
            && targetFriendly
            && pObject->isAStructure()
            && (pObject->getOwner()->getTeamID() == owner->getTeamID())
            && pObject->isVisible(getOwner()->getTeamID()))
        {
            // are we entering a repair yard?
            return (goingToRepairYard && (pObject->getItemID() == Structure_RepairYard) && static_cast<const RepairYard*>(pObject)->isFree());
        } else {
            return false;
        }
    }

    return true;
}

UnitBase::PathInputFingerprint UnitBase::capturePathInputs() const {
    PathInputFingerprint inputs;
    inputs.location = location;
    inputs.destination = resolvePathDestination();
    inputs.pathingRevision = (currentGameMap != nullptr) ? currentGameMap->getPathingRevision() : 0;
    inputs.targetObjectID = target.getObjectID();
    inputs.houseID = (owner != nullptr) ? owner->getHouseID() : -1;
    inputs.teamID = (owner != nullptr) ? owner->getTeamID() : -1;
    inputs.targetFriendly = targetFriendly;
    inputs.goingToRepairYard = goingToRepairYard;
    inputs.itemID = itemID;
    inputs.originalHouseID = originalHouseID;
    const ObjectBase* targetObject = target.getObjPointer();
    if(targetObject != nullptr) {
        inputs.targetPresent = true;
        inputs.targetIsStructure = targetObject->isAStructure();
        inputs.targetItemID = targetObject->getItemID();
        if(targetObject->getOwner() != nullptr) inputs.targetOwnerTeamID = targetObject->getOwner()->getTeamID();
        if(owner != nullptr) inputs.targetVisibleToUs = targetObject->isVisible(owner->getTeamID());
        if(targetObject->getItemID() == Structure_RepairYard) {
            inputs.repairYardFree = static_cast<const RepairYard*>(targetObject)->isFree();
        }
    }
    return inputs;
}

Coord UnitBase::resolvePathDestination() const {
    if(target && target.getObjPointer() != nullptr) {
        const ObjectBase* pTargetObject = target.getObjPointer();

        if(isCarryallUnit(itemID) && getHarvesterDropoff(pTargetObject) != nullptr) {
            const auto* dropoff = getHarvesterDropoff(pTargetObject);
            return pTargetObject->getLocation() + Coord(dropoff->getStructureSizeX() - 1, 0);
        } else if(itemID == Unit_Frigate && pTargetObject->getItemID() == Structure_StarPort) {
            return pTargetObject->getLocation() + Coord(1,1);
        }

        return pTargetObject->getClosestPoint(location);
    }

    return destination;
}

void UnitBase::updateCachedPathMetadata(const Coord& destinationCoord) {
    updateCachedPathMetadata(destinationCoord,
        (currentGameMap != nullptr) ? currentGameMap->getPathingRevision() : 0);
}

void UnitBase::updateCachedPathMetadata(const Coord& destinationCoord, Uint32 revision) {
    cachedPathDestination = destinationCoord;
    cachedPathRevision = revision;
}

bool UnitBase::isCachedPathStillValid() {
    auto registerHit = [&]() {
        if(currentGame != nullptr) {
            currentGame->frameTiming.pathReuseHitsWindow++;
        }
    };
    auto registerMiss = [&]() {
        if(currentGame != nullptr) {
            currentGame->frameTiming.pathReuseMissesWindow++;
        }
    };

    if(pathList.empty() || currentGameMap == nullptr) {
        registerMiss();
        return false;
    }

    Coord desiredDestination = resolvePathDestination();
    if(!desiredDestination.isValid()) {
        registerMiss();
        return false;
    }
    
    // HUNT mode optimization: allow path reuse if target moved slightly
    // Only apply tolerance when queue is building up (>= 10) to reduce load
    if(desiredDestination != cachedPathDestination) {
        if(attackMode == HUNT) {
            // Check if queue is building up
            const bool queueBusy = (currentGame != nullptr) && 
                                   (currentGame->getPathRequestQueueSize() >= 10);
            
            if(queueBusy) {
                FixPoint distance = blockDistance(desiredDestination, cachedPathDestination);
                if(distance < 5) {
                    // Queue is building up and target moved < 5 tiles - keep heading in that direction
                    cachedPathDestination = desiredDestination;
                    registerHit();
                    return true;
                }
            }
            
            // Queue is healthy or target moved >5 tiles - repath for responsiveness
            if(currentGame != nullptr) {
                currentGame->frameTiming.pathInvalidHuntTooFar++;
            }
        } else {
            if(currentGame != nullptr) {
                currentGame->frameTiming.pathInvalidDestChanged++;
            }
        }
        
        // Not in HUNT or destination changed significantly
        registerMiss();
        return false;
    }

    const Uint32 currentRevision = currentGameMap->getPathingRevision();
    if(cachedPathRevision == currentRevision) {
        registerHit();
        return true;
    }

    int nodesChecked = 0;
    for(const Coord& coord : pathList) {
        if(!currentGameMap->tileExists(coord) || !canPathThrough(coord.x, coord.y)) {
            if(currentGame != nullptr) {
                currentGame->frameTiming.pathInvalidBlocked++;
            }
            registerMiss();
            return false;
        }

        if(++nodesChecked >= kPathValidationProbeCount) {
            // Record this validation for long routes too. The unchecked tail is
            // still protected by the live collision check before each step.
            cachedPathRevision = currentRevision;
            registerHit();
            return true;
        }
    }

    cachedPathRevision = currentRevision;
    registerHit();
    return true;
}

bool UnitBase::SearchPathWithAStar(std::size_t& nodesExpanded, bool& invalidDestination) {
    nodesExpanded = 0;
    invalidDestination = false;

    Coord destinationCoord = resolvePathDestination();

    AStarSearch pathfinder(currentGameMap, this, location, destinationCoord);
    nodesExpanded = static_cast<size_t>(pathfinder.getNodesChecked());
    pathList = pathfinder.getFoundPath();

    if(pathList.empty()) {
        cachedPathDestination.invalidate();
        cachedPathRevision = 0;
        nextSpotFound = false;
        return false;
    }

    updateCachedPathMetadata(destinationCoord);
    return true;
}

void UnitBase::drawSmoke(int x, int y) const {
    int frame = ((currentGame->getGameCycleCount() + (getObjectID() * 10)) / SMOKEDELAY) % (2*2);
    if(frame == 3) {
        frame = 1;
    }

    SDL_Texture* pSmokeTex = pGFXManager->getZoomedObjPic(ObjPic_Smoke, getOwner()->getHouseID(), currentZoomlevel);
    SDL_Rect dest = calcSpriteDrawingRect(pSmokeTex, x, y, 3, 1, HAlign::Center, VAlign::Bottom);
    SDL_Rect source = calcSpriteSourceRect(pSmokeTex, frame, 3);

    SDL_RenderCopy(renderer, pSmokeTex, &source, &dest);
}

void UnitBase::playAttackSound() {
}
