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

#include <structures/TurretBase.h>

#include <globals.h>

#include <Game.h>
#include <Map.h>
#include <House.h>
#include <Bullet.h>
#include <SoundPlayer.h>
#include <ScreenBorder.h>
#include <FileClasses/GFXManager.h>
#include <misc/draw_util.h>
#include <mod/ModManager.h>

#include <players/HumanPlayer.h>
#include <players/QuantBotMissionAuthority.h>

namespace {
const FixPoint kRocketTurretFireTolerance = 15.0_fix / 45.0_fix; // ~15 degrees in turret-angle units
const FixPoint kHalfCircle = 4_fix;  // 8 directions => half-circle is 4 units
const FixPoint kFullCircle = 8_fix;
}

TurretBase::TurretBase(House* newOwner) : StructureBase(newOwner)
{
    TurretBase::init();

    angle = currentGame->randomGen.rand(0, 7);
    drawnAngle = lround(angle);

    // BUG FIX: Stagger initial scans so not all turrets scan on first frame
    // Use objectID for deterministic staggering (no randomness needed for multiplayer)
    findTargetTimer = objectID % 50;  // 0-49 cycle stagger based on object ID
    weaponTimer = 0;
}

TurretBase::TurretBase(InputStream& stream) : StructureBase(stream) {
    TurretBase::init();

    findTargetTimer = stream.readSint32();
    weaponTimer = stream.readSint32();
}

void TurretBase::init() {
    attackSound = Sound_Gun;
    bulletType = Bullet_ShellTurret;

    structureSize.x = 1;
    structureSize.y = 1;

    canAttackStuff = true;
    attackMode = AREAGUARD;
}

TurretBase::~TurretBase() = default;

void TurretBase::save(OutputStream& stream) const {
    StructureBase::save(stream);

    stream.writeSint32(findTargetTimer);
    stream.writeSint32(weaponTimer);
}

void TurretBase::updateStructureSpecificStuff() {
    revalidateMissionTarget();
    if(target && (target.getObjPointer() != nullptr)) {
        // A building our side starts capturing is dropped unless a player ordered the attack.
        if(!canAttack(target.getObjPointer()) || !targetInWeaponRange()
           || (!wasForced() && (owner->spareForCapture(target.getObjPointer())
               || (currentGame->usesRazorUnitRules() && isCarryallUnit(target.getObjPointer()->getItemID()))))) {
            // MULTIPLAYER-SAFE: Track when turret loses ornithopter target
            if(getItemID() == Structure_RocketTurret && isOrnithopterUnit(target.getObjPointer()->getItemID())) {
                currentGame->combatStats.rocketTurretLosesOrniTarget++;
            }
            
            setTarget(nullptr);
            // BUG FIX: Reset timer when losing target to prevent immediate rescan spam
            // Use deterministic stagger based on objectID for multiplayer sync
            if(findTargetTimer < 25) {
                findTargetTimer = 25 + (objectID % 15);  // 25-39 cycles, deterministic per turret
            }
        } else if(targetInWeaponRange()) {
            Coord closestPoint = target.getObjPointer()->getClosestPoint(location);
            int wantedAngle = destinationDrawnAngle(location, closestPoint);

            if(angle != wantedAngle) {
                // turn
                FixPoint  angleLeft = 0;
                FixPoint  angleRight = 0;

                if(angle > wantedAngle) {
                    angleRight = angle - wantedAngle;
                    angleLeft = FixPoint::abs(NUM_ANGLES-angle)+wantedAngle;
                }
                else if(angle < wantedAngle) {
                    angleRight = FixPoint::abs(NUM_ANGLES-wantedAngle) + angle;
                    angleLeft = wantedAngle - angle;
                }

                if(angleLeft <= angleRight) {
                    turnLeft();
                } else {
                    turnRight();
                }
            }

            bool shouldFire = false;
            if(bulletType == Bullet_TurretRocket) {
                FixPoint desiredAngle = FixPoint(wantedAngle);
                FixPoint angleDelta = FixPoint::abs(angle - desiredAngle);
                if(angleDelta > kHalfCircle) {
                    angleDelta = kFullCircle - angleDelta;
                }
                if(angleDelta <= kRocketTurretFireTolerance) {
                    shouldFire = true;
                }
                
                // MULTIPLAYER-SAFE: Track firing opportunities for rocket turrets vs ornithopters
                if(getItemID() == Structure_RocketTurret && isOrnithopterUnit(target.getObjPointer()->getItemID())) {
                    if(shouldFire) {
                        currentGame->combatStats.orniInRangeCorrectAngle++;
                    } else {
                        currentGame->combatStats.orniInRangeButWrongAngle++;
                    }
                }
            } else if(drawnAngle == wantedAngle) {
                shouldFire = true;
            }

            if(shouldFire) {
                attack();
            }

        } else {
            setTarget(nullptr);
            // BUG FIX: Reset timer when target moves out of range
            // Use deterministic stagger based on objectID for multiplayer sync
            if(findTargetTimer < 25) {
                findTargetTimer = 25 + (objectID % 15);  // 25-39 cycles, deterministic per turret
            }
        }
    } else if((attackMode != STOP) && (findTargetTimer == 0)) {
        // Measure turret target scan performance
        const Uint64 scanStart = SDL_GetPerformanceCounter();
        const ObjectBase* newTarget = findTarget();
        
        // MULTIPLAYER-SAFE: Track stats unconditionally (doesn't affect game logic)
        if(getItemID() == Structure_RocketTurret && newTarget && isOrnithopterUnit(newTarget->getItemID())) {
            currentGame->combatStats.rocketTurretTargetsOrni++;
        }
        
        setTarget(newTarget);
        setForced(false); // chosen by the turret, not ordered
        const Uint64 scanEnd = SDL_GetPerformanceCounter();
        
        // Record timing to Game's performance tracking system
        const double scanMs = currentGame->getElapsedMs(scanStart, scanEnd);
        currentGame->frameTiming.turretScanMsThisFrame += scanMs;
        currentGame->frameTiming.turretScansThisFrame++;
        
        // Scan every ~1 second at default speed (16ms/cycle) with deterministic stagger
        // Base: 50 cycles, Stagger: 0-19 cycles per turret (based on objectID)
        // Result: 50-69 cycle intervals, averages to ~59.5 cycles = 0.95 seconds
        findTargetTimer = 50 + (objectID % 20);
    }

    if(findTargetTimer > 0) {
        findTargetTimer--;
    }

    if(weaponTimer > 0) {
        weaponTimer--;
    }
}

void TurretBase::handleActionCommand(int xPos, int yPos) {
    if(currentGameMap->tileExists(xPos, yPos)) {
        ObjectBase* tempTarget = currentGameMap->getTile(xPos, yPos)->getObject();
        currentGame->getCommandManager().addCommand(Command(pLocalPlayer->getPlayerID(), CMD_TURRET_ATTACKOBJECT,objectID,tempTarget->getObjectID()));

    }
}

void TurretBase::doAttackObject(Uint32 targetObjectID) {
    const ObjectBase* pObject = currentGame->getObjectManager().getObject(targetObjectID);
    doAttackObject(pObject);
}

void TurretBase::doAttackObject(const ObjectBase* pObject) {
    if(pObject == nullptr || !allowsMissionTarget(*pObject)
       || (currentGame->usesRazorUnitRules() && owner->isAI() && isCarryallUnit(pObject->getItemID()))) {
        return;
    }

    setDestination(INVALID_POS,INVALID_POS);
    setTarget(pObject);
    setForced(true);
    currentGame->getQuantBotMissionAuthority().accepted(*currentGame, *this);
}

bool TurretBase::targetAllowed(const ObjectBase* object) {
    return object == nullptr || !object->isAStructure()
        || currentGame->getGameInitSettings().getGameOptions().turretsFireOnBuildings;
}

bool TurretBase::canAttack(const ObjectBase* object) const {
    // Rocket and Gun Turrets only: Tornie-family posts keep their own targeting.
    const bool turret = itemID == Structure_GunTurret || itemID == Structure_RocketTurret;
    return (!turret || targetAllowed(object)) && ObjectBase::canAttack(object);
}

void TurretBase::handleDamage(int damage, Uint32 damagerID, House* damagerOwner,
                                 const DeviationReward::Provenance& provenance) {
    // Call base class damage handling
    ObjectBase::handleDamage(damage, damagerID, damagerOwner, provenance);
    
    // If turret doesn't have a target, scan soon (but not immediately to prevent spam)
    // This allows turrets to retaliate quickly when attacked
    if(!target && findTargetTimer > 10) {
        findTargetTimer = 10;  // Scan in 10 cycles = quick response to damage
    }
}

void TurretBase::turnLeft() {
    angle += currentGame->objectData.data[itemID][getTechnologyHouseID()].turnspeed;
    if (angle >= 7.5_fix)    //must keep drawnangle between 0 and 7
        angle -= 8;
    drawnAngle = lround(angle);
    firstAnimFrame = lastAnimFrame = ((10-drawnAngle) % 8) + 2;
    if(justPlacedTimer <= 0) {
        curAnimFrame = firstAnimFrame;
    }
}

void TurretBase::turnRight() {
    angle -= currentGame->objectData.data[itemID][getTechnologyHouseID()].turnspeed;
    if(angle < -0.5_fix) {
        //must keep angle between 0 and 7
        angle += 8;
    }
    drawnAngle = lround(angle);
    firstAnimFrame = lastAnimFrame = ((10-drawnAngle) % 8) + 2;
    if(justPlacedTimer <= 0) {
        curAnimFrame = firstAnimFrame;
    }
}

void TurretBase::blitToScreen() {
    StructureBase::blitToScreen();

    if(currentGame == nullptr || pGFXManager == nullptr || fireFlashStartMs == 0 || justPlacedTimer > 0) {
        return;
    }
    const Uint32 elapsedMs = currentGame->getGameTime() - fireFlashStartMs;
    constexpr Uint32 kFlashFrameMs = 60;
    constexpr Uint32 kFlashTotalMs = kFlashFrameMs * 3;
    if(elapsedMs >= kFlashTotalMs) {
        fireFlashStartMs = 0;
        return;
    }

    const int stage = static_cast<int>(elapsedMs / kFlashFrameMs); // 0, 1, 2
    const unsigned int flashPicID = (stage == 0) ? ObjPic_Hit_ShellSmall
                                  : (stage == 1) ? ObjPic_Hit_ShellMedium
                                                 : ObjPic_Hit_ShellLarge;
    SDL_Texture* flashTex = pGFXManager->getZoomedObjPic(flashPicID, owner ? owner->getHouseID() : HOUSE_HARKONNEN, currentZoomlevel);
    if(flashTex == nullptr) {
        return;
    }

    // 8 Dune Legacy angles: 0=E, 1=NE, 2=N, 3=NW, 4=W, 5=SW, 6=S, 7=SE
    static constexpr int kDirX[8] = {  1,  1,  0, -1, -1, -1,  0,  1 };
    static constexpr int kDirY[8] = {  0, -1, -1, -1,  0,  1,  1,  1 };
    const int dir = ((drawnAngle % 8) + 8) % 8;
    const bool diag = (dir & 1) != 0;
    const int fwd = diag ? 10 : 14;
    const Coord center = getCenterPoint();

    auto drawFlashAt = [&](int wx, int wy) {
        const int sx = screenborder->world2screenX(wx);
        const int sy = screenborder->world2screenY(wy);
        SDL_Rect dest = calcSpriteDrawingRect(flashTex, sx, sy, 1, 1, HAlign::Center, VAlign::Center);
        SDL_RenderCopy(renderer, flashTex, nullptr, &dest);
    };

    if(fireFlashRocket) {
        // Twin rocket pods sit perpendicular to the barrel direction
        const int perp = diag ? 6 : 9;
        const int px = -kDirY[dir] * perp;
        const int py =  kDirX[dir] * perp;
        const int fx = center.x + kDirX[dir] * (diag ? 8 : 10);
        const int fy = center.y + kDirY[dir] * (diag ? 8 : 10);
        drawFlashAt(fx + px, fy + py);
        drawFlashAt(fx - px, fy - py);
    } else {
        drawFlashAt(center.x + kDirX[dir] * fwd, center.y + kDirY[dir] * fwd);
    }
}

void TurretBase::attack() {
    if((weaponTimer == 0) && (target.getObjPointer() != nullptr)) {
        Coord centerPoint = getCenterPoint();
        ObjectBase* pObject = target.getObjPointer();
        Coord targetCenterPoint = pObject->getClosestCenterPoint(location);
        int damage = currentGame->objectData.data[itemID][getTechnologyHouseID()].weapondamage;
        if(ModManager::instance().isTornieFamilyContentActive()) damage = owner->radarAttackDamage(itemID, damage);

        bulletList.push_back( new Bullet( objectID, &centerPoint, &targetCenterPoint,bulletType,
                                               damage,
                                               pObject->isAFlyingUnit(),
                                               pObject) );

        fireFlashStartMs = currentGame->getGameTime();
        fireFlashRocket = (bulletType == Bullet_TurretRocket);
        currentGameMap->viewMap(pObject->getOwner()->getHouseID(), location, 2);
        if(!soundPlayer->playModAttackSoundAt(itemID, location)) soundPlayer->playSoundAt(attackSound, location);
        weaponTimer = getWeaponReloadTime();
    }
}
